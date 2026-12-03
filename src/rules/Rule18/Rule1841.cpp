#include "Rule1841.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Lex/Lexer.h"

#include <set>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

namespace {

bool isProhibitedCAllocName(llvm::StringRef name) {
    return name == "malloc"  ||
           name == "calloc"  ||
           name == "realloc" ||
           name == "free";
}

bool isAllocaName(llvm::StringRef name) {
    return name == "alloca" || name == "_alloca" || name == "__builtin_alloca";
}

/// Returns true if `fd` is declared in the global namespace, an `extern "C"`
/// linkage specification in global scope, or the `std` namespace (including
/// inline namespaces inside `std`). Returns false for class methods or
/// user-defined namespaces such as `mylib::malloc`.
bool isGlobalOrStdNamespace(const FunctionDecl* fd) {
    if (!fd || isa<CXXMethodDecl>(fd)) return false;
    const DeclContext* dc = fd->getDeclContext();
    if (!dc) return false;
    dc = dc->getRedeclContext();
    if (dc->isTranslationUnit() || dc->isExternCContext()) {
        return true;
    }
    if (const auto* ns = dyn_cast<NamespaceDecl>(dc)) {
        if (ns->isStdNamespace()) return true;
        // Walk up through inline namespaces inside `std` (e.g. `std::__1`).
        const DeclContext* parent = ns->getParent();
        while (parent && parent->isInlineNamespace()) {
            parent = parent->getParent();
        }
        if (const auto* parentNs = dyn_cast_or_null<NamespaceDecl>(parent)) {
            if (parentNs->isStdNamespace()) return true;
        }
    }
    return false;
}

/// Verify that `fd` has a signature compatible with the standard C allocation
/// function or `alloca`, preventing false positives on unrelated global
/// functions that happen to share a name with different parameter types.
bool hasStandardAllocSignature(const FunctionDecl* fd, llvm::StringRef name) {
    if (!fd) return false;
    if (fd->getBuiltinID() != 0) return true;

    unsigned numParams = fd->getNumParams();
    if (name == "malloc" || isAllocaName(name)) {
        if (numParams != 1) return false;
        QualType p0 = fd->getParamDecl(0)->getType().getCanonicalType();
        return p0->isIntegerType() && !p0->isBooleanType();
    }
    if (name == "calloc") {
        if (numParams != 2) return false;
        QualType p0 = fd->getParamDecl(0)->getType().getCanonicalType();
        QualType p1 = fd->getParamDecl(1)->getType().getCanonicalType();
        return p0->isIntegerType() && !p0->isBooleanType() &&
               p1->isIntegerType() && !p1->isBooleanType();
    }
    if (name == "realloc") {
        if (numParams != 2) return false;
        QualType p0 = fd->getParamDecl(0)->getType().getCanonicalType();
        QualType p1 = fd->getParamDecl(1)->getType().getCanonicalType();
        return p0->isPointerType() && p1->isIntegerType() && !p1->isBooleanType();
    }
    if (name == "free") {
        if (numParams != 1) return false;
        QualType p0 = fd->getParamDecl(0)->getType().getCanonicalType();
        return p0->isPointerType();
    }
    return false;
}

/// Resolve a call location to a project location: when a standard library macro
/// (such as MSVC's `#define alloca _alloca` in `<malloc.h>`) expands in a
/// project file, return the expansion location in the project file.
SourceLocation resolveReportLocation(SourceLocation loc,
                                     const SourceManager& sm,
                                     const ViolationStore* store) {
    if (loc.isInvalid()) return SourceLocation();
    if (Rule::isProjectLocation(loc, sm, store)) {
        return loc;
    }
    if (loc.isMacroID()) {
        SourceLocation expLoc = sm.getExpansionLoc(loc);
        if (expLoc.isValid() && Rule::isProjectLocation(expLoc, sm, store)) {
            return expLoc;
        }
    }
    return SourceLocation();
}

/// AST visitor collecting all prohibited dynamic heap memory allocations
/// (non-placement `new`/`new[]`, `delete`/`delete[]`, `malloc`, `calloc`,
/// `realloc`, `free`, `alloca`, and direct non-placement `operator new`/
/// `operator delete` calls) plus project function bodies for error-recovery
/// scanning when standard headers are omitted.
class HeapAllocVisitor : public SafeASTVisitor<HeapAllocVisitor> {
public:
    HeapAllocVisitor(const SourceManager& sm,
                     const ViolationStore* store,
                     std::function<void(SourceLocation, const std::string&)> reportFn)
        : sm_(sm), store_(store), reportFn_(std::move(reportFn)) {}

    bool TraverseFunctionDecl(FunctionDecl* fd) {
        if (!fd) return true;
        if (fd->isImplicit() || fd->isTemplateInstantiation()) {
            return true;
        }
        SourceLocation loc = fd->getLocation();
        if (loc.isInvalid()) loc = fd->getBeginLoc();
        if (Rule::isProjectLocation(loc, sm_, store_)) {
            if (fd->getIdentifier()) {
                userDeclaredFuncNames_.insert(fd->getName().str());
            }
            if (fd->hasBody()) {
                projectFunctions_.push_back(fd);
            }
        }
        return SafeASTVisitor<HeapAllocVisitor>::TraverseFunctionDecl(fd);
    }

