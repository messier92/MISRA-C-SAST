#ifndef MISRA_RULES_MISRA2023_RULE_2552_H
#define MISRA_RULES_MISRA2023_RULE_2552_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 25-5-2 (Mandatory)
/// "The pointers returned by the C++ Standard Library functions localeconv,
///  getenv, setlocale or strerror must only be used as if they have pointer
///  to const-qualified type."
class Rule2023_2552 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_2552();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_2552_H
