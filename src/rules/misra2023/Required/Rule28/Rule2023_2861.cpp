#include "Rule2023_2861.h"
#include "analysis/Cxx17AndStdlibHelpers.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;
using namespace misra::analysis;

namespace misra {

Rule2023_2861::Rule2023_2861()
    : Rule("MISRA2023-28-6-1",
           "The argument to std::move shall be a non-const lvalue.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_2861::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(callExpr().bind("call"), this);
}

void Rule2023_2861::run(const MatchFinder::MatchResult& result) {
    const auto* call = result.Nodes.getNodeAs<CallExpr>("call");
    if (!call || call->getNumArgs() != 1 || !result.Context || !result.SourceManager) {
        return;
    }

    const FunctionDecl* callee = call->getDirectCallee();
    if (!callee || !callee->getIdentifier() || callee->getName() != "move") {
        return;
    }
    if (!isGlobalOrStdFunction(callee)) return;

    setContext(result.Context);
    const SourceManager& sm = *result.SourceManager;
    SourceLocation loc = call->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    const Expr* arg = call->getArg(0);
    if (!arg) return;
    const Expr* unwrapped = arg->IgnoreParenImpCasts();
    if (!unwrapped) return;

    // 1. Argument must be an lvalue (not a prvalue/xvalue temporary).
    if (!unwrapped->isLValue()) {
        report(loc,
               "Argument to 'std::move' is not an lvalue; moving a temporary is redundant [MISRA2023-28-6-1]");
        return;
    }

    // 2. Argument must not be const-qualified (moving const silently copies).
    if (unwrapped->getType().isConstQualified()) {
        report(loc,
               "Argument to 'std::move' is const-qualified and will silently copy instead of move [MISRA2023-28-6-1]");
        return;
    }
}

} // namespace misra