    bool VisitCXXNewExpr(CXXNewExpr* newExpr) {
        if (!newExpr) return true;
        SourceLocation loc = resolveReportLocation(newExpr->getBeginLoc(), sm_, store_);
        if (loc.isInvalid()) return true;

        // Placement `new` (e.g., `new (buffer) T(...)`) has one or more placement
        // arguments and is permitted under MISRA C++:2008 Rule 18-4-1.
        if (newExpr->getNumPlacementArgs() > 0) {
            return true;
        }

        const char* opName = newExpr->isArray() ? "new[]" : "new";
        reportOnce(loc,
                   std::string("Dynamic heap memory allocation using '") + opName +
                   "' operator is prohibited [MISRA-18-4-1]");
        return true;
    }

    bool VisitCXXDeleteExpr(CXXDeleteExpr* delExpr) {
        if (!delExpr) return true;
        SourceLocation loc = resolveReportLocation(delExpr->getBeginLoc(), sm_, store_);
        if (loc.isInvalid()) return true;

        const char* opName = delExpr->isArrayForm() ? "delete[]" : "delete";
        reportOnce(loc,
                   std::string("Dynamic heap memory deallocation using '") + opName +
                   "' operator is prohibited [MISRA-18-4-1]");
        return true;
    }

    bool VisitCallExpr(CallExpr* call) {
        if (!call) return true;
        // Member function calls (e.g. `allocator.free()`, `pool.malloc()`) are
        // not C heap allocation functions.
        if (isa<CXXMemberCallExpr>(call)) return true;

        SourceLocation loc = resolveReportLocation(call->getBeginLoc(), sm_, store_);
        if (loc.isInvalid()) return true;

        const FunctionDecl* callee = call->getDirectCallee();
        if (!callee) return true;

        // 1. Direct calls to global `operator new` / `operator new[]` /
        //    `operator delete` / `operator delete[]` (distinguishing placement forms).
        OverloadedOperatorKind oo = callee->getOverloadedOperator();
        if (oo == OO_New || oo == OO_Array_New) {
            if (isGlobalOrStdNamespace(callee) && call->getNumArgs() == 1) {
                const char* opName = (oo == OO_Array_New) ? "operator new[]" : "operator new";
                reportOnce(loc,
                           std::string("Dynamic heap memory allocation using '") + opName +
                           "' is prohibited [MISRA-18-4-1]");
            }
            return true;
        }
        if (oo == OO_Delete || oo == OO_Array_Delete) {
            if (isGlobalOrStdNamespace(callee)) {
                bool isNonPlacement = (call->getNumArgs() == 1);
                if (!isNonPlacement && call->getNumArgs() == 2) {
                    // C++14 sized deallocation `operator delete(void*, std::size_t)`
                    // is non-placement, whereas `operator delete(void*, void*)` is placement.
                    QualType secondParam =
                        callee->getNumParams() >= 2
                            ? callee->getParamDecl(1)->getType().getCanonicalType()
                            : QualType();
                    if (!secondParam.isNull() && secondParam->isIntegerType()) {
                        isNonPlacement = true;
                    }
                }
                if (isNonPlacement) {
                    const char* opName =
                        (oo == OO_Array_Delete) ? "operator delete[]" : "operator delete";
                    reportOnce(loc,
                               std::string("Dynamic heap memory deallocation using '") + opName +
                               "' is prohibited [MISRA-18-4-1]");
                }
            }
            return true;
        }

        // 2. C heap allocation functions (`malloc`, `calloc`, `realloc`, `free`)
        //    and `alloca` (`alloca`, `_alloca`, `__builtin_alloca`).
        if (!callee->getIdentifier()) return true;
        llvm::StringRef name = callee->getName();

        if (!isProhibitedCAllocName(name) && !isAllocaName(name)) {
            return true;
        }

        if (!isGlobalOrStdNamespace(callee)) {
            return true;
        }

        // Accept system-header/builtin declarations or matching standard signatures.
        bool fromSystemOrBuiltin =
            callee->getBuiltinID() != 0 ||
            (callee->getLocation().isValid() &&
             sm_.isInSystemHeader(sm_.getSpellingLoc(callee->getLocation())));
        if (!fromSystemOrBuiltin && !hasStandardAllocSignature(callee, name)) {
            return true;
        }

        std::string displayName = isAllocaName(name) ? "alloca" : name.str();
        reportOnce(loc,
                   "Dynamic memory allocation function '" + displayName +
                   "' shall not be used [MISRA-18-4-1]");
        return true;
    }

