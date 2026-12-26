#include "Rule2023_2552.h"
#include "analysis/Cxx17AndStdlibHelpers.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

using namespace clang;
using namespace clang::ast_matchers;
using namespace misra::analysis;

namespace misra {

namespace {

const Expr* stripAllCasts(const Expr* e) {
    while (e) {
        const Expr* next = e->IgnoreParenCasts();
        if (const auto* ewc = dyn_cast<ExprWithCleanups>(next)) {
            next = ewc->getSubExpr();
        }
        if (next == e) break;
        e = next;
    }
    return e;
}

class ConstStdPtrVisitor : public SafeASTVisitor<ConstStdPtrVisitor> {
public:
    ConstStdPtrVisitor(const SourceManager& sm,
                       const ViolationStore* store,
                       std::function<void(SourceLocation, const std::string&)> reportFn)
        : sm_(sm), store_(store), reportFn_(std::move(reportFn)) {}

    bool TraverseFunctionDecl(FunctionDecl* fd) {
        if (!fd) return true;
        if (fd->isImplicit() || fd->isTemplateInstantiation()) {
            return true;
        }
        const FunctionDecl* prevFn = currentFn_;
        currentFn_ = fd;
        bool ret = SafeASTVisitor<ConstStdPtrVisitor>::TraverseFunctionDecl(fd);
        currentFn_ = prevFn;
        return ret;
    }

    bool VisitCallExpr(CallExpr* call) {
        if (!call) return true;
        // Mark the direct callee DeclRefExpr so VisitDeclRefExpr knows this is
        // an invocation rather than taking the function's address.
        if (const Expr* calleeExpr = call->getCallee()) {
            if (const auto* dre = dyn_cast<DeclRefExpr>(calleeExpr->IgnoreParenImpCasts())) {
                directCalleeRefs_.insert(dre);
            }
        }

        SourceLocation callLoc = call->getBeginLoc();
        if (!Rule::isProjectLocation(callLoc, sm_, store_)) return true;

        const FunctionDecl* callee = call->getDirectCallee();
        if (!callee) return true;

        // Passing a pointer returned by localeconv/getenv/setlocale/strerror
        // (or a variable tainted by one) to a non-const pointer parameter violates 25-5-2.
        for (unsigned i = 0; i < call->getNumArgs() && i < callee->getNumParams(); ++i) {
            QualType paramType = callee->getParamDecl(i)->getType().getCanonicalType();
            if (!paramType->isPointerType() || isPointerToConstQualified(paramType)) {
                continue;
            }
            std::string srcName = resolveTaintedSource(call->getArg(i));
            if (!srcName.empty()) {
                reportOnce(call->getArg(i)->getBeginLoc(),
                           "Pointer returned by '" + srcName +
                           "' is passed to a non-const pointer parameter [MISRA2023-25-5-2]");
            }
        }
        return true;
    }

    bool VisitDeclRefExpr(DeclRefExpr* dre) {
        if (!dre) return true;
        if (directCalleeRefs_.count(dre) > 0) return true;

        const auto* fd = dyn_cast_or_null<FunctionDecl>(dre->getDecl());
        if (!fd || classifyConstReturnStdFunc(fd) == StdNonReentrantFamily::None) {
            return true;
        }
        SourceLocation loc = dre->getLocation();
        if (!Rule::isProjectLocation(loc, sm_, store_)) return true;

        reportOnce(loc,
                   "Address of standard library function '" + fd->getNameAsString() +
                   "' shall not be taken [MISRA2023-25-5-2]");
        return true;
    }

    bool VisitVarDecl(VarDecl* vd) {
        if (!vd || !vd->hasInit()) return true;
        SourceLocation loc = vd->getLocation();
        if (!Rule::isProjectLocation(loc, sm_, store_)) return true;

        std::string srcName = resolveTaintedSource(vd->getInit());
        if (srcName.empty()) return true;

        // Track even const-qualified pointers (e.g. `const struct lconv* conv = localeconv();`)
        // so writes through non-const sub-pointers like `conv->grouping[2] = 'x'` are caught.
        taintedVars_[cast<VarDecl>(vd->getCanonicalDecl())] = srcName;

        if (vd->getType()->isPointerType() && !isPointerToConstQualified(vd->getType())) {
            reportOnce(loc,
                       "Pointer returned by '" + srcName +
                       "' shall be assigned to a pointer to const-qualified type [MISRA2023-25-5-2]");
        }
        return true;
    }

