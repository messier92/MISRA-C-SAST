#ifndef MISRA_RULES_MISRA2023_RULE_706_H
#define MISRA_RULES_MISRA2023_RULE_706_H

#include "Rule.h"
#include "rules/Rule5/Rule504.h"
#include "rules/Rule5/Rule506.h"

namespace misra {

/// MISRA C++:2023 Rule 7-0-6 (Required)
/// "Assignment between numeric types shall be appropriate."
/// Combines implicit signedness-changing conversion checks (Rule504) and
/// implicit narrowing conversion checks (Rule506) under MISRA2023-7-0-6.
class Rule2023_706 : public Rule {
public:
    Rule2023_706();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;

private:
    Rule504 signednessChecker_;
    Rule506 narrowingChecker_;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_706_H
