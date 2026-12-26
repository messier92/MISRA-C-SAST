#include "LifetimeAnalysis.h"
#include "SafeASTVisitor.h"

#include "clang/AST/DeclCXX.h"
#include "clang/AST/StmtCXX.h"

using namespace clang;

namespace misra {
namespace analysis {

namespace {

const Expr* unwrapExpr(const Expr* e) {
    while (e) {
        const Expr* next = e->IgnoreParens();
        if (const auto* ewc = dyn_cast<ExprWithCleanups>(next)) {
            next = ewc->getSubExpr();
        } else if (const auto* mte = dyn_cast<MaterializeTemporaryExpr>(next)) {
            next = mte->getSubExpr();
        } else if (const auto* bte = dyn_cast<CXXBindTemporaryExpr>(next)) {
            next = bte->getSubExpr();
        } else if (const auto* ic = dyn_cast<ImplicitCastExpr>(next)) {
            // Unwrap no-op, lvalue-to-rvalue, derived-to-base, bitcast, etc.,
            // but stop at ArrayToPointerDecay so callers can recognize array decay.
            if (ic->getCastKind() != CK_ArrayToPointerDecay) {
                next = ic->getSubExpr();
            }
        }
        if (next == e) break;
        e = next;
    }
    return e;
}

const LambdaExpr* extractReturnedLambda(const Expr* e, unsigned depth = 0) {
    if (!e || depth >= 16) return nullptr;
    e = e->IgnoreParenImpCasts();
    if (const auto* ewc = dyn_cast<ExprWithCleanups>(e)) {
        return extractReturnedLambda(ewc->getSubExpr(), depth + 1);
    }
    if (const auto* bte = dyn_cast<CXXBindTemporaryExpr>(e)) {
        return extractReturnedLambda(bte->getSubExpr(), depth + 1);
    }
    if (const auto* mte = dyn_cast<MaterializeTemporaryExpr>(e)) {
        return extractReturnedLambda(mte->getSubExpr(), depth + 1);
    }
    if (const auto* le = dyn_cast<LambdaExpr>(e)) {
        return le;
    }
    if (const auto* ctor = dyn_cast<CXXConstructExpr>(e)) {
        if (ctor->getNumArgs() == 1) {
            return extractReturnedLambda(ctor->getArg(0), depth + 1);
        }
    }
    return nullptr;
}

/// Checks whether `target` appears inside the `try`-block of a `CXXTryStmt`
/// (with at least one catch handler) within the enclosing function body.
class TryCatchContainmentVisitor : public SafeASTVisitor<TryCatchContainmentVisitor> {
public:
    explicit TryCatchContainmentVisitor(const Stmt* target) : target_(target) {}

    bool foundInsideCaughtTry = false;

    bool TraverseLambdaExpr(LambdaExpr*) { return true; }
    bool TraverseCXXRecordDecl(CXXRecordDecl*) { return true; }

    bool TraverseCXXTryStmt(CXXTryStmt* ts) {
        if (!ts) return true;
        bool hasHandlers = ts->getNumHandlers() > 0;
        if (hasHandlers) ++caughtTryDepth_;
        TraverseStmt(ts->getTryBlock());
        if (hasHandlers) --caughtTryDepth_;

        for (unsigned i = 0; i < ts->getNumHandlers(); ++i) {
            TraverseStmt(ts->getHandler(i));
        }
        return true;
    }

