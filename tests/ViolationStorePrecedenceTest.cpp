#include "GlobalSymbolDatabase.h"
#include "ViolationStore.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::cerr << "Assertion failed at " << __FILE__ << ":" << __LINE__ \
                      << ": " << #cond << "\n";                                \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

using misra::Violation;
using misra::ViolationStore;

namespace {

Violation makeViolation(const std::string& file,
                        uint32_t line,
                        uint32_t col,
                        const std::string& ruleId,
                        const std::string& message = "test violation",
                        const std::string& sourceLine = "int x = 0;") {
    Violation v;
    v.file = file;
    v.line = line;
    v.col = col;
    v.ruleId = ruleId;
    v.message = message;
    v.sourceLine = sourceLine;
    return v;
}

/// 1. Test full precedence chain across all 11 rule groups:
///    15 > 18 > 5 > 3 > 16 > 7 > 9 > 11 > 2 > 6 > 0
void testRuleGroupPrecedenceOrder() {
    const std::vector<std::string> orderedRules = {
        "MISRA-15-3-5",
        "MISRA-18-4-1",
        "MISRA-5-2-4",
        "MISRA-3-2-2",
        "MISRA-16-0-1",
        "MISRA-7-1-1",
        "MISRA-9-3-1",
        "MISRA-11-0-1",
        "MISRA-2-10-1",
        "MISRA-6-2-1",
        "MISRA-0-1-6",
    };

    for (size_t i = 0; i < orderedRules.size(); ++i) {
        REQUIRE(ViolationStore::getRulePrecedenceRank(orderedRules[i]) ==
                static_cast<int>(i + 1));
    }
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-99-9-9") == 12);

    for (size_t i = 0; i + 1 < orderedRules.size(); ++i) {
        REQUIRE(ViolationStore::getRulePrecedenceRank(orderedRules[i]) <
                ViolationStore::getRulePrecedenceRank(orderedRules[i + 1]));
    }

    // Verify pairwise conflicts between every pair of rule groups (excluding 0-1-x vs 6-6-5).
    for (size_t higher = 0; higher < orderedRules.size(); ++higher) {
        for (size_t lower = higher + 1; lower < orderedRules.size(); ++lower) {
            ViolationStore store("");
            // Add lower-priority violation first (even at an earlier column) and
            // higher-priority violation second to verify precedence overrides order/column.
            store.addViolation(makeViolation("test.cpp", 10, 2, orderedRules[lower]));
            store.addViolation(makeViolation("test.cpp", 10, 15, orderedRules[higher]));

            // Before applyPrecedence(), both violations are stored.
            REQUIRE(store.getViolations().size() == 2);

            store.applyPrecedence();

            REQUIRE(store.getViolations().size() == 1);
            REQUIRE(store.getViolations()[0].ruleId == orderedRules[higher]);
        }
    }
}

/// 2. Test conflicts with 3+ violations on the same source line.
void testMultipleViolationsSameLine() {
    ViolationStore store("");
    store.addViolation(makeViolation("multi.cpp", 25, 1, "MISRA-0-1-9"));
    store.addViolation(makeViolation("multi.cpp", 25, 4, "MISRA-6-2-1"));
    store.addViolation(makeViolation("multi.cpp", 25, 8, "MISRA-2-10-2"));
    store.addViolation(makeViolation("multi.cpp", 25, 12, "MISRA-7-1-1"));
    store.addViolation(makeViolation("multi.cpp", 25, 16, "MISRA-3-1-1"));

    REQUIRE(store.getViolations().size() == 5);
    store.applyPrecedence();

    // Rule 3 has the highest precedence among {0, 6, 2, 7, 3}.
    REQUIRE(store.getViolations().size() == 1);
    REQUIRE(store.getViolations()[0].ruleId == "MISRA-3-1-1");
    REQUIRE(store.getViolations()[0].line == 25);
}

/// 3. Test the specific Rule 0-1-x exception over Rule 6-6-5.
void testRule01xExceptionOverRule665() {
    const std::vector<std::string> rule01xIds = {
        "MISRA-0-1-1",
        "MISRA-0-1-3",
        "MISRA-0-1-6",
        "MISRA-0-1-7",
        "MISRA-0-1-8",
        "MISRA-0-1-9",
    };

    for (const auto& r01x : rule01xIds) {
        ViolationStore store("");
        store.addViolation(makeViolation("except.cpp", 42, 5, "MISRA-6-6-5"));
        store.addViolation(makeViolation("except.cpp", 42, 10, r01x));

        store.applyPrecedence();

        // Rule 0-1-x must take precedence over Rule 6-6-5.
        REQUIRE(store.getViolations().size() == 1);
        REQUIRE(store.getViolations()[0].ruleId == r01x);
    }

    // Other Rule 6 rules (e.g. 6-2-1, 6-4-5, 6-5-1) still take precedence over Rule 0-1-x.
    {
        ViolationStore store("");
        store.addViolation(makeViolation("except.cpp", 50, 2, "MISRA-0-1-1"));
        store.addViolation(makeViolation("except.cpp", 50, 8, "MISRA-6-4-5"));

        store.applyPrecedence();

        REQUIRE(store.getViolations().size() == 1);
        REQUIRE(store.getViolations()[0].ruleId == "MISRA-6-4-5");
    }

    // Three-way conflict: Rule 0-1-1 + Rule 6-6-5 + Rule 5-2-4 -> Rule 5-2-4 wins.
    {
        ViolationStore store("");
        store.addViolation(makeViolation("except.cpp", 60, 2, "MISRA-6-6-5"));
        store.addViolation(makeViolation("except.cpp", 60, 4, "MISRA-0-1-1"));
        store.addViolation(makeViolation("except.cpp", 60, 12, "MISRA-5-2-4"));

        store.applyPrecedence();

        REQUIRE(store.getViolations().size() == 1);
        REQUIRE(store.getViolations()[0].ruleId == "MISRA-5-2-4");
    }
}

/// 4. Test that lines with only a single violation remain unaffected.
void testSingleViolationLinesUnaffected() {
    ViolationStore store("");
    store.addViolation(makeViolation("single.cpp", 10, 2, "MISRA-0-1-1"));
    store.addViolation(makeViolation("single.cpp", 20, 4, "MISRA-6-6-5"));
    store.addViolation(makeViolation("single.cpp", 30, 6, "MISRA-5-2-4"));
    store.addViolation(makeViolation("other.cpp", 10, 2, "MISRA-15-3-5"));

    store.applyPrecedence();

    REQUIRE(store.getViolations().size() == 4);
    REQUIRE(store.getViolations()[0].file == "other.cpp");
    REQUIRE(store.getViolations()[0].line == 10);
    REQUIRE(store.getViolations()[0].ruleId == "MISRA-15-3-5");

    REQUIRE(store.getViolations()[1].file == "single.cpp");
    REQUIRE(store.getViolations()[1].line == 10);
    REQUIRE(store.getViolations()[1].ruleId == "MISRA-0-1-1");

    REQUIRE(store.getViolations()[2].line == 20);
    REQUIRE(store.getViolations()[2].ruleId == "MISRA-6-6-5");

    REQUIRE(store.getViolations()[3].line == 30);
    REQUIRE(store.getViolations()[3].ruleId == "MISRA-5-2-4");
}

/// 5. Regression check on HTML report generation and default report file preservation.
void testReportFormatPreserved() {
    // Capture existing misra_output.html content if present to ensure it is untouched.
    std::string originalContent;
    {
        std::ifstream ifs("misra_output.html", std::ios::binary);
        if (ifs.is_open()) {
            std::ostringstream ss;
            ss << ifs.rdbuf();
            originalContent = ss.str();
        }
    }

    const std::string tempReportPath = "temp_precedence_test_report.html";
    {
        ViolationStore store("C:\\repo\\my_project");
        store.registerRule("MISRA-0-1-6");
        store.registerRule("MISRA-5-2-4");
        store.setScannedFiles({"C:\\repo\\my_project\\sample.cpp"});
        store.setReportTag("2026-10-27 00:00:00");

        // Same line flagged by both MISRA-0-1-6 and MISRA-5-2-4.
        store.addViolation(makeViolation("C:\\repo\\my_project\\sample.cpp", 52, 2, "MISRA-0-1-6",
                                         "Unused init", "Base* obj2 = (Base*)(&obj);"));
        store.addViolation(makeViolation("C:\\repo\\my_project\\sample.cpp", 52, 15, "MISRA-5-2-4",
                                         "C-style cast", "Base* obj2 = (Base*)(&obj);"));

        size_t total = store.finalize(tempReportPath);
        REQUIRE(total == 1);

        std::ifstream reportIn(tempReportPath);
        REQUIRE(reportIn.is_open());
        std::ostringstream ss;
        ss << reportIn.rdbuf();
        std::string reportText = ss.str();
        reportIn.close();
        std::remove(tempReportPath.c_str());

        REQUIRE(reportText.find("<!DOCTYPE html>") != std::string::npos);
        REQUIRE(reportText.find("<meta charset=\"UTF-8\">") != std::string::npos);
        REQUIRE(reportText.find("<h1>Static Analysis for my_project</h1>") != std::string::npos);
        REQUIRE(reportText.find("<p>Total: 1 violations, 0 excluded findings</p>") != std::string::npos);
        REQUIRE(reportText.find("<pre>") != std::string::npos);
        REQUIRE(reportText.find("</pre>") != std::string::npos);
        REQUIRE(reportText.find("[1] MISRA C++ 2008 (MISRA2008)") != std::string::npos);
        REQUIRE(reportText.find("[0] Unused Assignments (MISRA 0-1-6)") != std::string::npos);
        REQUIRE(reportText.find("[1] C-Style and Functional Notation Casts (MISRA 5-2-4)") != std::string::npos);
        REQUIRE(reportText.find("Violations (1):") != std::string::npos);
        REQUIRE(reportText.find("C:\\repo\\my_project\\sample.cpp\n52: C-style cast [MISRA-5-2-4]") != std::string::npos);
        // Source snippet lines and column numbers MUST be removed:
        REQUIRE(reportText.find("Base* obj2") == std::string::npos);
        REQUIRE(reportText.find(":52:15") == std::string::npos);
        REQUIRE(reportText.find("Total: 1 violation") != std::string::npos);
    }

    // Verify misra_output.html was not modified.
    if (!originalContent.empty()) {
        std::ifstream ifs("misra_output.html", std::ios::binary);
        REQUIRE(ifs.is_open());
        std::ostringstream ss;
        ss << ifs.rdbuf();
        REQUIRE(ss.str() == originalContent);
    }
}

/// 6. Test canonicalisation of duplicate #include path spellings and collapsing
///    noisy included headers to one entry per line:file automatically.
void testDuplicatePathSpellingsAndHeaderCanonicalisation() {
    ViolationStore store("C:\\repo");

    // Same physical header arrived via multiple #include path spellings across TUs:
    store.addViolation(makeViolation("C:\\repo\\src\\modA\\..\\..\\include\\generated_hdr.h",
                                     100, 8, "MISRA-0-1-3", "Unused field"));
    store.addViolation(makeViolation("C:/repo/src/modB/sub/../../../include/generated_hdr.h",
                                     100, 8, "MISRA-0-1-3", "Unused field"));
    store.addViolation(makeViolation("c:\\repo\\include\\./generated_hdr.h",
                                     100, 12, "MISRA-0-1-3", "Unused field"));
    // Another per-TU rule (MISRA-2-10-1) firing on the exact same line in the header
    // under yet another path spelling:
    store.addViolation(makeViolation("C:\\repo\\src\\..\\include\\generated_hdr.h",
                                     100, 4, "MISRA-2-10-1", "Typographically ambiguous"));

    // Before applyPrecedence(), all MISRA-0-1-3 duplicates on line 100 collapsed
    // into 1 entry and MISRA-2-10-1 is 1 entry -> 2 entries total.
    REQUIRE(store.getViolations().size() == 2);

    store.applyPrecedence();

    // After applyPrecedence(), collapsed to a single entry for (file, line),
    // with Rule 2-10-1 winning over Rule 0-1-3 and canonical path preserved.
    REQUIRE(store.getViolations().size() == 1);
    REQUIRE(store.getViolations()[0].file == "C:\\repo\\include\\generated_hdr.h");
    REQUIRE(store.getViolations()[0].line == 100);
    REQUIRE(store.getViolations()[0].ruleId == "MISRA-2-10-1");
}

/// 7. Test that project-owned .cpp, .c, .h files under project root are
///    kept while .cxx, .hpp, Qt, MSVC, Windows SDK, compiler builtin, and
///    third-party dependency paths are filtered out.
void testSourceLocationAndExternalDirectoryFiltering() {
    ViolationStore store("C:\\repo");
    const auto& filter = store.getFilter();

    // Project-owned implementation and .h header files MUST be included:
    REQUIRE(filter.isProjectFile("C:\\repo\\src\\main.cpp"));
    REQUIRE(filter.isProjectFile("C:\\repo\\src\\driver.c"));
    REQUIRE(filter.isProjectFile("C:\\repo\\include\\config.h"));

    // .cxx and .hpp files MUST always be excluded (case-insensitively):
    REQUIRE(!filter.isProjectFile("C:\\repo\\include\\model.hpp"));
    REQUIRE(!filter.isProjectFile("C:\\repo\\include\\MODEL.HPP"));
    REQUIRE(!filter.isProjectFile("C:\\repo\\src\\legacy.cxx"));
    REQUIRE(!filter.isProjectFile("C:\\repo\\src\\LEGACY.CXX"));
    REQUIRE(misra::ProjectFileFilter::isExcludedExtension("foo.cxx"));
    REQUIRE(misra::ProjectFileFilter::isExcludedExtension("bar.hpp"));
    REQUIRE(!misra::ProjectFileFilter::isExcludedExtension("main.cpp"));
    REQUIRE(!misra::ProjectFileFilter::isExcludedExtension("config.h"));

    // Qt installation directories, MSVC toolchain, Windows SDK, compiler builtins,
    // and third-party dependencies (even inside C:\repo) MUST be skipped:
    REQUIRE(!filter.isProjectFile("C:\\Qt\\6.5.0\\msvc2019_64\\include\\QtCore\\qobject.h"));
    REQUIRE(!filter.isProjectFile("C:\\repo\\Qt\\include\\QtWidgets\\QWidget.h"));
    REQUIRE(!filter.isProjectFile("C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Tools\\MSVC\\14.44\\include\\vector"));
    REQUIRE(!filter.isProjectFile("C:\\Program Files (x86)\\Windows Kits\\10\\Include\\10.0.22621.0\\um\\Windows.h"));
    REQUIRE(!filter.isProjectFile("<built-in>"));
    REQUIRE(!filter.isProjectFile("C:\\Program Files\\llvm\\lib\\clang\\18\\include\\stdint.h"));
    REQUIRE(!filter.isProjectFile("C:\\repo\\third_party\\nlohmann\\json.hpp"));
    REQUIRE(!filter.isProjectFile("C:\\repo\\external\\fmt\\format.h"));
    REQUIRE(!filter.isProjectFile("C:\\repo\\vendor\\sdk\\api.h"));
    REQUIRE(!filter.isProjectFile("C:\\repo\\vcpkg_installed\\x64-windows\\include\\zlib.h"));
}

/// 8. Test crash-proof incremental snapshot HTML report generation and failure logging.
void testIncrementalSnapshotAndFailureReporting() {
    ViolationStore store("C:\\repo\\snapshot_proj");
    store.setReportTag("2026-11-03 12:00:00");
    store.setScannedFiles({"C:\\repo\\snapshot_proj\\alpha.cpp", "C:\\repo\\snapshot_proj\\beta.cpp"});
    store.registerRule("MISRA-5-2-4");
    store.registerRule("MISRA-0-1-6");

    const std::string snapshotPath = "temp_snapshot_test_report.html";

    // Write initial empty snapshot before any file completes.
    store.writeSnapshotReport(snapshotPath);
    {
        std::ifstream ifs(snapshotPath);
        REQUIRE(ifs.is_open());
        std::ostringstream ss;
        ss << ifs.rdbuf();
        std::string initHtml = ss.str();
        REQUIRE(initHtml.find("<!DOCTYPE html>") != std::string::npos);
        REQUIRE(initHtml.find("<meta charset=\"UTF-8\">") != std::string::npos);
        REQUIRE(initHtml.find("<h1>Static Analysis for snapshot_proj</h1>") != std::string::npos);
        REQUIRE(initHtml.find("<p>Total: 0 violations, 0 excluded findings</p>") != std::string::npos);
        REQUIRE(initHtml.find("Scanned files (2):\n  C:\\repo\\snapshot_proj\\alpha.cpp\n  C:\\repo\\snapshot_proj\\beta.cpp\n\n") != std::string::npos);
        REQUIRE(initHtml.find("No violations found.") != std::string::npos);
    }

    // Add conflicting violations on line 10 and record a timeout failure on beta.cpp.
    store.addViolation(makeViolation("C:\\repo\\snapshot_proj\\alpha.cpp", 10, 5, "MISRA-0-1-6", "Unused value"));
    store.addViolation(makeViolation("C:\\repo\\snapshot_proj\\alpha.cpp", 10, 9, "MISRA-5-2-4", "C-style cast"));
    store.recordFileFailure("C:\\repo\\snapshot_proj\\beta.cpp", "Timed out after 60s");

    // Write incremental snapshot and verify precedence was applied on the snapshot
    // while live violations in the store are still preserved for subsequent TUs.
    store.writeSnapshotReport(snapshotPath);
    REQUIRE(store.getViolations().size() == 2);
    REQUIRE(store.getFailedFiles().size() == 1);

    {
        std::ifstream ifs(snapshotPath);
        REQUIRE(ifs.is_open());
        std::ostringstream ss;
        ss << ifs.rdbuf();
        std::string content = ss.str();
        REQUIRE(content.find("<!DOCTYPE html>") != std::string::npos);
        REQUIRE(content.find("<p>Total: 1 violations, 0 excluded findings</p>") != std::string::npos);
        size_t failedPos = content.find("Failed / Timed-out files (1):");
        size_t summaryPos = content.find("[1] MISRA C++ 2008 (MISRA2008)");
        size_t rule016Pos = content.find("[0] Unused Assignments (MISRA 0-1-6)");
        size_t rule524Pos = content.find("[1] C-Style and Functional Notation Casts (MISRA 5-2-4)");
        size_t confirmedPos = content.find("Confirmed Findings — Violations (1):");
        REQUIRE(failedPos != std::string::npos);
        REQUIRE(summaryPos != std::string::npos);
        REQUIRE(rule016Pos != std::string::npos);
        REQUIRE(rule524Pos != std::string::npos);
        REQUIRE(confirmedPos != std::string::npos);
        // Summary section MUST appear after Failed / Timed-out files and before Confirmed Findings:
        REQUIRE(failedPos < summaryPos);
        REQUIRE(summaryPos < rule016Pos);
        REQUIRE(rule524Pos < confirmedPos);
        REQUIRE(content.find("Timed out after 60s") != std::string::npos);
        REQUIRE(content.find("[MISRA-5-2-4]") != std::string::npos);
    }

    std::remove(snapshotPath.c_str());
}

/// 9. Test Qt false-positive exclusions (emit signalName under 0-1-6 / 0-1-3,
///    Q_OBJECT member variables verified in .cpp files under 0-1-3, and '!' on
///    non-bool Qt expressions under 5-3-1), preservation of real findings
///    (7-1-1, 6-6-5, 7-3-1, 2-10-1, 0-1-7), and two-section auditable report.
void testQtFalsePositiveExclusionsAndAuditableReport() {
    namespace fs = std::filesystem;
    fs::path tempDir = fs::temp_directory_path() / "misra_qt_fp_unit_test";
    std::error_code ec;
    fs::remove_all(tempDir, ec);
    fs::create_directories(tempDir, ec);

    fs::path headerPath = tempDir / "Controller.h";
    fs::path cppPath    = tempDir / "Controller.cpp";
    fs::path reportPath = tempDir / "qt_audit_report.html";

    {
        std::ofstream hOut(headerPath);
        hOut << "#pragma once\n"
             << "class QObject {};\n"
             << "class QString { public: bool isEmpty() const; };\n"
             << "class Controller : public QObject {\n"
             << "    Q_OBJECT\n"
             << "signals:\n"
             << "    void statusChanged(const QString& s);\n"
             << "    void countUpdated(int c);\n"
             << "public slots:\n"
             << "    void onAction(const QString& text);\n"
             << "private:\n"
             << "    int m_usedInSlot;\n"
             << "    int m_trulyUnused;\n"
             << "};\n";
    }
    {
        std::ofstream cppOut(cppPath);
        cppOut << "#include \"Controller.h\"\n"
               << "int globalCounter = 0;\n"
               << "bool saveState(const QString& p);\n"
               << "Controller::Controller() : m_usedInSlot(0), m_trulyUnused(0) {}\n"
               << "void Controller::onAction(const QString& text) {\n"
               << "    m_usedInSlot++;\n"
               << "    if (!text.isEmpty()) {\n"
               << "        emit statusChanged(text);\n"
               << "        return;\n"
               << "    }\n"
               << "    int step = m_usedInSlot;\n"
               << "    emit countUpdated(step);\n"
               << "    saveState(text);\n"
               << "    return;\n"
               << "}\n";
    }

    ViolationStore store(tempDir.string());
    store.setScannedFiles({cppPath.string()});
    store.registerRule("MISRA-0-1-3");
    store.registerRule("MISRA-0-1-6");
    store.registerRule("MISRA-0-1-7");
    store.registerRule("MISRA-2-10-1");
    store.registerRule("MISRA-5-3-1");
    store.registerRule("MISRA-6-6-5");
    store.registerRule("MISRA-7-1-1");
    store.registerRule("MISRA-7-3-1");

    // 1. False positives to be excluded:
    // (a) Qt signal emission under MISRA-0-1-3 and MISRA-0-1-6:
    store.addViolation(makeViolation(
        cppPath.string(), 8, 14, "MISRA-0-1-3",
        "Variable 'statusChanged' is declared or defined but never used.",
        "emit statusChanged(text);"));
    store.addViolation(makeViolation(
        cppPath.string(), 12, 10, "MISRA-0-1-6",
        "Variable 'countUpdated' is initialized with a value that is never subsequently used.",
        "emit countUpdated(step);"));

    // (b) Q_OBJECT member variable used inside slot in Controller.cpp (MISRA-0-1-3):
    store.addViolation(makeViolation(
        headerPath.string(), 12, 9, "MISRA-0-1-3",
        "Member variable 'm_usedInSlot' is declared but never read or written.",
        "int m_usedInSlot;"));

    // (c) '!' on non-bool Qt expression (MISRA-5-3-1) on the SAME line as a real 7-1-1 finding:
    store.addViolation(makeViolation(
        cppPath.string(), 7, 9, "MISRA-5-3-1",
        "Operand of logical '!' operator does not have type bool [MISRA-5-3-1]",
        "if (!text.isEmpty()) {"));
    store.addViolation(makeViolation(
        cppPath.string(), 7, 5, "MISRA-7-1-1",
        "Variable 'localFlag' is not modified and shall be const qualified [MISRA-7-1-1]",
        "if (!text.isEmpty()) {"));

    // 2. Real findings that MUST still be reported:
    // - Genuinely unused Q_OBJECT member variable (only in ctor init list, never read/written in .cpp):
    store.addViolation(makeViolation(
        headerPath.string(), 13, 9, "MISRA-0-1-3",
        "Member variable 'm_trulyUnused' is declared but never read or written.",
        "int m_trulyUnused;"));
    // - MISRA-7-3-1, MISRA-6-6-5, MISRA-2-10-1, MISRA-0-1-7:
    store.addViolation(makeViolation(
        cppPath.string(), 2, 5, "MISRA-7-3-1",
        "Variable 'globalCounter' is declared in the global namespace [MISRA-7-3-1]",
        "int globalCounter = 0;"));
    store.addViolation(makeViolation(
        cppPath.string(), 9, 9, "MISRA-6-6-5",
        "Function 'onAction' has multiple return statements [MISRA-6-6-5]",
        "return;"));
    store.addViolation(makeViolation(
        cppPath.string(), 11, 9, "MISRA-2-10-1",
        "Identifier 'dataO1' is typographically ambiguous with 'data0l' [MISRA-2-10-1]",
        "int dataO1 = 1;"));
    store.addViolation(makeViolation(
        cppPath.string(), 13, 5, "MISRA-0-1-7",
        "Return value of non-void function call is ignored.",
        "saveState(text);"));

    size_t confirmedCount = store.finalize(reportPath.string());
    // 6 confirmed findings: m_trulyUnused (0-1-3), globalCounter (7-3-1),
    // localFlag (7-1-1 on line 7 after 5-3-1 was excluded!), onAction (6-6-5),
    // dataO1 (2-10-1), saveState (0-1-7).
    REQUIRE(confirmedCount == 6);
    REQUIRE(store.getExcludedViolations().size() == 4);

    std::ifstream ifs(reportPath);
    REQUIRE(ifs.is_open());
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string reportText = ss.str();
    ifs.close();

    // Verify HTML structure, header, summary line, and file-grouped two-section report body:
    REQUIRE(reportText.find("<!DOCTYPE html>") != std::string::npos);
    REQUIRE(reportText.find("<meta charset=\"UTF-8\">") != std::string::npos);
    REQUIRE(reportText.find("<h1>Static Analysis for misra_qt_fp_unit_test</h1>") != std::string::npos);
    REQUIRE(reportText.find("<p>Total: 6 violations, 4 excluded findings</p>") != std::string::npos);
    REQUIRE(reportText.find("Confirmed Findings — Violations (6):") != std::string::npos);
    REQUIRE(reportText.find("Excluded Findings (4):") != std::string::npos);
    // Exclusion Justification prefix and source snippet lines must be removed:
    REQUIRE(reportText.find("Exclusion Justification") == std::string::npos);
    REQUIRE(reportText.find("Excluded under ") == std::string::npos);
    REQUIRE(reportText.find("    | ") == std::string::npos);
    // Verify file-grouped Confirmed Findings format (<line>: <message> [<rule-id>]):
    REQUIRE(reportText.find("2: Variable 'globalCounter' is declared in the global namespace [MISRA-7-3-1]") != std::string::npos);
    REQUIRE(reportText.find("7: Variable 'localFlag' is not modified and shall be const qualified [MISRA-7-1-1]") != std::string::npos);
    REQUIRE(reportText.find("9: Function 'onAction' has multiple return statements [MISRA-6-6-5]") != std::string::npos);
    REQUIRE(reportText.find("11: Identifier 'dataO1' is typographically ambiguous with 'data0l' [MISRA-2-10-1]") != std::string::npos);
    REQUIRE(reportText.find("13: Return value of non-void function call is ignored. [MISRA-0-1-7]") != std::string::npos);
    REQUIRE(reportText.find("13: Member variable 'm_trulyUnused' is declared but never read or written. [MISRA-0-1-3]") != std::string::npos);
    // Verify file-grouped Excluded Findings format (<line>: <finding description> <justification summary> [<rule-id>]):
    REQUIRE(reportText.find("7: Operand of logical '!' operator does not have type bool Operand of logical '!' on Qt idiom (isEmpty(...)) is guaranteed by the Qt API to convert to bool. [MISRA-5-3-1]") != std::string::npos);
    REQUIRE(reportText.find("8: Variable 'statusChanged' is declared or defined but never used. Qt signal emission — 'emit statusChanged(...)' is a Qt macro that triggers a signal, not a variable use. [MISRA-0-1-3]") != std::string::npos);
    REQUIRE(reportText.find("12: Variable 'countUpdated' is initialized with a value that is never subsequently used. Qt signal emission — 'emit countUpdated(...)' is a Qt macro that triggers a signal, not a variable use. [MISRA-0-1-6]") != std::string::npos);
    REQUIRE(reportText.find("12: Member variable 'm_usedInSlot' is declared but never read or written. Member variable 'm_usedInSlot' of Q_OBJECT derived class was verified to be used in Controller.cpp:6 (inside a slot, method, or QObject macro). [MISRA-0-1-3]") != std::string::npos);

    fs::remove_all(tempDir, ec);
}

/// 10. Test HTML report structure, special character escaping, console plain-text
///     output preservation, and browser-valid document structure.
void testHtmlReportStructureAndEscaping() {
    namespace fs = std::filesystem;
    fs::path tempDir = fs::temp_directory_path() / "FlightControlSystem";
    std::error_code ec;
    fs::remove_all(tempDir, ec);
    fs::create_directories(tempDir, ec);

    fs::path srcFile = tempDir / "nav.cpp";
    fs::path htmlOut = tempDir / "misra_output.html";

    ViolationStore store(tempDir.string());
    store.setReportTag("2026-11-30 19:00:00");
    store.setScannedFiles({srcFile.string()});
    store.registerRule("MISRA-5-0-4");
    store.registerRule("MISRA-7-3-1");

    // Violation containing '<', '>', '&', and '"' in both message and source line.
    store.addViolation(makeViolation(
        srcFile.string(), 42, 8, "MISRA-5-0-4",
        "Implicit conversion in template<T> & expression \"a < b && c > d\"",
        "if (vec<int>.size() < limit && (flags & 0x01) > 0) { log(\"warn\"); }"));

    // Excluded finding containing special characters.
    store.addExcludedViolation(
        makeViolation(srcFile.string(), 50, 9, "MISRA-5-3-1",
                      "Operand of logical '!' operator does not have type bool [MISRA-5-3-1]",
                      "if (!str.isEmpty() && count > 0) {"),
        "Excluded under MISRA-5-3-1: Qt idiom <QString::isEmpty()> & \"bool\" conversion.");

    // Capture console stdout during finalize() to verify console output stays plain text.
    std::ostringstream capturedCout;
    std::streambuf* oldCoutBuf = std::cout.rdbuf(capturedCout.rdbuf());
    size_t total = store.finalize(htmlOut.string());
    std::cout.rdbuf(oldCoutBuf);

    REQUIRE(total == 1);
    std::string consoleText = capturedCout.str();

    // Console output MUST remain plain text (not HTML) and include full output filepath.
    REQUIRE(consoleText.find("<!DOCTYPE html>") == std::string::npos);
    REQUIRE(consoleText.find("<pre>") == std::string::npos);
    REQUIRE(consoleText.find("42: Implicit conversion in template<T> & expression \"a < b && c > d\" [MISRA-5-0-4]") != std::string::npos);
    REQUIRE(consoleText.find("50: Operand of logical '!' operator does not have type bool Qt idiom <QString::isEmpty()> & \"bool\" conversion. [MISRA-5-3-1]") != std::string::npos);
    REQUIRE(consoleText.find("Exclusion Justification") == std::string::npos);
    REQUIRE(consoleText.find("    | ") == std::string::npos);
    std::string expectedFullPath = misra::ProjectFileFilter::canonicalisePath(htmlOut.string());
    REQUIRE(consoleText.find("Report written to: " + expectedFullPath) != std::string::npos);

    // Read generated HTML file.
    std::ifstream ifs(htmlOut);
    REQUIRE(ifs.is_open());
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string html = ss.str();
    ifs.close();

    // 1. Valid HTML document structure for browser rendering:
    REQUIRE(html.find("<!DOCTYPE html>") == 0);
    REQUIRE(html.find("<html lang=\"en\">") != std::string::npos);
    REQUIRE(html.find("<meta charset=\"UTF-8\">") != std::string::npos);
    REQUIRE(html.find("<title>Static Analysis for FlightControlSystem</title>") != std::string::npos);
    REQUIRE(html.find("</html>") != std::string::npos);

    // 2. Top-level header and summary line immediately below it:
    size_t h1Pos = html.find("<h1>Static Analysis for FlightControlSystem</h1>");
    size_t totalPos = html.find("<p>Total: 1 violations, 1 excluded findings</p>");
    size_t preStart = html.find("<pre>");
    size_t preEnd = html.find("</pre>");
    REQUIRE(h1Pos != std::string::npos);
    REQUIRE(totalPos != std::string::npos);
    REQUIRE(preStart != std::string::npos);
    REQUIRE(preEnd != std::string::npos);
    REQUIRE(h1Pos < totalPos);
    REQUIRE(totalPos < preStart);
    REQUIRE(preStart < preEnd);

    // 3. Special characters inside <pre> are properly escaped:
    std::string preBody = html.substr(preStart + 5, preEnd - (preStart + 5));
    REQUIRE(preBody.find("42: Implicit conversion in template&lt;T&gt; &amp; expression &quot;a &lt; b &amp;&amp; c &gt; d&quot; [MISRA-5-0-4]") != std::string::npos);
    REQUIRE(preBody.find("50: Operand of logical '!' operator does not have type bool Qt idiom &lt;QString::isEmpty()&gt; &amp; &quot;bool&quot; conversion. [MISRA-5-3-1]") != std::string::npos);
    // Ensure no raw unescaped '<' or '>' exists inside the <pre> content.
    REQUIRE(preBody.find('<') == std::string::npos);
    REQUIRE(preBody.find('>') == std::string::npos);

    // 4. Legacy report formatting and new summary section placement/format inside <pre>:
    REQUIRE(preBody.find("================================================================") != std::string::npos);
    REQUIRE(preBody.find("  MISRA C++:2008 Static Analysis Report") != std::string::npos);
    size_t scannedPos = preBody.find("Scanned files (1):");
    size_t summaryHdrPos = preBody.find("[1] MISRA C++ 2008 (MISRA2008)");
    size_t rule504SummaryPos = preBody.find("[1] Implicit Integral Conversions Changing Signedness (MISRA 5-0-4)");
    size_t rule731SummaryPos = preBody.find("[0] Global Namespace Declarations (MISRA 7-3-1)");
    size_t confirmedHdrPos = preBody.find("Confirmed Findings — Violations (1):");
    size_t excludedHdrPos = preBody.find("Excluded Findings (1):");
    size_t excludedSummaryPos = preBody.find("Excluded summary by rule:");
    REQUIRE(scannedPos != std::string::npos);
    REQUIRE(summaryHdrPos != std::string::npos);
    REQUIRE(rule504SummaryPos != std::string::npos);
    REQUIRE(rule731SummaryPos != std::string::npos);
    REQUIRE(confirmedHdrPos != std::string::npos);
    REQUIRE(excludedHdrPos != std::string::npos);
    REQUIRE(excludedSummaryPos != std::string::npos);
    REQUIRE(scannedPos < summaryHdrPos);
    REQUIRE(summaryHdrPos < rule504SummaryPos);
    REQUIRE(rule731SummaryPos < confirmedHdrPos);
    REQUIRE(confirmedHdrPos < excludedHdrPos);
    REQUIRE(excludedHdrPos < excludedSummaryPos);
    REQUIRE(preBody.find("  Total: 1 violation (1 excluded finding)") != std::string::npos);

    // 5. Verify unknown rule ID fallback in summary section and static lookup table:
    REQUIRE(ViolationStore::getRuleDefinition("MISRA-0-1-1") == "Unreachable Code");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA-16-2-1") ==
            "`#define` and `#ifndef` Directives Used Only for Include Guards");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA-99-9-9") == "MISRA-99-9-9");
    REQUIRE(ViolationStore::getRuleDefinition("CUSTOM-RULE-42") == "CUSTOM-RULE-42");

