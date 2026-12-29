#include "ViolationStore.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace misra {

namespace {

namespace fs = std::filesystem;

/// Extract the numeric MISRA rule group from a rule ID (e.g. "MISRA-15-3-5" -> 15).
int extractRuleGroup(const std::string& ruleId) {
    size_t i = 0;
    while (i < ruleId.size() && !std::isdigit(static_cast<unsigned char>(ruleId[i]))) {
        ++i;
    }
    if (i >= ruleId.size()) return -1;

    int group = 0;
    while (i < ruleId.size() && std::isdigit(static_cast<unsigned char>(ruleId[i]))) {
        group = group * 10 + (ruleId[i] - '0');
        ++i;
    }
    return group;
}

/// Returns true if `ruleId` is a Rule 0-1-x rule (e.g. "MISRA-0-1-1").
bool isRule01x(const std::string& ruleId) {
    return extractRuleGroup(ruleId) == 0 &&
           ruleId.find("0-1-") != std::string::npos;
}

/// Returns true if `ruleId` is Rule 6-6-5 (e.g. "MISRA-6-6-5").
bool isRule665(const std::string& ruleId) {
    return extractRuleGroup(ruleId) == 6 &&
           ruleId.find("6-6-5") != std::string::npos;
}

bool isIdentStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}

bool isIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

/// Extract the first single-quoted identifier from a diagnostic message,
/// e.g. "Variable 'foo' is ..." -> "foo".
std::string extractQuotedIdentifier(const std::string& msg) {
    size_t first = msg.find('\'');
    if (first == std::string::npos) return "";
    size_t second = msg.find('\'', first + 1);
    if (second == std::string::npos || second <= first + 1) return "";
    std::string candidate = msg.substr(first + 1, second - first - 1);
    // Avoid returning operator symbols like '!' or '&&'.
    if (!candidate.empty() && !isIdentStart(candidate[0])) {
        return "";
    }
    return candidate;
}

/// Read all lines of a file on disk (1-indexed via vector index + 1).
const std::vector<std::string>& getFileLinesCached(const std::string& filePath) {
    static std::mutex cacheMutex;
    static std::unordered_map<std::string, std::vector<std::string>> cache;

    std::string norm = ProjectFileFilter::normalisePath(filePath);
    std::lock_guard<std::mutex> lock(cacheMutex);
    auto it = cache.find(norm);
    if (it != cache.end()) {
        return it->second;
    }

    std::vector<std::string>& lines = cache[norm];
    std::ifstream ifs(filePath);
    if (ifs.is_open()) {
        std::string line;
        while (std::getline(ifs, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            lines.push_back(std::move(line));
        }
    }
    return lines;
}

/// Strip comments and string/character literals from C++ source code while
/// preserving line numbers (newlines are kept intact). String literals inside
/// Qt `SIGNAL(...)` / `SLOT(...)` macros keep their inner text so signal/slot
/// identifiers remain visible.
std::string stripCommentsAndStringsPreserveLines(const std::string& src) {
    std::string out(src.size(), ' ');
    size_t n = src.size();
    size_t i = 0;
    while (i < n) {
        if (src[i] == '\n' || src[i] == '\r') {
            out[i] = src[i];
            ++i;
            continue;
        }
        // Line comment.
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            while (i < n && src[i] != '\n' && src[i] != '\r') {
                ++i;
            }
            continue;
        }
        // Block comment.
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') {
            i += 2;
            while (i < n) {
                if (i + 1 < n && src[i] == '*' && src[i + 1] == '/') {
                    i += 2;
                    break;
                }
                if (src[i] == '\n' || src[i] == '\r') {
                    out[i] = src[i];
                }
                ++i;
            }
            continue;
        }
        // String literal.
        if (src[i] == '"') {
            ++i;
            while (i < n && src[i] != '"') {
                if (src[i] == '\\' && i + 1 < n) {
                    if (src[i + 1] == '\n' || src[i + 1] == '\r') {
                        out[i + 1] = src[i + 1];
                    }
                    i += 2;
                    continue;
                }
                if (src[i] == '\n' || src[i] == '\r') {
                    out[i] = src[i];
                }
                ++i;
            }
            if (i < n) ++i;
            continue;
        }
        // Character literal.
        if (src[i] == '\'') {
            ++i;
            while (i < n && src[i] != '\'') {
                if (src[i] == '\\' && i + 1 < n) {
                    i += 2;
                    continue;
                }
                if (src[i] == '\n' || src[i] == '\r') {
                    out[i] = src[i];
                }
                ++i;
            }
            if (i < n) ++i;
            continue;
        }
        out[i] = src[i];
        ++i;
    }
    return out;
}

/// Blank out constructor member-initializer targets `: memberName(...)` and
/// `, memberName(...)` (between `)` of a constructor parameter list and `{` of
/// the constructor body) while preserving arguments inside `(...)` / `{...}`
/// and preserving line numbers.
void blankConstructorInitializerTargets(std::string& cleanSrc) {
    size_t n = cleanSrc.size();
    size_t i = 0;
    while (i < n) {
        if (cleanSrc[i] == ')') {
            size_t j = i + 1;
            // Skip whitespace and optional `const` / `noexcept`.
            while (j < n && std::isspace(static_cast<unsigned char>(cleanSrc[j]))) ++j;
            // Look for single ':' (not '::').
            if (j < n && cleanSrc[j] == ':' &&
                (j + 1 >= n || cleanSrc[j + 1] != ':') &&
                (j == 0 || cleanSrc[j - 1] != ':')) {
                ++j; // past ':'
                // Scan constructor initializer list until '{' or ';' at parenDepth 0.
                while (j < n) {
                    while (j < n && std::isspace(static_cast<unsigned char>(cleanSrc[j]))) ++j;
                    if (j >= n || cleanSrc[j] == '{' || cleanSrc[j] == ';') break;

                    // Read target identifier (or qualified Base::Name) before '(' or '{'.
                    size_t idStart = j;
                    while (j < n && (isIdentChar(cleanSrc[j]) || cleanSrc[j] == ':')) {
                        ++j;
                    }
                    size_t idEnd = j;
                    while (j < n && std::isspace(static_cast<unsigned char>(cleanSrc[j]))) ++j;

                    if (j < n && (cleanSrc[j] == '(' || cleanSrc[j] == '{')) {
                        // Blank out the target member/base name so `: m_unused(0)` is
                        // not treated as reading or writing `m_unused`.
                        for (size_t k = idStart; k < idEnd; ++k) {
                            if (cleanSrc[k] != '\n' && cleanSrc[k] != '\r') {
                                cleanSrc[k] = ' ';
                            }
                        }
                        char openCh = cleanSrc[j];
                        char closeCh = (openCh == '(') ? ')' : '}';
                        int depth = 1;
                        ++j;
                        while (j < n && depth > 0) {
                            if (cleanSrc[j] == openCh) ++depth;
                            else if (cleanSrc[j] == closeCh) --depth;
                            ++j;
                        }
                        while (j < n && std::isspace(static_cast<unsigned char>(cleanSrc[j]))) ++j;
                        if (j < n && cleanSrc[j] == ',') {
                            ++j;
                            continue;
                        }
                    } else {
                        break;
                    }
                }
                i = j;
                continue;
            }
        }
        ++i;
    }
}

/// Returns true if `line` contains `emit <ident>(` or `Q_EMIT <ident>(`.
/// If `outSignalName` is non-null, populates the emitted signal identifier.
bool isQtSignalEmissionLine(const std::string& line, std::string* outSignalName = nullptr) {
    size_t n = line.size();
    for (size_t i = 0; i < n;) {
        if (isIdentStart(line[i])) {
            size_t start = i;
            while (i < n && isIdentChar(line[i])) ++i;
            std::string kw = line.substr(start, i - start);
            if (kw == "emit" || kw == "Q_EMIT") {
                size_t j = i;
                while (j < n && std::isspace(static_cast<unsigned char>(line[j]))) ++j;
                if (j == i) continue; // must have whitespace after emit

                // Skip optional `this->`.
                if (j + 4 <= n && line.compare(j, 4, "this") == 0 &&
                    (j + 4 == n || !isIdentChar(line[j + 4]))) {
                    size_t k = j + 4;
                    while (k < n && std::isspace(static_cast<unsigned char>(line[k]))) ++k;
                    if (k + 2 <= n && line[k] == '-' && line[k + 1] == '>') {
                        j = k + 2;
                        while (j < n && std::isspace(static_cast<unsigned char>(line[j]))) ++j;
                    }
                }

                // Read identifier (and skip optional `ClassName::` qualifier).
                while (j < n && isIdentStart(line[j])) {
                    size_t idStart = j;
                    while (j < n && isIdentChar(line[j])) ++j;
                    std::string ident = line.substr(idStart, j - idStart);
                    size_t k = j;
                    while (k < n && std::isspace(static_cast<unsigned char>(line[k]))) ++k;
                    if (k + 2 <= n && line[k] == ':' && line[k + 1] == ':') {
                        j = k + 2;
                        while (j < n && std::isspace(static_cast<unsigned char>(line[j]))) ++j;
                        continue;
                    }
                    if (k < n && line[k] == '(') {
                        if (outSignalName) *outSignalName = ident;
                        return true;
                    }
                    break;
                }
            }
        } else {
            ++i;
        }
    }
    return false;
}

