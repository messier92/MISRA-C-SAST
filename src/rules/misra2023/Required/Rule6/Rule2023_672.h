#ifndef MISRA_RULES_MISRA2023_RULE_672_H
#define MISRA_RULES_MISRA2023_RULE_672_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 6-7-2 (Required)
/// "Global variables shall not be used."
/// Flags non-const / non-constexpr variables declared at global or namespace scope.
class Rule2023_672 : public Rule,
                     public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_672();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_672_H