    bool VisitBinaryOperator(BinaryOperator* bo) {
        if (!bo) return true;
        SourceLocation loc = bo->getOperatorLoc();
        if (!Rule::isProjectLocation(loc, sm_, store_)) return true;

        if (bo->getOpcode() == BO_Assign) {
            // 1. Check whether LHS modifies data through a tainted pointer
            //    (e.g. `s1[1] = 'A'`, `*s1 = 'A'`, `conv->decimal_point = "^"`,
            //    `conv->grouping[2] = 'x'`).
            std::string writeSrc = findDereferencedTaintedSource(bo->getLHS());
            if (!writeSrc.empty()) {
                reportOnce(bo->getLHS()->getBeginLoc(),
                           "Object pointed to by pointer returned from '" + writeSrc +
                           "' shall not be modified [MISRA2023-25-5-2]");
                return true;
            }

            // 2. Check assigning a tainted return value to a non-const pointer variable.
            std::string rhsSrc = resolveTaintedSource(bo->getRHS());
            if (!rhsSrc.empty()) {
                if (const auto* dre = dyn_cast<DeclRefExpr>(bo->getLHS()->IgnoreParenImpCasts())) {
                    if (const auto* vd = dyn_cast<VarDecl>(dre->getDecl())) {
                        taintedVars_[cast<VarDecl>(vd->getCanonicalDecl())] = rhsSrc;
                        if (vd->getType()->isPointerType() &&
                            !isPointerToConstQualified(vd->getType())) {
                            reportOnce(bo->getBeginLoc(),
                                       "Pointer returned by '" + rhsSrc +
                                       "' shall be assigned to a pointer to const-qualified type [MISRA2023-25-5-2]");
                        }
                    }
                }
            }
        } else if (bo->isCompoundAssignmentOp()) {
            std::string writeSrc = findDereferencedTaintedSource(bo->getLHS());
            if (!writeSrc.empty()) {
                reportOnce(bo->getLHS()->getBeginLoc(),
                           "Object pointed to by pointer returned from '" + writeSrc +
                           "' shall not be modified [MISRA2023-25-5-2]");
            }
        }
        return true;
    }

    bool VisitUnaryOperator(UnaryOperator* uo) {
        if (!uo || !uo->isIncrementDecrementOp()) return true;
        SourceLocation loc = uo->getOperatorLoc();
        if (!Rule::isProjectLocation(loc, sm_, store_)) return true;

        std::string writeSrc = findDereferencedTaintedSource(uo->getSubExpr());
        if (!writeSrc.empty()) {
            reportOnce(loc,
                       "Object pointed to by pointer returned from '" + writeSrc +
                       "' shall not be modified [MISRA2023-25-5-2]");
        }
        return true;
    }

