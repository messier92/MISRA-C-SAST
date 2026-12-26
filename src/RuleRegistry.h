#ifndef MISRA_RULE_REGISTRY_H
#define MISRA_RULE_REGISTRY_H

#include "Rule.h"
#include "RuleMetadata.h"

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace misra {

enum class StandardFilter {
    Cpp2008,
    Cpp2023,
    All
};

enum class CategoryFilter {
    All,
    Mandatory,
    Required,
    Advisory
};

struct RuleFilterOptions {
    StandardFilter        standard = StandardFilter::Cpp2008;
    CategoryFilter        category = CategoryFilter::All;
    std::set<std::string> enableRules;  // Canonicalized IDs (empty = all matching standard/category)
    std::set<std::string> disableRules; // Canonicalized IDs to exclude
};

/// Central registry for all implemented MISRA C++:2008 and C++:2023 checkers.
class RuleRegistry {
public:
    /// Instantiate all implemented rules matching `options`.
    static std::vector<std::unique_ptr<Rule>>
    createEnabledRules(const RuleFilterOptions& options);

    /// Return metadata for all implemented rules matching `options`.
    static std::vector<RuleInfo>
    getImplementedRuleInfos(const RuleFilterOptions& options);

    /// Parse standard selector string ("2008", "2023", "all").
    static bool parseStandardFilter(const std::string& value, StandardFilter& out);

    /// Parse category selector string ("all", "mandatory", "required", "advisory").
    static bool parseCategoryFilter(const std::string& value, CategoryFilter& out);
};

} // namespace misra

#endif // MISRA_RULE_REGISTRY_H
