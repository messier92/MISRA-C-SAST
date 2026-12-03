#include "Rule0110.h"

#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Basic/SourceManager.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

namespace {

bool isHeaderPath(const std::string& path) {
    if (path.empty()) return false;
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    return ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx" || ext == ".inl";
}

bool isMainEntryFunction(const FunctionDecl* fd) {
    if (!fd) return false;
    if (fd->isMain()) return true;
    return fd->getIdentifier() != nullptr &&
           fd->getName() == "main" &&
           !isa<CXXMethodDecl>(fd) &&
           fd->getDeclContext() &&
           fd->getDeclContext()->getRedeclContext()->isTranslationUnit();
}

bool isInsideExternCLinkage(const FunctionDecl* fd) {
    if (!fd) return false;
    if (fd->isExternC()) return true;
    for (const DeclContext* dc = fd->getLexicalDeclContext();
         dc != nullptr;
         dc = dc->getLexicalParent()) {
        if (const auto* lsd = dyn_cast<LinkageSpecDecl>(dc)) {
            if (lsd->getLanguage() == LinkageSpecLanguageIDs::C) {
                return true;
            }
        }
    }
    return false;
}

bool isInternalLinkageFreeFunction(const FunctionDecl* fd) {
    if (!fd || isa<CXXMethodDecl>(fd)) return false;
    if (fd->getStorageClass() == SC_Static) return true;
    if (fd->isInAnonymousNamespace()) return true;
    return false;
}

/// Build a stable cross-TU signature key distinguishing overloaded functions
/// by qualified name and canonical parameter types.
std::string buildFunctionSignatureKey(const FunctionDecl* fd) {
    if (!fd) return "";
    std::string key = fd->getQualifiedNameAsString();
    key.push_back('(');
    for (unsigned i = 0; i < fd->getNumParams(); ++i) {
        if (i > 0) key.push_back(',');
        if (const ParmVarDecl* p = fd->getParamDecl(i)) {
            // Strip top-level cv-qualifiers on by-value parameters (per C++
            // function signature rules, `f(int)` and `f(const int)` are the
            // same function, while `const T&` and `const T*` keep inner const).
            key += p->getType().getCanonicalType().getUnqualifiedType().getAsString();
        }
    }
    key.push_back(')');
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd)) {
        if (md->isConst()) key += " const";
    }
    return key;
}

/// Returns true if `fd` is an entity exempt from Rule 0-1-10 under MISRA C++:2008.
bool isExemptFunction(const FunctionDecl* fd) {
    if (!fd) return true;
    if (fd->isImplicit() || fd->isDefaulted() || fd->isDeleted()) return true;
    if (isMainEntryFunction(fd)) return true;

    // Exclude templates and template instantiations.
    if (fd->getDescribedFunctionTemplate() != nullptr ||
        fd->isTemplateInstantiation() ||
        fd->isDependentContext()) {
        return true;
    }

    // Exclude explicitly annotated entrypoints / callbacks / exported symbols.
    if (fd->hasAttr<UnusedAttr>() ||
        fd->hasAttr<UsedAttr>() ||
        fd->hasAttr<ConstructorAttr>() ||
        fd->hasAttr<DestructorAttr>() ||
        fd->hasAttr<DLLExportAttr>()) {
        return true;
    }

    // Exclude special member functions, overloaded operators, virtual methods,
    // lambdas, and class member functions (public/protected API, Qt slots, etc.).
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd)) {
        if (isa<CXXConstructorDecl>(md) ||
            isa<CXXDestructorDecl>(md)  ||
            isa<CXXConversionDecl>(md)  ||
            md->isOverloadedOperator()  ||
            md->isVirtual()) {
            return true;
        }
        if (const CXXRecordDecl* parent = md->getParent()) {
            if (parent->isLambda()) return true;
        }
        // Class member functions are excluded from free-function Rule 0-1-10
        // checks to avoid false positives on class APIs, Qt slots, and unit tests.
        return true;
    }

    if (fd->isOverloadedOperator()) return true;

    // Exclude external-linkage `extern "C"` functions (C API / ISR / runtime hooks).
    if (!isInternalLinkageFreeFunction(fd) && isInsideExternCLinkage(fd)) {
        return true;
    }

    return false;
}

class FunctionUsageCollector : public SafeASTVisitor<FunctionUsageCollector> {
public:
    FunctionUsageCollector(const SourceManager& sm, const ViolationStore* store)
        : sm_(sm), store_(store) {}

    bool TraverseFunctionDecl(FunctionDecl* fd) {
        if (!fd) return true;

        if (isMainEntryFunction(fd) && fd->isThisDeclarationADefinition()) {
            hasMain_ = true;
        }

        // Collect project function definitions (strictly distinguishing
        // definitions from pure forward declarations).
        if (fd->isThisDeclarationADefinition() && fd->hasBody() && !isExemptFunction(fd)) {
            SourceLocation loc = fd->getLocation();
            if (loc.isInvalid()) loc = fd->getBeginLoc();
            if (Rule::isProjectLocation(loc, sm_, store_)) {
                definedFunctions_.push_back(fd);
            }
        }

        const FunctionDecl* prevFunc = currentFunc_;
        currentFunc_ = fd->getCanonicalDecl();
        bool res = SafeASTVisitor<FunctionUsageCollector>::TraverseFunctionDecl(fd);
        currentFunc_ = prevFunc;
        return res;
    }

