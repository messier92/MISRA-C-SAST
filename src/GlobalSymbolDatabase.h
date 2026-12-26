#ifndef MISRA_GLOBAL_SYMBOL_DATABASE_H
#define MISRA_GLOBAL_SYMBOL_DATABASE_H

#include "ViolationStore.h"

#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace misra {

/// Stores cross-translation-unit facts for project-level MISRA rules.
///
/// During per-TU AST traversal, rules call the `add*` methods to record
/// plain-value facts (no AST pointers!).  After all TUs are processed,
/// `main()` calls the `eval*` methods, which examine the accumulated
/// facts and push violations into the ViolationStore.
class GlobalSymbolDatabase {
public:
    // ── Data recorded per TU ───────────────────────────────────

    struct DeclRecord {
        std::string qualifiedName; // e.g. "ns::foo"
        std::string file;
        uint32_t    line = 0;
        uint32_t    col  = 0;
        bool        isDefinition = false;
        std::string type;          // Stringified type.
    };

    struct IdentifierRecord {
        std::string name;
        std::string scope;         // scopeKey() from the declaring context.
        std::string file;
        uint32_t    line = 0;
    };

    struct FunctionDefRecord {
        std::string signatureKey;     // Qualified name + canonical param types.
        std::string displayName;      // Unqualified function name for diagnostics.
        std::string file;
        uint32_t    line = 0;
        uint32_t    col  = 0;
        std::string sourceLine;
        bool        definedInMainTu = false;
    };

    // ── Recording (called during per-TU traversal) ─────────────

    /// Record a declaration / definition for ODR and consistency checks.
    void addDeclaration(const DeclRecord& rec);

    /// Record an external variable/C-linkage function declaration for MISRA C++:2023 Rule 6-2-2.
    void addExternalDecl2023(const DeclRecord& rec);

    /// Record an identifier for uniqueness / hiding checks.
    void addIdentifier(const IdentifierRecord& rec);

    /// Record an external-linkage function definition for Rule 0-1-10 analysis.
    void addFunctionDefinition(const FunctionDefRecord& rec);

    /// Record a function call or reference (e.g. function pointer) for Rule 0-1-10.
    void addFunctionReference(const std::string& signatureKey);

    /// Mark that the scanned project contains a `main` entry point.
    void markHasMain();

    // ── Evaluation (called once after all TUs) ─────────────────

    /// Evaluate all project-level rules and emit violations into `store`.
    void evaluateAll(ViolationStore& store) const;

    // ── Accessors ──────────────────────────────────────────────

    const std::vector<DeclRecord>& getDeclarations() const { return declarations_; }
    const std::vector<IdentifierRecord>& getIdentifiers() const { return identifiers_; }
    const std::vector<FunctionDefRecord>& getFunctionDefinitions() const {
        return functionDefs_;
    }

private:
    /// Check for multiple conflicting definitions (ODR-like).
    void evalMultipleDefinitions(ViolationStore& store) const;

    /// Check for type-inconsistent external declarations.
    void evalInconsistentTypes(ViolationStore& store) const;

    /// Check for external-linkage functions defined but never called across the project (MISRA 0-1-10).
    void evalUnusedFunctions(ViolationStore& store) const;

    /// Check cross-TU type consistency for MISRA C++:2023 Rule 6-2-2.
    void evalInconsistentTypes2023(ViolationStore& store) const;

    mutable std::mutex             mutex_;
    std::vector<DeclRecord>        declarations_;
    std::vector<DeclRecord>        externalDecls2023_;
    std::vector<IdentifierRecord>  identifiers_;
    std::vector<FunctionDefRecord> functionDefs_;
    std::set<std::string>          referencedFunctions_;
    bool                           projectHasMain_ = false;
};

} // namespace misra

#endif // MISRA_GLOBAL_SYMBOL_DATABASE_H