    {
        ViolationStore unknownStore(tempDir.string());
        unknownStore.registerRule("MISRA-99-9-9");
        unknownStore.addViolation(makeViolation(
            srcFile.string(), 10, 1, "CUSTOM-RULE-42", "Custom finding", "int c = 0;"));
        fs::path unknownOut = tempDir / "unknown_rule_report.html";
        std::ostringstream dummyCout;
        std::streambuf* prevBuf = std::cout.rdbuf(dummyCout.rdbuf());
        unknownStore.finalize(unknownOut.string());
        std::cout.rdbuf(prevBuf);

        std::string unknownReport = dummyCout.str();
        REQUIRE(unknownReport.find("[1] MISRA C++ 2008 (MISRA2008)") != std::string::npos);
        REQUIRE(unknownReport.find("[0] MISRA-99-9-9 (MISRA 99-9-9)") != std::string::npos);
        REQUIRE(unknownReport.find("[1] CUSTOM-RULE-42 (CUSTOM-RULE-42)") != std::string::npos);
    }

    fs::remove_all(tempDir, ec);
}

/// 11. Test file-grouped Confirmed Findings and Excluded Findings presentation:
///     - Paths differing only by slash direction or case belong to the same group
///     - File path header is printed once per group
///     - Rule identifier appears exactly once per finding line
///     - Column numbers, source snippets, and Exclusion Justification prefixes are omitted
void testFileGroupedFindingsPresentation() {
    ViolationStore store("C:\\repo");
    store.registerRule("MISRA-7-3-1");
    store.registerRule("MISRA-6-6-5");
    store.registerRule("MISRA-0-1-3");
    store.registerRule("MISRA-5-3-1");

    // Add confirmed findings with path variations (slash direction and case) for the same file,
    // and messages with and without embedded [MISRA-...] tags:
    store.addViolation(makeViolation(
        "C:\\repo\\src\\Engine.cpp", 10, 4, "MISRA-7-3-1",
        "Function 'noEffect' is declared in global namespace [MISRA-7-3-1]",
        "void noEffect();"));
    store.addViolation(makeViolation(
        "c:/repo/src/engine.cpp", 25, 9, "MISRA-6-6-5",
        "Function 'run' has multiple return statements [MISRA-6-6-5]",
        "return;"));
    store.addViolation(makeViolation(
        "C:\\repo\\include\\Engine.h", 14, 5, "MISRA-0-1-3",
        "Member variable 'm_unused' is declared but never read or written.",
        "int m_unused;"));

    // Add excluded findings with path variations for the same file:
    store.addExcludedViolation(
        makeViolation("C:\\repo\\include\\Engine.h", 28, 5, "MISRA-0-1-3",
                      "Member variable 'm_active' is declared but never read or written",
                      "int m_active;"),
        "Excluded under MISRA-0-1-3: Member variable 'm_active' of Q_OBJECT derived class was verified to be used in Engine.cpp:40.");
    store.addExcludedViolation(
        makeViolation("c:/repo/include/engine.h", 35, 9, "MISRA-5-3-1",
                      "Operand of logical '!' operator does not have type bool [MISRA-5-3-1]",
                      "if (!name.isEmpty())"),
        "-> Exclusion Justification [MISRA-5-3-1]: Excluded under MISRA-5-3-1: Qt API method converts to bool.");
    store.addExcludedViolation(
        makeViolation("C:\\repo\\src\\Engine.cpp", 42, 9, "MISRA-0-1-6",
                      "Variable 'done' is initialized with a value that is never subsequently used.",
                      "emit done(1);"),
        "Excluded under MISRA-0-1-6: Qt signal emission — 'emit done(...)' is a Qt macro.");

    std::ostringstream capturedCout;
    std::streambuf* oldBuf = std::cout.rdbuf(capturedCout.rdbuf());
    const std::string tempPath = "temp_grouped_findings_test.html";
    size_t total = store.finalize(tempPath);
    std::cout.rdbuf(oldBuf);
    std::remove(tempPath.c_str());

    REQUIRE(total == 3);
    std::string report = capturedCout.str();

    // Extract Confirmed Findings section and Excluded Findings section.
    size_t confirmedStart = report.find("Confirmed Findings — Violations (3):");
    size_t excludedStart  = report.find("Excluded Findings (3):");
    size_t excludedSumPos = report.find("Excluded summary by rule:");
    REQUIRE(confirmedStart != std::string::npos);
    REQUIRE(excludedStart != std::string::npos);
    REQUIRE(excludedSumPos != std::string::npos);

    std::string confirmedSec = report.substr(confirmedStart, excludedStart - confirmedStart);
    std::string excludedSec  = report.substr(excludedStart, excludedSumPos - excludedStart);

    // 1. In Confirmed Findings, Engine.h and Engine.cpp must appear only ONCE each as group headers,
    //    separated by a blank line:
    size_t firstEngineCpp = confirmedSec.find("C:\\repo\\src\\Engine.cpp\n");
    REQUIRE(firstEngineCpp != std::string::npos);
    REQUIRE(confirmedSec.find("C:\\repo\\src\\Engine.cpp\n", firstEngineCpp + 1) == std::string::npos);
    REQUIRE(confirmedSec.find(
        "C:\\repo\\include\\Engine.h\n"
        "14: Member variable 'm_unused' is declared but never read or written. [MISRA-0-1-3]\n"
        "\n"
        "C:\\repo\\src\\Engine.cpp\n"
        "10: Function 'noEffect' is declared in global namespace [MISRA-7-3-1]\n"
        "25: Function 'run' has multiple return statements [MISRA-6-6-5]\n") != std::string::npos);

    // 2. Verify [MISRA-7-3-1] appears exactly once in Confirmed Findings:
    size_t first731 = confirmedSec.find("[MISRA-7-3-1]");
    REQUIRE(first731 != std::string::npos);
    REQUIRE(confirmedSec.find("[MISRA-7-3-1]", first731 + 1) == std::string::npos);

    // 3. In Excluded Findings, Engine.h and Engine.cpp must appear only ONCE each as group headers,
    //    separated by a blank line:
    size_t firstEngineH = excludedSec.find("C:\\repo\\include\\Engine.h\n");
    REQUIRE(firstEngineH != std::string::npos);
    REQUIRE(excludedSec.find("C:\\repo\\include\\Engine.h\n", firstEngineH + 1) == std::string::npos);
    REQUIRE(excludedSec.find(
        "C:\\repo\\include\\Engine.h\n"
        "28: Member variable 'm_active' is declared but never read or written Member variable 'm_active' of Q_OBJECT derived class was verified to be used in Engine.cpp:40. [MISRA-0-1-3]\n"
        "35: Operand of logical '!' operator does not have type bool Qt API method converts to bool. [MISRA-5-3-1]\n"
        "\n"
        "C:\\repo\\src\\Engine.cpp\n"
        "42: Variable 'done' is initialized with a value that is never subsequently used. Qt signal emission — 'emit done(...)' is a Qt macro. [MISRA-0-1-6]\n") != std::string::npos);

    // 4. Verify [MISRA-5-3-1] appears exactly once in Excluded Findings:
    size_t first531 = excludedSec.find("[MISRA-5-3-1]");
    REQUIRE(first531 != std::string::npos);
    REQUIRE(excludedSec.find("[MISRA-5-3-1]", first531 + 1) == std::string::npos);
}

