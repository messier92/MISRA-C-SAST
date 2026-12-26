#include "Rule2023_823.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

using namespace clang;
using namespace clang::ast_matchers;

namespace misra {

namespace {

bool stripsPointeeCVQualifiers(QualType srcType, QualType dstType) {
    QualType src = srcType.getCanonicalType();
    QualType dst = dstType.getCanonicalType();

    // Pointer -> Pointer (including multi-level pointers)
    while (src->isPointerType() && dst->isPointerType()) {
        QualType srcPointee = src->getPointeeType();
        QualType dstPointee = dst->getPointeeType();
        if ((srcPointee.isConstQualified() && !dstPointee.isConstQualified()) ||
            (srcPointee.isVolatileQualified() && !dstPointee.isVolatileQualified())) {
            return true;
        }
        src = srcPointee.getCanonicalType();
        dst = dstPointee.getCanonicalType();
    }

    // Reference casts: dst is reference (or glvalue cast result type), src is lvalue
    if (dst->isReferenceType()) {
        QualType dstPointee = dst->getPointeeType();
        QualType srcPointee = src->isReferenceType() ? src->getPointeeType() : src;
        if ((srcPointee.isConstQualified() && !dstPointee.isConstQualified()) ||
            (srcPointee.isVolatileQualified() && !dstPointee.isVolatileQualified())) {
            return true;
        }
    }
    return false;
}

} // namespace

Rule2023_823::Rule2023_823()
    : Rule("MISRA2023-8-2-3",
           "A cast shall not remove any const or volatile qualification from the type accessed via a pointer or by reference.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_823::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(cxxConstCastExpr().bind("constCast"), this);
    finder.addMatcher(cStyleCastExpr().bind("cCast"), this);
}

void Rule2023_823::run(const MatchFinder::MatchResult& result) {
    if (!result.Context || !result.SourceManager) return;
    setContext(result.Context);
    const SourceManager& sm = *result.SourceManager;

    const ExplicitCastExpr* cast = result.Nodes.getNodeAs<CXXConstCastExpr>("constCast");
    if (!cast) {
        cast = result.Nodes.getNodeAs<CStyleCastExpr>("cCast");
    }
    if (!cast || !cast->getSubExpr()) return;

    SourceLocation loc = cast->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    QualType srcType = cast->getSubExpr()->getType();
    QualType dstType = cast->getTypeAsWritten();
    if (stripsPointeeCVQualifiers(srcType, dstType)) {
        report(loc,
               "Cast removes 'const' or 'volatile' qualification from pointed-to or referenced type [MISRA2023-8-2-3]");
    }
}

} // namespace misra
