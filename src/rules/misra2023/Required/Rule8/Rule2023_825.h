#ifndef MISRA_RULES_MISRA2023_RULE_825_H
#define MISRA_RULES_MISRA2023_RULE_825_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 8-2-5 (Required)
/// "reinterpret_cast shall not be used."
class Rule2023_825 : public Rule,
                     public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_825();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_825_H
