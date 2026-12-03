#ifndef MISRA_RULES_RULE_1841_H
#define MISRA_RULES_RULE_1841_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2008 Rule 18-4-1
/// "Dynamic heap memory allocation shall not be used."
class Rule1841 : public Rule,
                 public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule1841();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;

    // MatchCallback
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_RULE_1841_H