    bool VisitStmt(Stmt* s) {
        if (s == target_ && caughtTryDepth_ > 0) {
            foundInsideCaughtTry = true;
            return false;
        }
        return true;
    }

private:
    const Stmt* target_ = nullptr;
    unsigned    caughtTryDepth_ = 0;
};

} // namespace

bool isLocalAutomaticVar(const ValueDecl* decl) {
    const auto* vd = dyn_cast_or_null<VarDecl>(decl);
    if (!vd) return false;
    return vd->hasLocalStorage() && !vd->isStaticLocal() && !vd->hasGlobalStorage();
}

const VarDecl* findDirectLocalObject(const Expr* expr) {
    if (!expr) return nullptr;
    expr = unwrapExpr(expr);
    if (!expr) return nullptr;

    if (const auto* dre = dyn_cast<DeclRefExpr>(expr)) {
        const auto* vd = dyn_cast_or_null<VarDecl>(dre->getDecl());
        if (isLocalAutomaticVar(vd)) {
            return cast<VarDecl>(vd->getCanonicalDecl());
        }
        return nullptr;
    }

    if (const auto* me = dyn_cast<MemberExpr>(expr)) {
        if (me->isArrow()) return nullptr; // Dereference through pointer -> not local object itself.
        return findDirectLocalObject(me->getBase());
    }

    if (const auto* ase = dyn_cast<ArraySubscriptExpr>(expr)) {
        const Expr* base = ase->getBase();
        if (base) {
            const Expr* baseRaw = base->IgnoreParens();
            if (const auto* ic = dyn_cast<ImplicitCastExpr>(baseRaw)) {
                if (ic->getCastKind() == CK_ArrayToPointerDecay) {
                    return findDirectLocalObject(ic->getSubExpr());
                }
            }
            if (baseRaw->getType()->isArrayType()) {
                return findDirectLocalObject(baseRaw);
            }
        }
        return nullptr;
    }

    if (const auto* co = dyn_cast<ConditionalOperator>(expr)) {
        if (const VarDecl* t = findDirectLocalObject(co->getTrueExpr())) return t;
        return findDirectLocalObject(co->getFalseExpr());
    }

    if (const auto* bo = dyn_cast<BinaryOperator>(expr)) {
        if (bo->getOpcode() == BO_Comma) {
            return findDirectLocalObject(bo->getRHS());
        }
    }

    return nullptr;
}

const VarDecl* findDirectAddressOfLocal(const Expr* expr) {
    if (!expr) return nullptr;
    expr = unwrapExpr(expr);
    if (!expr) return nullptr;

    // Explicit casts wrapping `&var` (e.g. `static_cast<void*>(&var)`).
    if (const auto* ce = dyn_cast<ExplicitCastExpr>(expr)) {
        return findDirectAddressOfLocal(ce->getSubExpr());
    }

    // Local array decaying to pointer: `int arr[4]; return arr;`
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(expr)) {
        if (ic->getCastKind() == CK_ArrayToPointerDecay) {
            return findDirectLocalObject(ic->getSubExpr());
        }
    }

    // Unary `&localObj`
    if (const auto* uo = dyn_cast<UnaryOperator>(expr)) {
        if (uo->getOpcode() == UO_AddrOf) {
            return findDirectLocalObject(uo->getSubExpr());
        }
    }

    // Pointer arithmetic on address of local: `&arr[0] + 1` or `arr + 1`.
    if (const auto* bo = dyn_cast<BinaryOperator>(expr)) {
        if (bo->getOpcode() == BO_Add || bo->getOpcode() == BO_Sub) {
            if (const VarDecl* l = findDirectAddressOfLocal(bo->getLHS())) return l;
            if (bo->getOpcode() == BO_Add) {
                if (const VarDecl* r = findDirectAddressOfLocal(bo->getRHS())) return r;
            }
        } else if (bo->getOpcode() == BO_Comma) {
            return findDirectAddressOfLocal(bo->getRHS());
        }
    }

    if (const auto* co = dyn_cast<ConditionalOperator>(expr)) {
        if (const VarDecl* t = findDirectAddressOfLocal(co->getTrueExpr())) return t;
        return findDirectAddressOfLocal(co->getFalseExpr());
    }