    /// Fallback token-stream scan inside project function bodies when Clang
    /// encountered frontend parse errors (e.g. missing `#include <cstdlib>` or
    /// `#include <malloc.h>` causing `std::malloc`/`std::free`/`alloca` calls
    /// to be omitted from the AST).
    void scanBodiesForUnresolvedAllocCalls(const LangOptions& langOpts) {
        for (const FunctionDecl* fn : projectFunctions_) {
            const Stmt* body = fn ? fn->getBody() : nullptr;
            if (!body) continue;

            SourceLocation startLoc = sm_.getSpellingLoc(body->getBeginLoc());
            SourceLocation endLoc   = sm_.getSpellingLoc(body->getEndLoc());
            if (startLoc.isInvalid() || endLoc.isInvalid()) continue;

            FileID fid = sm_.getFileID(startLoc);
            if (fid != sm_.getFileID(endLoc)) continue;

            bool invalid = false;
            llvm::StringRef buffer = sm_.getBufferData(fid, &invalid);
            if (invalid) continue;

            const char* startPtr = sm_.getCharacterData(startLoc, &invalid);
            if (invalid || !startPtr) continue;
            const char* endPtr = sm_.getCharacterData(endLoc, &invalid);
            if (invalid || !endPtr || startPtr >= endPtr) continue;

            Lexer lexer(sm_.getLocForStartOfFile(fid), langOpts,
                        buffer.begin(), startPtr, endPtr);
            lexer.SetCommentRetentionState(false);

            std::vector<Token> tokens;
            Token tok;
            while (!lexer.LexFromRawLexer(tok)) {
                tokens.push_back(tok);
            }

            for (size_t i = 0; i + 1 < tokens.size(); ++i) {
                if (!tokens[i].is(tok::raw_identifier)) continue;
                llvm::StringRef name = tokens[i].getRawIdentifier();
                if (!isProhibitedCAllocName(name) && !isAllocaName(name)) {
                    continue;
                }
                if (!tokens[i + 1].is(tok::l_paren)) continue;

                // Skip member accesses (`obj.free()`, `ptr->malloc()`).
                if (i >= 1 && tokens[i - 1].isOneOf(tok::period, tok::arrow)) {
                    continue;
                }

                // Check namespace qualifier before `name`:
                //   - `std::name(` or `::name(` -> standard/global call (always flag)
                //   - `other_ns::name(` -> user namespace call (never flag)
                bool isStdOrGlobalQualified = false;
                if (i >= 1 && tokens[i - 1].is(tok::coloncolon)) {
                    if (i >= 2 && tokens[i - 2].is(tok::raw_identifier)) {
                        if (tokens[i - 2].getRawIdentifier() == "std") {
                            isStdOrGlobalQualified = true;
                        } else {
                            continue; // Qualified by a non-std namespace/class.
                        }
                    } else {
                        isStdOrGlobalQualified = true; // Global `::name(`
                    }
                } else {
                    // Unqualified call: skip if a user function with this name
                    // was declared in project code.
                    if (userDeclaredFuncNames_.count(name.str()) > 0) {
                        continue;
                    }
                }

                if (isStdOrGlobalQualified || isAllocaName(name) || isProhibitedCAllocName(name)) {
                    SourceLocation callLoc = tokens[i].getLocation();
                    std::string displayName = isAllocaName(name) ? "alloca" : name.str();
                    reportOnce(callLoc,
                               "Dynamic memory allocation function '" + displayName +
                               "' shall not be used [MISRA-18-4-1]");
                }
            }
        }
    }

private:
    void reportOnce(SourceLocation loc, const std::string& msg) {
        SourceLocation spelling = sm_.getSpellingLoc(loc);
        if (spelling.isInvalid()) return;
        std::string canonFile = Rule::getCanonicalFilePath(spelling, sm_);
        unsigned line = sm_.getSpellingLineNumber(spelling);
        if (canonFile.empty() || line == 0) return;

        auto key = std::make_pair(ProjectFileFilter::normalisePath(canonFile), line);
        if (!reportedLines_.insert(key).second) {
            return;
        }
        reportFn_(loc, msg);
    }

    const SourceManager& sm_;
    const ViolationStore* store_ = nullptr;
    std::function<void(SourceLocation, const std::string&)> reportFn_;
    std::vector<const FunctionDecl*> projectFunctions_;
    std::unordered_set<std::string> userDeclaredFuncNames_;
    std::set<std::pair<std::string, unsigned>> reportedLines_;
};

} // namespace

Rule1841::Rule1841()
    : Rule("MISRA-18-4-1",
           "Dynamic heap memory allocation shall not be used.") {}

void Rule1841::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(translationUnitDecl().bind("tu"), this);
}

void Rule1841::run(const MatchFinder::MatchResult& result) {
    const auto* tu = result.Nodes.getNodeAs<TranslationUnitDecl>("tu");
    if (!tu) return;

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    HeapAllocVisitor visitor(
        sm,
        store_,
        [this](SourceLocation loc, const std::string& msg) {
            report(loc, msg);
        });
    visitor.TraverseAST(ctx);

    // If Clang encountered parse errors (such as missing <cstdlib> / <malloc.h>),
    // scan project function bodies for unresolved std::malloc/calloc/realloc/free
    // and alloca calls that Clang omitted from the AST.
    if (ctx.getDiagnostics().hasErrorOccurred()) {
        visitor.scanBodiesForUnresolvedAllocCalls(ctx.getLangOpts());
    }
}

} // namespace misra
