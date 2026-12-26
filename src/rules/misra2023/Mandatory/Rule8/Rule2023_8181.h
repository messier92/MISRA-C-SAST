#ifndef MISRA_RULES_MISRA2023_RULE_8181_H
#define MISRA_RULES_MISRA2023_RULE_8181_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 8-18-1 (Mandatory)
/// "An object or subobject must not be copied to an overlapping object."
class Rule2023_8181 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_8181();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_8181_H