/// Collect all project source and header files under `projectRoot` and from `scannedFiles`.
std::vector<std::string> collectProjectFiles(
    const std::string& projectRoot,
    const std::vector<std::string>& scannedFiles,
    const std::string& extraFile = "") {
    std::vector<std::string> result;
    std::set<std::string> seenNorm;

    auto addFile = [&](const std::string& p) {
        if (p.empty()) return;
        std::error_code ec;
        if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return;
        if (ProjectFileFilter::isExcludedExternalOrThirdPartyPath(p)) return;
        std::string canon = ProjectFileFilter::canonicalisePath(p);
        std::string norm = ProjectFileFilter::normalisePath(canon);
        if (!canon.empty() && seenNorm.insert(norm).second) {
            result.push_back(std::move(canon));
        }
    };

    for (const auto& f : scannedFiles) {
        addFile(f);
        fs::path dir = fs::path(f).parent_path();
        std::error_code ec;
        if (fs::exists(dir, ec) && fs::is_directory(dir, ec)) {
            for (const auto& entry : fs::directory_iterator(dir, ec)) {
                if (entry.is_regular_file(ec)) {
                    auto ext = entry.path().extension().string();
                    std::transform(ext.begin(), ext.end(), ext.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (ext == ".cpp" || ext == ".c" || ext == ".cc" || ext == ".cxx" ||
                        ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx") {
                        addFile(entry.path().string());
                    }
                }
            }
        }
    }

    if (!extraFile.empty()) {
        addFile(extraFile);
        fs::path dir = fs::path(extraFile).parent_path();
        std::error_code ec;
        if (fs::exists(dir, ec) && fs::is_directory(dir, ec)) {
            for (const auto& entry : fs::directory_iterator(dir, ec)) {
                if (entry.is_regular_file(ec)) {
                    auto ext = entry.path().extension().string();
                    std::transform(ext.begin(), ext.end(), ext.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (ext == ".cpp" || ext == ".c" || ext == ".cc" || ext == ".cxx" ||
                        ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx") {
                        addFile(entry.path().string());
                    }
                }
            }
        }
    }

    if (!projectRoot.empty()) {
        std::error_code ec;
        if (fs::exists(projectRoot, ec) && fs::is_directory(projectRoot, ec)) {
            for (auto it = fs::recursive_directory_iterator(
                     projectRoot, fs::directory_options::skip_permission_denied, ec);
                 it != fs::recursive_directory_iterator();
                 it.increment(ec)) {
                if (ec) {
                    ec.clear();
                    continue;
                }
                if (!it->is_regular_file(ec)) continue;
                auto ext = it->path().extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (ext == ".cpp" || ext == ".c" || ext == ".cc" || ext == ".cxx" ||
                    ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx") {
                    addFile(it->path().string());
                }
            }
        }
    }

    return result;
}

/// Extract all Qt signal names declared under `signals:` / `Q_SIGNALS:` or
/// emitted via `emit <name>(` / `Q_EMIT <name>(` / `SIGNAL(<name>(...))` in `files`.
std::unordered_set<std::string> collectProjectSignalNames(
    const std::vector<std::string>& files) {
    std::unordered_set<std::string> signalsSet;

    for (const auto& f : files) {
        const auto& lines = getFileLinesCached(f);
        bool inSignalsBlock = false;
        for (const auto& line : lines) {
            std::string sigName;
            if (isQtSignalEmissionLine(line, &sigName) && !sigName.empty()) {
                signalsSet.insert(sigName);
            }

            // Check `SIGNAL(sigName(...)`
            size_t sigMacroPos = line.find("SIGNAL");
            if (sigMacroPos != std::string::npos &&
                (sigMacroPos == 0 || !isIdentChar(line[sigMacroPos - 1]))) {
                size_t j = sigMacroPos + 6;
                while (j < line.size() && std::isspace(static_cast<unsigned char>(line[j]))) ++j;
                if (j < line.size() && line[j] == '(') {
                    ++j;
                    while (j < line.size() && std::isspace(static_cast<unsigned char>(line[j]))) ++j;
                    if (j < line.size() && isIdentStart(line[j])) {
                        size_t idStart = j;
                        while (j < line.size() && isIdentChar(line[j])) ++j;
                        signalsSet.insert(line.substr(idStart, j - idStart));
                    }
                }
            }

            // Trim leading whitespace.
            size_t first = line.find_first_not_of(" \t");
            if (first == std::string::npos) continue;
            std::string trimmed = line.substr(first);

            if (trimmed.rfind("signals:", 0) == 0 ||
                trimmed.rfind("Q_SIGNALS:", 0) == 0 ||
                trimmed.rfind("signals :", 0) == 0 ||
                trimmed.rfind("Q_SIGNALS :", 0) == 0 ||
                trimmed.rfind("public signals:", 0) == 0 ||
                trimmed.rfind("public Q_SIGNALS:", 0) == 0) {
                inSignalsBlock = true;
                continue;
            }
            if (inSignalsBlock) {
                if (trimmed.rfind("public:", 0) == 0 ||
                    trimmed.rfind("protected:", 0) == 0 ||
                    trimmed.rfind("private:", 0) == 0 ||
                    trimmed.rfind("public slots:", 0) == 0 ||
                    trimmed.rfind("protected slots:", 0) == 0 ||
                    trimmed.rfind("private slots:", 0) == 0 ||
                    trimmed.rfind("public Q_SLOTS:", 0) == 0 ||
                    trimmed.rfind("protected Q_SLOTS:", 0) == 0 ||
                    trimmed.rfind("private Q_SLOTS:", 0) == 0 ||
                    trimmed.rfind("};", 0) == 0) {
                    inSignalsBlock = false;
                    continue;
                }
                // Extract function name immediately preceding '(' in signal declaration.
                size_t parenPos = trimmed.find('(');
                if (parenPos != std::string::npos && parenPos > 0) {
                    size_t endId = parenPos;
                    while (endId > 0 && std::isspace(static_cast<unsigned char>(trimmed[endId - 1]))) {
                        --endId;
                    }
                    size_t startId = endId;
                    while (startId > 0 && isIdentChar(trimmed[startId - 1])) {
                        --startId;
                    }
                    if (startId < endId && isIdentStart(trimmed[startId])) {
                        std::string fnName = trimmed.substr(startId, endId - startId);
                        if (fnName != "void" && fnName != "bool" && fnName != "int") {
                            signalsSet.insert(fnName);
                        }
                    }
                }
            }
        }
    }
    return signalsSet;
}

/// Returns true if `file` (at `declLine`) declares a member inside a Q_OBJECT
/// derived class or Qt class, or inside a header file (.h/.hpp).
bool isQObjectDerivedOrHeaderMember(const std::string& file, uint32_t declLine) {
    fs::path p(file);
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    bool isHeader = (ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx");

    const auto& lines = getFileLinesCached(file);
    if (lines.empty()) {
        return isHeader;
    }

    static const std::unordered_set<std::string> kQtMarkers = {
        "Q_OBJECT", "Q_GADGET", "Q_SIGNALS", "Q_SLOTS", "signals", "slots",
        "Q_PROPERTY", "Q_INVOKABLE", "QObject", "QWidget", "QMainWindow",
        "QDialog", "QThread", "QFrame"
    };

    for (const auto& line : lines) {
        size_t n = line.size();
        for (size_t i = 0; i < n;) {
            if (isIdentStart(line[i])) {
                size_t start = i;
                while (i < n && isIdentChar(line[i])) ++i;
                std::string tok = line.substr(start, i - start);
                if (kQtMarkers.count(tok) > 0) {
                    return true;
                }
                if (tok.size() >= 2 && tok[0] == 'Q' &&
                    std::isupper(static_cast<unsigned char>(tok[1]))) {
                    return true;
                }
            } else {
                ++i;
            }
        }
    }
    (void)declLine;
    return isHeader;
}

/// Verify whether member variable `memberName` (declared at `declFile:declLine`)
/// is actually used in any `.cpp`/`.cc`/`.cxx` implementation file (inside a
/// method, slot, constructor body, or QObject macro, excluding its own
/// declaration and excluding constructor member-initializer targets `: member(...)`).
/// If used, returns true and sets `outUsedAt` to `"<cppFile>:<line>"`.
bool isMemberUsedInCppFiles(const std::string& memberName,
                            const std::string& declFile,
                            uint32_t declLine,
                            const std::vector<std::string>& projectFiles,
                            std::string* outUsedAt = nullptr) {
    if (memberName.empty()) return false;

    std::string normDeclFile = ProjectFileFilter::normalisePath(declFile);

    for (const auto& f : projectFiles) {
        fs::path p(f);
        std::string ext = p.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        bool isCpp = (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c");
        bool isHeader = (ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx");
        if (!isCpp && !isHeader) continue;

        const auto& rawLines = getFileLinesCached(f);
        if (rawLines.empty()) continue;

        // Also check Q_PROPERTY(... MEMBER memberName ...) in headers or sources.
        for (size_t lineIdx = 0; lineIdx < rawLines.size(); ++lineIdx) {
            const std::string& raw = rawLines[lineIdx];
            if (raw.find("Q_PROPERTY") != std::string::npos ||
                raw.find("connect") != std::string::npos) {
                // Check whole-word match of `memberName`.
                size_t pos = 0;
                while ((pos = raw.find(memberName, pos)) != std::string::npos) {
                    bool leftOk = (pos == 0 || !isIdentChar(raw[pos - 1]));
                    bool rightOk = (pos + memberName.size() >= raw.size() ||
                                    !isIdentChar(raw[pos + memberName.size()]));
                    if (leftOk && rightOk) {
                        if (outUsedAt) {
                            *outUsedAt = fs::path(f).filename().string() + ":" +
                                         std::to_string(lineIdx + 1);
                        }
                        return true;
                    }
                    pos += memberName.size();
                }
            }
        }

        if (!isCpp) continue;

        // Reconstruct full file text to strip comments, string literals, and
        // constructor initializer targets `: memberName(...)` cleanly.
        std::ostringstream oss;
        for (size_t idx = 0; idx < rawLines.size(); ++idx) {
            oss << rawLines[idx] << "\n";
        }
        std::string clean = stripCommentsAndStringsPreserveLines(oss.str());
        blankConstructorInitializerTargets(clean);

        std::istringstream iss(clean);
        std::string cleanLine;
        uint32_t lineNo = 0;
        std::string normF = ProjectFileFilter::normalisePath(f);

        while (std::getline(iss, cleanLine)) {
            ++lineNo;
            if (normF == normDeclFile && lineNo == declLine) {
                continue;
            }
            // Skip preprocessor directives.
            size_t firstNonSpace = cleanLine.find_first_not_of(" \t");
            if (firstNonSpace == std::string::npos || cleanLine[firstNonSpace] == '#') {
                continue;
            }

            size_t pos = 0;
            while ((pos = cleanLine.find(memberName, pos)) != std::string::npos) {
                bool leftOk = (pos == 0 || !isIdentChar(cleanLine[pos - 1]));
                bool rightOk = (pos + memberName.size() >= cleanLine.size() ||
                                !isIdentChar(cleanLine[pos + memberName.size()]));
                if (leftOk && rightOk) {
                    if (outUsedAt) {
                        *outUsedAt = fs::path(f).filename().string() + ":" +
                                     std::to_string(lineNo);
                    }
                    return true;
                }
                pos += memberName.size();
            }
        }
    }
    return false;
}

/// Returns true if `line` (or the expression at `!`) is a Qt idiom / Qt API
/// expression guaranteed to convert to `bool` under MISRA 5-3-1.
bool isQtBooleanIdiomLine(const std::string& line,
                          const std::string& file,
                          const std::vector<std::string>& projectFiles,
                          std::string* outExprDesc = nullptr) {
    if (line.empty()) return false;

    static const std::unordered_set<std::string> kQtBoolMethods = {
        "isEmpty", "isNull", "isValid", "isOpen", "isReadable", "isWritable",
        "isExecutable", "isDir", "isFile", "isRelative", "isAbsolute", "isRoot",
        "isSymLink", "isHidden", "isBundle", "isActive", "isRunning", "isFinished",
        "isInterruptionRequested", "isSignalConnected", "isWidgetType", "isWindowType",
        "isEnabled", "isVisible", "isChecked", "isDown", "isModified", "isReadOnly",
        "isModal", "isMinimized", "isMaximized", "isFullScreen", "isSequential",
        "isTextModeEnabled", "isTransaction", "isSelect", "isForwardOnly",
        "open", "exists", "remove", "rename", "copy", "link", "mkdir", "mkpath",
        "rmdir", "rmpath", "cd", "cdUp", "flush", "reset", "seek", "atEnd",
        "canReadLine", "waitForConnected", "waitForReadyRead", "waitForBytesWritten",
        "waitForDisconnected", "waitForStarted", "waitForFinished",
        "contains", "startsWith", "endsWith", "compare", "exactMatch",
        "hasMatch", "hasPartialMatch", "hasNext", "hasPrevious", "hasError",
        "hasPendingConnections", "hasPendingDatagrams", "hasFormat", "hasUrls",
        "hasText", "hasImage", "hasHtml", "hasColor", "hasFocus",
        "hasAcceptableInput", "hasSelectedText", "hasSelection", "hasChildren",
        "hasIndex", "exec", "prepare", "next", "previous", "first", "last",
        "transaction", "commit", "rollback", "load", "save", "loadFromData",
        "setContent", "parse", "validate", "bind", "listen", "setData",
        "insertRow", "insertColumn", "removeRow", "removeColumn", "moveRow",
        "canFetchMore", "canConvert", "convert", "toBool", "testFlag",
        "connect", "disconnect", "invokeMethod",
        "qEnvironmentVariableIsEmpty", "qEnvironmentVariableIsSet",
        "qFuzzyCompare", "qFuzzyIsNull", "qIsNull", "qIsInf", "qIsNaN", "qIsFinite"
    };

    // 1. Scan identifiers followed by '(' on the line.
    size_t n = line.size();
    for (size_t i = 0; i < n;) {
        if (isIdentChar(line[i]) && !std::isdigit(static_cast<unsigned char>(line[i]))) {
            size_t start = i;
            while (i < n && isIdentChar(line[i])) ++i;
            std::string ident = line.substr(start, i - start);
            size_t j = i;
            while (j < n && std::isspace(static_cast<unsigned char>(line[j]))) ++j;
            if (j < n && line[j] == '(') {
                if (kQtBoolMethods.count(ident) > 0) {
                    if (outExprDesc) *outExprDesc = ident + "(...)";
                    return true;
                }
            }
        } else {
            ++i;
        }
    }

    // 2. Scan operands of '!' on the line.
    for (size_t bangPos = line.find('!'); bangPos != std::string::npos;
         bangPos = line.find('!', bangPos + 1)) {
        if (bangPos + 1 < n && line[bangPos + 1] == '=') continue; // skip '!='
        size_t j = bangPos + 1;
        while (j < n && (std::isspace(static_cast<unsigned char>(line[j])) || line[j] == '(')) {
            ++j;
        }
        // Skip optional `this->`.
        if (j + 6 <= n && line.compare(j, 4, "this") == 0) {
            size_t k = j + 4;
            while (k < n && std::isspace(static_cast<unsigned char>(line[k]))) ++k;
            if (k + 2 <= n && line[k] == '-' && line[k + 1] == '>') {
                j = k + 2;
                while (j < n && std::isspace(static_cast<unsigned char>(line[j]))) ++j;
            }
        }
        if (j < n && isIdentChar(line[j]) && !std::isdigit(static_cast<unsigned char>(line[j]))) {
            size_t idStart = j;
            while (j < n && isIdentChar(line[j])) ++j;
            std::string ident = line.substr(idStart, j - idStart);

            // Direct Qt class/type/function name after `!` (e.g. `!QVariant(...)`, `!Qt::...`, `!qFuzzyCompare(...)`).
            if ((ident.size() >= 2 && (ident[0] == 'Q' || ident[0] == 'q') &&
                 std::isupper(static_cast<unsigned char>(ident[1]))) ||
                ident == "Qt") {
                if (outExprDesc) *outExprDesc = "!" + ident;
                return true;
            }

            // Check if `ident` is declared with a Qt type `Q[A-Z]...` in `file` or `projectFiles`.
            auto lineDeclaresQtIdent = [&](const std::string& srcLine) -> bool {
                size_t idPos = srcLine.find(ident);
                if (idPos == std::string::npos) return false;
                bool leftOk = (idPos == 0 || !isIdentChar(srcLine[idPos - 1]));
                bool rightOk = (idPos + ident.size() >= srcLine.size() ||
                                !isIdentChar(srcLine[idPos + ident.size()]));
                if (!leftOk || !rightOk) return false;
                for (size_t p = 0; p < idPos; ++p) {
                    if (srcLine[p] == 'Q' && p + 1 < idPos &&
                        std::isupper(static_cast<unsigned char>(srcLine[p + 1])) &&
                        (p == 0 || !isIdentChar(srcLine[p - 1]))) {
                        return true;
                    }
                }
                return false;
            };

            for (const auto& l : getFileLinesCached(file)) {
                if (lineDeclaresQtIdent(l)) {
                    if (outExprDesc) *outExprDesc = "!" + ident;
                    return true;
                }
            }
            for (const auto& pf : projectFiles) {
                for (const auto& l : getFileLinesCached(pf)) {
                    if (lineDeclaresQtIdent(l)) {
                        if (outExprDesc) *outExprDesc = "!" + ident;
                        return true;
                    }
                }
            }
        }
    }

    return false;
}

} // namespace

// ── Violation ordering ─────────────────────────────────────────

bool Violation::operator<(const Violation& rhs) const {
    std::string normL = ProjectFileFilter::normalisePath(file);
    std::string normR = ProjectFileFilter::normalisePath(rhs.file);
    if (normL != normR) return normL < normR;
    if (line != rhs.line) return line < rhs.line;
    if (col  != rhs.col)  return col  < rhs.col;
    return ruleId < rhs.ruleId;
}

// ── ViolationStore ─────────────────────────────────────────────

ViolationStore::ViolationStore(const std::string& projectRoot)
    : rawProjectRoot_(projectRoot), filter_(projectRoot) {}

void ViolationStore::addViolation(const Violation& v) {
    Violation canonV = v;
    canonV.file = ProjectFileFilter::canonicalisePath(v.file);

    // Skip files outside the project root.
    if (!filter_.isProjectFile(canonV.file)) {
        return;
    }

    std::string normFile = ProjectFileFilter::normalisePath(canonV.file);

    std::lock_guard<std::mutex> lock(mutex_);
    // Deduplicate by canonical (file, line, ruleId), collapsing repeated
    // reports from headers included under different path spellings across TUs.
    for (auto& existing : violations_) {
        if (existing.line   == canonV.line   &&
            existing.ruleId == canonV.ruleId &&
            ProjectFileFilter::normalisePath(existing.file) == normFile) {
            if (canonV < existing) {
                existing = std::move(canonV);
            }
            return;
        }
    }
    violations_.push_back(std::move(canonV));
}

void ViolationStore::addExcludedViolation(const Violation& v,
                                          const std::string& justification) {
    Violation canonV = v;
    canonV.file = ProjectFileFilter::canonicalisePath(v.file);

    if (!filter_.isProjectFile(canonV.file)) {
        return;
    }

    std::string normFile = ProjectFileFilter::normalisePath(canonV.file);

    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& existing : excludedViolations_) {
        if (existing.violation.line   == canonV.line   &&
            existing.violation.ruleId == canonV.ruleId &&
            ProjectFileFilter::normalisePath(existing.violation.file) == normFile) {
            if (canonV < existing.violation) {
                existing.violation     = std::move(canonV);
                existing.justification = justification;
            }
            return;
        }
    }
    excludedViolations_.push_back(ExcludedViolation{std::move(canonV), justification});
}

void ViolationStore::registerRule(const std::string& ruleId) {
    std::lock_guard<std::mutex> lock(mutex_);
    registeredRules_.insert(ruleId);
}

void ViolationStore::setScannedFiles(const std::vector<std::string>& files) {
    std::lock_guard<std::mutex> lock(mutex_);
    scannedFiles_.clear();
    std::set<std::string> seen;
    for (const auto& f : files) {
        std::string canon = ProjectFileFilter::canonicalisePath(f);
        std::string norm  = ProjectFileFilter::normalisePath(canon);
        if (!canon.empty() && seen.insert(norm).second) {
            scannedFiles_.push_back(std::move(canon));
        }
    }
}

std::string ViolationStore::healthStatusToString(FileHealthStatus status) {
    switch (status) {
        case FileHealthStatus::Clean:            return "clean";
        case FileHealthStatus::ParseDegraded:    return "parse-degraded";
        case FileHealthStatus::FailedOrTimedOut: return "failed-or-timed-out";
    }
    return "clean";
}

void ViolationStore::recordFileFailure(const std::string& file,
                                       const std::string& reason) {
    std::string canon = ProjectFileFilter::canonicalisePath(file);
    std::string display = canon.empty() ? file : canon;
    std::string norm = ProjectFileFilter::normalisePath(display);
    std::lock_guard<std::mutex> lock(mutex_);
    failedFiles_.emplace_back(display, reason);

    FileHealthRecord rec;
    rec.file   = display;
    rec.status = FileHealthStatus::FailedOrTimedOut;
    rec.reason = reason;
    if (!reason.empty()) {
        rec.diagnostics.push_back(reason);
    }
    fileHealthByNormPath_[norm] = std::move(rec);
}

void ViolationStore::recordCleanFile(const std::string& file, size_t warningCount) {
    std::string canon = ProjectFileFilter::canonicalisePath(file);
    std::string display = canon.empty() ? file : canon;
    std::string norm = ProjectFileFilter::normalisePath(display);
    std::lock_guard<std::mutex> lock(mutex_);
    // Never downgrade an already recorded failure/degradation for the same file.
    auto it = fileHealthByNormPath_.find(norm);
    if (it != fileHealthByNormPath_.end() && it->second.status != FileHealthStatus::Clean) {
        return;
    }
    FileHealthRecord rec;
    rec.file         = display;
    rec.status       = FileHealthStatus::Clean;
    rec.reason       = "Parsed cleanly";
    rec.errorCount   = 0;
    rec.warningCount = warningCount;
    fileHealthByNormPath_[norm] = std::move(rec);
}

void ViolationStore::recordParseDegradedFile(
    const std::string& file,
    size_t errorCount,
    size_t warningCount,
    const std::vector<std::string>& diagnostics) {
    std::string canon = ProjectFileFilter::canonicalisePath(file);
    std::string display = canon.empty() ? file : canon;
    std::string norm = ProjectFileFilter::normalisePath(display);
    std::lock_guard<std::mutex> lock(mutex_);

    FileHealthRecord rec;
    rec.file         = display;
    rec.status       = FileHealthStatus::ParseDegraded;
    rec.errorCount   = errorCount > 0 ? errorCount : std::max<size_t>(1, diagnostics.size());
    rec.warningCount = warningCount;
    rec.reason       = std::to_string(rec.errorCount) + " Clang parse/semantic error(s) — findings gated, NOT analyzed";
    rec.diagnostics  = diagnostics;
    if (rec.diagnostics.empty()) {
        rec.diagnostics.push_back(rec.reason);
    }
    fileHealthByNormPath_[norm] = std::move(rec);
}

ViolationStore::CoverageSummary ViolationStore::computeCoverageLocked() const {
    CoverageSummary cov;
    std::set<std::string> seenNorm;
    std::vector<std::string> orderedNorms;
    std::unordered_map<std::string, std::string> displayByNorm;

    for (const auto& f : scannedFiles_) {
        std::string norm = ProjectFileFilter::normalisePath(f);
        if (seenNorm.insert(norm).second) {
            orderedNorms.push_back(norm);
            displayByNorm[norm] = f;
        }
    }
    for (const auto& [norm, rec] : fileHealthByNormPath_) {
        if (seenNorm.insert(norm).second) {
            orderedNorms.push_back(norm);
            displayByNorm[norm] = rec.file;
        }
    }

    cov.totalFiles = orderedNorms.size();
    for (const auto& norm : orderedNorms) {
        auto it = fileHealthByNormPath_.find(norm);
        FileHealthRecord rec;
        if (it != fileHealthByNormPath_.end()) {
            rec = it->second;
        } else {
            rec.file   = displayByNorm[norm];
            rec.status = FileHealthStatus::Clean;
            rec.reason = "Parsed cleanly";
        }

        if (rec.status == FileHealthStatus::ParseDegraded) {
            ++cov.degradedFiles;
            cov.degradedRecords.push_back(rec);
            cov.notAnalyzedRecords.push_back(rec);
        } else if (rec.status == FileHealthStatus::FailedOrTimedOut) {
            ++cov.failedFiles;
            cov.failedRecords.push_back(rec);
            cov.notAnalyzedRecords.push_back(rec);
        } else {
            ++cov.analyzedFiles;
        }
        cov.allRecords.push_back(std::move(rec));
    }
    cov.notAnalyzedFiles = cov.degradedFiles + cov.failedFiles;
    return cov;
}

std::vector<FileHealthRecord> ViolationStore::getFileHealthRecords() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return computeCoverageLocked().allRecords;
}

std::vector<FileHealthRecord> ViolationStore::getParseDegradedFiles() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return computeCoverageLocked().degradedRecords;
}

size_t ViolationStore::getAnalyzedFileCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return computeCoverageLocked().analyzedFiles;
}

