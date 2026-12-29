#ifndef MISRA_VIOLATION_STORE_H
#define MISRA_VIOLATION_STORE_H

#include "ProjectFileFilter.h"
#include "RuleMetadata.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace misra {

/// A single MISRA violation found during analysis.
struct Violation {
    std::string file;       // Absolute path of the source file.
    uint32_t    line;       // 1-based line number.
    uint32_t    col;        // 1-based column number.
    std::string ruleId;     // e.g. "MISRA-0-1-1"
    std::string message;    // Human-readable description.
    std::string sourceLine; // The offending source line (trimmed).

    /// Ordering: file, then line, then column.
    bool operator<(const Violation& rhs) const;
};

/// A finding excluded by false-positive suppression rules, retained with its
/// MISRA rule ID and justification so all exclusions are auditable.
struct ExcludedViolation {
    Violation   violation;
    std::string justification;

    bool operator<(const ExcludedViolation& rhs) const {
        return violation < rhs.violation;
    }
};

/// Health classification for each translation unit processed by misra_checker.
enum class FileHealthStatus {
    Clean,            // Parsed cleanly (0 Clang errors); findings are valid.
    ParseDegraded,    // Clang reported >= 1 parse/semantic error; findings gated (not analyzed).
    FailedOrTimedOut  // Worker crashed (SEH/exception) or timed out (not analyzed).
};

/// Per-file analysis health classification and captured diagnostics.
struct FileHealthRecord {
    std::string              file;
    FileHealthStatus         status       = FileHealthStatus::Clean;
    std::string              reason;
    size_t                   errorCount   = 0;
    size_t                   warningCount = 0;
    std::vector<std::string> diagnostics;
};

/// Collects violations from all rules and all translation units,
/// then prints a sorted plain-text report to the console and writes an HTML
/// report to a .html file.
/// Thread-safe for concurrent per-file analysis and incremental crash-proof reporting.
class ViolationStore {
public:
    /// @param projectRoot  Root directory for the ProjectFileFilter.
    ///                     Pass "" to disable filtering.
    explicit ViolationStore(const std::string& projectRoot = "");

    // ── Recording ──────────────────────────────────────────────

    /// Add a violation. Duplicates (same file/line/rule) are collapsed.
    void addViolation(const Violation& v);

    /// Add an explicitly excluded finding with its auditable justification.
    void addExcludedViolation(const Violation& v, const std::string& justification);

    /// Register a rule ID so it appears in the summary even with 0 violations.
    void registerRule(const std::string& ruleId);

    /// Set the list of scanned files (shown at the top of the report).
    void setScannedFiles(const std::vector<std::string>& files);

    /// Record a file that failed, crashed, or timed out during analysis.
    void recordFileFailure(const std::string& file, const std::string& reason);

    /// Record a file that parsed cleanly with zero Clang errors.
    void recordCleanFile(const std::string& file, size_t warningCount = 0);

    /// Record a file whose Clang parse/semantic step produced one or more errors.
    /// Findings from parse-degraded files are gated and never reported as confirmed.
    void recordParseDegradedFile(const std::string& file,
                                 size_t errorCount,
                                 size_t warningCount,
                                 const std::vector<std::string>& diagnostics);

    /// Convert a FileHealthStatus enum value to its canonical string label.
    static std::string healthStatusToString(FileHealthStatus status);

    /// Set an optional tag for the report (e.g. timestamp, commit hash).
    void setReportTag(const std::string& tag);

    /// Set the default standard label used when no rules of that standard are registered yet.
    void setDefaultStandard(MisraStandard std) { defaultStandard_ = std; }

    /// Enable or disable honoring inline `// MISRA-DEVIATION[<rule>]: <rationale>` comments.
    /// Mandatory rules are never suppressed regardless of this setting.
    void setHonorDeviations(bool honor) { honorDeviations_ = honor; }

    /// Returns false if `ruleId` is a Mandatory rule (which cannot be deviated under MISRA).
    static bool isDeviationAllowed(const std::string& ruleId);

    /// Check the offending line (and immediately preceding line) of `file` for a valid
    /// `MISRA-DEVIATION[<rule-id>]: <rationale>` comment matching `ruleId`.
    /// Returns true and writes the rationale to `outRationale` only when allowed and non-empty.
    static bool findInlineDeviation(const std::string& file,
                                    uint32_t line,
                                    const std::string& ruleId,
                                    std::string* outRationale = nullptr);

    /// Add user-specified file/wildcard/directory exclusion patterns to the filter.
    void addExcludePattern(const std::string& pattern) { filter_.addExcludePattern(pattern); }
    void addExcludePatterns(const std::vector<std::string>& patterns) {
        filter_.addExcludePatterns(patterns);
    }

    /// Returns true if `ruleId` has been registered in this store.
    bool isRuleRegistered(const std::string& ruleId) const;

    // ── Precedence & Output ────────────────────────────────────

    /// Resolve false-positive exclusions and reporting conflicts when multiple
    /// violations flag the same source line, enforcing MISRA rule group
    /// precedence and the Rule 0-1-x over Rule 6-6-5 exception.
    void applyPrecedence();

    /// Evaluate whether `v` matches a false-positive exclusion rule (Qt signal
    /// emission under 0-1-6 / 0-1-3, Q_OBJECT member variable verified as used
    /// in .cpp files under 0-1-3, or '!' on non-bool Qt expressions under 5-3-1).
    bool isFalsePositiveViolation(const Violation& v,
                                  std::string* outJustification = nullptr) const;

