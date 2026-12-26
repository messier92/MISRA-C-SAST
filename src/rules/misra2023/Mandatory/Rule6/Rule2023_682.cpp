#include "Rule2023_682.h"
#include "analysis/LifetimeAnalysis.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/StmtCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Lex/Lexer.h"

#include <set>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace clang;
using namespace clang::ast_matchers;
using namespace misra::analysis;

namespace misra {

namespace {

/// Visitor scanning a single function body (excluding nested lambdas and local
/// classes) for return statements and uncaught throw expressions that escape
/// local automatic variables.
class LocalEscapeFunctionVisitor : public SafeASTVisitor<LocalEscapeFunctionVisitor> {
public:
    LocalEscapeFunctionVisitor(const FunctionDecl* fn,
                               std::vector<std::pair<SourceLocation, std::string>>& outFindings)
        : fn_(fn), findings_(outFindings) {}

    bool TraverseLambdaExpr(LambdaExpr*) { return true; }
    bool TraverseCXXRecordDecl(CXXRecordDecl*) { return true; }

    bool VisitReturnStmt(ReturnStmt* ret) {
        if (!ret || !ret->getRetValue()) return true;
        LocalEscapeResult res = findEscapingLocalInReturnExpr(ret->getRetValue(), fn_);
        if (!res.escaped()) return true;

        std::string varName = res.localVar ? res.localVar->getNameAsString() : "";
        std::string msg;
        switch (res.kind) {
            case LocalEscapeKind::ReturnReferenceToLocal:
                msg = "Function returns a reference to local automatic variable '" +
                      varName + "' [MISRA2023-6-8-2]";
                break;
            case LocalEscapeKind::ReturnAddressOfLocal:
                msg = "Function returns a pointer to local automatic variable '" +
                      varName + "' [MISRA2023-6-8-2]";
                break;
            case LocalEscapeKind::ReturnLambdaCapturingLocalByRef:
                msg = "Function returns a lambda capturing local automatic variable '" +
                      varName + "' by reference [MISRA2023-6-8-2]";
                break;
            case LocalEscapeKind::ReturnLambdaCapturingLocalAddress:
                msg = "Function returns a lambda capturing a pointer to local automatic variable '" +
                      varName + "' [MISRA2023-6-8-2]";
                break;
            default:
                return true;
        }
        findings_.emplace_back(ret->getReturnLoc(), std::move(msg));
        return true;
    }

