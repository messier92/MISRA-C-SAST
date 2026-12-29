#ifndef MISRA_CHECKER_H
#define MISRA_CHECKER_H

#include "GlobalSymbolDatabase.h"
#include "Rule.h"
#include "ViolationStore.h"

#include "clang/AST/ASTConsumer.h"
#include "clang/Basic/Diagnostic.h"
#include "clang/Frontend/FrontendAction.h"
#include "clang/Tooling/Tooling.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace misra {

/// Captures all Clang diagnostics (errors, fatal errors, and warnings) for a
/// single translation unit so the per-file driver and ASTConsumer can gate
/// analysis whenever parsing/type-resolution is degraded.
class TuDiagnosticConsumer : public clang::DiagnosticConsumer {
public:
    static constexpr size_t kMaxStoredDiagnostics = 25;

    void HandleDiagnostic(clang::DiagnosticsEngine::Level diagLevel,
                          const clang::Diagnostic& info) override;

    size_t getErrorCount() const { return errorCount_; }
    size_t getWarningCount() const { return warningCount_; }
    bool hasErrors() const { return errorCount_ > 0; }
    const std::vector<std::string>& getErrorDiagnostics() const {
        return errorDiagnostics_;
    }

private:
    size_t                   errorCount_   = 0;
    size_t                   warningCount_ = 0;
    std::vector<std::string> errorDiagnostics_;
};

/// ASTConsumer that wires all Rule instances into a MatchFinder
/// and runs them over the translation unit's AST only if the TU parsed cleanly.
class MisraConsumer : public clang::ASTConsumer {
public:
    MisraConsumer(std::vector<std::unique_ptr<Rule>>& rules,
                  ViolationStore* store,
                  GlobalSymbolDatabase* db,
                  const TuDiagnosticConsumer* diagConsumer = nullptr);

    void HandleTranslationUnit(clang::ASTContext& ctx) override;

private:
    std::vector<std::unique_ptr<Rule>>& rules_;
    ViolationStore*                     store_;
    GlobalSymbolDatabase*               db_;
    const TuDiagnosticConsumer*         diagConsumer_ = nullptr;
};

/// ASTFrontendAction that creates a MisraConsumer for each TU.
/// The rules, store, and database are shared across all TUs.
class MisraChecker : public clang::ASTFrontendAction {
public:
    MisraChecker(std::vector<std::unique_ptr<Rule>>& rules,
                 ViolationStore* store,
                 GlobalSymbolDatabase* db,
                 const TuDiagnosticConsumer* diagConsumer = nullptr);

    std::unique_ptr<clang::ASTConsumer>
    CreateASTConsumer(clang::CompilerInstance& ci,
                      llvm::StringRef file) override;

private:
    std::vector<std::unique_ptr<Rule>>& rules_;
    ViolationStore*                     store_;
    GlobalSymbolDatabase*               db_;
    const TuDiagnosticConsumer*         diagConsumer_ = nullptr;
};

/// Factory for creating MisraChecker actions.
/// Used with ClangTool::run().
class MisraActionFactory
    : public clang::tooling::FrontendActionFactory {
public:
    MisraActionFactory(std::vector<std::unique_ptr<Rule>>& rules,
                       ViolationStore* store,
                       GlobalSymbolDatabase* db,
                       const TuDiagnosticConsumer* diagConsumer = nullptr);

    std::unique_ptr<clang::FrontendAction> create() override;

private:
    std::vector<std::unique_ptr<Rule>>& rules_;
    ViolationStore*                     store_;
    GlobalSymbolDatabase*               db_;
    const TuDiagnosticConsumer*         diagConsumer_ = nullptr;
};

} // namespace misra

#endif // MISRA_CHECKER_H
