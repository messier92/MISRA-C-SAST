#ifndef MISRA_RULES_MISRA2023_RULE_811_H
#define MISRA_RULES_MISRA2023_RULE_811_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 8-1-1 (Required)
/// "A non-transient lambda shall not implicitly capture this."
class Rule2023_811 : public Rule,
                     public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_811();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_811_H
