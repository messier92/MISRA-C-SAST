#ifndef MISRA_RULES_MISRA2023_RULE_622_H
#define MISRA_RULES_MISRA2023_RULE_622_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 6-2-2 (Required, Project-Wide Cross-TU)
/// "All declarations of a variable or function shall have the same type."
class Rule2023_622 : public Rule,
                     public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_622();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_622_H
