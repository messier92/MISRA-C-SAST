#include "Rule2023_2121.h"
#include "analysis/Cxx17AndStdlibHelpers.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;
using namespace misra::analysis;

namespace misra {

Rule2023_2121::Rule2023_2121()
    : Rule("MISRA2023-21-2-1",
           "The library functions atof, atoi, atol and atoll from <cstdlib> shall not be used.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_2121::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(callExpr(unless(cxxMemberCallExpr())).bind("call"), this);
}

void Rule2023_2121::run(const MatchFinder::MatchResult& result) {
    const auto* call = result.Nodes.getNodeAs<CallExpr>("call");
    if (!call || !result.Context || !result.SourceManager) return;

    const FunctionDecl* callee = call->getDirectCallee();
    if (!callee || !callee->getIdentifier() || !isGlobalOrStdFunction(callee)) {
        return;
    }

    llvm::StringRef name = callee->getName();
    if (name != "atof" && name != "atoi" && name != "atol" && name != "atoll") {
        return;
    }

    setContext(result.Context);
    const SourceManager& sm = *result.SourceManager;
    SourceLocation loc = call->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    report(loc,
           "Standard library function '" + name.str() +
           "' from <cstdlib> shall not be used; prefer std::strtol/strtod or std::from_chars [MISRA2023-21-2-1]");
}

} // namespace misra