    return nullptr;
}

std::vector<LambdaCaptureInfo> analyzeLambdaCaptures(const LambdaExpr* lambda) {
    std::vector<LambdaCaptureInfo> infos;
    if (!lambda) return infos;

    auto initIt = lambda->capture_init_begin();
    auto initEnd = lambda->capture_init_end();

    for (const LambdaCapture& cap : lambda->captures()) {
        const Expr* initExpr = (initIt != initEnd) ? *initIt : nullptr;
        if (initIt != initEnd) ++initIt;

        if (!cap.capturesVariable()) continue;
        const auto* capturedVar = dyn_cast_or_null<VarDecl>(cap.getCapturedVar());
        if (!capturedVar) continue;

        LambdaCaptureInfo info;
        info.loc = cap.getLocation();

        if (capturedVar->isInitCapture()) {
            const Expr* varInit = capturedVar->getInit();
            if (!varInit) varInit = initExpr;

            if (capturedVar->getType()->isReferenceType()) {
                if (const VarDecl* local = findDirectLocalObject(varInit)) {
                    info.capturedLocal = local;
                    info.escapeKind = LocalEscapeKind::ReturnLambdaCapturingLocalByRef;
                    infos.push_back(info);
                    continue;
                }
            }
            if (const VarDecl* localAddr = findDirectAddressOfLocal(varInit)) {
                info.capturedLocal = localAddr;
                info.escapeKind = LocalEscapeKind::ReturnLambdaCapturingLocalAddress;
                infos.push_back(info);
                continue;
            }
        } else if (cap.getCaptureKind() == LCK_ByRef) {
            if (isLocalAutomaticVar(capturedVar)) {
                info.capturedLocal = cast<VarDecl>(capturedVar->getCanonicalDecl());
                info.escapeKind = LocalEscapeKind::ReturnLambdaCapturingLocalByRef;
                infos.push_back(info);
                continue;
            }
        }

        // Safe by-value capture (recorded with LocalEscapeKind::None).
        if (isLocalAutomaticVar(capturedVar)) {
            info.capturedLocal = cast<VarDecl>(capturedVar->getCanonicalDecl());
            info.escapeKind = LocalEscapeKind::None;
            infos.push_back(info);
        }
    }

    return infos;
}

LocalEscapeResult findEscapingLocalInReturnExpr(
    const Expr* retExpr,
    const FunctionDecl* enclosingFn) {
    LocalEscapeResult res;
    if (!retExpr || !enclosingFn) return res;

    // 1. Check returned lambda capturing local automatic variable by ref or pointer.
    if (const LambdaExpr* lambda = extractReturnedLambda(retExpr)) {
        auto captures = analyzeLambdaCaptures(lambda);
        for (const auto& c : captures) {
            if (c.escapeKind != LocalEscapeKind::None) {
                res.kind = c.escapeKind;
                res.localVar = c.capturedLocal;
                res.reportLoc = retExpr->getBeginLoc();
                return res;
            }
        }
        return res;
    }

    QualType retType = enclosingFn->getReturnType().getCanonicalType();

    // 2. Function returns a reference to a local automatic variable or parameter.
    if (retType->isReferenceType()) {
        if (const VarDecl* local = findDirectLocalObject(retExpr)) {
            res.kind = LocalEscapeKind::ReturnReferenceToLocal;
            res.localVar = local;
            res.reportLoc = retExpr->getBeginLoc();
            return res;
        }
    }

    // 3. Function returns the direct address (`&var` or local array decay) of a local.
    if (retType->isPointerType()) {
        if (const VarDecl* local = findDirectAddressOfLocal(retExpr)) {
            res.kind = LocalEscapeKind::ReturnAddressOfLocal;
            res.localVar = local;
            res.reportLoc = retExpr->getBeginLoc();
            return res;
        }
    }

    return res;
}

bool isStmtCaughtWithinFunction(const Stmt* targetStmt,
                                const FunctionDecl* enclosingFn) {
    if (!targetStmt || !enclosingFn || !enclosingFn->hasBody()) return false;
    TryCatchContainmentVisitor visitor(targetStmt);
    visitor.TraverseStmt(enclosingFn->getBody());
    return visitor.foundInsideCaughtTry;
}

LocalEscapeResult findEscapingLocalInThrowExpr(
    const CXXThrowExpr* throwExpr,
    const FunctionDecl* enclosingFn) {
    LocalEscapeResult res;
    if (!throwExpr || !enclosingFn) return res;

    const Expr* sub = throwExpr->getSubExpr();
    if (!sub) return res; // Rethrow `throw;`

    if (const VarDecl* local = findDirectAddressOfLocal(sub)) {
        if (!isStmtCaughtWithinFunction(throwExpr, enclosingFn)) {
            res.kind = LocalEscapeKind::ThrowAddressOfLocal;
            res.localVar = local;
            res.reportLoc = throwExpr->getBeginLoc();
            return res;
        }
    }
    return res;
}

} // namespace analysis
} // namespace misra
