#include "Rule2023_811.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/ParentMapContext.h"
#include "clang/AST/Stmt.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

namespace {

/// Returns true if `lambda` appears to be non-transient (returned from a
/// function, assigned to a variable/field, or stored in a local/member variable
/// rather than immediately invoked or passed to an immediate algorithm call).
bool isLikelyNonTransientLambda(const LambdaExpr* lambda, ASTContext& ctx) {
    if (!lambda) return false;
    DynTypedNode cur = DynTypedNode::create(*lambda);
    for (unsigned hops = 0; hops < 16; ++hops) {
        auto parents = ctx.getParents(cur);
        if (parents.empty()) break;
        const DynTypedNode& p = parents[0];

        if (p.get<ReturnStmt>() || p.get<VarDecl>() || p.get<FieldDecl>()) {
            return true;
        }
        if (const auto* bo = p.get<BinaryOperator>()) {
            if (bo->getOpcode() == BO_Assign) return true;
        }
        if (const auto* op = p.get<CXXOperatorCallExpr>()) {
            if (op->getOperator() == OO_Equal) return true;
            if (op->getOperator() == OO_Call) return false; // Immediate invocation `[](){}()`.
        }
        if (p.get<CallExpr>()) {
            return false; // Passed transiently as call argument.
        }
        cur = p;
    }
    return false;
}

} // namespace

Rule2023_811::Rule2023_811()
    : Rule("MISRA2023-8-1-1",
           "A non-transient lambda shall not implicitly capture this.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_811::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(lambdaExpr().bind("lambda"), this);
}

void Rule2023_811::run(const MatchFinder::MatchResult& result) {
    const auto* lambda = result.Nodes.getNodeAs<LambdaExpr>("lambda");
    if (!lambda || !result.Context || !result.SourceManager) return;

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    SourceLocation loc = lambda->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    bool hasImplicitThisCapture = false;
    for (const LambdaCapture& cap : lambda->captures()) {
        if (cap.capturesThis() && cap.isImplicit()) {
            hasImplicitThisCapture = true;
            break;
        }
    }
    if (!hasImplicitThisCapture) return;

    if (isLikelyNonTransientLambda(lambda, ctx)) {
        report(loc,
               "Non-transient lambda implicitly captures 'this'; capture 'this' or '*this' explicitly [MISRA2023-8-1-1]");
    }
}

} // namespace misra
