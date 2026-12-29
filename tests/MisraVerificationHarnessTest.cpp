// Automated End-to-End MISRA C++:2023 Verification Harness
// Invokes misra_checker.exe against the Mandatory, Required, and Deviations
// test suites, parses `// Noncompliant` source annotations, and verifies both
// machine-readable JSON and OASIS SARIF 2.1.0 outputs.

#include "ProjectFileFilter.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::cerr << "Verification failure at " << __FILE__ << ":"         \
                      << __LINE__ << ": " << #cond << "\n";                    \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

namespace {

struct JsonFinding {
    std::string file;
    uint32_t    line = 0;
    uint32_t    col  = 0;
    std::string ruleId;
    std::string category;
    std::string message;
    std::string justification;
};

struct ExpectedAnnotation {
    std::string file;
    uint32_t    line = 0;
    std::string expectedRuleId; // empty if annotation didn't specify a rule ID
};

std::string readFileText(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    REQUIRE(ifs.is_open());
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

std::string unescapeJsonString(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            char next = raw[++i];
            switch (next) {
                case '"':  out.push_back('"');  break;
                case '\\': out.push_back('\\'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                default:   out.push_back(next); break;
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

/// Extract a string value `"key": "..."` from a flat JSON object slice.
std::string extractJsonStringField(const std::string& obj, const std::string& key) {
    std::string pattern = "\"" + key + "\": \"";
    size_t pos = obj.find(pattern);
    if (pos == std::string::npos) return "";
    size_t start = pos + pattern.size();
    size_t cur = start;
    while (cur < obj.size()) {
        if (obj[cur] == '\\' && cur + 1 < obj.size()) {
            cur += 2;
            continue;
        }
        if (obj[cur] == '"') {
            return unescapeJsonString(obj.substr(start, cur - start));
        }
        ++cur;
    }
    return "";
}

/// Extract an unsigned integer value `"key": 123` from a flat JSON object slice.
uint32_t extractJsonUintField(const std::string& obj, const std::string& key) {
    std::string pattern = "\"" + key + "\": ";
    size_t pos = obj.find(pattern);
    if (pos == std::string::npos) return 0;
    size_t cur = pos + pattern.size();
    uint32_t val = 0;
    while (cur < obj.size() && std::isdigit(static_cast<unsigned char>(obj[cur]))) {
        val = val * 10 + static_cast<uint32_t>(obj[cur] - '0');
        ++cur;
    }
    return val;
}

/// Parse either the `"violations": [...]` or `"excluded": [...]` array from
/// our deterministic JSON report format.
std::vector<JsonFinding> parseJsonFindingsArray(const std::string& json,
                                                const std::string& arrayKey) {
    std::vector<JsonFinding> result;
    std::string marker = "\"" + arrayKey + "\": [";
    size_t start = json.find(marker);
    REQUIRE(start != std::string::npos);

    size_t cur = start + marker.size();
    int bracketDepth = 1;
    bool inStr = false;
    size_t objStart = std::string::npos;
    int braceDepth = 0;

    while (cur < json.size() && bracketDepth > 0) {
        char c = json[cur];
        if (inStr) {
            if (c == '\\' && cur + 1 < json.size()) {
                cur += 2;
                continue;
            }
            if (c == '"') inStr = false;
            ++cur;
            continue;
        }
        if (c == '"') {
            inStr = true;
        } else if (c == '[') {
            ++bracketDepth;
        } else if (c == ']') {
            --bracketDepth;
            if (bracketDepth == 0) break;
        } else if (c == '{') {
            if (braceDepth == 0) objStart = cur;
            ++braceDepth;
        } else if (c == '}') {
            --braceDepth;
            if (braceDepth == 0 && objStart != std::string::npos) {
                std::string obj = json.substr(objStart, cur - objStart + 1);
                JsonFinding f;
                f.file          = extractJsonStringField(obj, "file");
                f.line          = extractJsonUintField(obj, "line");
                f.col           = extractJsonUintField(obj, "col");
                f.ruleId        = extractJsonStringField(obj, "ruleId");
                f.category      = extractJsonStringField(obj, "category");
                f.message       = extractJsonStringField(obj, "message");
                f.justification = extractJsonStringField(obj, "justification");
                result.push_back(std::move(f));
                objStart = std::string::npos;
            }
        }
        ++cur;
    }
    return result;
}

/// Verify basic JSON structural validity (balanced quotes, braces, brackets).
void verifyBalancedJson(const std::string& text) {
    REQUIRE(!text.empty());
    bool inStr = false;
    int braces = 0;
    int brackets = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (inStr) {
            if (c == '\\' && i + 1 < text.size()) {
                ++i;
                continue;
            }
            REQUIRE(c != '\n' && c != '\r');
            if (c == '"') inStr = false;
            continue;
        }
        if (c == '"') inStr = true;
        else if (c == '{') ++braces;
        else if (c == '}') { --braces; REQUIRE(braces >= 0); }
        else if (c == '[') ++brackets;
        else if (c == ']') { --brackets; REQUIRE(brackets >= 0); }
    }
    REQUIRE(!inStr);
    REQUIRE(braces == 0);
    REQUIRE(brackets == 0);
}

/// Collect `// Noncompliant` annotations across all `.cpp` files under `dir`.
std::vector<ExpectedAnnotation> collectNoncompliantAnnotations(const fs::path& dir) {
    std::vector<ExpectedAnnotation> out;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        if (!entry.is_regular_file()) continue;
        if (entry.path().extension() != ".cpp") continue;

        std::ifstream ifs(entry.path());
        REQUIRE(ifs.is_open());
        std::string lineText;
        uint32_t lineNo = 0;
        while (std::getline(ifs, lineText)) {
            ++lineNo;
            size_t commentPos = lineText.find("//");
            if (commentPos == std::string::npos) continue;
            std::string comment = lineText.substr(commentPos + 2);
            size_t ncPos = comment.find("Noncompliant");
            if (ncPos == std::string::npos) continue;
            // Skip pure header banner comments that merely describe `// Noncompliant`.
            if (commentPos == 0) continue;

            ExpectedAnnotation ann;
            ann.file = misra::ProjectFileFilter::canonicalisePath(entry.path().string());
            ann.line = lineNo;

            // Optional `(MISRA2023-x-y-z)` tag right after `Noncompliant`.
            size_t lp = comment.find("(MISRA2023-", ncPos);
            if (lp != std::string::npos) {
                size_t rp = comment.find(')', lp);
                if (rp != std::string::npos) {
                    ann.expectedRuleId = comment.substr(lp + 1, rp - (lp + 1));
                }
            }
            out.push_back(std::move(ann));
        }
    }
    return out;
}

int runCheckerCommand(const std::string& checkerExe, const std::string& args) {
#ifdef _WIN32
    // On Windows cmd.exe, wrap the entire command line in outer quotes when quoting the exe.
    std::string cmd = "\"\"" + checkerExe + "\" " + args + " >NUL 2>&1\"";
#else
    std::string cmd = "\"" + checkerExe + "\" " + args + " >/dev/null 2>&1";
#endif
    return std::system(cmd.c_str());
}

void verifySuiteAnnotations(const std::string& suiteName,
                            const fs::path& suiteDir,
                            const std::vector<JsonFinding>& violations,
                            const std::set<std::string>& expectedDegradedNormFiles = {}) {
    auto expected = collectNoncompliantAnnotations(suiteDir);
    REQUIRE(!expected.empty());

    // Build lookup: normalized(file) -> (line -> set of ruleIds).
    std::map<std::string, std::map<uint32_t, std::set<std::string>>> actualByFile;
    for (const auto& v : violations) {
        std::string norm = misra::ProjectFileFilter::normalisePath(v.file);
        actualByFile[norm][v.line].insert(v.ruleId);
    }

    // 1. Every `// Noncompliant` line in clean-parsing files must be hit;
    //    parse-degraded files must have 0 confirmed violations.
    size_t verifiedCleanAnnotations = 0;
    for (const auto& ann : expected) {
        std::string norm = misra::ProjectFileFilter::normalisePath(ann.file);
        if (expectedDegradedNormFiles.count(norm) > 0) {
            REQUIRE(actualByFile.count(norm) == 0 || actualByFile[norm].empty());
            continue;
        }
        auto fit = actualByFile.find(norm);
        if (fit == actualByFile.end() || fit->second.find(ann.line) == fit->second.end()) {
            std::cerr << "[" << suiteName << "] Missing expected violation at "
                      << ann.file << ":" << ann.line;
            if (!ann.expectedRuleId.empty()) {
                std::cerr << " (" << ann.expectedRuleId << ")";
            }
            std::cerr << "\n";
            std::exit(1);
        }
        if (!ann.expectedRuleId.empty()) {
            const auto& rules = fit->second[ann.line];
            if (rules.count(ann.expectedRuleId) == 0) {
                std::cerr << "[" << suiteName << "] Wrong rule at " << ann.file << ":"
                          << ann.line << " — expected " << ann.expectedRuleId << "\n";
                std::exit(1);
            }
        }
        ++verifiedCleanAnnotations;
    }

    // 2. Every `*Compliant*.cpp` file in the suite must have 0 confirmed violations.
    for (const auto& entry : fs::recursive_directory_iterator(suiteDir)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".cpp") continue;
        std::string fname = entry.path().filename().string();
        if (fname.find("Compliant") == std::string::npos) continue;

        std::string norm = misra::ProjectFileFilter::normalisePath(
            misra::ProjectFileFilter::canonicalisePath(entry.path().string()));
        if (actualByFile.count(norm) != 0 && !actualByFile[norm].empty()) {
            std::cerr << "[" << suiteName << "] Unexpected violation in compliant file "
                      << entry.path().string() << "\n";
            std::exit(1);
        }
    }

    std::cout << "  [PASS] " << suiteName << ": verified " << verifiedCleanAnnotations
              << " annotated noncompliant line(s) in clean files and 0 violations in compliant files.\n";
}

} // namespace

int main() {
    const fs::path srcRoot(MISRA_SOURCE_DIR);
    const std::string checkerExe(MISRA_CHECKER_EXE);
    REQUIRE(fs::exists(checkerExe));

    fs::path tempDir = fs::temp_directory_path() / "misra_phase6_verify_harness";
    std::error_code ec;
    fs::remove_all(tempDir, ec);
    fs::create_directories(tempDir, ec);

    // 1. Verify MISRA C++:2023 Mandatory suite (JSON + SARIF + annotations).
    {
        fs::path suiteDir  = srcRoot / "tests" / "misra2023" / "Mandatory";
        fs::path htmlOut   = tempDir / "mandatory.html";
        fs::path jsonOut   = tempDir / "mandatory.json";
        fs::path sarifOut  = tempDir / "mandatory.sarif";

        std::ostringstream args;
        args << "\"" << suiteDir.string() << "\""
             << " --standard=2023 --category=mandatory"
             << " --output=\"" << htmlOut.string() << "\""
             << " --json=\"" << jsonOut.string() << "\""
             << " --sarif=\"" << sarifOut.string() << "\"";
        int rc = runCheckerCommand(checkerExe, args.str());
        REQUIRE(rc == 1); // Violations expected.

        std::string jsonText  = readFileText(jsonOut);
        std::string sarifText = readFileText(sarifOut);
        verifyBalancedJson(jsonText);
        verifyBalancedJson(sarifText);

        auto violations = parseJsonFindingsArray(jsonText, "violations");
        // Rule682.cpp contains intentional duplicate overloads differing only in return type
        // (4 Clang errors), so the TU health gate classifies it as parse-degraded and gates
        // its findings while all 5 clean-parsing Mandatory fixtures are verified normally.
        fs::path rule682Path = suiteDir / "Rule6" / "Rule682.cpp";
        std::string normRule682 = misra::ProjectFileFilter::normalisePath(
            misra::ProjectFileFilter::canonicalisePath(rule682Path.string()));
        verifySuiteAnnotations("MISRA2023-Mandatory", suiteDir, violations, {normRule682});

        REQUIRE(jsonText.find("\"parseDegradedFileCount\": 1") != std::string::npos);
        REQUIRE(jsonText.find("\"coverageRatio\": \"5/6\"") != std::string::npos);
        REQUIRE(jsonText.find("cannot be overloaded") != std::string::npos);

        REQUIRE(sarifText.find("\"version\": \"2.1.0\"") != std::string::npos);
        REQUIRE(sarifText.find("sarif-2.1.0.json") != std::string::npos);
        REQUIRE(sarifText.find("\"level\": \"error\"") != std::string::npos);
        REQUIRE(sarifText.find("MISRA-TU-PARSE-DEGRADED") != std::string::npos);
    }

    // 2. Verify MISRA C++:2023 Required suite (all 25 rules incl. Phase 5 & Cross-TU).
    {
        fs::path suiteDir  = srcRoot / "tests" / "misra2023" / "Required";
        fs::path htmlOut   = tempDir / "required.html";
        fs::path jsonOut   = tempDir / "required.json";
        fs::path sarifOut  = tempDir / "required.sarif";

        std::ostringstream args;
        args << "\"" << suiteDir.string() << "\""
             << " --standard=2023 --category=required"
             << " --output=\"" << htmlOut.string() << "\""
             << " --json=\"" << jsonOut.string() << "\""
             << " --sarif=\"" << sarifOut.string() << "\"";
        int rc = runCheckerCommand(checkerExe, args.str());
        REQUIRE(rc == 1);

        std::string jsonText  = readFileText(jsonOut);
        std::string sarifText = readFileText(sarifOut);
        verifyBalancedJson(jsonText);
        verifyBalancedJson(sarifText);

        auto violations = parseJsonFindingsArray(jsonText, "violations");
        verifySuiteAnnotations("MISRA2023-Required", suiteDir, violations);

        REQUIRE(sarifText.find("\"version\": \"2.1.0\"") != std::string::npos);
        REQUIRE(sarifText.find("\"level\": \"warning\"") != std::string::npos);
    }

    // 3. Verify Deviation Governance (valid Required deviations, blank rationale rejection,
    //    Mandatory rule deviation rejection, SARIF suppressions, and --ignore-deviations).
    {
        fs::path devDir   = srcRoot / "tests" / "misra2023" / "Deviations";
        fs::path htmlOut  = tempDir / "dev.html";
        fs::path jsonOut  = tempDir / "dev.json";
        fs::path sarifOut = tempDir / "dev.sarif";

        std::ostringstream args;
        args << "\"" << devDir.string() << "\""
             << " --standard=2023"
             << " --output=\"" << htmlOut.string() << "\""
             << " --json=\"" << jsonOut.string() << "\""
             << " --sarif=\"" << sarifOut.string() << "\"";
        int rc = runCheckerCommand(checkerExe, args.str());
        REQUIRE(rc == 1);

        std::string jsonText  = readFileText(jsonOut);
        std::string sarifText = readFileText(sarifOut);
        verifyBalancedJson(jsonText);
        verifyBalancedJson(sarifText);

        auto violations = parseJsonFindingsArray(jsonText, "violations");
        auto excluded   = parseJsonFindingsArray(jsonText, "excluded");

        // Expect 2 confirmed violations:
        //   - line 23: empty-rationale Required deviation (MISRA2023-8-2-5)
        //   - line 28: rejected Mandatory deviation (MISRA2023-6-8-2)
        // Expect 2 excluded findings:
        //   - line 13: valid same-line Required deviation (MISRA2023-8-2-5)
        //   - line 18: valid preceding-line Required deviation (MISRA2023-8-2-3)
        REQUIRE(violations.size() == 2);
        REQUIRE(excluded.size() == 2);

        bool foundEmptyRationaleConfirmed = false;
        bool foundMandatoryConfirmed = false;
        for (const auto& v : violations) {
            if (v.line == 23 && v.ruleId == "MISRA2023-8-2-5") foundEmptyRationaleConfirmed = true;
            if (v.line == 28 && v.ruleId == "MISRA2023-6-8-2") foundMandatoryConfirmed = true;
        }
        REQUIRE(foundEmptyRationaleConfirmed);
        REQUIRE(foundMandatoryConfirmed);

        bool foundSameLineExcluded = false;
        bool foundPrevLineExcluded = false;
        for (const auto& ex : excluded) {
            if (ex.line == 13 && ex.ruleId == "MISRA2023-8-2-5" &&
                ex.justification.find("Hardware register MMIO pointer cast") != std::string::npos) {
                foundSameLineExcluded = true;
            }
            if (ex.line == 18 && ex.ruleId == "MISRA2023-8-2-3" &&
                ex.justification.find("Legacy C driver API") != std::string::npos) {
                foundPrevLineExcluded = true;
            }
        }
        REQUIRE(foundSameLineExcluded);
        REQUIRE(foundPrevLineExcluded);

        // SARIF must contain suppressions for the deviated findings.
        REQUIRE(sarifText.find("\"suppressions\"") != std::string::npos);
        REQUIRE(sarifText.find("\"kind\": \"inSource\"") != std::string::npos);
        REQUIRE(sarifText.find("Hardware register MMIO pointer cast") != std::string::npos);

        // Re-run with --ignore-deviations: all 4 findings must be confirmed, 0 excluded.
        fs::path jsonIgnoreOut = tempDir / "dev_ignore.json";
        std::ostringstream argsIgnore;
        argsIgnore << "\"" << devDir.string() << "\""
                   << " --standard=2023 --ignore-deviations"
                   << " --output=\"" << htmlOut.string() << "\""
                   << " --json=\"" << jsonIgnoreOut.string() << "\"";
        int rcIgnore = runCheckerCommand(checkerExe, argsIgnore.str());
        REQUIRE(rcIgnore == 1);

        std::string jsonIgnoreText = readFileText(jsonIgnoreOut);
        verifyBalancedJson(jsonIgnoreText);
        auto ignoreViolations = parseJsonFindingsArray(jsonIgnoreText, "violations");
        auto ignoreExcluded   = parseJsonFindingsArray(jsonIgnoreText, "excluded");
        REQUIRE(ignoreViolations.size() == 4);
        REQUIRE(ignoreExcluded.empty());

        std::cout << "  [PASS] MISRA2023-Deviations: governance, Mandatory rejection, SARIF suppressions, and --ignore-deviations verified.\n";
    }

    // 4. Verify Translation-Unit Health Gate fixtures (Clean TU vs Missing-Include Degraded TU).
    {
        fs::path hgDir    = srcRoot / "tests" / "HealthGate";
        fs::path htmlOut  = tempDir / "health_gate.html";
        fs::path jsonOut  = tempDir / "health_gate.json";
        fs::path sarifOut = tempDir / "health_gate.sarif";

        // (a) Combined directory scan: 1 clean TU + 1 missing-include degraded TU.
        std::ostringstream args;
        args << "\"" << hgDir.string() << "\""
             << " --standard=2023"
             << " --output=\"" << htmlOut.string() << "\""
             << " --json=\"" << jsonOut.string() << "\""
             << " --sarif=\"" << sarifOut.string() << "\"";
        int rc = runCheckerCommand(checkerExe, args.str());
        REQUIRE(rc == 1); // Confirmed violations from CleanTU_WithViolations.cpp.

        std::string htmlText  = readFileText(htmlOut);
        std::string jsonText  = readFileText(jsonOut);
        std::string sarifText = readFileText(sarifOut);
        verifyBalancedJson(jsonText);
        verifyBalancedJson(sarifText);

        auto violations = parseJsonFindingsArray(jsonText, "violations");
        auto excluded   = parseJsonFindingsArray(jsonText, "excluded");

        // CleanTU_WithViolations.cpp must report its 3 confirmed violations + 1 valid deviation;
        // MissingInclude_Degraded.cpp must report 0 confirmed and 0 excluded findings!
        REQUIRE(violations.size() == 3);
        REQUIRE(excluded.size() == 1);

        fs::path cleanPath    = hgDir / "CleanTU_WithViolations.cpp";
        fs::path degradedPath = hgDir / "MissingInclude_Degraded.cpp";
        std::string normDegraded = misra::ProjectFileFilter::normalisePath(
            misra::ProjectFileFilter::canonicalisePath(degradedPath.string()));
        verifySuiteAnnotations("HealthGate-Mixed", hgDir, violations, {normDegraded});

        for (const auto& ex : excluded) {
            REQUIRE(misra::ProjectFileFilter::normalisePath(ex.file) != normDegraded);
        }

        // JSON coverage & diagnostic details.
        REQUIRE(jsonText.find("\"analyzedFileCount\": 1") != std::string::npos);
        REQUIRE(jsonText.find("\"parseDegradedFileCount\": 1") != std::string::npos);
        REQUIRE(jsonText.find("\"notAnalyzedFileCount\": 1") != std::string::npos);
        REQUIRE(jsonText.find("\"analysisComplete\": false") != std::string::npos);
        REQUIRE(jsonText.find("\"coverageRatio\": \"1/2\"") != std::string::npos);
        REQUIRE(jsonText.find("nonexistent_external_sdk_header.h") != std::string::npos);

        // HTML must visibly show coverage and the NOT ANALYZED alert with the missing header reason.
        REQUIRE(htmlText.find("Coverage: <strong>1/2</strong>") != std::string::npos);
        REQUIRE(htmlText.find("NOT ANALYZED (1/2 file(s)):") != std::string::npos);
        REQUIRE(htmlText.find("nonexistent_external_sdk_header.h") != std::string::npos);

        // SARIF 2.1.0 must mark executionSuccessful=false and report MISRA-TU-PARSE-DEGRADED.
        REQUIRE(sarifText.find("\"executionSuccessful\": false") != std::string::npos);
        REQUIRE(sarifText.find("MISRA-TU-PARSE-DEGRADED") != std::string::npos);

        // (b) Standalone scan of the missing-include file alone: MUST NOT return exit code 0
        //     and MUST NEVER display as clean!
        fs::path soloHtml  = tempDir / "solo_degraded.html";
        fs::path soloJson  = tempDir / "solo_degraded.json";
        std::ostringstream soloArgs;
        soloArgs << "\"" << degradedPath.string() << "\""
                 << " --standard=2023"
                 << " --output=\"" << soloHtml.string() << "\""
                 << " --json=\"" << soloJson.string() << "\"";
        int soloRc = runCheckerCommand(checkerExe, soloArgs.str());
        REQUIRE(soloRc == 2); // Incomplete analysis exit code (never 0 = clean).

        std::string soloHtmlText = readFileText(soloHtml);
        std::string soloJsonText = readFileText(soloJson);
        verifyBalancedJson(soloJsonText);
        REQUIRE(soloJsonText.find("\"totalViolations\": 0") != std::string::npos);
        REQUIRE(soloJsonText.find("\"totalExcluded\": 0") != std::string::npos);
        REQUIRE(soloJsonText.find("\"coverageRatio\": \"0/1\"") != std::string::npos);
        REQUIRE(soloJsonText.find("\"analysisComplete\": false") != std::string::npos);
        REQUIRE(soloHtmlText.find("Confirmed Findings: No violations found.") == std::string::npos);
        REQUIRE(soloHtmlText.find("NOT CLEAN") != std::string::npos);
        REQUIRE(soloHtmlText.find("nonexistent_external_sdk_header.h") != std::string::npos);

        std::cout << "  [PASS] HealthGate: clean TU reports violations, missing-include TU gated (0 findings) and clearly reported as Not Analyzed.\n";
    }

    fs::remove_all(tempDir, ec);
    std::cout << "All MISRA verification harness checks passed.\n";
    return 0;
}
