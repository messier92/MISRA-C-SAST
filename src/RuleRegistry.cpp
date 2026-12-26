#include "RuleRegistry.h"

// ── MISRA C++:2008 Rules ───────────────────────────────────────
#include "rules/Rule0/Rule011.h"
#include "rules/Rule0/Rule013.h"
#include "rules/Rule0/Rule016.h"
#include "rules/Rule0/Rule017.h"
#include "rules/Rule0/Rule018.h"
#include "rules/Rule0/Rule019.h"
#include "rules/Rule0/Rule0110.h"
#include "rules/Rule2/Rule2101.h"
#include "rules/Rule2/Rule2102.h"
#include "rules/Rule2/Rule2103.h"
#include "rules/Rule2/Rule2104.h"
#include "rules/Rule2/Rule2106.h"
#include "rules/Rule3/Rule311.h"
#include "rules/Rule3/Rule322.h"
#include "rules/Rule3/Rule323.h"
#include "rules/Rule3/Rule391.h"
#include "rules/Rule5/Rule504.h"
#include "rules/Rule5/Rule506.h"
#include "rules/Rule5/Rule508.h"
#include "rules/Rule5/Rule524.h"
#include "rules/Rule5/Rule531.h"
#include "rules/Rule6/Rule621.h"
#include "rules/Rule6/Rule645.h"
#include "rules/Rule6/Rule651.h"
#include "rules/Rule6/Rule665.h"
#include "rules/Rule7/Rule711.h"
#include "rules/Rule7/Rule731.h"
#include "rules/Rule9/Rule931.h"
#include "rules/Rule9/Rule933.h"
#include "rules/Rule9/Rule951.h"
#include "rules/Rule11/Rule1101.h"
#include "rules/Rule15/Rule1535.h"
#include "rules/Rule15/Rule1536.h"
#include "rules/Rule15/Rule1537.h"
#include "rules/Rule15/Rule1551.h"
#include "rules/Rule16/Rule1601.h"
#include "rules/Rule16/Rule1606.h"
#include "rules/Rule16/Rule1621.h"
#include "rules/Rule18/Rule1841.h"

// ── MISRA C++:2023 Mandatory Rules ─────────────────────────────
#include "rules/misra2023/Mandatory/Rule6/Rule2023_682.h"
#include "rules/misra2023/Mandatory/Rule8/Rule2023_8181.h"
#include "rules/misra2023/Mandatory/Rule11/Rule2023_1162.h"
#include "rules/misra2023/Mandatory/Rule25/Rule2023_2552.h"
#include "rules/misra2023/Mandatory/Rule25/Rule2023_2553.h"

// ── MISRA C++:2023 Required Rules ──────────────────────────────
#include "rules/misra2023/Required/Rule6/Rule2023_622.h"
#include "rules/misra2023/Required/Rule6/Rule2023_672.h"
#include "rules/misra2023/Required/Rule7/Rule2023_706.h"
#include "rules/misra2023/Required/Rule7/Rule2023_7111.h"
#include "rules/misra2023/Required/Rule8/Rule2023_811.h"
#include "rules/misra2023/Required/Rule8/Rule2023_823.h"
#include "rules/misra2023/Required/Rule8/Rule2023_825.h"
#include "rules/misra2023/Required/Rule9/Rule2023_964.h"
#include "rules/misra2023/Required/Rule13/Rule2023_1331.h"
#include "rules/misra2023/Required/Rule21/Rule2023_2121.h"
#include "rules/misra2023/Required/Rule21/Rule2023_2123.h"
#include "rules/misra2023/Required/Rule28/Rule2023_2861.h"
#include "rules/misra2023/Required/Rule28/Rule2023_2863.h"

#include <algorithm>
#include <cctype>
#include <functional>