size_t ViolationStore::getNotAnalyzedFileCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return computeCoverageLocked().notAnalyzedFiles;
}

void ViolationStore::setReportTag(const std::string& tag) {
    std::lock_guard<std::mutex> lock(mutex_);
    reportTag_ = tag;
}

// ── Deviation governance & false-positive evaluation ───────────

bool ViolationStore::isDeviationAllowed(const std::string& ruleId) {
    if (const RuleInfo* info = findRuleInfo(ruleId)) {
        if (info->category == RuleCategory::Mandatory) {
            return false;
        }
    }
    return true;
}

bool ViolationStore::findInlineDeviation(const std::string& file,
                                         uint32_t line,
                                         const std::string& ruleId,
                                         std::string* outRationale) {
    if (file.empty() || line == 0 || ruleId.empty()) return false;
    if (!isDeviationAllowed(ruleId)) return false;

    const auto& lines = getFileLinesCached(file);
    if (lines.empty()) return false;

    std::string targetCanon = canonicalizeRuleId(ruleId);

    auto extractDeviationFromLine = [&](const std::string& srcLine,
                                        std::string* rationaleOut) -> bool {
        // Locate comment portion (`//` or `/*`).
        size_t commentPos = srcLine.find("//");
        bool isBlock = false;
        size_t blockPos = srcLine.find("/*");
        if (blockPos != std::string::npos &&
            (commentPos == std::string::npos || blockPos < commentPos)) {
            commentPos = blockPos;
            isBlock = true;
        }
        if (commentPos == std::string::npos) return false;

        std::string comment = srcLine.substr(commentPos + 2);
        if (isBlock) {
            size_t endBlock = comment.find("*/");
            if (endBlock != std::string::npos) {
                comment = comment.substr(0, endBlock);
            }
        }

        // Case-insensitive search for "MISRA-DEVIATION".
        std::string upper = comment;
        std::transform(upper.begin(), upper.end(), upper.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        const std::string tag = "MISRA-DEVIATION";
        size_t tagPos = upper.find(tag);
        if (tagPos == std::string::npos) return false;

        size_t pos = tagPos + tag.size();
        while (pos < comment.size() && std::isspace(static_cast<unsigned char>(comment[pos]))) {
            ++pos;
        }
        if (pos >= comment.size() || comment[pos] != '[') return false;
        size_t closeBracket = comment.find(']', pos + 1);
        if (closeBracket == std::string::npos) return false;

        std::string rawRule = comment.substr(pos + 1, closeBracket - (pos + 1));
        size_t rFirst = rawRule.find_first_not_of(" \t");
        if (rFirst == std::string::npos) return false;
        size_t rLast = rawRule.find_last_not_of(" \t");
        rawRule = rawRule.substr(rFirst, rLast - rFirst + 1);

        // Normalize rule ID in brackets; also accept short forms like "8-2-5" when ruleId is MISRA2023-8-2-5.
        std::string parsedCanon = canonicalizeRuleId(rawRule);
        bool matches = (parsedCanon == targetCanon);
        if (!matches && isMisra2023RuleId(targetCanon)) {
            std::string shortTail = targetCanon.size() > 10 ? targetCanon.substr(10) : "";
            std::string dotted = rawRule;
            std::replace(dotted.begin(), dotted.end(), '.', '-');
            if (!shortTail.empty() && dotted == shortTail) {
                matches = true;
            }
        }
        if (!matches) return false;

        // Require a ':' followed by a non-empty rationale.
        size_t colonPos = comment.find(':', closeBracket + 1);
        if (colonPos == std::string::npos) return false;

        std::string rationale = comment.substr(colonPos + 1);
        size_t f = rationale.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) return false;
        size_t l = rationale.find_last_not_of(" \t\r\n");
        rationale = rationale.substr(f, l - f + 1);
        if (rationale.empty()) return false;

        if (rationaleOut) {
            *rationaleOut = rationale;
        }
        return true;
    };

    // Check the offending line first, then the immediately preceding line.
    if (line >= 1 && line <= lines.size()) {
        if (extractDeviationFromLine(lines[line - 1], outRationale)) {
            return true;
        }
    }
    if (line >= 2 && (line - 1) <= lines.size()) {
        if (extractDeviationFromLine(lines[line - 2], outRationale)) {
            return true;
        }
    }
    return false;
}

