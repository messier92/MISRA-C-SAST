#ifndef MISRA_RULES_MISRA2023_RULE_2863_H
#define MISRA_RULES_MISRA2023_RULE_2863_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 28-6-3 (Required)
/// "An object shall not be used while in a potentially moved-from state."
class Rule2023_2863 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_2863();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_2863_H
