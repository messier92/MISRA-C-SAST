#ifndef MISRA_ANALYSIS_CXX17_AND_STDLIB_HELPERS_H
#define MISRA_ANALYSIS_CXX17_AND_STDLIB_HELPERS_H

#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/Type.h"

#include <string>

namespace misra {
namespace analysis {

/// Shared static-buffer families for non-reentrant C/C++ standard library
/// functions covered by MISRA C++:2023 Rules 25-5-2 and 25-5-3.
/// Functions in the same family share internal static storage (e.g.
/// `asctime`/`ctime` and `gmtime`/`localtime`).
enum class StdNonReentrantFamily {
    None,
    AsctimeCtime,
    GmtimeLocaltime,
    Localeconv,
    Getenv,
    Setlocale,
    Strerror
};

// ── C++17 Attribute & Language Helpers ─────────────────────────

/// Returns true if `stmt` is an AttributedStmt carrying `[[fallthrough]]`.
bool hasFallthroughAttr(const clang::Stmt* stmt);

/// Returns true if `decl` carries `[[maybe_unused]]` (or GNU unused attribute).
bool hasMaybeUnusedAttr(const clang::Decl* decl);

/// Returns true if `decl` carries `[[nodiscard]]`.
bool hasNodiscardAttr(const clang::Decl* decl);

/// Returns true if `param` is a forwarding (universal) reference `T&&` where `T`
/// is an unqualified template type parameter of the enclosing function template.
bool isForwardingReference(const clang::ParmVarDecl* param);

// ── Standard Library Function Classification ───────────────────

/// Returns true if `fd` is a free function declared in the global namespace,
/// an `extern "C"` context, or `std` (including inline namespaces inside `std`).
/// Returns false for class methods and user-defined namespaces.
bool isGlobalOrStdFunction(const clang::FunctionDecl* fd);

/// Classify functions governed by MISRA C++:2023 Rule 25-5-2:
/// `localeconv`, `getenv`, `setlocale`, `strerror`.
StdNonReentrantFamily classifyConstReturnStdFunc(const clang::FunctionDecl* fd);

/// Classify non-reentrant functions governed by MISRA C++:2023 Rule 25-5-3:
/// `asctime`, `ctime`, `gmtime`, `localtime`, `localeconv`, `getenv`,
/// `setlocale`, `strerror`.
StdNonReentrantFamily classifyNonReentrantStdFunc(const clang::FunctionDecl* fd);

/// Human-readable name for a StdNonReentrantFamily.
std::string nonReentrantFamilyName(StdNonReentrantFamily family);

/// Returns true if `fd` is a standard string/memory search function whose
/// returned pointer aliases its first pointer argument (e.g., `strchr`,
/// `strrchr`, `strstr`, `strpbrk`, `memchr`).
bool isPointerPropagatingStdFunc(const clang::FunctionDecl* fd);

/// Returns true if `fd` is a raw C/C++ memory/string copy function with
/// undefined behavior on overlapping source and destination (`memcpy`, `strcpy`,
/// `strncpy`, `sprintf`). Returns false for overlap-safe `memmove`.
bool isRawOverlapCopyFunc(const clang::FunctionDecl* fd);

/// Returns true if `qt` is a pointer type whose pointee is `const`-qualified.
bool isPointerToConstQualified(clang::QualType qt);

} // namespace analysis
} // namespace misra

#endif // MISRA_ANALYSIS_CXX17_AND_STDLIB_HELPERS_H