bool ViolationStore::isFalsePositiveViolation(
    const Violation& v,
    std::string* outJustification) const {
    // 0. Documented inline MISRA deviation (Required / Advisory only; Mandatory cannot be deviated).
    if (honorDeviations_) {
        std::string rationale;
        if (findInlineDeviation(v.file, v.line, v.ruleId, &rationale)) {
            if (outJustification) {
                *outJustification =
                    "Documented deviation (" + v.ruleId + "): " + rationale;
            }
            return true;
        }
    }
    std::string srcLine = v.sourceLine;
    if (srcLine.empty()) {
        const auto& fileLines = getFileLinesCached(v.file);
        if (v.line >= 1 && v.line <= fileLines.size()) {
            srcLine = fileLines[v.line - 1];
        }
    }

    // 1. Qt signal emissions: `emit signalName(args)` is NOT a variable use.
    //    `emit` is a Qt macro that triggers a signal. Ignore any finding about
    //    a signal name under MISRA-0-1-6 and MISRA-0-1-3.
    if (v.ruleId == "MISRA-0-1-6" || v.ruleId == "MISRA-0-1-3") {
        std::string ident = extractQuotedIdentifier(v.message);
        std::string emittedSignal;
        if (isQtSignalEmissionLine(srcLine, &emittedSignal)) {
            std::string sigLabel = !ident.empty() ? ident : emittedSignal;
            if (outJustification) {
                *outJustification =
                    "Excluded under " + v.ruleId +
                    ": Qt signal emission — 'emit " + sigLabel +
                    "(...)' is a Qt macro that triggers a signal, not a variable use.";
            }
            return true;
        }
        if (!ident.empty()) {
            std::vector<std::string> projFiles =
                collectProjectFiles(rawProjectRoot_, scannedFiles_, v.file);
            std::unordered_set<std::string> sigNames =
                collectProjectSignalNames(projFiles);
            if (sigNames.count(ident) > 0) {
                if (outJustification) {
                    *outJustification =
                        "Excluded under " + v.ruleId +
                        ": Identifier '" + ident +
                        "' is a Qt signal name triggered via Qt signal emission ('emit'), not a variable.";
                }
                return true;
            }
        }
    }

    // 2. Q_OBJECT member variables reported as unused under MISRA-0-1-3:
    //    Member variables of a Q_OBJECT derived class that are used inside slots
    //    or via QObject macros may be reported as "declared but never read or written".
    //    Before reporting, verify the member is not actually used in the .cpp files.
    if (v.ruleId == "MISRA-0-1-3" &&
        (v.message.find("Member variable '") != std::string::npos ||
         v.message.find("declared but never read or written") != std::string::npos)) {
        std::string memberName = extractQuotedIdentifier(v.message);
        if (!memberName.empty() && isQObjectDerivedOrHeaderMember(v.file, v.line)) {
            std::vector<std::string> projFiles =
                collectProjectFiles(rawProjectRoot_, scannedFiles_, v.file);
            std::string usedAt;
            if (isMemberUsedInCppFiles(memberName, v.file, v.line, projFiles, &usedAt)) {
                if (outJustification) {
                    *outJustification =
                        "Excluded under MISRA-0-1-3: Member variable '" + memberName +
                        "' of Q_OBJECT derived class was verified to be used in " +
                        usedAt + " (inside a slot, method, or QObject macro).";
                }
                return true;
            }
        }
    }

    // 3. "!" on non-bool Qt expressions under MISRA-5-3-1:
    //    Operand of logical '!' does not have type bool on Qt idioms is a false
    //    positive. Qt API methods used this way are guaranteed to convert to bool.
    if (v.ruleId == "MISRA-5-3-1") {
        std::vector<std::string> projFiles =
            collectProjectFiles(rawProjectRoot_, scannedFiles_, v.file);
        std::string exprDesc;
        if (isQtBooleanIdiomLine(srcLine, v.file, projFiles, &exprDesc)) {
            if (outJustification) {
                *outJustification =
                    "Excluded under MISRA-5-3-1: Operand of logical '!' on Qt idiom (" +
                    (exprDesc.empty() ? srcLine : exprDesc) +
                    ") is guaranteed by the Qt API to convert to bool.";
            }
            return true;
        }
    }

    return false;
}

