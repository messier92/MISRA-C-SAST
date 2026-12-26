#ifndef MISRA_RULES_MISRA2023_RULE_2121_H
#define MISRA_RULES_MISRA2023_RULE_2121_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 21-2-1 (Required)
/// "The library functions atof, atoi, atol and atoll from <cstdlib> shall not be used."
class Rule2023_2121 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_2121();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_2121_H
