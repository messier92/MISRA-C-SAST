/// ============================================================
/// misra_checker — MISRA C++:2008 Static Analysis Tool
/// ============================================================
///
/// Built on Clang LibTooling.  This is the CLI entry point that:
///   1. Parses command-line arguments (source files or directories).
///   2. Creates the shared ViolationStore and GlobalSymbolDatabase.
///   3. Instantiates all enabled Rule subclasses per isolated worker.
///   4. Processes translation units in parallel with per-file crash,
///      parse-error, and timeout isolation.
///   5. Incrementally writes a crash-proof report after each file and on
///      signals / abnormal termination.
///   6. Evaluates project-level rules from the GlobalSymbolDatabase.
///   7. Prints the final report to the console and to misra_output.html.
///

#include "GlobalSymbolDatabase.h"
#include "MisraChecker.h"
#include "Rule.h"
#include "RuleMetadata.h"
#include "RuleRegistry.h"
#include "ViolationStore.h"

#include "clang/Tooling/ArgumentsAdjusters.h"
#include "clang/Tooling/CommonOptionsParser.h"
#include "clang/Tooling/Tooling.h"

#include "llvm/Support/CommandLine.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <malloc.h>
#endif

namespace fs = std::filesystem;

// ── CLI options ────────────────────────────────────────────────

static llvm::cl::OptionCategory MisraCategory("MISRA Checker Options");