void ViolationStore::evaluateExclusionsAndPrecedence(
    std::vector<Violation>& vec,
    std::vector<ExcludedViolation>& excluded) const {
    // Build the set of parse-degraded / failed-or-timed-out files so neither
    // confirmed violations nor excluded findings can leak from unanalyzed TUs,
    // keeping exclusions and precedence consistent with TU health gating.
    std::unordered_set<std::string> gatedNormFiles;
    for (const auto& [norm, rec] : fileHealthByNormPath_) {
        if (rec.status != FileHealthStatus::Clean) {
            gatedNormFiles.insert(norm);
        }
    }
    for (const auto& [file, /*reason*/ _] : failedFiles_) {
        gatedNormFiles.insert(ProjectFileFilter::normalisePath(file));
    }

    if (!gatedNormFiles.empty()) {
        excluded.erase(
            std::remove_if(excluded.begin(), excluded.end(),
                           [&](const ExcludedViolation& ex) {
                               return gatedNormFiles.count(
                                          ProjectFileFilter::normalisePath(ex.violation.file)) > 0;
                           }),
            excluded.end());
    }

    std::vector<Violation> confirmed;
    confirmed.reserve(vec.size());

    auto addExcludedUnique = [&](const Violation& v, const std::string& reason) {
        std::string normFile = ProjectFileFilter::normalisePath(v.file);
        for (auto& ex : excluded) {
            if (ex.violation.line   == v.line   &&
                ex.violation.ruleId == v.ruleId &&
                ProjectFileFilter::normalisePath(ex.violation.file) == normFile) {
                if (v < ex.violation) {
                    ex.violation     = v;
                    ex.justification = reason;
                }
                return;
            }
        }
        excluded.push_back(ExcludedViolation{v, reason});
    };

    for (const auto& v : vec) {
        if (!gatedNormFiles.empty() &&
            gatedNormFiles.count(ProjectFileFilter::normalisePath(v.file)) > 0) {
            continue;
        }
        std::string reason;
        if (isFalsePositiveViolation(v, &reason)) {
            addExcludedUnique(v, reason);
        } else {
            confirmed.push_back(v);
        }
    }

    vec = std::move(confirmed);
    resolvePrecedenceOnVector(vec);
    std::sort(excluded.begin(), excluded.end());
}

// ── Precedence resolution ──────────────────────────────────────

int ViolationStore::getRulePrecedenceRank(const std::string& ruleId) {
    // MISRA C++:2023 rules: Mandatory (0) always outranks Required (1..10) and Advisory (12).
    if (isMisra2023RuleId(ruleId)) {
        if (const RuleInfo* info = findRuleInfo(ruleId)) {
            if (info->category == RuleCategory::Mandatory) {
                return 0;
            }
            if (info->category == RuleCategory::Advisory) {
                return 12;
            }
            // Required 2023 rules ranked by chapter group (skipping "MISRA2023-"):
            std::string canon = canonicalizeRuleId(ruleId);
            int chapter = extractRuleGroup(canon.size() > 10 ? canon.substr(10) : canon);
            switch (chapter) {
                case 18: return 1;  // Exceptions
                case 28: return 2;  // Standard library utilities (std::move / moved-from)
                case 21: return 2;  // C standard library safety (atoi / system)
                case 8:  return 3;  // Expressions / casts / lambdas
                case 7:  return 4;  // Numeric & bool conversions / nullptr
                case 6:  return 5;  // ODR / cross-TU / global vars / scope hiding
                case 19: return 6;  // Preprocessor
                case 13: return 7;  // Derived classes (virtual / override / final)
                case 12: return 7;  // Classes / unions
                case 9:  return 8;  // Statements / switch / [[noreturn]]
                case 0:  return 10; // Unreachable / unused
                default: return 9;
            }
        }
        return 12;
    }

    // MISRA C++:2008 precedence order from highest (1) to lowest (11):
    //  1. Rule 15
    //  2. Rule 18
    //  3. Rule 5
    //  4. Rule 3
    //  5. Rule 16
    //  6. Rule 7
    //  7. Rule 9
    //  8. Rule 11
    //  9. Rule 2
    // 10. Rule 6
    // 11. Rule 0
    switch (extractRuleGroup(ruleId)) {
        case 15: return 1;
        case 18: return 2;
        case 5:  return 3;
        case 3:  return 4;
        case 16: return 5;
        case 7:  return 6;
        case 9:  return 7;
        case 11: return 8;
        case 2:  return 9;
        case 6:  return 10;
        case 0:  return 11;
        default: return 12;
    }
}

bool ViolationStore::hasHigherPrecedence(const Violation& lhs, const Violation& rhs) {
    // Exception: Any Rule 0-1-x violation takes precedence over Rule 6-6-5.
    if (isRule01x(lhs.ruleId) && isRule665(rhs.ruleId)) return true;
    if (isRule665(lhs.ruleId) && isRule01x(rhs.ruleId)) return false;

    int lhsRank = getRulePrecedenceRank(lhs.ruleId);
    int rhsRank = getRulePrecedenceRank(rhs.ruleId);
    if (lhsRank != rhsRank) {
        return lhsRank < rhsRank;
    }
    return lhs < rhs;
}

void ViolationStore::resolvePrecedenceOnVector(std::vector<Violation>& vec) {
    if (vec.size() <= 1) {
        std::sort(vec.begin(), vec.end());
        return;
    }

    using LineKey = std::pair<std::string, uint32_t>;
    std::map<LineKey, std::vector<Violation>> byLine;

    for (const auto& v : vec) {
        LineKey key{ProjectFileFilter::normalisePath(v.file), v.line};
        byLine[key].push_back(v);
    }

    std::vector<Violation> resolved;
    resolved.reserve(byLine.size());

    for (auto& [key, group] : byLine) {
        if (group.size() == 1) {
            resolved.push_back(group.front());
            continue;
        }

        // Exception: If any Rule 0-1-x violation is present on this line,
        // suppress Rule 6-6-5 on this line.
        bool has01x = std::any_of(group.begin(), group.end(),
                                  [](const Violation& v) { return isRule01x(v.ruleId); });
        if (has01x) {
            group.erase(
                std::remove_if(group.begin(), group.end(),
                               [](const Violation& v) { return isRule665(v.ruleId); }),
                group.end());
        }

        auto bestIt = std::min_element(group.begin(), group.end(), hasHigherPrecedence);
        if (bestIt != group.end()) {
            resolved.push_back(*bestIt);
        }
    }

    std::sort(resolved.begin(), resolved.end());
    vec = std::move(resolved);
}

void ViolationStore::applyPrecedence() {
    std::lock_guard<std::mutex> lock(mutex_);
    evaluateExclusionsAndPrecedence(violations_, excludedViolations_);
}

bool ViolationStore::isRuleRegistered(const std::string& ruleId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return registeredRules_.count(ruleId) > 0;
}

// ── Report generation ──────────────────────────────────────────

std::string ViolationStore::getRuleDefinition(const std::string& ruleId) {
    if (const RuleInfo* info = findRuleInfo(ruleId)) {
        return info->title;
    }
    return ruleId;
}

std::string ViolationStore::normalizeRuleId(const std::string& ruleId) {
    return normalizeRuleIdForDisplay(ruleId);
}

namespace {

std::string trimWhitespace(const std::string& s) {
    size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

/// Remove embedded or trailing `[MISRA-...]` / `[<ruleId>]` tags from `text`
/// so that appending ` [<ruleId>]` at the end of a finding line produces
/// exactly one rule identifier tag.
std::string stripEmbeddedRuleTags(const std::string& text, const std::string& ruleId) {
    std::string out = text;

    auto eraseAllSubstr = [&](const std::string& needle) {
        if (needle.empty()) return;
        size_t pos = 0;
        while ((pos = out.find(needle, pos)) != std::string::npos) {
            out.erase(pos, needle.size());
        }
    };

    if (!ruleId.empty()) {
        eraseAllSubstr("[" + ruleId + "]");
        eraseAllSubstr("[" + ViolationStore::normalizeRuleId(ruleId) + "]");
    }

    // Also strip any generic `[MISRA-...]` or `[MISRA ...]` or `[MISRA2023-...]` tag.
    size_t pos = 0;
    while ((pos = out.find("[MISRA", pos)) != std::string::npos) {
        size_t closePos = out.find(']', pos + 6);
        if (closePos != std::string::npos && closePos - pos <= 36) {
            out.erase(pos, closePos - pos + 1);
        } else {
            pos += 6;
        }
    }

    return trimWhitespace(out);
}

/// Strip prefixes such as `-> Exclusion Justification [MISRA-...]:`,
/// `Exclusion Justification:`, `Exclude Justification:`, and
/// `Excluded under MISRA-...:` from `rawJust`, plus any embedded `[MISRA-...]`
/// tags, returning only the meaningful justification summary.
std::string cleanJustificationText(const std::string& rawJust, const std::string& ruleId) {
    std::string s = trimWhitespace(rawJust);

    if (s.rfind("->", 0) == 0) {
        s = trimWhitespace(s.substr(2));
    } else if (s.rfind("-&gt;", 0) == 0) {
        s = trimWhitespace(s.substr(5));
    }

    auto startsWithIgnoreCase = [](const std::string& str, const std::string& prefix) -> bool {
        if (str.size() < prefix.size()) return false;
        for (size_t i = 0; i < prefix.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(str[i])) !=
                std::tolower(static_cast<unsigned char>(prefix[i]))) {
                return false;
            }
        }
        return true;
    };

    if (startsWithIgnoreCase(s, "Exclusion Justification") ||
        startsWithIgnoreCase(s, "Exclude Justification")) {
        size_t colonPos = s.find(':');
        if (colonPos != std::string::npos) {
            s = trimWhitespace(s.substr(colonPos + 1));
        }
    }

    if (startsWithIgnoreCase(s, "Excluded under ")) {
        size_t colonPos = s.find(':');
        if (colonPos != std::string::npos) {
            s = trimWhitespace(s.substr(colonPos + 1));
        }
    }

    return stripEmbeddedRuleTags(s, ruleId);
}

} // namespace

