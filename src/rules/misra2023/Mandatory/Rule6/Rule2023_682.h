#ifndef MISRA_RULES_MISRA2023_RULE_682_H
#define MISRA_RULES_MISRA2023_RULE_682_H

#include "Rule.h"

#include <set>
#include <string>
#include <utility>

namespace misra {

/// MISRA C++:2023 Rule 6-8-2 (Mandatory)
/// "A function must not return a reference or a pointer to a local variable
///  with automatic storage duration."
class Rule2023_682 : public Rule,
                     public clang::ast_matchers::MatchFinder::MatchCallback {
public:
    Rule2023_682();
    void registerMatchers(clang::ast_matchers::MatchFinder& finder) override;
    void run(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

private:
    void emitOnce(clang::SourceLocation loc,
                  const clang::SourceManager& sm,
                  const std::string& msg);

    std::set<std::pair<std::string, unsigned>> reportedLines_;
};

} // namespace misra

#endif // MISRA_RULES_MISRA2023_RULE_682_H
