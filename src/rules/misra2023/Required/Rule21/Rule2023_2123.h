#ifndef MISRA_RULES_MISRA2023_RULE_2123_H
#define MISRA_RULES_MISRA2023_RULE_2123_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 21-2-3 (Required)
/// "The library function system from <cstdlib> shall not be used."
class Rule2023_2123 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_2123();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_2123_H