namespace misra {

namespace {

struct RegisteredRuleEntry {
    std::string ruleId;
    std::function<std::unique_ptr<Rule>()> factory;
};

template <typename RuleT>
RegisteredRuleEntry makeEntry(const char* ruleId) {
    return RegisteredRuleEntry{
        ruleId,
        []() -> std::unique_ptr<Rule> { return std::make_unique<RuleT>(); }
    };
}

template <typename RuleT>
RegisteredRuleEntry makeAdapted2023Entry(const char* ruleId2023) {
    return RegisteredRuleEntry{
        ruleId2023,
        [ruleId2023]() -> std::unique_ptr<Rule> {
            auto r = std::make_unique<RuleT>();
            if (const RuleInfo* info = findRuleInfo(ruleId2023)) {
                r->configureIdentity(info->ruleId, info->description,
                                     info->standard, info->category, info->scope);
            }
            return r;
        }
    };
}

const std::vector<RegisteredRuleEntry>& getRegistryEntries() {
    static const std::vector<RegisteredRuleEntry> kEntries = {
        // MISRA C++:2008
        makeEntry<Rule011>("MISRA-0-1-1"),
        makeEntry<Rule013>("MISRA-0-1-3"),
        makeEntry<Rule016>("MISRA-0-1-6"),
        makeEntry<Rule017>("MISRA-0-1-7"),
        makeEntry<Rule018>("MISRA-0-1-8"),
        makeEntry<Rule019>("MISRA-0-1-9"),
        makeEntry<Rule0110>("MISRA-0-1-10"),
        makeEntry<Rule2101>("MISRA-2-10-1"),
        makeEntry<Rule2102>("MISRA-2-10-2"),
        makeEntry<Rule2103>("MISRA-2-10-3"),
        makeEntry<Rule2104>("MISRA-2-10-4"),
        makeEntry<Rule2106>("MISRA-2-10-6"),
        makeEntry<Rule311>("MISRA-3-1-1"),
        makeEntry<Rule322>("MISRA-3-2-2"),
        makeEntry<Rule323>("MISRA-3-2-3"),
        makeEntry<Rule391>("MISRA-3-9-1"),
        makeEntry<Rule504>("MISRA-5-0-4"),
        makeEntry<Rule506>("MISRA-5-0-6"),
        makeEntry<Rule508>("MISRA-5-0-8"),
        makeEntry<Rule524>("MISRA-5-2-4"),
        makeEntry<Rule531>("MISRA-5-3-1"),
        makeEntry<Rule621>("MISRA-6-2-1"),
        makeEntry<Rule645>("MISRA-6-4-5"),
        makeEntry<Rule651>("MISRA-6-5-1"),
        makeEntry<Rule665>("MISRA-6-6-5"),
        makeEntry<Rule711>("MISRA-7-1-1"),
        makeEntry<Rule731>("MISRA-7-3-1"),
        makeEntry<Rule931>("MISRA-9-3-1"),
        makeEntry<Rule933>("MISRA-9-3-3"),
        makeEntry<Rule951>("MISRA-9-5-1"),
        makeEntry<Rule1101>("MISRA-11-0-1"),
        makeEntry<Rule1535>("MISRA-15-3-5"),
        makeEntry<Rule1536>("MISRA-15-3-6"),
        makeEntry<Rule1537>("MISRA-15-3-7"),
        makeEntry<Rule1551>("MISRA-15-5-1"),
        makeEntry<Rule1601>("MISRA-16-0-1"),
        makeEntry<Rule1606>("MISRA-16-0-6"),
        makeEntry<Rule1621>("MISRA-16-2-1"),
        makeEntry<Rule1841>("MISRA-18-4-1"),
        // MISRA C++:2023 Mandatory Rules
        makeEntry<Rule2023_682>("MISRA2023-6-8-2"),
        makeEntry<Rule2023_8181>("MISRA2023-8-18-1"),
        makeEntry<Rule2023_1162>("MISRA2023-11-6-2"),
        makeEntry<Rule2023_2552>("MISRA2023-25-5-2"),
        makeEntry<Rule2023_2553>("MISRA2023-25-5-3"),
        // MISRA C++:2023 Required Rules (Adapted & C++17 Upgraded)
        makeAdapted2023Entry<Rule011>("MISRA2023-0-0-1"),
        makeAdapted2023Entry<Rule017>("MISRA2023-0-1-2"),
        makeAdapted2023Entry<Rule322>("MISRA2023-6-2-1"),
        makeAdapted2023Entry<Rule2102>("MISRA2023-6-4-1"),
        makeAdapted2023Entry<Rule531>("MISRA2023-7-0-2"),
        makeEntry<Rule2023_706>("MISRA2023-7-0-6"),
        makeAdapted2023Entry<Rule524>("MISRA2023-8-2-2"),
        makeAdapted2023Entry<Rule645>("MISRA2023-9-4-2"),
        makeAdapted2023Entry<Rule951>("MISRA2023-12-3-1"),
        makeAdapted2023Entry<Rule1535>("MISRA2023-18-3-2"),
        makeAdapted2023Entry<Rule1551>("MISRA2023-18-4-1"),
        makeAdapted2023Entry<Rule1601>("MISRA2023-19-0-1"),
        makeAdapted2023Entry<Rule1606>("MISRA2023-19-3-4"),
        // MISRA C++:2023 Required Rules (Modern C++17 & Cross-TU)
        makeEntry<Rule2023_622>("MISRA2023-6-2-2"),
        makeEntry<Rule2023_672>("MISRA2023-6-7-2"),
        makeEntry<Rule2023_7111>("MISRA2023-7-11-1"),
        makeEntry<Rule2023_811>("MISRA2023-8-1-1"),
        makeEntry<Rule2023_823>("MISRA2023-8-2-3"),
        makeEntry<Rule2023_825>("MISRA2023-8-2-5"),
        makeEntry<Rule2023_964>("MISRA2023-9-6-4"),
        makeEntry<Rule2023_1331>("MISRA2023-13-3-1"),
        makeEntry<Rule2023_2121>("MISRA2023-21-2-1"),
        makeEntry<Rule2023_2123>("MISRA2023-21-2-3"),
        makeEntry<Rule2023_2861>("MISRA2023-28-6-1"),
        makeEntry<Rule2023_2863>("MISRA2023-28-6-3")
    };
    return kEntries;
}

std::string toLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool matchesFilter(const RuleInfo& info, const RuleFilterOptions& options) {
    // Explicit disable always wins.
    if (options.disableRules.count(info.ruleId) > 0) {
        return false;
    }

    // If explicit --enable-rule list is given, only enable those rules.
    if (!options.enableRules.empty()) {
        return options.enableRules.count(info.ruleId) > 0;
    }

    if (options.standard == StandardFilter::Cpp2008 &&
        info.standard != MisraStandard::Cpp2008) {
        return false;
    }
    if (options.standard == StandardFilter::Cpp2023 &&
        info.standard != MisraStandard::Cpp2023) {
        return false;
    }

    if (options.category == CategoryFilter::Mandatory &&
        info.category != RuleCategory::Mandatory) {
        return false;
    }
    if (options.category == CategoryFilter::Required &&
        info.category != RuleCategory::Required) {
        return false;
    }
    if (options.category == CategoryFilter::Advisory &&
        info.category != RuleCategory::Advisory) {
        return false;
    }

    return true;
}

RuleInfo resolveEntryInfo(const RegisteredRuleEntry& entry) {
    if (const RuleInfo* info = findRuleInfo(entry.ruleId)) {
        return *info;
    }
    RuleInfo fallback;
    fallback.ruleId      = entry.ruleId;
    fallback.title       = entry.ruleId;
    fallback.description = entry.ruleId;
    fallback.standard    = isMisra2023RuleId(entry.ruleId)
                               ? MisraStandard::Cpp2023
                               : MisraStandard::Cpp2008;
    fallback.category    = RuleCategory::Required;
    fallback.scope       = RuleScope::SingleTU;
    return fallback;
}

} // namespace

std::vector<std::unique_ptr<Rule>>
RuleRegistry::createEnabledRules(const RuleFilterOptions& options) {
    std::vector<std::unique_ptr<Rule>> result;
    for (const auto& entry : getRegistryEntries()) {
        RuleInfo info = resolveEntryInfo(entry);
        if (matchesFilter(info, options)) {
            result.push_back(entry.factory());
        }
    }
    return result;
}

std::vector<RuleInfo>
RuleRegistry::getImplementedRuleInfos(const RuleFilterOptions& options) {
    std::vector<RuleInfo> result;
    for (const auto& entry : getRegistryEntries()) {
        RuleInfo info = resolveEntryInfo(entry);
        if (matchesFilter(info, options)) {
            result.push_back(std::move(info));
        }
    }
    return result;
}

bool RuleRegistry::parseStandardFilter(const std::string& value, StandardFilter& out) {
    std::string v = toLowerStr(value);
    if (v == "2008" || v == "misra2008" || v == "cpp2008" || v == "c++2008") {
        out = StandardFilter::Cpp2008;
        return true;
    }
    if (v == "2023" || v == "misra2023" || v == "cpp2023" || v == "c++2023") {
        out = StandardFilter::Cpp2023;
        return true;
    }
    if (v == "all" || v == "both") {
        out = StandardFilter::All;
        return true;
    }
    return false;
}

bool RuleRegistry::parseCategoryFilter(const std::string& value, CategoryFilter& out) {
    std::string v = toLowerStr(value);
    if (v == "all") {
        out = CategoryFilter::All;
        return true;
    }
    if (v == "mandatory") {
        out = CategoryFilter::Mandatory;
        return true;
    }
    if (v == "required") {
        out = CategoryFilter::Required;
        return true;
    }
    if (v == "advisory") {
        out = CategoryFilter::Advisory;
        return true;
    }
    return false;
}

} // namespace misra