    bool VisitCXXThrowExpr(CXXThrowExpr* throwExpr) {
        if (!throwExpr) return true;
        LocalEscapeResult res = findEscapingLocalInThrowExpr(throwExpr, fn_);
        if (!res.escaped()) return true;

        std::string varName = res.localVar ? res.localVar->getNameAsString() : "";
        std::string msg =
            "Function throws a pointer to local automatic variable '" +
            varName + "' without catching it within the function [MISRA2023-6-8-2]";
        findings_.emplace_back(throwExpr->getThrowLoc(), std::move(msg));
        return true;
    }

private:
    const FunctionDecl* fn_;
    std::vector<std::pair<SourceLocation, std::string>>& findings_;
};

/// Fallback token scanner used ONLY when Clang encountered parse errors in a
/// project file (for example, overloaded functions differing only in return
/// type whose bodies Clang dropped from the AST).
void scanFileForDroppedEscapingLocals(
    FileID fid,
    const SourceManager& sm,
    const LangOptions& langOpts,
    const std::set<unsigned>& astCoveredLines,
    std::vector<std::pair<SourceLocation, std::string>>& outFindings) {
    bool invalid = false;
    llvm::StringRef buffer = sm.getBufferData(fid, &invalid);
    if (invalid || buffer.empty()) return;

    Lexer lexer(sm.getLocForStartOfFile(fid), langOpts,
                buffer.begin(), buffer.begin(), buffer.end());
    lexer.SetCommentRetentionState(false);

    std::vector<Token> toks;
    Token tok;
    while (!lexer.LexFromRawLexer(tok)) {
        toks.push_back(tok);
    }

    auto tokText = [](const Token& t) -> llvm::StringRef {
        if (t.is(tok::raw_identifier)) return t.getRawIdentifier();
        return "";
    };

    // Track simple brace depth and whether we are inside a `try { ... }` block.
    int braceDepth = 0;
    std::vector<bool> tryBlockStack;
    bool nextBraceIsTry = false;

    for (size_t i = 0; i < toks.size(); ++i) {
        if (toks[i].is(tok::raw_identifier) && tokText(toks[i]) == "try") {
            nextBraceIsTry = true;
            continue;
        }
        if (toks[i].is(tok::l_brace)) {
            ++braceDepth;
            tryBlockStack.push_back(nextBraceIsTry);
            nextBraceIsTry = false;
            continue;
        }
        if (toks[i].is(tok::r_brace)) {
            if (braceDepth > 0) --braceDepth;
            if (!tryBlockStack.empty()) tryBlockStack.pop_back();
            continue;
        }

        if (braceDepth <= 0) continue;

        unsigned line = sm.getSpellingLineNumber(toks[i].getLocation());
        if (astCoveredLines.count(line) > 0) continue;

        // Pattern 1: `return [ ... ] (...) { ... }` where capture list has `&ident`
        // or `name = &ident`.
        if (toks[i].is(tok::raw_identifier) && tokText(toks[i]) == "return" &&
            i + 1 < toks.size() && toks[i + 1].is(tok::l_square)) {
            size_t j = i + 2;
            bool capturesByRef = false;
            bool capturesAddr  = false;
            std::string capturedName;
            while (j < toks.size() && !toks[j].is(tok::r_square)) {
                if (toks[j].is(tok::amp)) {
                    if (j + 1 < toks.size() && toks[j + 1].is(tok::raw_identifier)) {
                        capturedName = tokText(toks[j + 1]).str();
                        if (j >= i + 3 && toks[j - 1].is(tok::equal)) {
                            capturesAddr = true;
                        } else {
                            capturesByRef = true;
                        }
                    }
                }
                ++j;
            }
            if (capturesAddr) {
                outFindings.emplace_back(
                    toks[i].getLocation(),
                    "Function returns a lambda capturing a pointer to local automatic variable '" +
                    capturedName + "' [MISRA2023-6-8-2]");
            } else if (capturesByRef) {
                outFindings.emplace_back(
                    toks[i].getLocation(),
                    "Function returns a lambda capturing local automatic variable '" +
                    capturedName + "' by reference [MISRA2023-6-8-2]");
            }
            continue;
        }

        // Pattern 2: `throw &ident;` outside a `try` block.
        if (toks[i].is(tok::raw_identifier) && tokText(toks[i]) == "throw" &&
            i + 2 < toks.size() && toks[i + 1].is(tok::amp) &&
            toks[i + 2].is(tok::raw_identifier)) {
            bool inTry = false;
            for (bool t : tryBlockStack) {
                if (t) { inTry = true; break; }
            }
            if (!inTry) {
                std::string varName = tokText(toks[i + 2]).str();
                outFindings.emplace_back(
                    toks[i].getLocation(),
                    "Function throws a pointer to local automatic variable '" +
                    varName + "' without catching it within the function [MISRA2023-6-8-2]");
            }
        }
    }
}

} // namespace

Rule2023_682::Rule2023_682()
    : Rule("MISRA2023-6-8-2",
           "A function must not return a reference or a pointer to a local variable with automatic storage duration.",
           MisraStandard::Cpp2023,
           RuleCategory::Mandatory,
           RuleScope::SingleTU) {}

void Rule2023_682::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(translationUnitDecl().bind("tu"), this);
    finder.addMatcher(functionDecl(isDefinition()).bind("fn"), this);
}