/// 12. Test MISRA-0-1-10 rule definition, precedence, and cross-TU GlobalSymbolDatabase
///     unused-function evaluation.
void testRule0110GlobalEvaluationAndMetadata() {
    REQUIRE(ViolationStore::getRuleDefinition("MISRA-0-1-10") == "Unused Defined Functions");
    REQUIRE(ViolationStore::normalizeRuleId("MISRA-0-1-10") == "MISRA 0-1-10");
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-0-1-10") == 11);

    // Verify Rule 0-1-x over Rule 6-6-5 exception also applies to MISRA-0-1-10.
    {
        ViolationStore store("");
        store.addViolation(makeViolation("r0110.cpp", 10, 1, "MISRA-6-6-5"));
        store.addViolation(makeViolation("r0110.cpp", 10, 1, "MISRA-0-1-10"));
        store.applyPrecedence();
        REQUIRE(store.getViolations().size() == 1);
        REQUIRE(store.getViolations()[0].ruleId == "MISRA-0-1-10");
    }

    // Cross-TU project with main(): called function and overload must NOT be flagged,
    // while uncalled external function and uncalled overload MUST be flagged.
    {
        ViolationStore store("C:\\proj");
        misra::GlobalSymbolDatabase db;
        db.markHasMain();

        misra::GlobalSymbolDatabase::FunctionDefRecord usedDef;
        usedDef.signatureKey = "compute(int)";
        usedDef.displayName  = "compute";
        usedDef.file         = "C:\\proj\\math.cpp";
        usedDef.line         = 5;
        usedDef.col          = 5;
        db.addFunctionDefinition(usedDef);

        misra::GlobalSymbolDatabase::FunctionDefRecord unusedOverload;
        unusedOverload.signatureKey = "compute(double)";
        unusedOverload.displayName  = "compute";
        unusedOverload.file         = "C:\\proj\\math.cpp";
        unusedOverload.line         = 10;
        unusedOverload.col          = 8;
        db.addFunctionDefinition(unusedOverload);

        misra::GlobalSymbolDatabase::FunctionDefRecord unusedFn;
        unusedFn.signatureKey = "helper()";
        unusedFn.displayName  = "helper";
        unusedFn.file         = "C:\\proj\\util.cpp";
        unusedFn.line         = 14;
        unusedFn.col          = 6;
        db.addFunctionDefinition(unusedFn);

        db.addFunctionReference("compute(int)");
        db.evaluateAll(store);
        store.applyPrecedence();

        REQUIRE(store.getViolations().size() == 2);
        REQUIRE(store.getViolations()[0].ruleId == "MISRA-0-1-10");
        REQUIRE(store.getViolations()[0].line == 10);
        REQUIRE(store.getViolations()[1].ruleId == "MISRA-0-1-10");
        REQUIRE(store.getViolations()[1].line == 14);
    }

    // Library project without main(): external-linkage functions must NOT be flagged.
    {
        ViolationStore store("C:\\lib");
        misra::GlobalSymbolDatabase db;
        misra::GlobalSymbolDatabase::FunctionDefRecord apiFn;
        apiFn.signatureKey = "exportedApi(int)";
        apiFn.displayName  = "exportedApi";
        apiFn.file         = "C:\\lib\\api.cpp";
        apiFn.line         = 3;
        apiFn.col          = 5;
        db.addFunctionDefinition(apiFn);

        db.evaluateAll(store);
        store.applyPrecedence();
        REQUIRE(store.getViolations().empty());
    }
}

