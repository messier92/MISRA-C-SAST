#include "Rule2023_8181.h"
#include "analysis/AliasOverlap.h"
#include "analysis/Cxx17AndStdlibHelpers.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

#include <set>
#include <string>
#include <utility>

using namespace clang;
using namespace clang::ast_matchers;
using namespace misra::analysis;

namespace misra {

namespace {

class OverlapCopyVisitor : public SafeASTVisitor<OverlapCopyVisitor> {
public:
    OverlapCopyVisitor(ASTContext& ctx,
                       const SourceManager& sm,
                       const ViolationStore* store,
                       std::function<void(SourceLocation, const std::string&)> reportFn)
        : ctx_(ctx), sm_(sm), store_(store), reportFn_(std::move(reportFn)) {}

    bool TraverseFunctionDecl(FunctionDecl* fd) {
        if (!fd) return true;
        if (fd->isImplicit() || fd->isTemplateInstantiation()) {
            return true;
        }
        return SafeASTVisitor<OverlapCopyVisitor>::TraverseFunctionDecl(fd);
    }

    bool VisitBinaryOperator(BinaryOperator* bo) {
        if (!bo || bo->getOpcode() != BO_Assign) return true;
        checkAssignment(bo, bo->getLHS(), bo->getRHS(), bo->getOperatorLoc());
        return true;
    }

    bool VisitCXXOperatorCallExpr(CXXOperatorCallExpr* opCall) {
        if (!opCall || opCall->getOperator() != OO_Equal || opCall->getNumArgs() != 2) {
            return true;
        }
        checkAssignment(opCall, opCall->getArg(0), opCall->getArg(1), opCall->getOperatorLoc());
        return true;
    }

    bool VisitCallExpr(CallExpr* call) {
        if (!call || isa<CXXOperatorCallExpr>(call) || isa<CXXMemberCallExpr>(call)) {
            return true;
        }
        SourceLocation loc = call->getBeginLoc();
        if (!Rule::isProjectLocation(loc, sm_, store_)) return true;

        const FunctionDecl* callee = call->getDirectCallee();
        if (!callee || !isRawOverlapCopyFunc(callee)) return true;

        llvm::StringRef name = callee->getName();
        OverlapKind kind = OverlapKind::NoOverlap;

        if ((name == "memcpy" || name == "strncpy") && call->getNumArgs() >= 3) {
            kind = checkMemoryRangeOverlap(
                call->getArg(0), call->getArg(1), call->getArg(2), ctx_);
        } else if (name == "strcpy" && call->getNumArgs() >= 2) {
            kind = checkMemoryRangeOverlap(
                call->getArg(0), call->getArg(1), nullptr, ctx_);
        } else if (name == "sprintf" && call->getNumArgs() >= 2) {
            for (unsigned i = 1; i < call->getNumArgs(); ++i) {
                OverlapKind k = checkMemoryRangeOverlap(
                    call->getArg(0), call->getArg(i), nullptr, ctx_);
                if (k != OverlapKind::NoOverlap) {
                    kind = k;
                    break;
                }
            }
        }

        if (kind == OverlapKind::OverlappingMemoryRange) {
            reportOnce(loc,
                       "Call to '" + name.str() +
                       "' copies between overlapping memory regions [MISRA2023-8-18-1]");
        }
        return true;
    }

private:
    void checkAssignment(const Expr* expr,
                         const Expr* lhs,
                         const Expr* rhs,
                         SourceLocation loc) {
        if (!expr || !lhs || !rhs) return;
        SourceLocation reportLoc = loc.isValid() ? loc : expr->getBeginLoc();
        if (!Rule::isProjectLocation(reportLoc, sm_, store_)) return;

        OverlapKind kind = checkUnionMemberOverlap(lhs, rhs, ctx_);
        if (kind == OverlapKind::SameUnionDifferentMembers) {
            reportOnce(reportLoc,
                       "Union member is copied to an overlapping member of the same union [MISRA2023-8-18-1]");
        } else if (kind == OverlapKind::SubobjectOverlap) {
            reportOnce(reportLoc,
                       "Object or subobject is copied to an overlapping object [MISRA2023-8-18-1]");
        }
    }

    void reportOnce(SourceLocation loc, const std::string& msg) {
        SourceLocation spelling = sm_.getSpellingLoc(loc);
        if (spelling.isInvalid()) return;
        std::string canon = Rule::getCanonicalFilePath(spelling, sm_);
        unsigned line = sm_.getSpellingLineNumber(spelling);
        if (canon.empty() || line == 0) return;
        if (reportedLines_.insert({ProjectFileFilter::normalisePath(canon), line}).second) {
            reportFn_(loc, msg);
        }
    }

    ASTContext& ctx_;
    const SourceManager& sm_;
    const ViolationStore* store_ = nullptr;
    std::function<void(SourceLocation, const std::string&)> reportFn_;
    std::set<std::pair<std::string, unsigned>> reportedLines_;
};

} // namespace

Rule2023_8181::Rule2023_8181()
    : Rule("MISRA2023-8-18-1",
           "An object or subobject must not be copied to an overlapping object.",
           MisraStandard::Cpp2023,
           RuleCategory::Mandatory,
           RuleScope::SingleTU) {}

void Rule2023_8181::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(translationUnitDecl().bind("tu"), this);
}

void Rule2023_8181::run(const MatchFinder::MatchResult& result) {
    const auto* tu = result.Nodes.getNodeAs<TranslationUnitDecl>("tu");
    if (!tu || !result.Context || !result.SourceManager) return;

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    OverlapCopyVisitor visitor(
        ctx,
        sm,
        store_,
        [this](SourceLocation loc, const std::string& msg) {
            report(loc, msg);
        });
    visitor.TraverseAST(ctx);
}

} // namespace misra