void Rule2023_682::emitOnce(SourceLocation loc,
                            const SourceManager& sm,
                            const std::string& msg) {
    SourceLocation spelling = sm.getSpellingLoc(loc);
    if (spelling.isInvalid() || !Rule::isProjectLocation(spelling, sm, store_)) return;
    std::string canon = Rule::getCanonicalFilePath(spelling, sm);
    unsigned line = sm.getSpellingLineNumber(spelling);
    if (canon.empty() || line == 0) return;
    if (reportedLines_.insert({ProjectFileFilter::normalisePath(canon), line}).second) {
        report(loc, msg);
    }
}

void Rule2023_682::run(const MatchFinder::MatchResult& result) {
    if (!result.Context || !result.SourceManager) return;

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    if (result.Nodes.getNodeAs<TranslationUnitDecl>("tu") != nullptr) {
        reportedLines_.clear();

        // If Clang encountered parse errors (e.g., overloaded functions differing
        // only in return type whose bodies were discarded), collect valid AST
        // function body line ranges from project top-level decls and run the
        // token fallback strictly on uncovered lines.
        FileID mainFid = sm.getMainFileID();
        if (ctx.getDiagnostics().hasErrorOccurred() && mainFid.isValid()) {
            SourceLocation mainStart = sm.getLocForStartOfFile(mainFid);
            if (Rule::isProjectLocation(mainStart, sm, store_)) {
                std::set<unsigned> coveredMainFileLines;
                auto recordDeclContext = [&](auto&& self, const Decl* d) -> void {
                    if (!d) return;
                    if (const auto* fd = dyn_cast<FunctionDecl>(d)) {
                        if (!fd->isImplicit() && !fd->isInvalidDecl() &&
                            fd->doesThisDeclarationHaveABody()) {
                            if (const Stmt* b = fd->getBody()) {
                                SourceLocation sLoc = sm.getSpellingLoc(b->getBeginLoc());
                                SourceLocation eLoc = sm.getSpellingLoc(b->getEndLoc());
                                if (sLoc.isValid() && eLoc.isValid() &&
                                    sm.getFileID(sLoc) == mainFid &&
                                    sm.getFileID(eLoc) == mainFid) {
                                    unsigned sLine = sm.getSpellingLineNumber(sLoc);
                                    unsigned eLine = sm.getSpellingLineNumber(eLoc);
                                    for (unsigned l = sLine; l <= eLine; ++l) {
                                        coveredMainFileLines.insert(l);
                                    }
                                }
                            }
                        }
                    } else if (const auto* ns = dyn_cast<NamespaceDecl>(d)) {
                        for (const Decl* child : ns->decls()) {
                            self(self, child);
                        }
                    }
                };

                for (const Decl* d : ctx.getTraversalScope()) {
                    recordDeclContext(recordDeclContext, d);
                }

                std::vector<std::pair<SourceLocation, std::string>> findings;
                scanFileForDroppedEscapingLocals(
                    mainFid, sm, ctx.getLangOpts(), coveredMainFileLines, findings);
                for (const auto& [findingLoc, msg] : findings) {
                    emitOnce(findingLoc, sm, msg);
                }
            }
        }
        return;
    }

    const auto* fd = result.Nodes.getNodeAs<FunctionDecl>("fn");
    if (!fd || !fd->doesThisDeclarationHaveABody()) return;
    if (fd->isImplicit() || fd->isTemplateInstantiation()) return;

    Stmt* body = fd->getBody();
    if (!body) return;

    SourceLocation loc = fd->getLocation();
    if (loc.isInvalid()) loc = fd->getBeginLoc();
    if (!Rule::isProjectLocation(loc, sm, store_)) return;

    std::vector<std::pair<SourceLocation, std::string>> findings;
    LocalEscapeFunctionVisitor visitor(fd, findings);
    visitor.TraverseStmt(body);
    for (const auto& [findingLoc, msg] : findings) {
        emitOnce(findingLoc, sm, msg);
    }
}

} // namespace misra
