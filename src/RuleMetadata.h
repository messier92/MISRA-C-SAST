#ifndef MISRA_RULE_METADATA_H
#define MISRA_RULE_METADATA_H

#include <string>
#include <vector>

namespace misra {

/// Supported MISRA C++ standards.
enum class MisraStandard {
    Cpp2008,
    Cpp2023
};

/// MISRA compliance category.
enum class RuleCategory {
    Mandatory,
    Required,
    Advisory
};

/// Analysis scope of a rule.
enum class RuleScope {
    SingleTU,
    ProjectWide
};

/// Canonical metadata for a MISRA rule across standards.
struct RuleInfo {
    std::string   ruleId;       // e.g. "MISRA-0-1-1" or "MISRA2023-8-18-1"
    std::string   title;        // Short canonical title for summary reports
    std::string   description;  // Full MISRA rule statement
    MisraStandard standard = MisraStandard::Cpp2008;
    RuleCategory  category = RuleCategory::Required;
    RuleScope     scope    = RuleScope::SingleTU;
};

/// Return the full canonical metadata table (MISRA C++:2008 + MISRA C++:2023).
const std::vector<RuleInfo>& getAllRuleInfos();

/// Look up canonical metadata for a rule ID (accepts both internal IDs like
/// "MISRA-0-1-1" / "MISRA2023-8-18-1" and normalized display forms).
/// Returns nullptr if the rule ID is unknown.
const RuleInfo* findRuleInfo(const std::string& ruleId);

/// Canonicalize a rule ID string into internal lookup key form
/// (e.g. "MISRA 0-1-1" -> "MISRA-0-1-1",
///       "MISRA C++:2023 8-18-1" / "MISRA2023-8.18.1" -> "MISRA2023-8-18-1").
std::string canonicalizeRuleId(const std::string& ruleId);

/// Normalize an internal rule ID for parenthesized summary display
/// (e.g. "MISRA-0-1-1" -> "MISRA 0-1-1",
///       "MISRA2023-8-18-1" -> "MISRA C++:2023 8-18-1").
std::string normalizeRuleIdForDisplay(const std::string& ruleId);

/// Return true if `ruleId` belongs to MISRA C++:2023.
bool isMisra2023RuleId(const std::string& ruleId);

/// Human-readable labels.
std::string standardToString(MisraStandard standard);
std::string categoryToString(RuleCategory category);

} // namespace misra

#endif // MISRA_RULE_METADATA_H
