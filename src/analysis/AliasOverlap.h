#ifndef MISRA_ANALYSIS_ALIAS_OVERLAP_H
#define MISRA_ANALYSIS_ALIAS_OVERLAP_H

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"

#include <cstdint>
#include <vector>

namespace misra {
namespace analysis {

/// Single step in a resolved object/subobject access chain.
struct AccessStep {
    enum class Kind {
        Field,
        ArrayIndex,
        Deref
    };

    Kind                     kind          = Kind::Field;
    const clang::FieldDecl*  field         = nullptr;
    const clang::RecordDecl* parentRecord  = nullptr;
    bool                     isUnionField  = false;
    bool                     hasConstIndex = false;
    int64_t                  constIndex    = 0;
};

/// Symbolic object access path rooted at a variable/parameter or `this`.
struct ObjectAccessPath {
    const clang::ValueDecl* rootDecl     = nullptr;
    bool                    rootedAtThis = false;
    bool                    valid        = false;
    std::vector<AccessStep> steps;

    bool hasSameRoot(const ObjectAccessPath& other) const {
        if (!valid || !other.valid) return false;
        if (rootedAtThis != other.rootedAtThis) return false;
        return rootedAtThis || (rootDecl != nullptr && rootDecl == other.rootDecl);
    }
};

/// Result of checking whether two expressions access overlapping storage.
enum class OverlapKind {
    NoOverlap,
    SameUnionDifferentMembers,
    SubobjectOverlap,
    OverlappingMemoryRange
};

/// Resolved base object and optional constant byte offset for a pointer expression.
struct PointerBaseOffset {
    const clang::ValueDecl* rootDecl           = nullptr;
    bool                    rootedAtThis       = false;
    bool                    valid              = false;
    bool                    hasConstByteOffset = false;
    int64_t                 byteOffset         = 0;

    bool hasSameBase(const PointerBaseOffset& other) const {
        if (!valid || !other.valid) return false;
        if (rootedAtThis != other.rootedAtThis) return false;
        return rootedAtThis || (rootDecl != nullptr && rootDecl == other.rootDecl);
    }
};

/// Resolve an lvalue/object expression (e.g. `a.j`, `s.u.x`, `arr[2].m`) into a
/// normalized ObjectAccessPath.
ObjectAccessPath resolveObjectPath(const clang::Expr* expr,
                                   const clang::ASTContext& ctx);

/// Extract LHS and RHS operands from either a built-in scalar assignment
/// (`BinaryOperator` with `BO_Assign`) or a class/struct/union assignment
/// (`CXXOperatorCallExpr` with `OO_Equal`). Returns true if `expr` is an
/// assignment expression.
bool extractAssignmentOperands(const clang::Expr* expr,
                               const clang::Expr*& outLhs,
                               const clang::Expr*& outRhs);

/// Check whether assigning/copying from `rhs` into `lhs` copies between
/// overlapping union members or overlapping subobjects of the same object.
OverlapKind checkUnionMemberOverlap(const clang::Expr* lhs,
                                    const clang::Expr* rhs,
                                    const clang::ASTContext& ctx);

/// Resolve a pointer expression (e.g. `arr + 2`, `&arr[i]`, `&s.field`, `ptr`)
/// to its base declaration and constant byte offset when statically determinable.
PointerBaseOffset extractPointerBaseAndOffset(const clang::Expr* ptrExpr,
                                              const clang::ASTContext& ctx);

/// Check whether two memory ranges `[dstPtr, dstPtr + size)` and
/// `[srcPtr, srcPtr + size)` provably overlap on the same base object/array.
/// If `sizeExpr` is null (e.g. `strcpy`), reports overlap when both pointers
/// resolve to the exact same base and byte offset.
OverlapKind checkMemoryRangeOverlap(const clang::Expr* dstPtr,
                                    const clang::Expr* srcPtr,
                                    const clang::Expr* sizeExpr,
                                    const clang::ASTContext& ctx);

} // namespace analysis
} // namespace misra

#endif // MISRA_ANALYSIS_ALIAS_OVERLAP_H