    bool VisitReturnStmt(ReturnStmt* ret) {
        if (!ret || !ret->getRetValue() || !currentFn_) return true;
        SourceLocation loc = ret->getReturnLoc();
        if (!Rule::isProjectLocation(loc, sm_, store_)) return true;

        QualType retType = currentFn_->getReturnType().getCanonicalType();
        if (!retType->isPointerType() || isPointerToConstQualified(retType)) {
            return true;
        }
        std::string srcName = resolveTaintedSource(ret->getRetValue());
        if (!srcName.empty()) {
            reportOnce(loc,
                       "Pointer returned by '" + srcName +
                       "' shall not be returned as a non-const pointer [MISRA2023-25-5-2]");
        }
        return true;
    }

private:
    /// Returns the originating standard library function name if `expr` is a
    /// direct call to localeconv/getenv/setlocale/strerror or a pointer derived
    /// from an already-tainted variable (including `conv->grouping`).
    std::string resolveTaintedSource(const Expr* expr, unsigned depth = 0) const {
        if (!expr || depth >= 32) return "";
        expr = stripAllCasts(expr);
        if (!expr) return "";

        if (const auto* call = dyn_cast<CallExpr>(expr)) {
            const FunctionDecl* callee = call->getDirectCallee();
            if (callee) {
                if (classifyConstReturnStdFunc(callee) != StdNonReentrantFamily::None) {
                    return callee->getNameAsString();
                }
                if (isPointerPropagatingStdFunc(callee) && call->getNumArgs() >= 1) {
                    return resolveTaintedSource(call->getArg(0), depth + 1);
                }
            }
            return "";
        }

        if (const auto* dre = dyn_cast<DeclRefExpr>(expr)) {
            if (const auto* vd = dyn_cast<VarDecl>(dre->getDecl())) {
                auto it = taintedVars_.find(cast<VarDecl>(vd->getCanonicalDecl()));
                if (it != taintedVars_.end()) return it->second;
            }
            return "";
        }

        if (const auto* me = dyn_cast<MemberExpr>(expr)) {
            // e.g. `conv->grouping` where `conv` came from `localeconv()`.
            return resolveTaintedSource(me->getBase(), depth + 1);
        }

        if (const auto* bo = dyn_cast<BinaryOperator>(expr)) {
            if (bo->getOpcode() == BO_Add || bo->getOpcode() == BO_Sub) {
                std::string l = resolveTaintedSource(bo->getLHS(), depth + 1);
                if (!l.empty()) return l;
                if (bo->getOpcode() == BO_Add) {
                    return resolveTaintedSource(bo->getRHS(), depth + 1);
                }
            }
        }
        return "";
    }

    /// Returns the originating function name if `lhs` writes through a
    /// dereference (`*p`, `p[i]`, `p->field`, `p->field[i]`) of a tainted pointer.
    std::string findDereferencedTaintedSource(const Expr* lhs, unsigned depth = 0) const {
        if (!lhs || depth >= 32) return "";
        lhs = lhs->IgnoreParenImpCasts();
        if (!lhs) return "";

        if (const auto* ase = dyn_cast<ArraySubscriptExpr>(lhs)) {
            return resolveTaintedSource(ase->getBase(), depth + 1);
        }
        if (const auto* uo = dyn_cast<UnaryOperator>(lhs)) {
            if (uo->getOpcode() == UO_Deref) {
                return resolveTaintedSource(uo->getSubExpr(), depth + 1);
            }
        }
        if (const auto* me = dyn_cast<MemberExpr>(lhs)) {
            if (me->isArrow()) {
                return resolveTaintedSource(me->getBase(), depth + 1);
            }
            return findDereferencedTaintedSource(me->getBase(), depth + 1);
        }
        return "";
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

    const SourceManager& sm_;
    const ViolationStore* store_ = nullptr;
    std::function<void(SourceLocation, const std::string&)> reportFn_;
    const FunctionDecl* currentFn_ = nullptr;
    std::unordered_set<const DeclRefExpr*> directCalleeRefs_;
    std::unordered_map<const VarDecl*, std::string> taintedVars_;
    std::set<std::pair<std::string, unsigned>> reportedLines_;
};

} // namespace

Rule2023_2552::Rule2023_2552()
    : Rule("MISRA2023-25-5-2",
           "The pointers returned by the C++ Standard Library functions localeconv, getenv, setlocale or strerror must only be used as if they have pointer to const-qualified type.",
           MisraStandard::Cpp2023,
           RuleCategory::Mandatory,
           RuleScope::SingleTU) {}

void Rule2023_2552::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(translationUnitDecl().bind("tu"), this);
}

void Rule2023_2552::run(const MatchFinder::MatchResult& result) {
    const auto* tu = result.Nodes.getNodeAs<TranslationUnitDecl>("tu");
    if (!tu || !result.Context || !result.SourceManager) return;

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    ConstStdPtrVisitor visitor(
        sm,
        store_,
        [this](SourceLocation loc, const std::string& msg) {
            report(loc, msg);
        });
    visitor.TraverseAST(ctx);
}

} // namespace misra