void ViolationStore::printReportFor(
    std::ostream& os,
    const std::vector<Violation>& violations,
    const std::vector<ExcludedViolation>& excluded) const {
    // Partition registered/observed rules by standard (2008 vs. 2023) so
    // reports display the right standard heading and summary blocks while
    // keeping MISRA 2008-only output byte-for-byte identical.
    std::map<std::string, size_t> counts2008;
    std::map<std::string, size_t> counts2023;
    size_t total2008 = 0;
    size_t total2023 = 0;
    size_t mandatory2023 = 0;
    size_t required2023 = 0;

    for (const auto& ruleId : registeredRules_) {
        if (isMisra2023RuleId(ruleId)) {
            counts2023[ruleId] = 0;
        } else {
            counts2008[ruleId] = 0;
        }
    }
    for (const auto& v : violations) {
        if (isMisra2023RuleId(v.ruleId)) {
            counts2023[v.ruleId]++;
            total2023++;
            if (const RuleInfo* info = findRuleInfo(v.ruleId)) {
                if (info->category == RuleCategory::Mandatory) {
                    mandatory2023++;
                } else if (info->category == RuleCategory::Required) {
                    required2023++;
                }
            }
        } else {
            counts2008[v.ruleId]++;
            total2008++;
        }
    }

    const bool has2008 = !counts2008.empty();
    const bool has2023 = !counts2023.empty();
    const bool show2008 = has2008 || (!has2023 && defaultStandard_ == MisraStandard::Cpp2008);
    const bool show2023 = has2023 || (!has2008 && defaultStandard_ == MisraStandard::Cpp2023);

    // Header.
    os << "================================================================\n";
    if (show2023 && show2008) {
        os << "  MISRA C++:2008 / C++:2023 Static Analysis Report\n";
    } else if (show2023) {
        os << "  MISRA C++:2023 Static Analysis Report\n";
    } else {
        os << "  MISRA C++:2008 Static Analysis Report\n";
    }
    if (!reportTag_.empty()) {
        os << "  Tag: " << reportTag_ << "\n";
    }
    os << "================================================================\n\n";

    const CoverageSummary cov = computeCoverageLocked();

    // Scanned files.
    if (!scannedFiles_.empty()) {
        os << "Scanned files (" << scannedFiles_.size() << "):\n";
        for (const auto& f : scannedFiles_) {
            os << "  " << f << "\n";
        }
        os << "\n";
    }

    // Coverage summary (always shown whenever files were scanned or classified).
    if (cov.totalFiles > 0) {
        os << "Analysis Coverage: " << cov.analyzedFiles << "/" << cov.totalFiles
           << " file(s) analyzed cleanly";
        if (cov.notAnalyzedFiles > 0) {
            os << " (" << cov.degradedFiles << " parse-degraded, "
               << cov.failedFiles << " failed/timed-out — INCOMPLETE; NOT CLEAN)";
        }
        os << "\n\n";
    }

    // Failed, timed-out, or parse-degraded files (unmissable Not Analyzed section).
    if (cov.degradedFiles > 0) {
        constexpr size_t kMaxDisplayedDiags = 5;
        os << "Not Analyzed — Failed / Parse-Degraded files (" << cov.notAnalyzedFiles << "):\n";
        for (const auto& rec : cov.notAnalyzedRecords) {
            if (rec.status == FileHealthStatus::ParseDegraded) {
                os << "  [PARSE-DEGRADED] " << rec.file << "  (" << rec.reason << ")\n";
                size_t shown = std::min(rec.diagnostics.size(), kMaxDisplayedDiags);
                for (size_t i = 0; i < shown; ++i) {
                    os << "    - " << rec.diagnostics[i] << "\n";
                }
                if (rec.errorCount > shown) {
                    os << "    ... (+" << (rec.errorCount - shown)
                       << " more diagnostic(s))\n";
                }
            } else {
                os << "  [FAILED / TIMED-OUT] " << rec.file << "  [" << rec.reason << "]\n";
            }
        }
        os << "\n";
    } else if (!failedFiles_.empty()) {
        os << "Failed / Timed-out files (" << failedFiles_.size() << "):\n";
        for (const auto& [file, reason] : failedFiles_) {
            os << "  " << file << "  [" << reason << "]\n";
        }
        os << "\n";
    }

    // Per-rule summary (placed after Failed / Timed-out files and before Confirmed Findings).
    if (show2008) {
        os << "[" << total2008 << "] MISRA C++ 2008 (MISRA2008)\n";
        for (const auto& [ruleId, count] : counts2008) {
            os << "[" << count << "] " << getRuleDefinition(ruleId)
               << " (" << normalizeRuleId(ruleId) << ")\n";
        }
        os << "\n";
    }
    if (show2023) {
        os << "[" << total2023 << "] MISRA C++ 2023 (MISRA2023)"
           << " [Mandatory: " << mandatory2023
           << ", Required: " << required2023 << "]\n";
        for (const auto& [ruleId, count] : counts2023) {
            os << "[" << count << "] " << getRuleDefinition(ruleId)
               << " (" << normalizeRuleId(ruleId) << ")";
            if (const RuleInfo* info = findRuleInfo(ruleId)) {
                os << " [" << categoryToString(info->category) << "]";
            }
            os << "\n";
        }
        os << "\n";
    }

    // Section 1: Confirmed Findings (grouped by normalized file path).
    if (violations.empty()) {
        if (cov.notAnalyzedFiles > 0) {
            os << "Confirmed Findings: 0 violations in analyzed files "
               << "(INCOMPLETE — " << cov.notAnalyzedFiles << "/" << cov.totalFiles
               << " file(s) NOT analyzed due to parse errors or failures; NOT CLEAN).\n\n";
        } else {
            os << "Confirmed Findings: No violations found.\n\n";
        }
    } else {
        os << "Confirmed Findings — Violations (" << violations.size() << "):\n";
        os << std::string(72, '-') << "\n";

        struct ConfirmedFileGroup {
            std::string displayPath;
            std::vector<const Violation*> items;
        };
        std::vector<ConfirmedFileGroup> confirmedGroups;
        std::unordered_map<std::string, size_t> groupIdxByNormPath;

        for (const auto& v : violations) {
            std::string normPath = ProjectFileFilter::normalisePath(v.file);
            auto it = groupIdxByNormPath.find(normPath);
            if (it == groupIdxByNormPath.end()) {
                size_t idx = confirmedGroups.size();
                groupIdxByNormPath.emplace(normPath, idx);
                confirmedGroups.push_back(ConfirmedFileGroup{v.file, {&v}});
            } else {
                confirmedGroups[it->second].items.push_back(&v);
            }
        }

        for (size_t gi = 0; gi < confirmedGroups.size(); ++gi) {
            if (gi > 0) {
                os << "\n";
            }
            const auto& group = confirmedGroups[gi];
            os << group.displayPath << "\n";
            for (const Violation* v : group.items) {
                std::string cleanMsg = stripEmbeddedRuleTags(v->message, v->ruleId);
                os << v->line << ": " << cleanMsg << " [" << v->ruleId << "]\n";
            }
        }
        os << std::string(72, '-') << "\n\n";
    }

    // Section 2: Excluded Findings (grouped by normalized file path).
    os << "Excluded Findings (" << excluded.size() << "):\n";
    os << std::string(72, '-') << "\n";
    if (excluded.empty()) {
        os << "  None.\n";
    } else {
        struct ExcludedFileGroup {
            std::string displayPath;
            std::vector<const ExcludedViolation*> items;
        };
        std::vector<ExcludedFileGroup> excludedGroups;
        std::unordered_map<std::string, size_t> exGroupIdxByNormPath;

        for (const auto& ex : excluded) {
            std::string normPath = ProjectFileFilter::normalisePath(ex.violation.file);
            auto it = exGroupIdxByNormPath.find(normPath);
            if (it == exGroupIdxByNormPath.end()) {
                size_t idx = excludedGroups.size();
                exGroupIdxByNormPath.emplace(normPath, idx);
                excludedGroups.push_back(ExcludedFileGroup{ex.violation.file, {&ex}});
            } else {
                excludedGroups[it->second].items.push_back(&ex);
            }
        }

        for (size_t gi = 0; gi < excludedGroups.size(); ++gi) {
            if (gi > 0) {
                os << "\n";
            }
            const auto& group = excludedGroups[gi];
            os << group.displayPath << "\n";
            for (const ExcludedViolation* ex : group.items) {
                const auto& v = ex->violation;
                std::string cleanMsg = stripEmbeddedRuleTags(v.message, v.ruleId);
                std::string cleanJust = cleanJustificationText(ex->justification, v.ruleId);
                os << v.line << ": " << cleanMsg;
                if (!cleanJust.empty()) {
                    os << " " << cleanJust;
                }
                os << " [" << v.ruleId << "]\n";
            }
        }
    }
    os << std::string(72, '-') << "\n";

    if (!excluded.empty()) {
        std::map<std::string, size_t> excludedCounts;
        for (const auto& ex : excluded) {
            excludedCounts[ex.violation.ruleId]++;
        }
        os << "\nExcluded summary by rule:\n";
        for (const auto& [ruleId, count] : excludedCounts) {
            os << "  " << std::left << std::setw(20) << ruleId
               << count << " excluded finding" << (count == 1 ? "" : "s") << "\n";
        }
    }

    os << "\n  Total: " << violations.size() << " violation"
       << (violations.size() == 1 ? "" : "s")
       << " (" << excluded.size() << " excluded finding"
       << (excluded.size() == 1 ? "" : "s") << ")";
    if (cov.notAnalyzedFiles > 0) {
        os << " | Coverage: " << cov.analyzedFiles << "/" << cov.totalFiles
           << " analyzed (" << cov.degradedFiles << " parse-degraded, "
           << cov.failedFiles << " failed/timed-out — INCOMPLETE)";
    }
    os << "\n";
    os << "================================================================\n";
}

std::string ViolationStore::escapeHtml(const std::string& text) {
    std::string escaped;
    escaped.reserve(text.size() + text.size() / 8);
    for (char c : text) {
        switch (c) {
            case '&':  escaped.append("&amp;");  break;
            case '<':  escaped.append("&lt;");   break;
            case '>':  escaped.append("&gt;");   break;
            case '"':  escaped.append("&quot;"); break;
            default:   escaped.push_back(c);     break;
        }
    }
    return escaped;
}