/// 13. Test MISRA-18-4-1 metadata, normalization, and same-line precedence.
void testRule1841MetadataAndPrecedence() {
    REQUIRE(ViolationStore::getRuleDefinition("MISRA-18-4-1") ==
            "Dynamic Heap Memory Allocation Shall Not Be Used");
    REQUIRE(ViolationStore::normalizeRuleId("MISRA-18-4-1") == "MISRA 18-4-1");
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-15-3-5") <
            ViolationStore::getRulePrecedenceRank("MISRA-18-4-1"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-18-4-1") <
            ViolationStore::getRulePrecedenceRank("MISRA-5-2-4"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-18-4-1") <
            ViolationStore::getRulePrecedenceRank("MISRA-7-1-1"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-18-4-1") <
            ViolationStore::getRulePrecedenceRank("MISRA-2-10-2"));

    ViolationStore store("");
    store.addViolation(makeViolation("heap.cpp", 44, 8, "MISRA-7-1-1",
                                     "Variable 'ptr' is not modified [MISRA-7-1-1]"));
    store.addViolation(makeViolation("heap.cpp", 44, 14, "MISRA-18-4-1",
                                     "Dynamic heap memory allocation using 'new' operator is prohibited [MISRA-18-4-1]"));
    store.applyPrecedence();
    REQUIRE(store.getViolations().size() == 1);
    REQUIRE(store.getViolations()[0].ruleId == "MISRA-18-4-1");
}

/// 14. Test MISRA-11-0-1 metadata, normalization, and same-line precedence.
void testRule1101MetadataAndPrecedence() {
    REQUIRE(ViolationStore::getRuleDefinition("MISRA-11-0-1") ==
            "Member Data in Non-POD Class Types Shall Be Private");
    REQUIRE(ViolationStore::normalizeRuleId("MISRA-11-0-1") == "MISRA 11-0-1");
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-9-3-1") <
            ViolationStore::getRulePrecedenceRank("MISRA-11-0-1"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-11-0-1") <
            ViolationStore::getRulePrecedenceRank("MISRA-2-10-1"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA-11-0-1") <
            ViolationStore::getRulePrecedenceRank("MISRA-0-1-3"));

    ViolationStore store("");
    store.addViolation(makeViolation("nonpod.cpp", 31, 7, "MISRA-0-1-3",
                                     "Member variable 'x' is declared but never read or written."));
    store.addViolation(makeViolation("nonpod.cpp", 31, 7, "MISRA-11-0-1",
                                     "Public data member 'x' in non-POD class 'nonPOD' shall be private [MISRA-11-0-1]"));
    store.applyPrecedence();
    REQUIRE(store.getViolations().size() == 1);
    REQUIRE(store.getViolations()[0].ruleId == "MISRA-11-0-1");
}

/// 15. Test MISRA C++:2023 metadata, Mandatory > Required precedence,
///     multi-standard report rendering, and native ProjectFileFilter exclusions.
void testMisra2023MetadataPrecedenceAndNativeExclusions() {
    // 1. Canonical metadata and display normalization for the 5 Mandatory 2023 rules.
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-6-8-2") ==
            "No Returning Reference or Pointer to Local Automatic Variable");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-8-18-1") ==
            "No Copying Object or Subobject to Overlapping Object");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-11-6-2") ==
            "No Reading Value of Object Before Initialization");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-25-5-2") ==
            "Pointers from `localeconv`, `getenv`, `setlocale`, `strerror` Used Only as `const`");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-25-5-3") ==
            "No Using Non-Reentrant Standard Library Pointer After Subsequent Call");

    // Dotted and display forms canonicalize to the same internal rule ID.
    REQUIRE(misra::canonicalizeRuleId("MISRA2023-8.18.1") == "MISRA2023-8-18-1");
    REQUIRE(misra::canonicalizeRuleId("MISRA C++:2023 6-8-2") == "MISRA2023-6-8-2");
    REQUIRE(ViolationStore::normalizeRuleId("MISRA2023-8-18-1") == "MISRA C++:2023 8-18-1");

    // 2. Mandatory MISRA 2023 rules strictly outrank all Required rules (both 2008 and 2023).
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-8-18-1") == 0);
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-8-18-1") <
            ViolationStore::getRulePrecedenceRank("MISRA-15-3-5"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-6-8-2") <
            ViolationStore::getRulePrecedenceRank("MISRA-5-2-4"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-8-18-1") <
            ViolationStore::getRulePrecedenceRank("MISRA2023-18-3-2"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-8-2-2") <
            ViolationStore::getRulePrecedenceRank("MISRA2023-0-0-1"));
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-8-2-2") ==
            "C-Style and Functional Notation Casts Shall Not Be Used");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-9-4-2") ==
            "Appropriate Switch Statement Structure and Clause Termination");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-12-3-1") ==
            "The `union` Keyword Shall Not Be Used");

    {
        ViolationStore store("");
        store.addViolation(makeViolation("overlap.cpp", 15, 3, "MISRA-15-3-5", "2008 rule"));
        store.addViolation(makeViolation("overlap.cpp", 15, 3, "MISRA2023-8-18-1",
                                         "Overlapping copy [MISRA2023-8-18-1]"));
        store.applyPrecedence();
        REQUIRE(store.getViolations().size() == 1);
        REQUIRE(store.getViolations()[0].ruleId == "MISRA2023-8-18-1");
    }

    // 3. Standalone MISRA 2023 report rendering.
    {
        ViolationStore store("C:\\repo\\proj23");
        store.registerRule("MISRA2023-8-18-1");
        store.registerRule("MISRA2023-6-8-2");
        store.addViolation(makeViolation("C:\\repo\\proj23\\sample.cpp", 15, 3, "MISRA2023-8-18-1",
                                         "Union member copied to overlapping member [MISRA2023-8-18-1]"));

        std::ostringstream capturedCout;
        std::streambuf* oldBuf = std::cout.rdbuf(capturedCout.rdbuf());
        const std::string tempPath = "temp_misra2023_report.html";
        size_t total = store.finalize(tempPath);
        std::cout.rdbuf(oldBuf);
        std::remove(tempPath.c_str());

        REQUIRE(total == 1);
        std::string report = capturedCout.str();
        REQUIRE(report.find("MISRA C++:2023 Static Analysis Report") != std::string::npos);
        REQUIRE(report.find("[1] MISRA C++ 2023 (MISRA2023) [Mandatory: 1, Required: 0]") != std::string::npos);
        REQUIRE(report.find("[1] No Copying Object or Subobject to Overlapping Object (MISRA C++:2023 8-18-1) [Mandatory]") != std::string::npos);
        REQUIRE(report.find("15: Union member copied to overlapping member [MISRA2023-8-18-1]") != std::string::npos);
    }

    // 4. Native ProjectFileFilter --exclude patterns (exact file, wildcard, directory).
    {
        misra::ProjectFileFilter filter("C:\\repo");
        filter.addExcludePattern("test.h, mock_*.cpp; \\src\\legacy\\exclude");
        filter.addExcludePattern("*/generated/*");

        REQUIRE(filter.isProjectFile("C:\\repo\\src\\main.cpp"));
        REQUIRE(filter.isProjectFile("C:\\repo\\include\\engine.h"));
        REQUIRE(!filter.isProjectFile("C:\\repo\\include\\test.h"));
        REQUIRE(!filter.isProjectFile("C:\\repo\\tests\\mock_sensor.cpp"));
        REQUIRE(!filter.isProjectFile("C:\\repo\\src\\legacy\\exclude\\old.cpp"));
        REQUIRE(!filter.isProjectFile("C:\\repo\\src\\legacy\\exclude\\sub\\hdr.h"));
        REQUIRE(!filter.isProjectFile("C:\\repo\\src\\generated\\auto.cpp"));
    }
}

