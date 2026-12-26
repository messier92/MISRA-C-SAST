#include "Rule2023_825.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/ExprCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

Rule2023_825::Rule2023_825()
    : Rule("MISRA2023-8-2-5",
           "reinterpret_cast shall not be used.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_825::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(cxxReinterpretCastExpr().bind("reinterp"), this);
}

void Rule2023_825::run(const MatchFinder::MatchResult& result) {
    const auto* cast = result.Nodes.getNodeAs<CXXReinterpretCastExpr>("reinterp");
    if (!cast || !result.Context || !result.SourceManager) return;

    setContext(result.Context);
    const SourceManager& sm = *result.SourceManager;
    SourceLocation loc = cast->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    report(loc, "Use of 'reinterpret_cast' is prohibited [MISRA2023-8-2-5]");
}

} // namespace misra
