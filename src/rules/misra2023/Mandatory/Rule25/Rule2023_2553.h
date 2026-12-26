#ifndef MISRA_RULES_MISRA2023_RULE_2553_H
#define MISRA_RULES_MISRA2023_RULE_2553_H

#include "Rule.h"

namespace misra {

/// MISRA C++:2023 Rule 25-5-3 (Mandatory)
/// "The pointer returned by the C++ Standard Library functions asctime, ctime,
///  gmtime, localtime, localeconv, getenv, setlocale or strerror must not be
///  used following a subsequent call to the same function."
class Rule2023_2553 : public Rule,
                      public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_2553();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_2553_H