/// 16. Test MISRA C++:2023 Phase 5 metadata, chapter precedence, and
///     cross-TU MISRA2023-6-2-2 GlobalSymbolDatabase evaluation.
void testMisra2023Phase5RulesAndCrossTuEvaluation() {
    // 1. Metadata definitions for Phase 5 rules.
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-6-2-2") ==
            "All Declarations of a Variable or Function Shall Have the Same Type");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-6-7-2") ==
            "Global Variables Shall Not Be Used");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-7-11-1") ==
            "`nullptr` Shall Be the Only Form of the Null-Pointer-Constant");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-8-1-1") ==
            "Non-Transient Lambda Shall Not Implicitly Capture `this`");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-8-2-3") ==
            "A Cast Shall Not Remove `const` or `volatile` Qualification");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-8-2-5") ==
            "`reinterpret_cast` Shall Not Be Used");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-9-6-4") ==
            "A Function Declared `[[noreturn]]` Shall Not Return");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-13-3-1") ==
            "Appropriate Use of `virtual`, `override`, and `final` Specifiers");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-21-2-1") ==
            "The Library Functions `atof`, `atoi`, `atol` and `atoll` Shall Not Be Used");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-21-2-3") ==
            "The Library Function `system` Shall Not Be Used");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-28-6-1") ==
            "The Argument to `std::move` Shall Be a Non-`const` Lvalue");
    REQUIRE(ViolationStore::getRuleDefinition("MISRA2023-28-6-3") ==
            "An Object Shall Not Be Used While in a Potentially Moved-From State");

    // 2. Precedence: Mandatory (0) < Required 28/21 (2) < Required 8 (3) < Required 13 (7) < Required 0 (10).
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-6-8-2") <
            ViolationStore::getRulePrecedenceRank("MISRA2023-28-6-3"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-28-6-3") <
            ViolationStore::getRulePrecedenceRank("MISRA2023-8-2-5"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-8-2-5") <
            ViolationStore::getRulePrecedenceRank("MISRA2023-13-3-1"));
    REQUIRE(ViolationStore::getRulePrecedenceRank("MISRA2023-13-3-1") <
            ViolationStore::getRulePrecedenceRank("MISRA2023-0-0-1"));

    // 3. Cross-TU MISRA2023-6-2-2 evaluation: emits only when MISRA2023-6-2-2 is registered.
    {
        misra::GlobalSymbolDatabase db;
        misra::GlobalSymbolDatabase::DeclRecord a;
        a.qualifiedName = "var:sharedCalibrationLimit";
        a.file          = "C:\\proj23\\a.cpp";
        a.line          = 5;
        a.col           = 18;
        a.type          = "const int";
        db.addExternalDecl2023(a);

        misra::GlobalSymbolDatabase::DeclRecord b;
        b.qualifiedName = "var:sharedCalibrationLimit";
        b.file          = "C:\\proj23\\b.cpp";
        b.line          = 5;
        b.col           = 21;
        b.type          = "const double";
        db.addExternalDecl2023(b);

        misra::GlobalSymbolDatabase::DeclRecord ok1{"var:matchingVersion", "C:\\proj23\\a.cpp", 4, 18, false, "const int"};
        misra::GlobalSymbolDatabase::DeclRecord ok2{"var:matchingVersion", "C:\\proj23\\b.cpp", 4, 18, false, "const int"};
        db.addExternalDecl2023(ok1);
        db.addExternalDecl2023(ok2);

        // When MISRA2023-6-2-2 is NOT registered, nothing is emitted.
        ViolationStore storeUnreg("C:\\proj23");
        db.evaluateAll(storeUnreg);
        REQUIRE(storeUnreg.getViolations().empty());

        // When MISRA2023-6-2-2 IS registered, the conflicting declaration in b.cpp is flagged.
        ViolationStore storeReg("C:\\proj23");
        storeReg.registerRule("MISRA2023-6-2-2");
        db.evaluateAll(storeReg);
        storeReg.applyPrecedence();
        REQUIRE(storeReg.getViolations().size() == 1);
        REQUIRE(storeReg.getViolations()[0].ruleId == "MISRA2023-6-2-2");
        REQUIRE(storeReg.getViolations()[0].file == "C:\\proj23\\b.cpp");
        REQUIRE(storeReg.getViolations()[0].line == 5);
    }
}

