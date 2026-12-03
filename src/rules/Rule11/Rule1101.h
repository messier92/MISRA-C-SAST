#ifndef MISRA_RULES_RULE_1101_H
#define MISRA_RULES_RULE_1101_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2008 Rule 11-0-1
/// "Member data in non-POD class types shall be private."
class Rule1101 : public Rule,
                 public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule1101();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;

    // MatchCallback
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_RULE_1101_H
