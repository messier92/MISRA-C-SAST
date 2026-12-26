#ifndef MISRA_RULES_MISRA2023_RULE_1162_H
#define MISRA_RULES_MISRA2023_RULE_1162_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 11-6-2 (Mandatory)
/// "The value of an object must not be read before it has been set."
class Rule2023_1162 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_1162();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_1162_H
