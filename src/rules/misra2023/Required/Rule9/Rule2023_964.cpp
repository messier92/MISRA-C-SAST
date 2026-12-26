#include "Rule2023_964.h"
#include "analysis/CFGRunner.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Stmt.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;
using namespace misra::analysis;

namespace misra {

Rule2023_964::Rule2023_964()
    : Rule("MISRA2023-9-6-4",
           "A function declared with the [[noreturn]] attribute shall not return.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_964::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(functionDecl(isDefinition()).bind("func"), this);
}

void Rule2023_964::run(const MatchFinder::MatchResult& result) {
    const auto* fd = result.Nodes.getNodeAs<FunctionDecl>("func");
    if (!fd || !fd->hasBody() || !result.Context || !result.SourceManager) return;
    if (fd->isImplicit() || fd->isDependentContext() || fd->isTemplateInstantiation()) {
        return;
    }

    if (!fd->hasAttr<CXX11NoReturnAttr>() && !fd->isNoReturn()) {
        return;
    }

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    SourceLocation loc = fd->getLocation();
    if (loc.isInvalid()) loc = fd->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    // 1. Flag any explicit `return` statement inside the [[noreturn]] function body.
    struct ReturnFinder : SafeASTVisitor<ReturnFinder> {
        const ReturnStmt* found = nullptr;
        bool TraverseLambdaExpr(LambdaExpr*) { return true; }
        bool TraverseCXXRecordDecl(CXXRecordDecl*) { return true; }
        bool VisitReturnStmt(ReturnStmt* rs) {
            if (rs && !found) {
                found = rs;
                return false;
            }
            return true;
        }
    } rf;
    rf.TraverseStmt(fd->getBody());
    if (rf.found) {
        report(rf.found->getReturnLoc(),
               "Function '" + fd->getNameAsString() +
               "' declared [[noreturn]] executes a return statement [MISRA2023-9-6-4]");
        return;
    }

    // 2. Check CFG for any reachable fall-off-the-end exit path.
    auto cfg = buildStandardCFG(fd, ctx);
    if (cfg && hasReachableExitWithoutReturn(*cfg)) {
        SourceLocation endLoc = fd->getBody()->getEndLoc();
        if (endLoc.isInvalid()) endLoc = loc;
        report(endLoc,
               "Function '" + fd->getNameAsString() +
               "' declared [[noreturn]] can reach the end of its body and return [MISRA2023-9-6-4]");
    }
}

} // namespace misra
