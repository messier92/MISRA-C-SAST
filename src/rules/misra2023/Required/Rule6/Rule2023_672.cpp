#include "Rule2023_672.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

Rule2023_672::Rule2023_672()
    : Rule("MISRA2023-6-7-2",
           "Global variables shall not be used.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_672::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(varDecl().bind("var"), this);
}

void Rule2023_672::run(const MatchFinder::MatchResult& result) {
    const auto* vd = result.Nodes.getNodeAs<VarDecl>("var");
    if (!vd || !result.Context || !result.SourceManager) return;

    if (vd->isImplicit() || vd->isStaticDataMember() || !vd->isFileVarDecl()) {
        return;
    }
    if (vd->getDeclContext()->isDependentContext() ||
        vd->getDescribedVarTemplate() != nullptr ||
        vd->getTemplateSpecializationKind() != TSK_Undeclared ||
        vd->getType()->isDependentType()) {
        return;
    }

    // Only flag mutable global/namespace-scope variables; const and constexpr
    // constants (e.g. `constexpr int kLimit = 10;`) are compliant.
    if (vd->isConstexpr() || vd->getType().isConstQualified()) {
        return;
    }

    // Only flag definitions (or first declaration if pure extern with no def in TU).
    if (!vd->isThisDeclarationADefinition() && vd->getDefinition() != nullptr) {
        return;
    }
    if (!vd->isThisDeclarationADefinition() && vd != vd->getCanonicalDecl()) {
        return;
    }

    setContext(result.Context);
    const SourceManager& sm = *result.SourceManager;
    SourceLocation loc = vd->getLocation();
    if (loc.isInvalid()) loc = vd->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    report(loc,
           "Global variable '" + vd->getNameAsString() +
           "' shall not be used; prefer local state or const/constexpr constants [MISRA2023-6-7-2]");
}

} // namespace misra
