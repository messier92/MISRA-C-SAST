#include "MisraChecker.h"
#include "rules/Rule16/PreprocessorTracker.h"

#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Frontend/CompilerInstance.h"
#include "llvm/ADT/SmallString.h"

#include <exception>
#include <iostream>
#include <mutex>

namespace misra {

namespace {
std::mutex gConsoleMutex;
} // namespace

// ── TuDiagnosticConsumer ───────────────────────────────────────

void TuDiagnosticConsumer::HandleDiagnostic(
    clang::DiagnosticsEngine::Level diagLevel,
    const clang::Diagnostic& info) {
    clang::DiagnosticConsumer::HandleDiagnostic(diagLevel, info);

    if (diagLevel == clang::DiagnosticsEngine::Warning) {
        ++warningCount_;
        return;
    }

    if (diagLevel >= clang::DiagnosticsEngine::Error) {
        ++errorCount_;
        if (errorDiagnostics_.size() < kMaxStoredDiagnostics) {
            llvm::SmallString<256> msg;
            info.FormatDiagnostic(msg);

            std::string formatted;
            if (info.hasSourceManager() && info.getLocation().isValid()) {
                const clang::SourceManager& sm = info.getSourceManager();
                clang::PresumedLoc ploc = sm.getPresumedLoc(info.getLocation());
                if (ploc.isValid()) {
                    formatted = std::string(ploc.getFilename()) + ":" +
                                std::to_string(ploc.getLine()) + ":" +
                                std::to_string(ploc.getColumn()) + ": ";
                }
            }
            formatted += (diagLevel == clang::DiagnosticsEngine::Fatal)
                             ? "fatal error: "
                             : "error: ";
            formatted += msg.str().str();
            errorDiagnostics_.push_back(std::move(formatted));
        }
    }
}

// ── MisraConsumer ──────────────────────────────────────────────

MisraConsumer::MisraConsumer(std::vector<std::unique_ptr<Rule>>& rules,
                             ViolationStore* store,
                             GlobalSymbolDatabase* db,
                             const TuDiagnosticConsumer* diagConsumer)
    : rules_(rules), store_(store), db_(db), diagConsumer_(diagConsumer) {}

void MisraConsumer::HandleTranslationUnit(clang::ASTContext& ctx) {
    // Translation-unit health gate: if Clang reported any parse, preprocessor,
    // or semantic error in this TU, types and AST subtrees are incomplete or
    // opaque. Do NOT run rules or populate GlobalSymbolDatabase from a degraded
    // AST; the per-file driver classifies the TU as parse-degraded and records
    // its Clang diagnostics in the report.
    const bool hasParseErrors =
        (diagConsumer_ && diagConsumer_->hasErrors()) ||
        ctx.getDiagnostics().hasErrorOccurred() ||
        ctx.getDiagnostics().hasUncompilableErrorOccurred() ||
        ctx.getDiagnostics().getNumErrors() > 0;
    if (hasParseErrors) {
        return;
    }

    // Restrict AST traversal scope to declarations whose SourceLocation belongs
    // to the configured project root (including project .cpp, .c, .h files),
    // skipping .cxx and .hpp files as well as AST nodes from Qt installation
    // directories, MSVC toolchain, Windows SDK directories, compiler builtin
    // headers, and third-party dependencies.
    const auto& sm = ctx.getSourceManager();
    std::vector<clang::Decl*> projectDecls;
    if (auto* tu = ctx.getTranslationUnitDecl()) {
        for (clang::Decl* d : tu->decls()) {
            if (!d) continue;
            clang::SourceLocation loc = d->getLocation();
            if (loc.isInvalid()) loc = d->getBeginLoc();
            if (Rule::isProjectLocation(loc, sm, store_)) {
                projectDecls.push_back(d);
            }
        }
    }
    ctx.setTraversalScope(projectDecls);

    if (rules_.empty()) {
        return;
    }

    // Register all enabled rules onto a single shared MatchFinder so each
    // translation unit AST is traversed once instead of once per rule.
    clang::ast_matchers::MatchFinder finder;
    for (auto& rule : rules_) {
        try {
            rule->setStore(store_);
            rule->setDatabase(db_);
            rule->setContext(&ctx);
            rule->registerMatchers(finder);
        } catch (const std::exception& ex) {
            std::lock_guard<std::mutex> lock(gConsoleMutex);
            std::cerr << "  [Rule Error] Registration exception in "
                      << rule->getRuleId() << ": " << ex.what() << "\n";
        } catch (...) {
            std::lock_guard<std::mutex> lock(gConsoleMutex);
            std::cerr << "  [Rule Error] Unknown registration exception in "
                      << rule->getRuleId() << "\n";
        }
    }

    try {
        finder.matchAST(ctx);
    } catch (const std::exception& ex) {
        std::lock_guard<std::mutex> lock(gConsoleMutex);
        std::cerr << "  [Rule Error] Exception during AST matching: "
                  << ex.what() << "\n";
    } catch (...) {
        std::lock_guard<std::mutex> lock(gConsoleMutex);
        std::cerr << "  [Rule Error] Unknown exception during AST matching.\n";
    }
}

// ── MisraChecker (FrontendAction) ──────────────────────────────

MisraChecker::MisraChecker(std::vector<std::unique_ptr<Rule>>& rules,
                           ViolationStore* store,
                           GlobalSymbolDatabase* db,
                           const TuDiagnosticConsumer* diagConsumer)
    : rules_(rules), store_(store), db_(db), diagConsumer_(diagConsumer) {}

std::unique_ptr<clang::ASTConsumer>
MisraChecker::CreateASTConsumer(clang::CompilerInstance& ci,
                                llvm::StringRef file) {
    {
        std::lock_guard<std::mutex> lock(gConsoleMutex);
        std::cout << "  Analyzing: " << file.str() << std::endl;
    }
    // Demote fatal preprocessor errors (such as missing #include files) to
    // regular errors so Clang can report additional diagnostics for the file;
    // the TU health gate still catches every error and gates rule execution.
    ci.getDiagnostics().setFatalsAsError(true);
    ci.getPreprocessor().addPPCallbacks(
        std::make_unique<MisraPPCallbacks>(ci.getSourceManager(), store_));
    return std::make_unique<MisraConsumer>(rules_, store_, db_, diagConsumer_);
}

// ── MisraActionFactory ─────────────────────────────────────────

MisraActionFactory::MisraActionFactory(
    std::vector<std::unique_ptr<Rule>>& rules,
    ViolationStore* store,
    GlobalSymbolDatabase* db,
    const TuDiagnosticConsumer* diagConsumer)
    : rules_(rules), store_(store), db_(db), diagConsumer_(diagConsumer) {}

std::unique_ptr<clang::FrontendAction> MisraActionFactory::create() {
    return std::make_unique<MisraChecker>(rules_, store_, db_, diagConsumer_);
}

} // namespace misra