/// 17. Test Phase 6 inline deviation governance, Mandatory rule non-deviability,
///     and JSON / SARIF 2.1.0 export rendering.
void testDeviationGovernanceAndJsonSarifExport() {
    namespace fs = std::filesystem;
    fs::path tempDir = fs::temp_directory_path() / "misra_phase6_unit_test";
    std::error_code ec;
    fs::remove_all(tempDir, ec);
    fs::create_directories(tempDir, ec);

    fs::path sampleCpp = tempDir / "dev_sample.cpp";
    {
        std::ofstream ofs(sampleCpp);
        ofs << "int* f(const int* cp) {\n"
            << "    int local = 1;\n"
            << "    return &local; // MISRA-DEVIATION[MISRA2023-6-8-2]: Cannot suppress mandatory\n"
            << "    // MISRA-DEVIATION[MISRA2023-8-2-3]: Verified safe by hardware spec\n"
            << "    return const_cast<int*>(cp);\n"
            << "}\n";
    }

    // Mandatory rule cannot be deviated; Required rule can.
    REQUIRE(!ViolationStore::isDeviationAllowed("MISRA2023-6-8-2"));
    REQUIRE(!ViolationStore::isDeviationAllowed("MISRA2023-8-18-1"));
    REQUIRE(ViolationStore::isDeviationAllowed("MISRA2023-8-2-3"));
    REQUIRE(ViolationStore::isDeviationAllowed("MISRA-5-2-4"));

    ViolationStore store(tempDir.string());
    store.registerRule("MISRA2023-6-8-2");
    store.registerRule("MISRA2023-8-2-3");
    store.setScannedFiles({sampleCpp.string()});
    store.setReportTag("2026-12-26 11:00:00");
    store.setDefaultStandard(misra::MisraStandard::Cpp2023);

    store.addViolation(makeViolation(
        sampleCpp.string(), 3, 12, "MISRA2023-6-8-2",
        "Function returns a pointer to local automatic variable 'local' [MISRA2023-6-8-2]"));
    store.addViolation(makeViolation(
        sampleCpp.string(), 5, 12, "MISRA2023-8-2-3",
        "Cast removes 'const' qualification [MISRA2023-8-2-3]"));

    std::string jsonStr  = store.renderJsonReport();
    std::string sarifStr = store.renderSarifReport();

    // Mandatory finding on line 3 MUST remain confirmed; Required finding on line 5 MUST be excluded.
    REQUIRE(jsonStr.find("\"totalViolations\": 1") != std::string::npos);
    REQUIRE(jsonStr.find("\"totalExcluded\": 1") != std::string::npos);
    REQUIRE(jsonStr.find("\"ruleId\": \"MISRA2023-6-8-2\"") != std::string::npos);
    REQUIRE(jsonStr.find("Verified safe by hardware spec") != std::string::npos);

    // SARIF 2.1.0 checks.
    REQUIRE(sarifStr.find("\"$schema\": \"https://json.schemastore.org/sarif-2.1.0.json\"") != std::string::npos);
    REQUIRE(sarifStr.find("\"version\": \"2.1.0\"") != std::string::npos);
    REQUIRE(sarifStr.find("\"level\": \"error\"") != std::string::npos);
    REQUIRE(sarifStr.find("\"level\": \"warning\"") != std::string::npos);
    REQUIRE(sarifStr.find("\"suppressions\"") != std::string::npos);
    REQUIRE(sarifStr.find("\"kind\": \"inSource\"") != std::string::npos);

    // Writing JSON and SARIF files to disk succeeds.
    fs::path jsonOut  = tempDir / "report.json";
    fs::path sarifOut = tempDir / "report.sarif";
    REQUIRE(store.writeJsonReport(jsonOut.string()));
    REQUIRE(store.writeSarifReport(sarifOut.string()));
    REQUIRE(fs::exists(jsonOut));
    REQUIRE(fs::exists(sarifOut));

    fs::remove_all(tempDir, ec);
}

