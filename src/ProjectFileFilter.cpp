#include "ProjectFileFilter.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <unordered_map>

namespace misra {

namespace {

std::string trimAscii(const std::string& s) {
    size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

/// Simple wildcard matcher supporting `*` (0 or more chars) and `?` (1 char).
/// Safe under `_HAS_EXCEPTIONS=0` (no std::regex).
bool wildcardMatch(const std::string& text, const std::string& pattern) {
    size_t ti = 0, pi = 0;
    size_t starIdx = std::string::npos;
    size_t matchIdx = 0;

    while (ti < text.size()) {
        if (pi < pattern.size() && (pattern[pi] == '?' || pattern[pi] == text[ti])) {
            ++ti;
            ++pi;
        } else if (pi < pattern.size() && pattern[pi] == '*') {
            starIdx = pi;
            matchIdx = ti;
            ++pi;
        } else if (starIdx != std::string::npos) {
            pi = starIdx + 1;
            ++matchIdx;
            ti = matchIdx;
        } else {
            return false;
        }
    }
    while (pi < pattern.size() && pattern[pi] == '*') {
        ++pi;
    }
    return pi == pattern.size();
}

} // namespace

ProjectFileFilter::ProjectFileFilter(const std::string& root)
    : root_(root.empty() ? "" : normalisePath(root)) {}

void ProjectFileFilter::addExcludePattern(const std::string& pattern) {
    if (pattern.empty()) return;
    size_t start = 0;
    while (start <= pattern.size()) {
        size_t sep = pattern.find_first_of(",;", start);
        std::string part = (sep == std::string::npos)
            ? pattern.substr(start)
            : pattern.substr(start, sep - start);
        part = trimAscii(part);
        if (!part.empty()) {
            std::replace(part.begin(), part.end(), '\\', '/');
#ifdef _WIN32
            part = toLowerCopy(std::move(part));
#endif
            if (std::find(excludePatterns_.begin(), excludePatterns_.end(), part) ==
                excludePatterns_.end()) {
                excludePatterns_.push_back(std::move(part));
            }
        }
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
}

void ProjectFileFilter::addExcludePatterns(const std::vector<std::string>& patterns) {
    for (const auto& p : patterns) {
        addExcludePattern(p);
    }
}

bool ProjectFileFilter::isExcludedByUserPattern(const std::string& filePath) const {
    if (excludePatterns_.empty() || filePath.empty()) return false;

    std::string fullNorm = normalisePath(filePath);
    if (fullNorm.empty()) return false;

    size_t lastSlash = fullNorm.find_last_of('/');
    std::string fileName = (lastSlash == std::string::npos)
        ? fullNorm
        : fullNorm.substr(lastSlash + 1);

    std::string relNoLead = fullNorm;
    if (!root_.empty() &&
        fullNorm.size() > root_.size() &&
        fullNorm.compare(0, root_.size(), root_) == 0 &&
        fullNorm[root_.size()] == '/') {
        relNoLead = fullNorm.substr(root_.size() + 1);
    }
    std::string relWithLead = "/" + relNoLead;
    std::string fullPadded  = "/" + fullNorm + "/";
    std::string relPadded   = relWithLead + "/";

    for (const std::string& pat : excludePatterns_) {
        bool hasWildcard = (pat.find('*') != std::string::npos) ||
                           (pat.find('?') != std::string::npos);
        bool hasSlash    = (pat.find('/') != std::string::npos);

        if (hasWildcard) {
            if (hasSlash) {
                if (wildcardMatch(relWithLead, pat) ||
                    wildcardMatch(relNoLead, pat) ||
                    wildcardMatch(fullNorm, pat) ||
                    wildcardMatch(relWithLead, "*" + pat + "*")) {
                    return true;
                }
            } else {
                if (wildcardMatch(fileName, pat)) {
                    return true;
                }
            }
        } else if (!hasSlash) {
            // Exact filename or single path segment (e.g. "test.h" or "mock").
            if (fileName == pat) {
                return true;
            }
            std::string seg = "/" + pat + "/";
            if (relPadded.find(seg) != std::string::npos ||
                fullPadded.find(seg) != std::string::npos) {
                return true;
            }
        } else {
            // Directory, relative path, or full path prefix/segment.
            std::string cleanPat = pat;
            while (!cleanPat.empty() && cleanPat.front() == '/') cleanPat.erase(cleanPat.begin());
            while (!cleanPat.empty() && cleanPat.back() == '/') cleanPat.pop_back();
            if (cleanPat.empty()) continue;

            // Check rooted full path match (e.g. "c:/repo/src/exclude").
            if (pat.size() >= 2 && pat[1] == ':') {
                std::string patFull = normalisePath(pat);
                if (fullNorm == patFull ||
                    (fullNorm.size() > patFull.size() &&
                     fullNorm.compare(0, patFull.size(), patFull) == 0 &&
                     fullNorm[patFull.size()] == '/')) {
                    return true;
                }
            }

            if (relNoLead == cleanPat ||
                (relNoLead.size() > cleanPat.size() &&
                 relNoLead.compare(0, cleanPat.size(), cleanPat) == 0 &&
                 relNoLead[cleanPat.size()] == '/')) {
                return true;
            }

            std::string seg = "/" + cleanPat + "/";
            if (relPadded.find(seg) != std::string::npos ||
                fullPadded.find(seg) != std::string::npos) {
                return true;
            }
        }
    }

    return false;
}

std::string ProjectFileFilter::canonicalisePath(const std::string& path) {
    if (path.empty()) return "";

    thread_local std::unordered_map<std::string, std::string> cache;
    auto it = cache.find(path);
    if (it != cache.end()) {
        return it->second;
    }

    std::error_code ec;
    std::filesystem::path p(path);
    std::filesystem::path canon;
    if (std::filesystem::exists(p, ec)) {
        ec.clear();
        canon = std::filesystem::weakly_canonical(p, ec);
        if (ec || canon.empty()) {
            ec.clear();
            canon = std::filesystem::absolute(p, ec).lexically_normal();
        } else {
            canon = canon.lexically_normal();
        }
    } else if (p.has_parent_path()) {
        ec.clear();
        if (p.is_absolute()) {
            canon = std::filesystem::weakly_canonical(p, ec);
            if (ec || canon.empty()) {
                canon = p.lexically_normal();
            } else {
                canon = canon.lexically_normal();
            }
        } else {
            canon = p.lexically_normal();
        }
    } else {
        canon = p.lexically_normal();
    }

    std::string result = canon.make_preferred().string();
#ifdef _WIN32
    if (result.size() >= 2 && result[1] == ':') {
        result[0] = static_cast<char>(
            std::toupper(static_cast<unsigned char>(result[0])));
    }
#endif
    while (result.size() > 3 &&
           (result.back() == '\\' || result.back() == '/')) {
        result.pop_back();
    }

    cache.emplace(path, result);
    return result;
}

std::string ProjectFileFilter::normalisePath(const std::string& path) {
    if (path.empty()) return "";

    thread_local std::unordered_map<std::string, std::string> normCache;
    auto it = normCache.find(path);
    if (it != normCache.end()) {
        return it->second;
    }

    std::string result = canonicalisePath(path);
    // Convert backslashes to forward slashes for consistency.
    std::replace(result.begin(), result.end(), '\\', '/');
    // Lowercase on Windows for case-insensitive comparison.
#ifdef _WIN32
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
#endif
    // Remove trailing slash.
    if (!result.empty() && result.back() == '/') {
        result.pop_back();
    }

    normCache.emplace(path, result);
    return result;
}

bool ProjectFileFilter::isExcludedExtension(const std::string& path) {
    if (path.empty()) return false;
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    return ext == ".cxx" || ext == ".hpp";
}

bool ProjectFileFilter::isExcludedExternalOrThirdPartyPath(const std::string& path) {
    if (path.empty()) return true;
    if (path.front() == '<') return true; // <built-in>, <command line>, <scratch space>
    if (isExcludedExtension(path)) return true;

    std::string norm = normalisePath(path);
    if (norm.empty() || norm.front() == '<') return true;

    // Pad with leading and trailing '/' for exact directory segment matching.
    std::string padded = "/" + norm + "/";

    static const char* const kExcludedSegments[] = {
        // Compiler builtin & LLVM/Clang internal headers
        "/lib/clang/",
        "/llvm/include/",
        "/clang/include/",
        // MSVC toolchain directories
        "/microsoft visual studio/",
        "/vc/tools/msvc/",
        "/vc/auxiliary/",
        "/vc/include/",
        "/atlmfc/",
        // Windows SDK directories
        "/windows kits/",
        "/microsoft sdks/",
        "/ucrt/",
        // Qt installation directories & modules
        "/qt/",
        "/qt5/",
        "/qt6/",
        "/qtcore/",
        "/qtgui/",
        "/qtwidgets/",
        "/qtnetwork/",
        "/qtqml/",
        "/qtquick/",
        "/qtsql/",
        "/qtxml/",
        "/qttest/",
        "/qtconcurrent/",
        "/qtmultimedia/",
        "/qtdbus/",
        "/qtopengl/",
        "/qtprintsupport/",
        "/qtsvg/",
        "/qtwebsockets/",
        "/qtserialport/",
        "/qtpositioning/",
        "/qtbluetooth/",
        "/qtwebengine/",
        "/qtcharts/",
        "/mkspecs/",
        "/include/qt/",
        "/include/qt5/",
        "/include/qt6/",
        // Third-party dependencies & package managers
        "/third_party/",
        "/thirdparty/",
        "/3rdparty/",
        "/3rd_party/",
        "/external/",
        "/extern/",
        "/vendor/",
        "/vendors/",
        "/deps/",
        "/dependencies/",
        "/vcpkg/",
        "/vcpkg_installed/",
        "/conan/",
        "/.conan/",
        "/node_modules/",
        "/boost/",
        "/googletest/",
        "/gtest/",
        "/gmock/",
        "/catch2/",
        "/nlohmann/",
        "/eigen/",
        "/eigen3/",
        "/fmt/",
        "/spdlog/",
        "/protobuf/",
        "/abseil/",
        "/CMakeFiles/",
        "/cmakefiles/"
    };

    for (const char* seg : kExcludedSegments) {
        if (padded.find(seg) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool ProjectFileFilter::isProjectFile(const std::string& filePath) const {
    if (filePath.empty()) return false;
    if (isExcludedExternalOrThirdPartyPath(filePath)) {
        return false;
    }
    if (isExcludedByUserPattern(filePath)) {
        return false;
    }
    if (root_.empty()) {
        return true; // Root filter disabled; external/third-party check above still applies.
    }
    std::string normalised = normalisePath(filePath);
    // File must start with root path followed by a separator.
    if (normalised.size() <= root_.size()) {
        return normalised == root_;
    }
    return normalised.substr(0, root_.size()) == root_ &&
           normalised[root_.size()] == '/';
}

} // namespace misra
