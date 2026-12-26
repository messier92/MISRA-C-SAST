#ifndef MISRA_RULES_MISRA2023_RULE_7111_H
#define MISRA_RULES_MISRA2023_RULE_7111_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 7-11-1 (Required)
/// "nullptr shall be the only form of the null-pointer-constant."
class Rule2023_7111 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_7111();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_7111_H
