#include "Rule2023_7111.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

Rule2023_7111::Rule2023_7111()
    : Rule("MISRA2023-7-11-1",
           "nullptr shall be the only form of the null-pointer-constant.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_7111::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(implicitCastExpr().bind("cast"), this);
}

void Rule2023_7111::run(const MatchFinder::MatchResult& result) {
    const auto* cast = result.Nodes.getNodeAs<ImplicitCastExpr>("cast");
    if (!cast || !result.Context || !result.SourceManager) return;

    CastKind ck = cast->getCastKind();
    if (ck != CK_NullToPointer && ck != CK_NullToMemberPointer) {
        return;
    }

    const Expr* sub = cast->getSubExpr();
    if (!sub) return;
    sub = sub->IgnoreParens();
    if (isa<CXXNullPtrLiteralExpr>(sub)) {
        return; // Compliant: uses `nullptr`.
    }

    // Only flag literal `0` / `NULL` / `__null` null-pointer-constants.
    if (!isa<IntegerLiteral>(sub) && !isa<GNUNullExpr>(sub)) {
        return;
    }

    setContext(result.Context);
    const SourceManager& sm = *result.SourceManager;
    SourceLocation loc = sub->getBeginLoc();
    // Resolve expansion location when `NULL` macro is used in project code.
    if (loc.isMacroID()) {
        loc = sm.getExpansionLoc(loc);
    }
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    report(loc,
           "Use 'nullptr' instead of integer literal '0' or 'NULL' as a null-pointer-constant [MISRA2023-7-11-1]");
}

} // namespace misra