    /// Returns the precedence rank (0 = Mandatory, 1..11 = Required, 12 = Advisory/default).
    static int getRulePrecedenceRank(const std::string& ruleId);

    /// Returns true if `lhs` takes reporting precedence over `rhs` on the same line.
    static bool hasHigherPrecedence(const Violation& lhs, const Violation& rhs);

    /// Atomically write a crash-proof snapshot report of all violations
    /// collected so far (with precedence applied on a snapshot copy) to `outputPath`.
    void writeSnapshotReport(const std::string& outputPath) const;

    /// Apply precedence, sort violations, print plain text to console, and write
    /// HTML report to `outputPath`.
    /// Returns the total number of confirmed violations.
    size_t finalize(const std::string& outputPath = "misra_output.html");

    /// Escape special HTML characters (&, <, >, ") so text renders safely in HTML.
    static std::string escapeHtml(const std::string& text);

    /// Escape special JSON characters (", \, control chars) for JSON/SARIF output.
    static std::string escapeJson(const std::string& text);

    /// Render finalized findings as a machine-readable JSON string.
    std::string renderJsonReport() const;

    /// Render finalized findings as an OASIS SARIF 2.1.0 JSON string.
    std::string renderSarifReport() const;

    /// Write the structured JSON report atomically to `outputPath`.
    bool writeJsonReport(const std::string& outputPath) const;

    /// Write the OASIS SARIF 2.1.0 report atomically to `outputPath`.
    bool writeSarifReport(const std::string& outputPath) const;

    /// Resolve a rule ID (e.g. "MISRA-0-1-1") to its canonical rule definition
    /// sourced from misra_definitions.txt, falling back to `ruleId` if unknown.
    static std::string getRuleDefinition(const std::string& ruleId);

    /// Normalize a rule ID for parenthesized summary display (e.g. "MISRA-0-1-1" -> "MISRA 0-1-1").
    static std::string normalizeRuleId(const std::string& ruleId);

    // ── Accessors ──────────────────────────────────────────────

    const std::vector<Violation>& getViolations() const { return violations_; }
    const std::vector<ExcludedViolation>& getExcludedViolations() const {
        return excludedViolations_;
    }
    const std::vector<std::string>& getScannedFiles() const { return scannedFiles_; }
    const std::vector<std::pair<std::string, std::string>>& getFailedFiles() const {
        return failedFiles_;
    }
    std::vector<FileHealthRecord> getFileHealthRecords() const;
    std::vector<FileHealthRecord> getParseDegradedFiles() const;
    size_t getAnalyzedFileCount() const;
    size_t getNotAnalyzedFileCount() const;
    const ProjectFileFilter& getFilter() const { return filter_; }
    const std::string& getProjectRoot() const { return rawProjectRoot_; }

private:
    /// Partition false positives into `excluded` and apply precedence on `vec`.
    void evaluateExclusionsAndPrecedence(
        std::vector<Violation>& vec,
        std::vector<ExcludedViolation>& excluded) const;

    /// Apply precedence and sort on a vector of violations in place.
    static void resolvePrecedenceOnVector(std::vector<Violation>& vec);

    /// Print the plain-text report body for `violations` and `excluded` to the given stream.
    void printReportFor(std::ostream& os,
                        const std::vector<Violation>& violations,
                        const std::vector<ExcludedViolation>& excluded) const;

    /// Wrap the plain-text report body in a complete HTML document for file output.
    void printHtmlReportFor(std::ostream& os,
                            const std::string& plainTextReport,
                            const std::vector<Violation>& violations,
                            const std::vector<ExcludedViolation>& excluded) const;

    /// Resolve the display directory name used in the HTML report header.
    std::string resolveDirectoryName(
        const std::vector<Violation>& violations,
        const std::vector<ExcludedViolation>& excluded) const;

    /// Write formatted report content atomically to `outputPath`.
    static bool writeFileAtomically(const std::string& outputPath,
                                    const std::string& content);

    struct CoverageSummary {
        size_t                        totalFiles       = 0;
        size_t                        analyzedFiles    = 0;
        size_t                        degradedFiles    = 0;
        size_t                        failedFiles      = 0;
        size_t                        notAnalyzedFiles = 0;
        std::vector<FileHealthRecord> allRecords;
        std::vector<FileHealthRecord> notAnalyzedRecords;
        std::vector<FileHealthRecord> degradedRecords;
        std::vector<FileHealthRecord> failedRecords;
    };

    /// Compute consistent coverage and health breakdown (caller must hold `mutex_`).
    CoverageSummary computeCoverageLocked() const;

    mutable std::mutex                               mutex_;
    std::string                                      rawProjectRoot_;
    ProjectFileFilter                                filter_;
    std::vector<Violation>                           violations_;
    std::vector<ExcludedViolation>                   excludedViolations_;
    std::set<std::string>                            registeredRules_;
    std::vector<std::string>                         scannedFiles_;
    std::vector<std::pair<std::string, std::string>> failedFiles_;
    std::map<std::string, FileHealthRecord>          fileHealthByNormPath_;
    std::string                                      reportTag_;
    MisraStandard                                    defaultStandard_ = MisraStandard::Cpp2008;
    bool                                             honorDeviations_ = true;
};

} // namespace misra

#endif // MISRA_VIOLATION_STORE_H
