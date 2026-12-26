#include "AliasOverlap.h"

#include "clang/AST/DeclCXX.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/RecordLayout.h"

#include <algorithm>

using namespace clang;

namespace misra {
namespace analysis {

namespace {

const Expr* stripWrappers(const Expr* e) {
    while (e) {
        const Expr* next = e->IgnoreParenImpCasts();
        if (const auto* ewc = dyn_cast<ExprWithCleanups>(next)) {
            next = ewc->getSubExpr();
        } else if (const auto* mte = dyn_cast<MaterializeTemporaryExpr>(next)) {
            next = mte->getSubExpr();
        } else if (const auto* bte = dyn_cast<CXXBindTemporaryExpr>(next)) {
            next = bte->getSubExpr();
        }
        if (next == e) break;
        e = next;
    }
    return e;
}

bool tryEvalInt64(const Expr* e, const ASTContext& ctx, int64_t& outVal) {
    if (!e || e->isValueDependent()) return false;
    if (auto opt = e->getIntegerConstantExpr(ctx)) {
        outVal = opt->getSExtValue();
        return true;
    }
    return false;
}

bool resolvePathRecursive(const Expr* expr,
                          const ASTContext& ctx,
                          ObjectAccessPath& out,
                          unsigned depth = 0) {
    if (!expr || depth >= 64) return false;
    expr = stripWrappers(expr);
    if (!expr) return false;

    if (isa<CXXThisExpr>(expr)) {
        out.rootedAtThis = true;
        out.valid = true;
        return true;
    }

    if (const auto* dre = dyn_cast<DeclRefExpr>(expr)) {
        const auto* vd = dyn_cast_or_null<ValueDecl>(dre->getDecl());
        if (!vd) return false;
        out.rootDecl = dyn_cast<ValueDecl>(vd->getCanonicalDecl());
        out.valid = (out.rootDecl != nullptr);
        return out.valid;
    }

    if (const auto* me = dyn_cast<MemberExpr>(expr)) {
        if (!resolvePathRecursive(me->getBase(), ctx, out, depth + 1)) {
            return false;
        }
        if (me->isArrow()) {
            AccessStep deref;
            deref.kind = AccessStep::Kind::Deref;
            out.steps.push_back(deref);
        }
        const FieldDecl* field = dyn_cast<FieldDecl>(me->getMemberDecl());
        if (!field) {
            if (const auto* ifd = dyn_cast<IndirectFieldDecl>(me->getMemberDecl())) {
                field = ifd->getAnonField();
            }
        }
        if (!field) return false;

        AccessStep step;
        step.kind = AccessStep::Kind::Field;
        step.field = cast<FieldDecl>(field->getCanonicalDecl());
        if (const RecordDecl* parent = field->getParent()) {
            step.parentRecord = cast<RecordDecl>(parent->getCanonicalDecl());
            step.isUnionField = parent->isUnion();
        }
        out.steps.push_back(step);
        return true;
    }

    if (const auto* ase = dyn_cast<ArraySubscriptExpr>(expr)) {
        if (!resolvePathRecursive(ase->getBase(), ctx, out, depth + 1)) {
            return false;
        }
        AccessStep step;
        step.kind = AccessStep::Kind::ArrayIndex;
        int64_t idx = 0;
        if (tryEvalInt64(ase->getIdx(), ctx, idx)) {
            step.hasConstIndex = true;
            step.constIndex = idx;
        }
        out.steps.push_back(step);
        return true;
    }

    if (const auto* uo = dyn_cast<UnaryOperator>(expr)) {
        if (uo->getOpcode() == UO_Deref) {
            if (!resolvePathRecursive(uo->getSubExpr(), ctx, out, depth + 1)) {
                return false;
            }
            AccessStep step;
            step.kind = AccessStep::Kind::Deref;
            out.steps.push_back(step);
            return true;
        }
        if (uo->getOpcode() == UO_AddrOf) {
            return resolvePathRecursive(uo->getSubExpr(), ctx, out, depth + 1);
        }
    }

    return false;
}

bool stepsEqual(const AccessStep& a, const AccessStep& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case AccessStep::Kind::Field:
            return a.field == b.field;
        case AccessStep::Kind::ArrayIndex:
            return a.hasConstIndex && b.hasConstIndex && a.constIndex == b.constIndex;
        case AccessStep::Kind::Deref:
            return true;
    }
    return false;
}

int64_t getPointeeSizeBytes(QualType ptrType, const ASTContext& ctx) {
    QualType canon = ptrType.getCanonicalType();
    QualType elem;
    if (canon->isPointerType()) {
        elem = canon->getPointeeType();
    } else if (const auto* arrTy = ctx.getAsArrayType(canon)) {
        elem = arrTy->getElementType();
    } else {
        return 1;
    }
    if (elem.isNull() || elem->isIncompleteType() || elem->isDependentType() || elem->isVoidType()) {
        return 1;
    }
    return ctx.getTypeSizeInChars(elem).getQuantity();
}

} // namespace

ObjectAccessPath resolveObjectPath(const Expr* expr, const ASTContext& ctx) {
    ObjectAccessPath path;
    if (!resolvePathRecursive(expr, ctx, path)) {
        path.valid = false;
        path.steps.clear();
    }
    return path;
}

bool extractAssignmentOperands(const Expr* expr,
                               const Expr*& outLhs,
                               const Expr*& outRhs) {
    if (!expr) return false;
    expr = stripWrappers(expr);
    if (!expr) return false;

    if (const auto* bo = dyn_cast<BinaryOperator>(expr)) {
        if (bo->getOpcode() == BO_Assign) {
            outLhs = bo->getLHS();
            outRhs = bo->getRHS();
            return true;
        }
    } else if (const auto* opCall = dyn_cast<CXXOperatorCallExpr>(expr)) {
        if (opCall->getOperator() == OO_Equal && opCall->getNumArgs() == 2) {
            outLhs = opCall->getArg(0);
            outRhs = opCall->getArg(1);
            return true;
        }
    }
    return false;
}

OverlapKind checkUnionMemberOverlap(const Expr* lhs,
                                    const Expr* rhs,
                                    const ASTContext& ctx) {
    ObjectAccessPath lhsPath = resolveObjectPath(lhs, ctx);
    ObjectAccessPath rhsPath = resolveObjectPath(rhs, ctx);
    if (!lhsPath.hasSameRoot(rhsPath)) {
        return OverlapKind::NoOverlap;
    }

    size_t minLen = std::min(lhsPath.steps.size(), rhsPath.steps.size());
    for (size_t i = 0; i < minLen; ++i) {
        const AccessStep& a = lhsPath.steps[i];
        const AccessStep& b = rhsPath.steps[i];
        if (stepsEqual(a, b)) {
            continue;
        }
        // Two different fields of the exact same union object overlap in memory.
        if (a.kind == AccessStep::Kind::Field &&
            b.kind == AccessStep::Kind::Field &&
            a.isUnionField && b.isUnionField &&
            a.parentRecord != nullptr &&
            a.parentRecord == b.parentRecord &&
            a.field != b.field) {
            return OverlapKind::SameUnionDifferentMembers;
        }
        return OverlapKind::NoOverlap;
    }

    // One path is a strict prefix of the other (e.g., subobject copied to/from
    // enclosing aggregate).
    if (lhsPath.steps.size() != rhsPath.steps.size()) {
        return OverlapKind::SubobjectOverlap;
    }

    return OverlapKind::NoOverlap;
}

PointerBaseOffset extractPointerBaseAndOffset(const Expr* ptrExpr,
                                              const ASTContext& ctx) {
    PointerBaseOffset out;
    if (!ptrExpr) return out;

    // Strip explicit C/C++ pointer casts (e.g. `static_cast<void*>(&arr[1])`).
    const Expr* e = ptrExpr->IgnoreParenCasts();
    if (!e) return out;

    // Case 1: Pointer arithmetic `ptr + k`, `k + ptr`, `ptr - k`.
    if (const auto* bo = dyn_cast<BinaryOperator>(e)) {
        if (bo->getOpcode() == BO_Add || bo->getOpcode() == BO_Sub) {
            const Expr* lhs = bo->getLHS();
            const Expr* rhs = bo->getRHS();
            int64_t idx = 0;

            if ((lhs->getType()->isPointerType() || lhs->getType()->isArrayType()) &&
                tryEvalInt64(rhs, ctx, idx)) {
                PointerBaseOffset base = extractPointerBaseAndOffset(lhs, ctx);
                if (base.valid && base.hasConstByteOffset) {
                    int64_t elemSize = getPointeeSizeBytes(lhs->getType(), ctx);
                    int64_t delta = (bo->getOpcode() == BO_Add) ? (idx * elemSize) : (-idx * elemSize);
                    base.byteOffset += delta;
                    return base;
                }
            } else if (bo->getOpcode() == BO_Add &&
                       (rhs->getType()->isPointerType() || rhs->getType()->isArrayType()) &&
                       tryEvalInt64(lhs, ctx, idx)) {
                PointerBaseOffset base = extractPointerBaseAndOffset(rhs, ctx);
                if (base.valid && base.hasConstByteOffset) {
                    int64_t elemSize = getPointeeSizeBytes(rhs->getType(), ctx);
                    base.byteOffset += idx * elemSize;
                    return base;
                }
            }
        }
    }

    // Case 2: Address-of expression `&expr` (e.g. `&arr[2]`, `&s.field`, `&obj`).
    if (const auto* uo = dyn_cast<UnaryOperator>(e)) {
        if (uo->getOpcode() == UO_AddrOf) {
            const Expr* sub = stripWrappers(uo->getSubExpr());
            if (!sub) return out;

            if (const auto* ase = dyn_cast<ArraySubscriptExpr>(sub)) {
                int64_t idx = 0;
                if (tryEvalInt64(ase->getIdx(), ctx, idx)) {
                    PointerBaseOffset base = extractPointerBaseAndOffset(ase->getBase(), ctx);
                    if (base.valid && base.hasConstByteOffset) {
                        int64_t elemSize = getPointeeSizeBytes(ase->getBase()->getType(), ctx);
                        base.byteOffset += idx * elemSize;
                        return base;
                    }
                }
            }

            if (const auto* me = dyn_cast<MemberExpr>(sub)) {
                const FieldDecl* field = dyn_cast<FieldDecl>(me->getMemberDecl());
                if (!field) {
                    if (const auto* ifd = dyn_cast<IndirectFieldDecl>(me->getMemberDecl())) {
                        field = ifd->getAnonField();
                    }
                }
                if (field && !me->isArrow()) {
                    ObjectAccessPath basePath = resolveObjectPath(me->getBase(), ctx);
                    if (basePath.valid && basePath.steps.empty()) {
                        out.rootDecl = basePath.rootDecl;
                        out.rootedAtThis = basePath.rootedAtThis;
                        out.valid = true;
                        const RecordDecl* parent = field->getParent();
                        if (parent && parent->isCompleteDefinition() && !parent->isDependentContext()) {
                            uint64_t bitOffset = ctx.getFieldOffset(field);
                            out.hasConstByteOffset = true;
                            out.byteOffset = static_cast<int64_t>(bitOffset / 8);
                        }
                        return out;
                    }
                }
            }

            if (const auto* dre = dyn_cast<DeclRefExpr>(sub)) {
                if (const auto* vd = dyn_cast_or_null<ValueDecl>(dre->getDecl())) {
                    out.rootDecl = cast<ValueDecl>(vd->getCanonicalDecl());
                    out.valid = true;
                    out.hasConstByteOffset = true;
                    out.byteOffset = 0;
                    return out;
                }
            }
        }
    }

    // Case 3: Direct array or pointer variable reference (`arr`, `ptr`).
    if (const auto* dre = dyn_cast<DeclRefExpr>(e)) {
        if (const auto* vd = dyn_cast_or_null<ValueDecl>(dre->getDecl())) {
            out.rootDecl = cast<ValueDecl>(vd->getCanonicalDecl());
            out.valid = true;
            out.hasConstByteOffset = true;
            out.byteOffset = 0;
            return out;
        }
    }

    return out;
}

OverlapKind checkMemoryRangeOverlap(const Expr* dstPtr,
                                    const Expr* srcPtr,
                                    const Expr* sizeExpr,
                                    const ASTContext& ctx) {
    PointerBaseOffset dst = extractPointerBaseAndOffset(dstPtr, ctx);
    PointerBaseOffset src = extractPointerBaseAndOffset(srcPtr, ctx);
    if (!dst.hasSameBase(src) || !dst.hasConstByteOffset || !src.hasConstByteOffset) {
        return OverlapKind::NoOverlap;
    }

    if (sizeExpr) {
        int64_t copyBytes = 0;
        if (tryEvalInt64(sizeExpr, ctx, copyBytes)) {
            if (copyBytes <= 0) {
                return OverlapKind::NoOverlap;
            }
            int64_t dstEnd = dst.byteOffset + copyBytes;
            int64_t srcEnd = src.byteOffset + copyBytes;
            if (dst.byteOffset < srcEnd && src.byteOffset < dstEnd) {
                return OverlapKind::OverlappingMemoryRange;
            }
            return OverlapKind::NoOverlap;
        }
    }

    // Unknown copy size (e.g. strcpy): report overlap when pointers refer to
    // the exact same base address.
    if (dst.byteOffset == src.byteOffset) {
        return OverlapKind::OverlappingMemoryRange;
    }
    return OverlapKind::NoOverlap;
}

} // namespace analysis
} // namespace misra