    bool VisitCallExpr(CallExpr* call) {
        if (!call) return true;
        if (const FunctionDecl* callee = call->getDirectCallee()) {
            recordReference(callee);
        }
        return true;
    }

    bool VisitDeclRefExpr(DeclRefExpr* dre) {
        if (!dre) return true;
        if (const auto* fd = dyn_cast<FunctionDecl>(dre->getDecl())) {
            // Covers direct calls, function pointer assignments, callbacks,
            // array/table initializers, and non-type template arguments.
            recordReference(fd);
        }
        return true;
    }

    bool VisitMemberExpr(MemberExpr* me) {
        if (!me) return true;
        if (const auto* fd = dyn_cast<FunctionDecl>(me->getMemberDecl())) {
            recordReference(fd);
        }
        return true;
    }

    bool VisitOverloadExpr(OverloadExpr* oe) {
        if (!oe) return true;
        for (const NamedDecl* nd : oe->decls()) {
            if (const auto* fd = dyn_cast<FunctionDecl>(nd)) {
                recordReference(fd);
            }
        }
        return true;
    }

    const SourceManager& sm_;
    const ViolationStore* store_ = nullptr;
    const FunctionDecl* currentFunc_ = nullptr;
    bool hasMain_ = false;
    std::vector<const FunctionDecl*> definedFunctions_;
    std::unordered_set<const FunctionDecl*> referencedCanonDecls_;
    std::unordered_set<std::string> referencedSignatureKeys_;

private:
    void recordReference(const FunctionDecl* callee) {
        if (!callee) return;
        const FunctionDecl* canon = callee->getCanonicalDecl();
        // Ignore pure self-recursive calls inside the function's own body.
        if (currentFunc_ && canon == currentFunc_) {
            return;
        }
        referencedCanonDecls_.insert(canon);
        std::string sigKey = buildFunctionSignatureKey(canon);
        if (!sigKey.empty()) {
            referencedSignatureKeys_.insert(std::move(sigKey));
        }
    }
};

} // namespace

Rule0110::Rule0110()
    : Rule("MISRA-0-1-10",
           "Every defined function shall be called at least once.") {}

void Rule0110::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(translationUnitDecl().bind("tu"), this);
}

void Rule0110::run(const MatchFinder::MatchResult& result) {
    const auto* tu = result.Nodes.getNodeAs<TranslationUnitDecl>("tu");
    if (!tu) return;

    const SourceManager& sm = *result.SourceManager;
    setContext(result.Context);

    FunctionUsageCollector collector(sm, store_);
    collector.TraverseAST(*result.Context);

    if (db_) {
        if (collector.hasMain_) {
            db_->markHasMain();
        }
        for (const std::string& sigKey : collector.referencedSignatureKeys_) {
            db_->addFunctionReference(sigKey);
        }
    }

    for (const FunctionDecl* fd : collector.definedFunctions_) {
        const FunctionDecl* canon = fd->getCanonicalDecl();
        SourceLocation loc = fd->getLocation();
        if (loc.isInvalid()) loc = fd->getBeginLoc();
        std::string canonFile = Rule::getCanonicalFilePath(loc, sm);

        // Skip inline functions defined in header files (e.g. `static inline`
        // utilities included by multiple translation units).
        if (fd->isInlined() && isHeaderPath(canonFile)) {
            continue;
        }

        bool calledInTu = (collector.referencedCanonDecls_.count(canon) > 0);
        if (isInternalLinkageFreeFunction(fd)) {
            // Internal-linkage functions (static / anonymous namespace) cannot
            // be called from other translation units; evaluate immediately.
            if (!calledInTu) {
                report(loc,
                       "Function '" + fd->getNameAsString() +
                       "' is defined but never called [MISRA-0-1-10]");
            }
            continue;
        }

        // External-linkage free functions: record in GlobalSymbolDatabase for
        // cross-TU resolution so functions called from other TUs are not flagged.
        if (db_) {
            GlobalSymbolDatabase::FunctionDefRecord rec;
            rec.signatureKey = buildFunctionSignatureKey(canon);
            rec.displayName  = fd->getNameAsString();
            rec.file         = canonFile;
            SourceLocation spellingLoc = sm.getSpellingLoc(loc);
            PresumedLoc presumed = sm.getPresumedLoc(spellingLoc);
            if (presumed.isValid()) {
                rec.line = presumed.getLine();
                rec.col  = presumed.getColumn();
            }
            rec.sourceLine      = getSourceLine(spellingLoc);
            rec.definedInMainTu = collector.hasMain_;
            db_->addFunctionDefinition(rec);
        } else if (collector.hasMain_ && !calledInTu) {
            report(loc,
                   "Function '" + fd->getNameAsString() +
                   "' is defined but never called [MISRA-0-1-10]");
        }
    }
}

} // namespace misra
