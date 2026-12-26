#ifndef MISRA_ANALYSIS_LIFETIME_ANALYSIS_H
#define MISRA_ANALYSIS_LIFETIME_ANALYSIS_H

#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/Basic/SourceLocation.h"

#include <string>
#include <vector>

namespace misra {
namespace analysis {

/// How a local automatic variable escapes a function or lambda.
enum class LocalEscapeKind {
    None,
    ReturnReferenceToLocal,
    ReturnAddressOfLocal,
    ReturnLambdaCapturingLocalByRef,
    ReturnLambdaCapturingLocalAddress,
    ThrowAddressOfLocal
};

/// Result of inspecting a return or throw expression for escaping locals.
struct LocalEscapeResult {
    LocalEscapeKind       kind       = LocalEscapeKind::None;
    const clang::VarDecl* localVar   = nullptr;
    clang::SourceLocation reportLoc;

    bool escaped() const { return kind != LocalEscapeKind::None; }
};

/// Information about a single lambda capture.
struct LambdaCaptureInfo {
    const clang::VarDecl* capturedLocal = nullptr;
    LocalEscapeKind       escapeKind    = LocalEscapeKind::None;
    clang::SourceLocation loc;
};

/// Returns true if `decl` is a local variable or parameter with automatic
/// storage duration (excluding `static` locals, globals, and thread-local vars).
bool isLocalAutomaticVar(const clang::ValueDecl* decl);

/// If `expr` directly designates a local automatic variable (or its direct
/// member/array element, without dereferencing through a pointer), returns
/// that VarDecl; otherwise returns nullptr.
const clang::VarDecl* findDirectLocalObject(const clang::Expr* expr);

/// If `expr` produces the address of a local automatic variable (e.g., `&var`,
/// `&var.field`, `&arr[i]`, or local array-to-pointer decay), returns that
/// VarDecl; otherwise returns nullptr.
const clang::VarDecl* findDirectAddressOfLocal(const clang::Expr* expr);

/// Analyze all captures of `lambda`, identifying by-reference captures and
/// init-captures holding references or pointers to local automatic variables.
std::vector<LambdaCaptureInfo> analyzeLambdaCaptures(const clang::LambdaExpr* lambda);

/// Inspect a `ReturnStmt`'s value expression inside `enclosingFn` for:
///  - Returning a reference directly to a local automatic variable/parameter.
///  - Returning the address (`&var` or local array decay) of a local automatic variable.
///  - Returning a lambda capturing a local automatic variable by reference or pointer.
LocalEscapeResult findEscapingLocalInReturnExpr(
    const clang::Expr* retExpr,
    const clang::FunctionDecl* enclosingFn);

/// Returns true if `targetStmt` is enclosed inside the `try` block of a
/// `CXXTryStmt` within `enclosingFn` that has at least one `catch` handler.
bool isStmtCaughtWithinFunction(const clang::Stmt* targetStmt,
                                const clang::FunctionDecl* enclosingFn);

/// Inspect a `CXXThrowExpr` inside `enclosingFn` for throwing the address of
/// a local automatic variable without being caught within `enclosingFn`.
LocalEscapeResult findEscapingLocalInThrowExpr(
    const clang::CXXThrowExpr* throwExpr,
    const clang::FunctionDecl* enclosingFn);

} // namespace analysis
} // namespace misra

#endif // MISRA_ANALYSIS_LIFETIME_ANALYSIS_H
