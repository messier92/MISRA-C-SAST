#include "Rule2023_622.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/PrettyPrinter.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

Rule2023_622::Rule2023_622()
    : Rule("MISRA2023-6-2-2",
           "All declarations of a variable or function shall have the same type.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::ProjectWide) {}

void Rule2023_622::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(varDecl().bind("var"), this);
    finder.addMatcher(functionDecl().bind("func"), this);
}

void Rule2023_622::run(const MatchFinder::MatchResult& result) {
    if (!db_ || !result.Context || !result.SourceManager) return;

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    PrintingPolicy policy(ctx.getLangOpts());
    policy.SuppressTagKeyword = false;

    if (const auto* vd = result.Nodes.getNodeAs<VarDecl>("var")) {
        if (vd->isImplicit() || !vd->isFileVarDecl() || vd->isStaticDataMember()) return;
        if (!vd->isExternallyVisible()) return;
        if (vd->getDeclContext()->isDependentContext() ||
            vd->getDescribedVarTemplate() != nullptr ||
            vd->getTemplateSpecializationKind() != TSK_Undeclared ||
            vd->getType()->isDependentType()) return;

        SourceLocation loc = vd->getLocation();
        if (loc.isInvalid()) loc = vd->getBeginLoc();
        if (!Rule::isProjectLocation(loc, sm, store_)) return;

        SourceLocation spell = sm.getSpellingLoc(loc);
        PresumedLoc presumed = sm.getPresumedLoc(spell);
        if (presumed.isInvalid()) return;

        GlobalSymbolDatabase::DeclRecord rec;
        rec.qualifiedName = "var:" + vd->getQualifiedNameAsString();
        rec.file          = Rule::getCanonicalFilePath(spell, sm);
        rec.line          = presumed.getLine();
        rec.col           = presumed.getColumn();
        rec.isDefinition  = vd->isThisDeclarationADefinition() != VarDecl::DeclarationOnly;
        rec.type          = vd->getType().getCanonicalType().getAsString(policy);
        db_->addExternalDecl2023(rec);
        return;
    }

    if (const auto* fd = result.Nodes.getNodeAs<FunctionDecl>("func")) {
        if (fd->isImplicit() || isa<CXXMethodDecl>(fd) || fd->isMain()) return;
        if (!fd->isExternallyVisible() || !fd->getIdentifier()) return;
        if (fd->isDependentContext() || fd->isTemplateInstantiation()) return;
        if (fd->getDescribedFunctionTemplate() != nullptr) return;

        // Only check non-overloaded C-linkage (`extern "C"`) functions across TUs
        // (C++ overloaded functions legitimately share a name with distinct parameter types).
        if (!fd->isExternC()) return;

        SourceLocation loc = fd->getLocation();
        if (loc.isInvalid()) loc = fd->getBeginLoc();
        if (!Rule::isProjectLocation(loc, sm, store_)) return;

        SourceLocation spell = sm.getSpellingLoc(loc);
        PresumedLoc presumed = sm.getPresumedLoc(spell);
        if (presumed.isInvalid()) return;

        GlobalSymbolDatabase::DeclRecord rec;
        rec.qualifiedName = "fn:" + fd->getQualifiedNameAsString();
        rec.file          = Rule::getCanonicalFilePath(spell, sm);
        rec.line          = presumed.getLine();
        rec.col           = presumed.getColumn();
        rec.isDefinition  = fd->isThisDeclarationADefinition();
        rec.type          = fd->getType().getCanonicalType().getAsString(policy);
        db_->addExternalDecl2023(rec);
    }
}

} // namespace misra
