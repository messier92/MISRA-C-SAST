#ifndef MISRA_RULES_MISRA2023_RULE_2861_H
#define MISRA_RULES_MISRA2023_RULE_2861_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 28-6-1 (Required)
/// "The argument to std::move shall be a non-const lvalue."
class Rule2023_2861 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_2861();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_2861_H