/// 18. Test translation-unit health gate classification (Clean, ParseDegraded,
///     FailedOrTimedOut), gating of both confirmed and excluded findings,
///     coverage ratio, and distinct Not Analyzed reporting across text, HTML,
///     JSON, and SARIF.
void testTuHealthGateClassificationAndReporting() {
    namespace fs = std::filesystem;
    fs::path tempDir = fs::temp_directory_path() / "misra_tu_health_gate_unit_test";
    std::error_code ec;
    fs::remove_all(tempDir, ec);
    fs::create_directories(tempDir, ec);

    fs::path cleanFile    = tempDir / "clean.cpp";
    fs::path degradedFile = tempDir / "broken.cpp";
    fs::path failedFile   = tempDir / "timeout.cpp";
    fs::path htmlOut      = tempDir / "health_report.html";

    // Case A: Mixed scan — 1 clean file with findings, 1 parse-degraded file, 1 timed-out file.
    {
        ViolationStore store(tempDir.string());
        store.registerRule("MISRA2023-8-2-5");
        store.registerRule("MISRA2023-6-8-2");
        store.setDefaultStandard(misra::MisraStandard::Cpp2023);
        store.setScannedFiles({cleanFile.string(), degradedFile.string(), failedFile.string()});

        store.recordCleanFile(cleanFile.string(), 0);
        store.recordParseDegradedFile(
            degradedFile.string(),
            2,
            0,
            {"broken.cpp:4:10: error: 'missing.h' file not found",
             "broken.cpp:8:5: error: unknown type name 'MissingType'"});
        store.recordFileFailure(failedFile.string(), "Timed out after 60s");

        // Add findings for ALL three files (including an excluded finding on degradedFile).
        store.addViolation(makeViolation(cleanFile.string(), 10, 5, "MISRA2023-8-2-5",
                                         "Use of reinterpret_cast [MISRA2023-8-2-5]"));
        store.addViolation(makeViolation(cleanFile.string(), 10, 5, "MISRA2023-6-8-2",
                                         "Returning local pointer [MISRA2023-6-8-2]"));
        store.addViolation(makeViolation(degradedFile.string(), 12, 5, "MISRA2023-8-2-5",
                                         "Artifact from broken AST [MISRA2023-8-2-5]"));
        store.addExcludedViolation(
            makeViolation(degradedFile.string(), 14, 5, "MISRA2023-8-2-5",
                          "Excluded artifact from broken AST [MISRA2023-8-2-5]"),
            "Documented deviation (MISRA2023-8-2-5): Should be gated too");
        store.addViolation(makeViolation(failedFile.string(), 20, 5, "MISRA2023-8-2-5",
                                         "Partial finding before timeout [MISRA2023-8-2-5]"));

        REQUIRE(store.getAnalyzedFileCount() == 1);
        REQUIRE(store.getNotAnalyzedFileCount() == 2);
        REQUIRE(store.getParseDegradedFiles().size() == 1);
        REQUIRE(store.getFileHealthRecords().size() == 3);

        std::ostringstream capturedCout;
        std::streambuf* oldBuf = std::cout.rdbuf(capturedCout.rdbuf());
        size_t total = store.finalize(htmlOut.string());
        std::cout.rdbuf(oldBuf);

        // Only the clean file's finding survives (and Mandatory 6-8-2 beats Required 8-2-5 on line 10).
        REQUIRE(total == 1);
        REQUIRE(store.getViolations().size() == 1);
        REQUIRE(store.getViolations()[0].ruleId == "MISRA2023-6-8-2");
        REQUIRE(store.getExcludedViolations().empty());

        std::string plainText = capturedCout.str();
        REQUIRE(plainText.find("Analysis Coverage: 1/3 file(s) analyzed cleanly") != std::string::npos);
        REQUIRE(plainText.find("Not Analyzed — Failed / Parse-Degraded files (2):") != std::string::npos);
        REQUIRE(plainText.find("[PARSE-DEGRADED]") != std::string::npos);
        REQUIRE(plainText.find("'missing.h' file not found") != std::string::npos);
        REQUIRE(plainText.find("unknown type name 'MissingType'") != std::string::npos);
        REQUIRE(plainText.find("[FAILED / TIMED-OUT]") != std::string::npos);
        REQUIRE(plainText.find("Timed out after 60s") != std::string::npos);
        REQUIRE(plainText.find("Artifact from broken AST") == std::string::npos);

        // HTML must include the high-visibility NOT ANALYZED alert banner and coverage ratio.
        std::ifstream htmlIn(htmlOut);
        REQUIRE(htmlIn.is_open());
        std::ostringstream htmlSs;
        htmlSs << htmlIn.rdbuf();
        std::string html = htmlSs.str();
        REQUIRE(html.find("Coverage: <strong>1/3</strong>") != std::string::npos);
        REQUIRE(html.find("role=\"alert\"") != std::string::npos);
        REQUIRE(html.find("NOT ANALYZED (2/3 file(s)):") != std::string::npos);
        REQUIRE(html.find("&#39;missing.h&#39;") != std::string::npos ||
                html.find("'missing.h' file not found") != std::string::npos);

        // JSON must expose coverage, analysisComplete=false, parseDegradedFiles, and fileHealth.
        std::string jsonStr = store.renderJsonReport();
        REQUIRE(jsonStr.find("\"analyzedFileCount\": 1") != std::string::npos);
        REQUIRE(jsonStr.find("\"parseDegradedFileCount\": 1") != std::string::npos);
        REQUIRE(jsonStr.find("\"failedFileCount\": 1") != std::string::npos);
        REQUIRE(jsonStr.find("\"notAnalyzedFileCount\": 2") != std::string::npos);
        REQUIRE(jsonStr.find("\"analysisComplete\": false") != std::string::npos);
        REQUIRE(jsonStr.find("\"coverageRatio\": \"1/3\"") != std::string::npos);
        REQUIRE(jsonStr.find("\"parseDegradedFiles\": [") != std::string::npos);
        REQUIRE(jsonStr.find("\"status\": \"parse-degraded\"") != std::string::npos);
        REQUIRE(jsonStr.find("'missing.h' file not found") != std::string::npos);

        // SARIF 2.1.0 must mark executionSuccessful=false and include execution notifications.
        std::string sarifStr = store.renderSarifReport();
        REQUIRE(sarifStr.find("\"executionSuccessful\": false") != std::string::npos);
        REQUIRE(sarifStr.find("MISRA-TU-PARSE-DEGRADED") != std::string::npos);
        REQUIRE(sarifStr.find("MISRA-TU-FAILED") != std::string::npos);
    }

    // Case B: Only a parse-degraded file (0 confirmed violations) MUST NEVER read as clean!
    {
        ViolationStore store(tempDir.string());
        store.registerRule("MISRA2023-8-2-5");
        store.setDefaultStandard(misra::MisraStandard::Cpp2023);
        store.setScannedFiles({degradedFile.string()});
        store.recordParseDegradedFile(
            degradedFile.string(), 1, 0,
            {"broken.cpp:1:10: error: 'missing.h' file not found"});
        store.addViolation(makeViolation(degradedFile.string(), 5, 1, "MISRA2023-8-2-5",
                                         "Gated finding [MISRA2023-8-2-5]"));

        std::ostringstream capturedCout;
        std::streambuf* oldBuf = std::cout.rdbuf(capturedCout.rdbuf());
        size_t total = store.finalize(htmlOut.string());
        std::cout.rdbuf(oldBuf);

        REQUIRE(total == 0);
        std::string plainText = capturedCout.str();
        REQUIRE(plainText.find("Confirmed Findings: No violations found.") == std::string::npos);
        REQUIRE(plainText.find("INCOMPLETE") != std::string::npos);
        REQUIRE(plainText.find("NOT CLEAN") != std::string::npos);
        REQUIRE(plainText.find("Analysis Coverage: 0/1") != std::string::npos);
    }

    fs::remove_all(tempDir, ec);
}

} // namespace

int main() {
    testRuleGroupPrecedenceOrder();
    testMultipleViolationsSameLine();
    testRule01xExceptionOverRule665();
    testSingleViolationLinesUnaffected();
    testReportFormatPreserved();
    testDuplicatePathSpellingsAndHeaderCanonicalisation();
    testSourceLocationAndExternalDirectoryFiltering();
    testIncrementalSnapshotAndFailureReporting();
    testQtFalsePositiveExclusionsAndAuditableReport();
    testHtmlReportStructureAndEscaping();
    testFileGroupedFindingsPresentation();
    testRule0110GlobalEvaluationAndMetadata();
    testRule1841MetadataAndPrecedence();
    testRule1101MetadataAndPrecedence();
    testMisra2023MetadataPrecedenceAndNativeExclusions();
    testMisra2023Phase5RulesAndCrossTuEvaluation();
    testDeviationGovernanceAndJsonSarifExport();
    testTuHealthGateClassificationAndReporting();

    std::cout << "All ViolationStore precedence tests passed successfully.\n";
    return 0;
}
