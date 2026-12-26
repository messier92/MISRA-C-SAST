#ifndef MISRA_PROJECT_FILE_FILTER_H
#define MISRA_PROJECT_FILE_FILTER_H

#include <string>
#include <vector>

namespace misra {

/// Filters source locations to include only files under the project root.
/// System headers, third-party includes, and compiler-generated locations
/// are excluded from violation reports.
class ProjectFileFilter {
public:
    /// Constructs a filter rooted at the given directory.
    /// If root is empty, the filter is disabled (all files pass).
    explicit ProjectFileFilter(const std::string& root = "");

    /// Returns true if the given file path is under the project root
    /// and does not belong to an external toolchain, SDK, Qt, third-party
    /// directory, or user-specified exclusion pattern.
    bool isProjectFile(const std::string& filePath) const;

    /// Add one or more user exclusion patterns (comma/semicolon-separated).
    /// Supports exact filenames ("test.h"), wildcards ("*.h", "test_*.cpp",
    /// "*/mock/*"), and directory/subpath segments ("\src\test\exclude").
    void addExcludePattern(const std::string& pattern);
    void addExcludePatterns(const std::vector<std::string>& patterns);

    /// Returns true if `filePath` matches any configured user exclusion pattern.
    bool isExcludedByUserPattern(const std::string& filePath) const;

    /// Returns all normalized user exclusion patterns.
    const std::vector<std::string>& getExcludePatterns() const {
        return excludePatterns_;
    }

    /// Returns true if the path has an excluded file extension (`.cxx` or `.hpp`).
    static bool isExcludedExtension(const std::string& path);

    /// Returns true if the path belongs to a compiler builtin buffer, MSVC toolchain,
    /// Windows SDK, Qt installation directory, third-party dependency directory,
    /// or has an excluded file extension (`.cxx` or `.hpp`).
    static bool isExcludedExternalOrThirdPartyPath(const std::string& path);

    /// Resolves relative segments (`.`, `..`), symlinks, and slash direction
    /// to produce a single canonical path string for a physical file on disk.
    static std::string canonicalisePath(const std::string& path);

    /// Normalizes a file path (canonicalizes, resolves separators to '/',
    /// lowercases on Windows) for case-insensitive path comparison and keying.
    static std::string normalisePath(const std::string& path);

    /// Returns the normalized root path.
    const std::string& getRoot() const { return root_; }

private:
    std::string              root_;
    std::vector<std::string> excludePatterns_;
};

} // namespace misra

#endif // MISRA_PROJECT_FILE_FILTER_H
