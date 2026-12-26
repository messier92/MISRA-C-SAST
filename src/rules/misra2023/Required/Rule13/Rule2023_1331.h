#ifndef MISRA_RULES_MISRA2023_RULE_1331_H
#define MISRA_RULES_MISRA2023_RULE_1331_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 13-3-1 (Required)
/// "User-declared member functions shall use the virtual, override, and final
///  specifiers appropriately."
class Rule2023_1331 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_1331();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_1331_H
