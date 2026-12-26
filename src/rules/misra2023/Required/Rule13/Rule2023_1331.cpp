#include "Rule2023_1331.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Attr.h"
#include "clang/AST/DeclCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

Rule2023_1331::Rule2023_1331()
    : Rule("MISRA2023-13-3-1",
           "User-declared member functions shall use the virtual, override, and final specifiers appropriately.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_1331::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(cxxMethodDecl().bind("method"), this);
}

void Rule2023_1331::run(const MatchFinder::MatchResult& result) {
    const auto* md = result.Nodes.getNodeAs<CXXMethodDecl>("method");
    if (!md || !result.Context || !result.SourceManager) return;

    // Inspect only explicit in-class member declarations (not out-of-line defs).
    if (md->isImplicit() || md->isOutOfLine()) return;
    if (md->isDependentContext() || md->isTemplateInstantiation()) return;

    setContext(result.Context);
    const SourceManager& sm = *result.SourceManager;
    SourceLocation loc = md->getLocation();
    if (loc.isInvalid()) loc = md->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    const bool hasVirtual  = md->isVirtualAsWritten();
    const bool hasOverride = md->hasAttr<OverrideAttr>();
    const bool hasFinal    = md->hasAttr<FinalAttr>();
    const bool overrides   = md->size_overridden_methods() > 0;

    // 1. Overriding a base virtual method must use `override` or `final` (and not `virtual`).
    if (overrides) {
        if (!hasOverride && !hasFinal) {
            report(loc,
                   "Overriding member function '" + md->getNameAsString() +
                   "' shall be declared with 'override' or 'final' [MISRA2023-13-3-1]");
            return;
        }
        if (hasVirtual) {
            report(loc,
                   "Overriding member function '" + md->getNameAsString() +
                   "' shall not redundantly combine 'virtual' with 'override' or 'final' [MISRA2023-13-3-1]");
            return;
        }
        if (hasOverride && hasFinal) {
            report(loc,
                   "Overriding member function '" + md->getNameAsString() +
                   "' shall not specify both 'override' and 'final' [MISRA2023-13-3-1]");
            return;
        }
    }
}

} // namespace misra