std::string ViolationStore::escapeJson(const std::string& text) {
    std::string out;
    out.reserve(text.size() + text.size() / 8);
    for (unsigned char c : text) {
        switch (c) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b");  break;
            case '\f': out.append("\\f");  break;
            case '\n': out.append("\\n");  break;
            case '\r': out.append("\\r");  break;
            case '\t': out.append("\\t");  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out.append(buf);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

namespace {

std::string pathToFileUri(const std::string& rawPath) {
    std::string p = rawPath;
    std::replace(p.begin(), p.end(), '\\', '/');
    std::string encoded;
    encoded.reserve(p.size() + 16);
    if (!p.empty() && p[0] == '/') {
        encoded = "file://";
    } else {
        encoded = "file:///";
    }
    for (unsigned char c : p) {
        if (c == ' ') {
            encoded.append("%20");
        } else if (c == '#') {
            encoded.append("%23");
        } else if (c == '%') {
            encoded.append("%25");
        } else {
            encoded.push_back(static_cast<char>(c));
        }
    }
    return encoded;
}

std::string sarifLevelForRule(const std::string& ruleId) {
    if (const RuleInfo* info = findRuleInfo(ruleId)) {
        switch (info->category) {
            case RuleCategory::Mandatory: return "error";
            case RuleCategory::Required:  return "warning";
            case RuleCategory::Advisory:  return "note";
        }
    }
    return "warning";
}

} // namespace

std::string ViolationStore::renderJsonReport() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Violation> violations = violations_;
    std::vector<ExcludedViolation> excluded = excludedViolations_;
    evaluateExclusionsAndPrecedence(violations, excluded);

    std::map<std::string, size_t> countsByRule;
    for (const auto& r : registeredRules_) {
        countsByRule[r] = 0;
    }
    for (const auto& v : violations) {
        countsByRule[v.ruleId]++;
    }

    const CoverageSummary cov = computeCoverageLocked();

    std::ostringstream os;
    os << "{\n";
    os << "  \"tool\": \"misra_checker\",\n";
    os << "  \"tag\": \"" << escapeJson(reportTag_) << "\",\n";
    os << "  \"projectRoot\": \"" << escapeJson(rawProjectRoot_) << "\",\n";
    os << "  \"summary\": {\n";
    os << "    \"totalViolations\": " << violations.size() << ",\n";
    os << "    \"totalExcluded\": " << excluded.size() << ",\n";
    os << "    \"scannedFileCount\": " << cov.totalFiles << ",\n";
    os << "    \"analyzedFileCount\": " << cov.analyzedFiles << ",\n";
    os << "    \"parseDegradedFileCount\": " << cov.degradedFiles << ",\n";
    os << "    \"failedFileCount\": " << cov.failedFiles << ",\n";
    os << "    \"notAnalyzedFileCount\": " << cov.notAnalyzedFiles << ",\n";
    os << "    \"analysisComplete\": " << (cov.notAnalyzedFiles == 0 ? "true" : "false") << ",\n";
    os << "    \"coverageRatio\": \"" << cov.analyzedFiles << "/" << cov.totalFiles << "\",\n";
    os << "    \"byRule\": {\n";
    size_t rIdx = 0;
    for (const auto& [ruleId, count] : countsByRule) {
        os << "      \"" << escapeJson(ruleId) << "\": " << count
           << (++rIdx < countsByRule.size() ? "," : "") << "\n";
    }
    os << "    }\n";
    os << "  },\n";

    os << "  \"scannedFiles\": [";
    for (size_t i = 0; i < scannedFiles_.size(); ++i) {
        if (i > 0) os << ", ";
        os << "\n    \"" << escapeJson(scannedFiles_[i]) << "\"";
    }
    if (!scannedFiles_.empty()) os << "\n  ";
    os << "],\n";

    auto emitHealthArray = [&](const std::vector<FileHealthRecord>& recs) {
        os << "[";
        for (size_t i = 0; i < recs.size(); ++i) {
            const auto& r = recs[i];
            if (i > 0) os << ",";
            os << "\n    {\n";
            os << "      \"file\": \"" << escapeJson(r.file) << "\",\n";
            os << "      \"status\": \"" << healthStatusToString(r.status) << "\",\n";
            os << "      \"reason\": \"" << escapeJson(r.reason) << "\",\n";
            os << "      \"errorCount\": " << r.errorCount << ",\n";
            os << "      \"warningCount\": " << r.warningCount << ",\n";
            os << "      \"diagnostics\": [";
            for (size_t d = 0; d < r.diagnostics.size(); ++d) {
                if (d > 0) os << ", ";
                os << "\"" << escapeJson(r.diagnostics[d]) << "\"";
            }
            os << "]\n";
            os << "    }";
        }
        if (!recs.empty()) os << "\n  ";
        os << "]";
    };

    os << "  \"parseDegradedFiles\": ";
    emitHealthArray(cov.degradedRecords);
    os << ",\n";

    os << "  \"failedFiles\": ";
    emitHealthArray(cov.failedRecords);
    os << ",\n";

    os << "  \"fileHealth\": ";
    emitHealthArray(cov.allRecords);
    os << ",\n";

    os << "  \"violations\": [";
    for (size_t i = 0; i < violations.size(); ++i) {
        const auto& v = violations[i];
        const RuleInfo* info = findRuleInfo(v.ruleId);
        std::string stdStr = info ? standardToString(info->standard)
                                  : (isMisra2023RuleId(v.ruleId) ? "MISRA C++:2023" : "MISRA C++:2008");
        std::string catStr = info ? categoryToString(info->category) : "Required";
        std::string cleanMsg = stripEmbeddedRuleTags(v.message, v.ruleId);

        if (i > 0) os << ",";
        os << "\n    {\n";
        os << "      \"file\": \"" << escapeJson(v.file) << "\",\n";
        os << "      \"line\": " << v.line << ",\n";
        os << "      \"col\": " << v.col << ",\n";
        os << "      \"ruleId\": \"" << escapeJson(v.ruleId) << "\",\n";
        os << "      \"standard\": \"" << escapeJson(stdStr) << "\",\n";
        os << "      \"category\": \"" << escapeJson(catStr) << "\",\n";
        os << "      \"message\": \"" << escapeJson(cleanMsg) << "\"\n";
        os << "    }";
    }
    if (!violations.empty()) os << "\n  ";
    os << "],\n";

    os << "  \"excluded\": [";
    for (size_t i = 0; i < excluded.size(); ++i) {
        const auto& ex = excluded[i];
        const auto& v = ex.violation;
        const RuleInfo* info = findRuleInfo(v.ruleId);
        std::string stdStr = info ? standardToString(info->standard)
                                  : (isMisra2023RuleId(v.ruleId) ? "MISRA C++:2023" : "MISRA C++:2008");
        std::string catStr = info ? categoryToString(info->category) : "Required";
        std::string cleanMsg = stripEmbeddedRuleTags(v.message, v.ruleId);
        std::string cleanJust = cleanJustificationText(ex.justification, v.ruleId);

        if (i > 0) os << ",";
        os << "\n    {\n";
        os << "      \"file\": \"" << escapeJson(v.file) << "\",\n";
        os << "      \"line\": " << v.line << ",\n";
        os << "      \"col\": " << v.col << ",\n";
        os << "      \"ruleId\": \"" << escapeJson(v.ruleId) << "\",\n";
        os << "      \"standard\": \"" << escapeJson(stdStr) << "\",\n";
        os << "      \"category\": \"" << escapeJson(catStr) << "\",\n";
        os << "      \"message\": \"" << escapeJson(cleanMsg) << "\",\n";
        os << "      \"justification\": \"" << escapeJson(cleanJust) << "\"\n";
        os << "    }";
    }
    if (!excluded.empty()) os << "\n  ";
    os << "]\n";
    os << "}\n";
    return os.str();
}

std::string ViolationStore::renderSarifReport() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Violation> violations = violations_;
    std::vector<ExcludedViolation> excluded = excludedViolations_;
    evaluateExclusionsAndPrecedence(violations, excluded);

    // Collect all rules referenced by registration, confirmed violations, or excluded findings.
    std::set<std::string> allRuleIds = registeredRules_;
    for (const auto& v : violations) allRuleIds.insert(v.ruleId);
    for (const auto& ex : excluded) allRuleIds.insert(ex.violation.ruleId);

    std::ostringstream os;
    os << "{\n";
    os << "  \"$schema\": \"https://json.schemastore.org/sarif-2.1.0.json\",\n";
    os << "  \"version\": \"2.1.0\",\n";
    os << "  \"runs\": [\n";
    os << "    {\n";
    os << "      \"tool\": {\n";
    os << "        \"driver\": {\n";
    os << "          \"name\": \"misra_checker\",\n";
    os << "          \"informationUri\": \"https://www.misra.org.uk/\",\n";
    os << "          \"rules\": [";

    size_t ruleIdx = 0;
    for (const auto& ruleId : allRuleIds) {
        const RuleInfo* info = findRuleInfo(ruleId);
        std::string title = info ? info->title : ruleId;
        std::string desc = info ? info->description : title;
        std::string stdStr = info ? standardToString(info->standard)
                                  : (isMisra2023RuleId(ruleId) ? "MISRA C++:2023" : "MISRA C++:2008");
        std::string catStr = info ? categoryToString(info->category) : "Required";
        std::string level = sarifLevelForRule(ruleId);

        if (ruleIdx++ > 0) os << ",";
        os << "\n            {\n";
        os << "              \"id\": \"" << escapeJson(ruleId) << "\",\n";
        os << "              \"name\": \"" << escapeJson(normalizeRuleId(ruleId)) << "\",\n";
        os << "              \"shortDescription\": { \"text\": \"" << escapeJson(title) << "\" },\n";
        os << "              \"fullDescription\": { \"text\": \"" << escapeJson(desc) << "\" },\n";
        os << "              \"defaultConfiguration\": { \"level\": \"" << level << "\" },\n";
        os << "              \"properties\": {\n";
        os << "                \"standard\": \"" << escapeJson(stdStr) << "\",\n";
        os << "                \"category\": \"" << escapeJson(catStr) << "\"\n";
        os << "              }\n";
        os << "            }";
    }
    if (!allRuleIds.empty()) os << "\n          ";
    os << "]\n";
    os << "        }\n";
    os << "      },\n";

    os << "      \"results\": [";
    size_t resCount = 0;

    auto emitSarifResult = [&](const Violation& v, const std::string* suppressionJust) {
        if (resCount++ > 0) os << ",";
        std::string cleanMsg = stripEmbeddedRuleTags(v.message, v.ruleId);
        uint32_t startLine = v.line > 0 ? v.line : 1;
        uint32_t startCol  = v.col > 0 ? v.col : 1;
        os << "\n        {\n";
        os << "          \"ruleId\": \"" << escapeJson(v.ruleId) << "\",\n";
        os << "          \"level\": \"" << sarifLevelForRule(v.ruleId) << "\",\n";
        os << "          \"message\": { \"text\": \"" << escapeJson(cleanMsg) << "\" },\n";
        os << "          \"locations\": [\n";
        os << "            {\n";
        os << "              \"physicalLocation\": {\n";
        os << "                \"artifactLocation\": { \"uri\": \""
           << escapeJson(pathToFileUri(v.file)) << "\" },\n";
        os << "                \"region\": { \"startLine\": " << startLine
           << ", \"startColumn\": " << startCol << " }\n";
        os << "              }\n";
        os << "            }\n";
        os << "          ]";
        if (suppressionJust != nullptr) {
            std::string cleanJust = cleanJustificationText(*suppressionJust, v.ruleId);
            os << ",\n          \"suppressions\": [\n";
            os << "            {\n";
            os << "              \"kind\": \"inSource\",\n";
            os << "              \"status\": \"accepted\",\n";
            os << "              \"justification\": \"" << escapeJson(cleanJust) << "\"\n";
            os << "            }\n";
            os << "          ]\n";
        } else {
            os << "\n";
        }
        os << "        }";
    };

    for (const auto& v : violations) {
        emitSarifResult(v, nullptr);
    }
    for (const auto& ex : excluded) {
        emitSarifResult(ex.violation, &ex.justification);
    }

    if (resCount > 0) os << "\n      ";
    os << "],\n";

    const CoverageSummary cov = computeCoverageLocked();
    os << "      \"invocations\": [\n";
    os << "        {\n";
    os << "          \"executionSuccessful\": "
       << (cov.notAnalyzedFiles == 0 ? "true" : "false") << ",\n";
    os << "          \"toolExecutionNotifications\": [";
    for (size_t i = 0; i < cov.notAnalyzedRecords.size(); ++i) {
        const auto& rec = cov.notAnalyzedRecords[i];
        std::string notifId = (rec.status == FileHealthStatus::ParseDegraded)
                                  ? "MISRA-TU-PARSE-DEGRADED"
                                  : "MISRA-TU-FAILED";
        std::string msgText = "[" + healthStatusToString(rec.status) + "] " +
                              rec.file + ": " + rec.reason;
        size_t shown = std::min<size_t>(rec.diagnostics.size(), 3);
        for (size_t d = 0; d < shown; ++d) {
            msgText += " | " + rec.diagnostics[d];
        }
        if (i > 0) os << ",";
        os << "\n            {\n";
        os << "              \"descriptor\": { \"id\": \"" << notifId << "\" },\n";
        os << "              \"level\": \"error\",\n";
        os << "              \"message\": { \"text\": \"" << escapeJson(msgText) << "\" }\n";
        os << "            }";
    }
    if (!cov.notAnalyzedRecords.empty()) os << "\n          ";
    os << "]\n";
    os << "        }\n";
    os << "      ]\n";
    os << "    }\n";
    os << "  ]\n";
    os << "}\n";
    return os.str();
}