static llvm::cl::opt<std::string> ProjectRoot(
    "project-root",
    llvm::cl::desc("Root directory of the project (filters out non-project files)"),
    llvm::cl::value_desc("path"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<std::string> OutputFile(
    "output",
    llvm::cl::desc("Output report file path (default: misra_output.html)"),
    llvm::cl::value_desc("file"),
    llvm::cl::init("misra_output.html"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<unsigned> JobsOpt(
    "jobs",
    llvm::cl::desc("Number of parallel worker threads (0 = automatic)"),
    llvm::cl::value_desc("N"),
    llvm::cl::init(0),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<unsigned> TimeoutOpt(
    "timeout",
    llvm::cl::desc("Per-file analysis timeout in seconds (default: 60)"),
    llvm::cl::value_desc("seconds"),
    llvm::cl::init(60),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<std::string> StandardOpt(
    "standard",
    llvm::cl::desc("MISRA standard to run: 2008, 2023, or all (default: 2008)"),
    llvm::cl::value_desc("2008|2023|all"),
    llvm::cl::init("2008"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<std::string> CategoryOpt(
    "category",
    llvm::cl::desc("MISRA rule category filter: all, mandatory, required, advisory (default: all)"),
    llvm::cl::value_desc("category"),
    llvm::cl::init("all"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::list<std::string> EnableRulesOpt(
    "enable-rule",
    llvm::cl::desc("Enable only specific rule ID(s) (repeatable or comma-separated)"),
    llvm::cl::value_desc("rule-id"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::list<std::string> DisableRulesOpt(
    "disable-rule",
    llvm::cl::desc("Disable specific rule ID(s) (repeatable or comma-separated)"),
    llvm::cl::value_desc("rule-id"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<bool> ListRulesOpt(
    "list-rules",
    llvm::cl::desc("List implemented rules matching --standard/--category and exit"),
    llvm::cl::init(false),
    llvm::cl::cat(MisraCategory));

static llvm::cl::list<std::string> ExcludeOpt(
    "exclude",
    llvm::cl::desc("Exclude file, wildcard, or directory patterns (repeatable or comma/semicolon-separated)"),
    llvm::cl::value_desc("pattern"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::list<std::string> IncludeDirsOpt(
    "include-dir",
    llvm::cl::desc("Additional header include directory passed as -I<dir> (repeatable)"),
    llvm::cl::value_desc("dir"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<std::string> CxxStdOpt(
    "cxx-std",
    llvm::cl::desc("Default C++ language standard when no -std= flag is provided (default: c++17)"),
    llvm::cl::value_desc("std"),
    llvm::cl::init("c++17"),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<std::string> JsonOutputOpt(
    "json",
    llvm::cl::desc("Optional path to export a machine-readable JSON report"),
    llvm::cl::value_desc("file"),
    llvm::cl::init(""),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<std::string> SarifOutputOpt(
    "sarif",
    llvm::cl::desc("Optional path to export an OASIS SARIF 2.1.0 report"),
    llvm::cl::value_desc("file"),
    llvm::cl::init(""),
    llvm::cl::cat(MisraCategory));

static llvm::cl::opt<bool> IgnoreDeviationsOpt(
    "ignore-deviations",
    llvm::cl::desc("Ignore inline MISRA-DEVIATION comments and report all findings"),
    llvm::cl::init(false),
    llvm::cl::cat(MisraCategory));

// ── Crash-Proof Emergency Report State ─────────────────────────

namespace {

misra::ViolationStore* gEmergencyStore      = nullptr;
std::string            gEmergencyOutputPath;
std::mutex             gLogMutex;
std::mutex             gCompilationsMutex;

void flushEmergencyReport() {
    if (gEmergencyStore && !gEmergencyOutputPath.empty()) {
        gEmergencyStore->writeSnapshotReport(gEmergencyOutputPath);
    }
}

void signalHandler(int sig) {
    flushEmergencyReport();
    std::_Exit(128 + sig);
}

#ifdef _WIN32
BOOL WINAPI consoleCtrlHandler(DWORD ctrlType) {
    switch (ctrlType) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            flushEmergencyReport();
            return FALSE;
        default:
            return FALSE;
    }
}

LONG WINAPI unhandledExceptionFilter(EXCEPTION_POINTERS* ep) {
    if (ep && ep->ExceptionRecord &&
        ep->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW) {
        _resetstkoflw();
    }
    flushEmergencyReport();
    return EXCEPTION_EXECUTE_HANDLER;
}

/// Pure-C frame wrapper around ClangTool::run to catch hardware / SEH exceptions
/// (e.g., access violations or stack overflows) per translation unit without
/// terminating the scan.
int runToolWithSEH(clang::tooling::ClangTool* tool,
                   clang::tooling::FrontendActionFactory* factory,
                   unsigned long* outExceptionCode) {
    __try {
        return tool->run(factory);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        unsigned long code = GetExceptionCode();
        if (code == EXCEPTION_STACK_OVERFLOW) {
            _resetstkoflw();
        }
        if (outExceptionCode) {
            *outExceptionCode = code;
        }
        return -999;
    }
}
#endif

} // namespace

// ── Helpers ────────────────────────────────────────────────────

/// Build a human-readable timestamp for the report tag.
static std::string makeTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);
    char buf[64];
    struct tm tmBuf;
#ifdef _WIN32
    localtime_s(&tmBuf, &time);
#else
    localtime_r(&time, &tmBuf);
#endif
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmBuf);
    return buf;
}

static std::string trimEnvToken(const std::string& s) {
    size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

static std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

/// Read `misra_output_folder` from a `.env` file if present.
static std::string readMisraOutputFolderFromEnvFile(const fs::path& envPath) {
    std::error_code ec;
    if (!fs::exists(envPath, ec) || !fs::is_regular_file(envPath, ec)) {
        return "";
    }
    std::ifstream ifs(envPath);
    if (!ifs.is_open()) return "";

    std::string line;
    bool firstLine = true;
    while (std::getline(ifs, line)) {
        if (firstLine) {
            firstLine = false;
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }
        std::string trimmed = trimEnvToken(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;
        if (trimmed.rfind("export ", 0) == 0) {
            trimmed = trimEnvToken(trimmed.substr(7));
        }
        size_t eqPos = trimmed.find('=');
        if (eqPos == std::string::npos) continue;

        std::string key = toLowerAscii(trimEnvToken(trimmed.substr(0, eqPos)));
        if (key != "misra_output_folder") continue;

        std::string val = trimEnvToken(trimmed.substr(eqPos + 1));
        if (val.size() >= 2 &&
            ((val.front() == '"' && val.back() == '"') ||
             (val.front() == '\'' && val.back() == '\''))) {
            val = val.substr(1, val.size() - 2);
        }
        return trimEnvToken(val);
    }
    return "";
}

/// Resolve `misra_output_folder` by checking `.env` in the current working
/// directory, parent directories of the executable, and process environment.
static std::string resolveMisraOutputFolder(const char* argv0) {
    std::error_code ec;
    // 1. Check .env in current working directory.
    fs::path cwd = fs::current_path(ec);
    if (!ec) {
        std::string folder = readMisraOutputFolderFromEnvFile(cwd / ".env");
        if (!folder.empty()) return folder;
    }

    // 2. Check .env next to the executable or up to 4 ancestor directories.
    if (argv0 && argv0[0] != '\0') {
        fs::path exePath = fs::weakly_canonical(fs::path(argv0), ec);
        if (!ec) {
            fs::path dir = exePath.parent_path();
            for (int depth = 0; depth < 5 && !dir.empty(); ++depth) {
                std::string folder = readMisraOutputFolderFromEnvFile(dir / ".env");
                if (!folder.empty()) return folder;
                fs::path parent = dir.parent_path();
                if (parent == dir) break;
                dir = parent;
            }
        }
    }

    // 3. Fallback to process environment variables.
    if (const char* envVal = std::getenv("misra_output_folder")) {
        std::string folder = trimEnvToken(envVal);
        if (!folder.empty()) return folder;
    }
    if (const char* envVal = std::getenv("MISRA_OUTPUT_FOLDER")) {
        std::string folder = trimEnvToken(envVal);
        if (!folder.empty()) return folder;
    }
    return "";
}

/// Recursively collect all .cpp / .c / .cc translation units under `dir`,
/// skipping .cxx, .hpp, and external/third-party/toolchain directories.
static std::vector<std::string> discoverSources(const std::string& dir) {
    std::vector<std::string> files;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return files;
    for (auto it = fs::recursive_directory_iterator(
             dir, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        std::string pathStr = it->path().string();
        if (misra::ProjectFileFilter::isExcludedExternalOrThirdPartyPath(pathStr)) {
            continue;
        }
        std::string ext = toLowerAscii(it->path().extension().string());
        if (ext == ".cpp" || ext == ".c" || ext == ".cc") {
            files.push_back(std::move(pathStr));
        }
    }
    return files;
}

/// Split comma/semicolon-separated rule IDs and canonicalize each entry.
static void parseRuleIdList(const llvm::cl::list<std::string>& rawList,
                            std::set<std::string>& outSet) {
    for (const std::string& item : rawList) {
        size_t start = 0;
        while (start <= item.size()) {
            size_t sep = item.find_first_of(",;", start);
            std::string part = (sep == std::string::npos)
                ? item.substr(start)
                : item.substr(start, sep - start);
            part = trimEnvToken(part);
            if (!part.empty()) {
                outSet.insert(misra::canonicalizeRuleId(part));
            }
            if (sep == std::string::npos) break;
            start = sep + 1;
        }
    }
}

struct FileAnalysisResult {
    int                      toolReturnCode = 0;
    bool                     crashed        = false;
    std::string              errorReason;
    size_t                   errorCount     = 0;
    size_t                   warningCount   = 0;
    std::vector<std::string> errorDiagnostics;
};

/// Analyze a single translation unit in isolation with its own ClangTool and
/// Rule instances, catching both C++ exceptions and OS/hardware exceptions.
static FileAnalysisResult analyzeSingleFileIsolated(
    clang::tooling::CompilationDatabase& compilations,
    const std::string& file,
    const misra::RuleFilterOptions& ruleFilter,
    const std::string& defaultCxxStd,
    const std::vector<std::string>& includeDirs,
    misra::ViolationStore* store,
    misra::GlobalSymbolDatabase* db) {
    FileAnalysisResult res;
    try {
        std::vector<std::unique_ptr<misra::Rule>> localRules =
            misra::RuleRegistry::createEnabledRules(ruleFilter);

        std::unique_ptr<clang::tooling::ClangTool> tool;
        {
            std::lock_guard<std::mutex> lock(gCompilationsMutex);
            tool = std::make_unique<clang::tooling::ClangTool>(
                compilations, std::vector<std::string>{file});
        }

        tool->appendArgumentsAdjuster(
            [defaultCxxStd, includeDirs](
                const clang::tooling::CommandLineArguments& args,
                llvm::StringRef /*filename*/) {
                clang::tooling::CommandLineArguments adjusted;
                adjusted.reserve(args.size() + includeDirs.size() + 16);

                bool hasStdFlag = false;
                for (const auto& a : args) {
                    if (a.rfind("-std=", 0) == 0 || a.rfind("/std:", 0) == 0) {
                        hasStdFlag = true;
                        break;
                    }
                }

                // Preserve argv[0] (compiler executable) at position 0.
                if (!args.empty()) {
                    adjusted.push_back(args.front());
                }

                // Inject default C++ standard if none was explicitly provided.
                if (!hasStdFlag && !defaultCxxStd.empty()) {
                    adjusted.push_back("-std=" + defaultCxxStd);
                }

                adjusted.push_back("-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH");
                adjusted.push_back("-DQ_OBJECT=");
                adjusted.push_back("-DQ_GADGET=");
                adjusted.push_back("-DQ_INVOKABLE=");
                adjusted.push_back("-Dsignals=public");
                adjusted.push_back("-DQ_SIGNALS=public");
                adjusted.push_back("-Dslots=");
                adjusted.push_back("-DQ_SLOTS=");
                adjusted.push_back("-fno-access-control");
                adjusted.push_back("-ffreestanding");
                adjusted.push_back("-w");

                for (size_t i = 1; i < args.size(); ++i) {
                    adjusted.push_back(args[i]);
                }

                for (const auto& incDir : includeDirs) {
                    if (!incDir.empty()) {
                        std::string flag = "-I" + incDir;
                        if (std::find(adjusted.begin(), adjusted.end(), flag) ==
                            adjusted.end()) {
                            adjusted.push_back(std::move(flag));
                        }
                    }
                }

                return adjusted;
            });

        misra::TuDiagnosticConsumer diagConsumer;
        tool->setDiagnosticConsumer(&diagConsumer);

        misra::MisraActionFactory factory(localRules, store, db, &diagConsumer);

#ifdef _WIN32
        unsigned long sehCode = 0;
        int rc = runToolWithSEH(tool.get(), &factory, &sehCode);
        res.errorCount       = diagConsumer.getErrorCount();
        res.warningCount     = diagConsumer.getWarningCount();
        res.errorDiagnostics = diagConsumer.getErrorDiagnostics();
        if (rc == -999) {
            res.crashed = true;
            std::ostringstream oss;
            oss << "Hardware exception 0x" << std::hex << std::uppercase << sehCode;
            if (sehCode == EXCEPTION_STACK_OVERFLOW) {
                oss << " (STACK_OVERFLOW)";
            } else if (sehCode == EXCEPTION_ACCESS_VIOLATION) {
                oss << " (ACCESS_VIOLATION)";
            }
            res.errorReason = oss.str();
            return res;
        }
        res.toolReturnCode = rc;
#else
        res.toolReturnCode   = tool->run(&factory);
        res.errorCount       = diagConsumer.getErrorCount();
        res.warningCount     = diagConsumer.getWarningCount();
        res.errorDiagnostics = diagConsumer.getErrorDiagnostics();
#endif
    } catch (const std::exception& ex) {
        res.crashed = true;
        res.errorReason = std::string("C++ exception: ") + ex.what();
    } catch (...) {
        res.crashed = true;
        res.errorReason = "Unknown C++ exception";
    }
    return res;
}

// ── main ───────────────────────────────────────────────────────

int main(int argc, const char** argv) {
    // ── Parse CLI ──────────────────────────────────────────────
    // When running directly from misra_checker.exe without `-p <build-dir>` or
    // `-- <compiler-flags>`, append a trailing `--` so CommonOptionsParser
    // cleanly initializes an empty FixedCompilationDatabase without printing
    // auto-detection errors (default -std=c++17 and -I<root> are injected below).
    std::vector<const char*> effectiveArgv(argv, argv + argc);
    bool hasDashDash = false;
    bool hasCompDbFlag = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--") {
            hasDashDash = true;
            break;
        }
        if (arg == "-p" || arg.rfind("-p=", 0) == 0 ||
            arg == "--p" || arg.rfind("--p=", 0) == 0 ||
            arg == "-help" || arg == "--help" || arg == "-h" ||
            arg == "-version" || arg == "--version") {
            hasCompDbFlag = true;
        }
    }
    if (!hasDashDash && !hasCompDbFlag) {
        effectiveArgv.push_back("--");
    }
    int effectiveArgc = static_cast<int>(effectiveArgv.size());

    auto optParser = clang::tooling::CommonOptionsParser::create(
        effectiveArgc, effectiveArgv.data(), MisraCategory, llvm::cl::ZeroOrMore);
    if (!optParser) {
        llvm::errs() << "Error: " << llvm::toString(optParser.takeError()) << "\n";
        return 1;
    }

    // ── Build rule filter options ──────────────────────────────
    misra::RuleFilterOptions ruleFilter;
    if (!misra::RuleRegistry::parseStandardFilter(StandardOpt.getValue(), ruleFilter.standard)) {
        std::cerr << "Error: Invalid --standard value '" << StandardOpt.getValue()
                  << "'. Expected: 2008, 2023, or all.\n";
        return 1;
    }
    if (!misra::RuleRegistry::parseCategoryFilter(CategoryOpt.getValue(), ruleFilter.category)) {
        std::cerr << "Error: Invalid --category value '" << CategoryOpt.getValue()
                  << "'. Expected: all, mandatory, required, or advisory.\n";
        return 1;
    }
    parseRuleIdList(EnableRulesOpt, ruleFilter.enableRules);
    parseRuleIdList(DisableRulesOpt, ruleFilter.disableRules);

    // Handle --list-rules without requiring any source paths.
    if (ListRulesOpt.getValue()) {
        std::vector<misra::RuleInfo> infos =
            misra::RuleRegistry::getImplementedRuleInfos(ruleFilter);
        std::cout << "Implemented rules matching filter (" << infos.size() << "):\n";
        for (const auto& info : infos) {
            std::cout << "  [" << info.ruleId << "] ("
                      << misra::standardToString(info.standard) << " / "
                      << misra::categoryToString(info.category) << ") "
                      << info.title << "\n";
        }
        return 0;
    }

    std::vector<std::string> sources = optParser->getSourcePathList();
    if (sources.empty()) {
        std::cerr << "Error: No source files or directories specified.\n"
                  << "Usage: misra_checker.exe [options] <file-or-dir>... [-- <compiler-flags>...]\n"
                  << "Run with --help or --list-rules for available options.\n";
        return 1;
    }

    std::string inferredRoot;
    std::vector<std::string> expandedSources;

    // Expand any directory arguments recursively while keeping explicit file paths.
    if (sources.size() == 1 && fs::is_directory(sources[0])) {
        std::string dir = sources[0];
        inferredRoot = misra::ProjectFileFilter::canonicalisePath(dir);
        expandedSources = discoverSources(dir);
        if (expandedSources.empty()) {
            std::cerr << "No C/C++ sources found under " << dir << "\n";
            return 1;
        }
    } else {
        for (const auto& s : sources) {
            if (fs::is_directory(s)) {
                auto dirFiles = discoverSources(s);
                expandedSources.insert(expandedSources.end(), dirFiles.begin(), dirFiles.end());
            } else {
                expandedSources.push_back(s);
            }
        }
        if (!expandedSources.empty()) {
            fs::path common = fs::path(
                misra::ProjectFileFilter::canonicalisePath(expandedSources[0])).parent_path();
            for (size_t i = 1; i < expandedSources.size(); ++i) {
                fs::path p = fs::path(
                    misra::ProjectFileFilter::canonicalisePath(expandedSources[i])).parent_path();
                fs::path nextCommon;
                auto itA = common.begin();
                auto itB = p.begin();
                while (itA != common.end() && itB != p.end() &&
                       misra::ProjectFileFilter::normalisePath(itA->string()) ==
                           misra::ProjectFileFilter::normalisePath(itB->string())) {
                    nextCommon /= *itA;
                    ++itA;
                    ++itB;
                }
                if (!nextCommon.empty()) {
                    common = nextCommon;
                }
            }
            inferredRoot = common.string();
        }
    }

    std::string root = !ProjectRoot.empty()
        ? misra::ProjectFileFilter::canonicalisePath(ProjectRoot.getValue())
        : (!inferredRoot.empty() ? inferredRoot : fs::current_path().string());

    // Build user exclusion filter (applied both to source discovery and header AST filtering).
    std::vector<std::string> excludePatterns(ExcludeOpt.begin(), ExcludeOpt.end());
    misra::ProjectFileFilter discoveryFilter(root);
    discoveryFilter.addExcludePatterns(excludePatterns);

    // Canonicalize, deduplicate, and skip excluded extensions (.cxx, .hpp) & --exclude patterns.
    {
        std::vector<std::string> uniqueSources;
        std::set<std::string> seenNorm;
        for (const auto& s : expandedSources) {
            std::string canon = misra::ProjectFileFilter::canonicalisePath(s);
            if (canon.empty() ||
                misra::ProjectFileFilter::isExcludedExtension(canon) ||
                discoveryFilter.isExcludedByUserPattern(canon)) {
                continue;
            }
            std::string norm = misra::ProjectFileFilter::normalisePath(canon);
            if (seenNorm.insert(norm).second) {
                uniqueSources.push_back(std::move(canon));
            }
        }
        sources = std::move(uniqueSources);
    }

    if (sources.empty()) {
        std::cout << "No eligible C/C++ source files to analyze (all input files were skipped).\n";
        return 0;
    }

    std::string bannerStd = "MISRA C++:2008";
    if (ruleFilter.standard == misra::StandardFilter::Cpp2023) {
        bannerStd = "MISRA C++:2023";
    } else if (ruleFilter.standard == misra::StandardFilter::All) {
        bannerStd = "MISRA C++:2008 / C++:2023";
    }

    std::cout << "================================================================\n";
    std::cout << "  misra_checker — " << bannerStd << " Static Analysis Tool\n";
    std::cout << "  " << sources.size() << " source file(s) to analyze\n";
    if (!excludePatterns.empty()) {
        std::cout << "  Exclude patterns: ";
        for (size_t i = 0; i < excludePatterns.size(); ++i) {
            if (i > 0) std::cout << ", ";
            std::cout << excludePatterns[i];
        }
        std::cout << "\n";
    }
    std::cout << "================================================================\n\n";

    // ── Create shared state ────────────────────────────────────
    std::string outputPath = OutputFile.getValue();
    if (OutputFile.getNumOccurrences() == 0) {
        std::string envOutputFolder = resolveMisraOutputFolder(argc > 0 ? argv[0] : nullptr);
        if (!envOutputFolder.empty()) {
            outputPath = (fs::path(envOutputFolder) / "misra_output.html").string();
        }
    }
    {
        std::string canonOut = misra::ProjectFileFilter::canonicalisePath(outputPath);
        if (!canonOut.empty()) {
            outputPath = std::move(canonOut);
        }
    }

    misra::ViolationStore       store(root);
    misra::GlobalSymbolDatabase db;

    store.addExcludePatterns(excludePatterns);
    store.setScannedFiles(sources);
    store.setReportTag(makeTimestamp());
    store.setHonorDeviations(!IgnoreDeviationsOpt.getValue());
    if (ruleFilter.standard == misra::StandardFilter::Cpp2023) {
        store.setDefaultStandard(misra::MisraStandard::Cpp2023);
    }

    // Build automatic include directories (project root + any --include-dir flags).
    std::vector<std::string> includeDirs;
    if (!root.empty() && fs::is_directory(root)) {
        includeDirs.push_back(root);
    }
    for (const std::string& inc : IncludeDirsOpt) {
        std::string trimmed = trimEnvToken(inc);
        if (!trimmed.empty()) {
            includeDirs.push_back(misra::ProjectFileFilter::canonicalisePath(trimmed));
        }
    }

    // ── Create and register rules ──────────────────────────────
    std::vector<std::unique_ptr<misra::Rule>> templateRules =
        misra::RuleRegistry::createEnabledRules(ruleFilter);

    for (const auto& rule : templateRules) {
        store.registerRule(rule->getRuleId());
    }

    // Register crash-proof emergency handlers and write initial checkpoint report
    // before analysis starts so a valid report always exists on disk.
    gEmergencyStore      = &store;
    gEmergencyOutputPath = outputPath;
    store.writeSnapshotReport(outputPath);

    std::atexit(flushEmergencyReport);
    std::signal(SIGINT,  signalHandler);
    std::signal(SIGTERM, signalHandler);
    std::signal(SIGABRT, signalHandler);
#ifdef _WIN32
    SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);
    SetUnhandledExceptionFilter(unhandledExceptionFilter);
#endif

    std::cout << "Enabled rules: " << templateRules.size() << "\n";
    for (const auto& rule : templateRules) {
        std::cout << "  [" << rule->getRuleId() << "] "
                  << rule->getDescription() << "\n";
    }
    std::cout << "\n";

    // ── Parallel, Isolated Per-File Execution ──────────────────
    unsigned hwThreads = std::thread::hardware_concurrency();
    if (hwThreads == 0) hwThreads = 4;
    unsigned maxWorkers = JobsOpt.getValue() > 0
        ? JobsOpt.getValue()
        : std::min<unsigned>(hwThreads, 8u);
    maxWorkers = std::max<unsigned>(1u, std::min<unsigned>(maxWorkers, static_cast<unsigned>(sources.size())));
    unsigned timeoutSec = TimeoutOpt.getValue() > 0 ? TimeoutOpt.getValue() : 60u;

    std::cout << "Running analysis (" << maxWorkers << " parallel worker(s), "
              << timeoutSec << "s per-file timeout)...\n";

    std::atomic<size_t> nextIndex{0};
    std::atomic<size_t> parseErrorCount{0};
    std::atomic<size_t> crashOrTimeoutCount{0};
    std::atomic<bool>   anyTimedOutThreadDetached{false};

    auto workerLoop = [&]() {
        while (true) {
            size_t idx = nextIndex.fetch_add(1);
            if (idx >= sources.size()) break;

            const std::string& file = sources[idx];

            // Run the file analysis on a dedicated task with a timeout guard.
            auto promisePtr = std::make_shared<std::promise<FileAnalysisResult>>();
            std::future<FileAnalysisResult> fut = promisePtr->get_future();

            std::thread fileThread([&compilations = optParser->getCompilations(),
                                    file,
                                    ruleFilter,
                                    defaultCxxStd = CxxStdOpt.getValue(),
                                    includeDirs,
                                    &store,
                                    &db,
                                    promisePtr]() {
                FileAnalysisResult r = analyzeSingleFileIsolated(
                    compilations, file, ruleFilter, defaultCxxStd, includeDirs, &store, &db);
                try {
                    promisePtr->set_value(std::move(r));
                } catch (...) {
                }
            });

            auto status = fut.wait_for(std::chrono::seconds(timeoutSec));
            if (status == std::future_status::timeout) {
                // Detach the timed-out thread so the scan continues without blocking.
                fileThread.detach();
                anyTimedOutThreadDetached.store(true);
                ++crashOrTimeoutCount;

                std::string reason = "Timed out after " + std::to_string(timeoutSec) + "s";
                store.recordFileFailure(file, reason);
                {
                    std::lock_guard<std::mutex> lock(gLogMutex);
                    std::cerr << "  [TIMEOUT] " << file << ": " << reason
                              << " — continuing scan.\n";
                }
            } else {
                if (fileThread.joinable()) {
                    fileThread.join();
                }
                FileAnalysisResult res = fut.get();
                if (res.crashed) {
                    ++crashOrTimeoutCount;
                    store.recordFileFailure(file, res.errorReason);
                    std::lock_guard<std::mutex> lock(gLogMutex);
                    std::cerr << "  [CRASH/ERROR] " << file << ": " << res.errorReason
                              << " — continuing scan.\n";
                } else if (res.errorCount > 0 || res.toolReturnCode != 0) {
                    ++parseErrorCount;
                    std::vector<std::string> diags = res.errorDiagnostics;
                    if (diags.empty()) {
                        diags.push_back("Clang frontend returned non-zero status (" +
                                        std::to_string(res.toolReturnCode) + ")");
                    }
                    size_t reportedErrors = res.errorCount > 0 ? res.errorCount : diags.size();
                    store.recordParseDegradedFile(file, reportedErrors, res.warningCount, diags);
                    std::lock_guard<std::mutex> lock(gLogMutex);
                    std::cerr << "  [PARSE-DEGRADED] " << file << ": " << reportedErrors
                              << " Clang error(s) — NOT analyzed (findings gated). First: "
                              << diags.front() << "\n";
                } else {
                    store.recordCleanFile(file, res.warningCount);
                }
            }

            // Incrementally update the report on disk after every file completes.
            store.writeSnapshotReport(outputPath);
        }
    };

    std::vector<std::thread> workers;
    workers.reserve(maxWorkers);
    for (unsigned w = 0; w < maxWorkers; ++w) {
        workers.emplace_back(workerLoop);
    }
    for (auto& t : workers) {
        if (t.joinable()) t.join();
    }

    if (parseErrorCount.load() > 0 || crashOrTimeoutCount.load() > 0) {
        std::cerr << "\nScan Diagnostics: " << store.getAnalyzedFileCount() << "/"
                  << sources.size() << " file(s) analyzed cleanly, "
                  << parseErrorCount.load() << " parse-degraded (gated/not analyzed), "
                  << crashOrTimeoutCount.load() << " crashed or timed out.\n";
    }

    // ── Project-level evaluation ───────────────────────────────
    std::cout << "\nEvaluating project-level rules...\n";
    db.evaluateAll(store);

    // ── Finalize and output ────────────────────────────────────
    std::cout << "\n";
    size_t total = store.finalize(outputPath);

    if (!JsonOutputOpt.empty()) {
        std::string jsonPath = misra::ProjectFileFilter::canonicalisePath(JsonOutputOpt.getValue());
        if (jsonPath.empty()) jsonPath = JsonOutputOpt.getValue();
        if (store.writeJsonReport(jsonPath)) {
            std::cout << "JSON report written to: " << jsonPath << "\n";
        } else {
            std::cerr << "Warning: could not write JSON report to " << jsonPath << "\n";
        }
    }

    if (!SarifOutputOpt.empty()) {
        std::string sarifPath = misra::ProjectFileFilter::canonicalisePath(SarifOutputOpt.getValue());
        if (sarifPath.empty()) sarifPath = SarifOutputOpt.getValue();
        if (store.writeSarifReport(sarifPath)) {
            std::cout << "SARIF report written to: " << sarifPath << "\n";
        } else {
            std::cerr << "Warning: could not write SARIF report to " << sarifPath << "\n";
        }
    }

    gEmergencyStore = nullptr;

    // Exit code:
    //   0 -> All scanned files parsed cleanly AND 0 confirmed violations.
    //   1 -> One or more confirmed MISRA violations found.
    //   2 -> 0 confirmed violations, but one or more files were NOT analyzed
    //        (parse-degraded, crashed, or timed out — never reported as clean).
    int exitCode = 0;
    if (total > 0) {
        exitCode = 1;
    } else if (store.getNotAnalyzedFileCount() > 0) {
        exitCode = 2;
    }
    if (anyTimedOutThreadDetached.load()) {
        std::cout.flush();
        std::cerr.flush();
        std::_Exit(exitCode);
    }
    return exitCode;
}
