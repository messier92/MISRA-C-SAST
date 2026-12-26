#include "Rule2023_706.h"

namespace misra {

Rule2023_706::Rule2023_706()
    : Rule("MISRA2023-7-0-6",
           "Assignment between numeric types shall be appropriate.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {
    signednessChecker_.configureIdentity(
        getRuleId(), getDescription(),
        MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU);
    narrowingChecker_.configureIdentity(
        getRuleId(), getDescription(),
        MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU);
}

void Rule2023_706::registerMatchers(clang::ast_matchers::MatchFinder& finder) {
    signednessChecker_.setStore(store_);
    signednessChecker_.setDatabase(db_);
    signednessChecker_.setContext(ctx_);
    signednessChecker_.registerMatchers(finder);

    narrowingChecker_.setStore(store_);
    narrowingChecker_.setDatabase(db_);
    narrowingChecker_.setContext(ctx_);
    narrowingChecker_.registerMatchers(finder);
}

} // namespace misra