bool ViolationStore::writeJsonReport(const std::string& outputPath) const {
    if (outputPath.empty()) return false;
    std::string fullPath = ProjectFileFilter::canonicalisePath(outputPath);
    if (fullPath.empty()) fullPath = outputPath;
    return writeFileAtomically(fullPath, renderJsonReport());
}

bool ViolationStore::writeSarifReport(const std::string& outputPath) const {
    if (outputPath.empty()) return false;
    std::string fullPath = ProjectFileFilter::canonicalisePath(outputPath);
    if (fullPath.empty()) fullPath = outputPath;
    return writeFileAtomically(fullPath, renderSarifReport());
}

std::string ViolationStore::resolveDirectoryName(
    const std::vector<Violation>& violations,
    const std::vector<ExcludedViolation>& excluded) const {
    auto extractLeafDirName = [](const std::string& dirPath) -> std::string {
        std::string trimmed = dirPath;
        while (!trimmed.empty() && (trimmed.back() == '\\' || trimmed.back() == '/')) {
            trimmed.pop_back();
        }
        if (trimmed.empty()) return "";
        fs::path p(trimmed);
        std::string name = p.filename().string();
        if (!name.empty() && name != "." && name != "..") {
            return name;
        }
        std::string canon = ProjectFileFilter::canonicalisePath(trimmed);
        if (!canon.empty()) {
            std::string canonTrim = canon;
            while (!canonTrim.empty() &&
                   (canonTrim.back() == '\\' || canonTrim.back() == '/')) {
                canonTrim.pop_back();
            }
            std::string canonName = fs::path(canonTrim).filename().string();
            if (!canonName.empty() && canonName != "." && canonName != "..") {
                return canonName;
            }
            return canonTrim;
        }
        return trimmed;
    };

    if (!rawProjectRoot_.empty()) {
        std::string name = extractLeafDirName(rawProjectRoot_);
        if (!name.empty()) return name;
    }

    auto extractParentDirName = [&](const std::string& filePath) -> std::string {
        if (filePath.empty()) return "";
        std::string parent = fs::path(filePath).parent_path().string();
        if (!parent.empty()) {
            std::string name = extractLeafDirName(parent);
            if (!name.empty()) return name;
        }
        std::string canon = ProjectFileFilter::canonicalisePath(filePath);
        if (!canon.empty()) {
            std::string canonParent = fs::path(canon).parent_path().string();
            std::string name = extractLeafDirName(canonParent);
            if (!name.empty()) return name;
        }
        return "";
    };

    if (!scannedFiles_.empty()) {
        std::string name = extractParentDirName(scannedFiles_.front());
        if (!name.empty()) return name;
    }
    if (!violations.empty()) {
        std::string name = extractParentDirName(violations.front().file);
        if (!name.empty()) return name;
    }
    if (!excluded.empty()) {
        std::string name = extractParentDirName(excluded.front().violation.file);
        if (!name.empty()) return name;
    }

    std::error_code ec;
    fs::path cwd = fs::current_path(ec);
    if (!ec) {
        std::string name = extractLeafDirName(cwd.string());
        if (!name.empty()) return name;
    }
    return "Project";
}

void ViolationStore::printHtmlReportFor(
    std::ostream& os,
    const std::string& plainTextReport,
    const std::vector<Violation>& violations,
    const std::vector<ExcludedViolation>& excluded) const {
    const CoverageSummary cov = computeCoverageLocked();
    std::string dirName = escapeHtml(resolveDirectoryName(violations, excluded));
    os << "<!DOCTYPE html>\n"
       << "<html lang=\"en\">\n"
       << "<head>\n"
       << "  <meta charset=\"UTF-8\">\n"
       << "  <title>Static Analysis for " << dirName << "</title>\n"
       << "</head>\n"
       << "<body>\n"
       << "  <h1>Static Analysis for " << dirName << "</h1>\n"
       << "  <p>Total: " << violations.size() << " violations, "
       << excluded.size() << " excluded findings</p>\n";
    if (cov.totalFiles > 0) {
        os << "  <p>Coverage: <strong>" << cov.analyzedFiles << "/" << cov.totalFiles
           << "</strong> file(s) analyzed cleanly";
        if (cov.notAnalyzedFiles > 0) {
            os << " &mdash; <strong style=\"color:#b52b27;\">INCOMPLETE ("
               << cov.degradedFiles << " parse-degraded, "
               << cov.failedFiles << " failed/timed-out; NOT CLEAN)</strong>";
        }
        os << "</p>\n";
    }
    if (cov.notAnalyzedFiles > 0) {
        constexpr size_t kMaxHtmlDiags = 5;
        os << "  <div role=\"alert\" style=\"background:#fff3cd;border:2px solid #d9534f;"
           << "color:#721c24;padding:12px 16px;margin:12px 0;font-family:sans-serif;\">\n"
           << "    <strong>NOT ANALYZED (" << cov.notAnalyzedFiles << "/" << cov.totalFiles
           << " file(s)):</strong> Findings from parse-degraded or failed translation units "
           << "were gated and excluded from confirmed violations. Unanalyzed files must NOT "
           << "be treated as clean.\n"
           << "    <ul>\n";
        for (const auto& rec : cov.notAnalyzedRecords) {
            std::string badge = (rec.status == FileHealthStatus::ParseDegraded)
                                    ? "[PARSE-DEGRADED]"
                                    : "[FAILED / TIMED-OUT]";
            os << "      <li><strong>" << badge << "</strong> "
               << escapeHtml(rec.file) << " &mdash; " << escapeHtml(rec.reason);
            if (!rec.diagnostics.empty()) {
                os << "<ul>";
                size_t shown = std::min(rec.diagnostics.size(), kMaxHtmlDiags);
                for (size_t i = 0; i < shown; ++i) {
                    os << "<li><code>" << escapeHtml(rec.diagnostics[i]) << "</code></li>";
                }
                if (rec.errorCount > shown) {
                    os << "<li>... (+" << (rec.errorCount - shown)
                       << " more diagnostic(s))</li>";
                }
                os << "</ul>";
            }
            os << "</li>\n";
        }
        os << "    </ul>\n"
           << "  </div>\n";
    }
    os << "  <pre>" << escapeHtml(plainTextReport) << "</pre>\n"
       << "</body>\n"
       << "</html>\n";
}

bool ViolationStore::writeFileAtomically(const std::string& outputPath,
                                         const std::string& content) {
    if (outputPath.empty()) return false;

    // Ensure the parent output directory exists before writing.
    std::error_code dirEc;
    fs::path parentDir = fs::path(outputPath).parent_path();
    if (!parentDir.empty() && !fs::exists(parentDir, dirEc)) {
        fs::create_directories(parentDir, dirEc);
    }

    std::string tmpPath = outputPath + ".tmp";
    {
        std::ofstream tmpOut(tmpPath, std::ios::out | std::ios::trunc);
        if (tmpOut.is_open()) {
            tmpOut << content;
            tmpOut.flush();
            if (tmpOut.good()) {
                tmpOut.close();
                std::error_code ec;
                std::filesystem::rename(tmpPath, outputPath, ec);
                if (!ec) {
                    return true;
                }
                std::filesystem::remove(tmpPath, ec);
            }
        }
    }

    std::ofstream ofs(outputPath, std::ios::out | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << content;
    ofs.flush();
    return ofs.good();
}

void ViolationStore::writeSnapshotReport(const std::string& outputPath) const {
    if (outputPath.empty()) return;

    std::string htmlContent;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<Violation> snapshot = violations_;
        std::vector<ExcludedViolation> excludedSnapshot = excludedViolations_;
        evaluateExclusionsAndPrecedence(snapshot, excludedSnapshot);

        std::ostringstream plainOss;
        printReportFor(plainOss, snapshot, excludedSnapshot);

        std::ostringstream htmlOss;
        printHtmlReportFor(htmlOss, plainOss.str(), snapshot, excludedSnapshot);
        htmlContent = htmlOss.str();
    }

    writeFileAtomically(outputPath, htmlContent);
}

size_t ViolationStore::finalize(const std::string& outputPath) {
    std::string plainTextReport;
    std::string htmlReport;
    size_t total = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        evaluateExclusionsAndPrecedence(violations_, excludedViolations_);
        total = violations_.size();

        std::ostringstream plainOss;
        printReportFor(plainOss, violations_, excludedViolations_);
        plainTextReport = plainOss.str();

        std::ostringstream htmlOss;
        printHtmlReportFor(htmlOss, plainTextReport, violations_, excludedViolations_);
        htmlReport = htmlOss.str();
    }

    // Console output (plain text).
    std::cout << plainTextReport;

    // File output (HTML).
    std::string fullOutputPath = ProjectFileFilter::canonicalisePath(outputPath);
    if (fullOutputPath.empty()) {
        fullOutputPath = outputPath;
    }
    if (writeFileAtomically(fullOutputPath, htmlReport)) {
        std::string resolvedWrittenPath = ProjectFileFilter::canonicalisePath(fullOutputPath);
        if (resolvedWrittenPath.empty()) {
            resolvedWrittenPath = fullOutputPath;
        }
        std::cout << "\nReport written to: " << resolvedWrittenPath << "\n";
    } else {
        std::cerr << "Warning: could not write report to " << fullOutputPath << "\n";
    }

    return total;
}

} // namespace misra
