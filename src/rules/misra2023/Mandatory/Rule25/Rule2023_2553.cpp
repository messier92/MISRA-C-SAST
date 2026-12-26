#include "Rule2023_2553.h"
#include "analysis/CFGRunner.h"
#include "analysis/Cxx17AndStdlibHelpers.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/Stmt.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceManager.h"

#include <map>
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

struct TrackedPtrStatus {
    StdNonReentrantFamily family      = StdNonReentrantFamily::None;
    bool                  invalidated = false;
    std::string           funcName;

    bool operator==(const TrackedPtrStatus& o) const {
        return family == o.family && invalidated == o.invalidated;
    }
};

using NonReentrantState = std::map<const VarDecl*, TrackedPtrStatus>;

struct StalePtrFinding {
    SourceLocation loc;
    std::string    message;
};

void collectDescendants(const Stmt* root, std::unordered_set<const Stmt*>& out) {
    if (!root) return;
    for (const Stmt* child : root->children()) {
        if (!child) continue;
        if (out.insert(child).second) {
            collectDescendants(child, out);
        }
    }
}

bool isNullPointerLiteralExpr(const Expr* e, ASTContext& ctx) {
    if (!e) return false;
    e = e->IgnoreParenCasts();
    if (isa<CXXNullPtrLiteralExpr>(e) || isa<GNUNullExpr>(e)) return true;
    if (auto opt = e->getIntegerConstantExpr(ctx)) {
        return opt->isZero();
    }
    return false;
}

TrackedPtrStatus resolveExprStatus(const Expr* expr,
                                   const NonReentrantState& state,
                                   unsigned depth = 0) {
    TrackedPtrStatus none;
    if (!expr || depth >= 32) return none;
    expr = expr->IgnoreParenCasts();
    if (const auto* ewc = dyn_cast<ExprWithCleanups>(expr)) {
        expr = ewc->getSubExpr()->IgnoreParenCasts();
    }
    if (!expr) return none;

    if (const auto* call = dyn_cast<CallExpr>(expr)) {
        const FunctionDecl* callee = call->getDirectCallee();
        if (callee) {
            StdNonReentrantFamily fam = classifyNonReentrantStdFunc(callee);
            if (fam != StdNonReentrantFamily::None) {
                return TrackedPtrStatus{fam, false, callee->getNameAsString()};
            }
            if (isPointerPropagatingStdFunc(callee) && call->getNumArgs() >= 1) {
                return resolveExprStatus(call->getArg(0), state, depth + 1);
            }
        }
        return none;
    }

    if (const auto* dre = dyn_cast<DeclRefExpr>(expr)) {
        if (const auto* vd = dyn_cast<VarDecl>(dre->getDecl())) {
            auto it = state.find(cast<VarDecl>(vd->getCanonicalDecl()));
            if (it != state.end()) {
                return it->second;
            }
        }
        return none;
    }

    if (const auto* me = dyn_cast<MemberExpr>(expr)) {
        return resolveExprStatus(me->getBase(), state, depth + 1);
    }

    if (const auto* bo = dyn_cast<BinaryOperator>(expr)) {
        if (bo->getOpcode() == BO_Add || bo->getOpcode() == BO_Sub) {
            TrackedPtrStatus l = resolveExprStatus(bo->getLHS(), state, depth + 1);
            if (l.family != StdNonReentrantFamily::None) return l;
            if (bo->getOpcode() == BO_Add) {
                return resolveExprStatus(bo->getRHS(), state, depth + 1);
            }
        }
    }

    return none;
}

void invalidateFamily(NonReentrantState& state, StdNonReentrantFamily fam) {
    for (auto& [vd, st] : state) {
        if (st.family == fam) {
            st.invalidated = true;
        }
    }
}

void checkInvalidatedExprUse(const Expr* expr,
                             const NonReentrantState& state,
                             bool recordFindings,
                             std::vector<StalePtrFinding>* findings) {
    if (!recordFindings || !findings || !expr) return;
    TrackedPtrStatus st = resolveExprStatus(expr, state);
    if (st.family != StdNonReentrantFamily::None && st.invalidated) {
        std::string famName = nonReentrantFamilyName(st.family);
        findings->push_back(StalePtrFinding{
            expr->getBeginLoc(),
            "Pointer returned by non-reentrant function '" + famName +
            "' is used after a subsequent call to the same function family [MISRA2023-25-5-3]"});
    }
}

void evalStmt2553(const Stmt* stmt,
                  const FunctionDecl* enclosingFn,
                  ASTContext& ctx,
                  NonReentrantState& state,
                  bool recordFindings,
                  std::vector<StalePtrFinding>* findings) {
    if (!stmt || isa<LambdaExpr>(stmt) || isa<UnaryExprOrTypeTraitExpr>(stmt)) {
        return;
    }

    if (const auto* ds = dyn_cast<DeclStmt>(stmt)) {
        for (const Decl* d : ds->decls()) {
            if (const auto* vd = dyn_cast<VarDecl>(d)) {
                const auto* canon = cast<VarDecl>(vd->getCanonicalDecl());
                if (vd->hasInit()) {
                    // Evaluate initializer first (invalidating prior pointers on a new call).
                    evalStmt2553(vd->getInit(), enclosingFn, ctx, state, recordFindings, findings);
                    TrackedPtrStatus st = resolveExprStatus(vd->getInit(), state);
                    if (st.family != StdNonReentrantFamily::None) {
                        state[canon] = st;
                    } else {
                        state.erase(canon);
                    }
                }
            }
        }
        return;
    }

    if (const auto* bo = dyn_cast<BinaryOperator>(stmt)) {
        if (bo->getOpcode() == BO_Assign) {
            // Evaluate RHS first so `user = getenv("USER")` invalidates prior
            // `Getenv` pointers before assigning the fresh live pointer to `user`.
            evalStmt2553(bo->getRHS(), enclosingFn, ctx, state, recordFindings, findings);
            if (const auto* dre = dyn_cast<DeclRefExpr>(bo->getLHS()->IgnoreParenImpCasts())) {
                if (const auto* vd = dyn_cast<VarDecl>(dre->getDecl())) {
                    const auto* canon = cast<VarDecl>(vd->getCanonicalDecl());
                    TrackedPtrStatus st = resolveExprStatus(bo->getRHS(), state);
                    if (st.family != StdNonReentrantFamily::None) {
                        state[canon] = st;
                    } else {
                        state.erase(canon);
                    }
                    return;
                }
            }
            // Indirect assignment target (e.g. `*ptr = val`) dereferences `ptr`.
            evalStmt2553(bo->getLHS(), enclosingFn, ctx, state, recordFindings, findings);
            return;
        }

        // Null checks (`ptr != NULL`, `ptr == nullptr`) on pointer operands do not
        // dereference or read the buffer, whereas integer comparisons such as
        // `strcmp(a, b) == 0` must still evaluate their operands!
        if (bo->getOpcode() == BO_EQ || bo->getOpcode() == BO_NE) {
            bool lhsIsPtr = bo->getLHS()->getType()->isPointerType();
            bool rhsIsPtr = bo->getRHS()->getType()->isPointerType();
            if ((lhsIsPtr && isNullPointerLiteralExpr(bo->getRHS(), ctx)) ||
                (rhsIsPtr && isNullPointerLiteralExpr(bo->getLHS(), ctx))) {
                return;
            }
        }

        evalStmt2553(bo->getLHS(), enclosingFn, ctx, state, recordFindings, findings);
        evalStmt2553(bo->getRHS(), enclosingFn, ctx, state, recordFindings, findings);
        return;
    }

    if (const auto* uo = dyn_cast<UnaryOperator>(stmt)) {
        if (uo->getOpcode() == UO_Deref) {
            checkInvalidatedExprUse(uo->getSubExpr(), state, recordFindings, findings);
        }
        evalStmt2553(uo->getSubExpr(), enclosingFn, ctx, state, recordFindings, findings);
        return;
    }

    if (const auto* ase = dyn_cast<ArraySubscriptExpr>(stmt)) {
        checkInvalidatedExprUse(ase->getBase(), state, recordFindings, findings);
        evalStmt2553(ase->getBase(), enclosingFn, ctx, state, recordFindings, findings);
        evalStmt2553(ase->getIdx(), enclosingFn, ctx, state, recordFindings, findings);
        return;
    }

    if (const auto* me = dyn_cast<MemberExpr>(stmt)) {
        if (me->isArrow()) {
            checkInvalidatedExprUse(me->getBase(), state, recordFindings, findings);
        }
        evalStmt2553(me->getBase(), enclosingFn, ctx, state, recordFindings, findings);
        return;
    }

    if (const auto* call = dyn_cast<CallExpr>(stmt)) {
        // Evaluate arguments first and flag any invalidated non-reentrant pointer
        // passed into a function call (e.g., `strcmp(user, user_name_from_home)`).
        for (unsigned i = 0; i < call->getNumArgs(); ++i) {
            const Expr* arg = call->getArg(i);
            evalStmt2553(arg, enclosingFn, ctx, state, recordFindings, findings);
            checkInvalidatedExprUse(arg, state, recordFindings, findings);
        }

        // Now, if this call invokes a non-reentrant stdlib function of family F,
        // invalidate all previously tracked pointers in family F.
        if (const FunctionDecl* callee = call->getDirectCallee()) {
            StdNonReentrantFamily fam = classifyNonReentrantStdFunc(callee);
            if (fam != StdNonReentrantFamily::None) {
                invalidateFamily(state, fam);
            }
        }
        return;
    }

    if (const auto* ret = dyn_cast<ReturnStmt>(stmt)) {
        if (const Expr* val = ret->getRetValue()) {
            evalStmt2553(val, enclosingFn, ctx, state, recordFindings, findings);
            if (recordFindings && findings && enclosingFn &&
                enclosingFn->getReturnType().getCanonicalType()->isPointerType()) {
                TrackedPtrStatus st = resolveExprStatus(val, state);
                if (st.family != StdNonReentrantFamily::None) {
                    std::string famName = nonReentrantFamilyName(st.family);
                    findings->push_back(StalePtrFinding{
                        ret->getReturnLoc(),
                        "Pointer returned by non-reentrant function '" + famName +
                        "' shall not be returned from a function [MISRA2023-25-5-3]"});
                }
            }
        }
        return;
    }

    for (const Stmt* child : stmt->children()) {
        evalStmt2553(child, enclosingFn, ctx, state, recordFindings, findings);
    }
}

void processBlock2553(const CFGBlock& block,
                      const FunctionDecl* enclosingFn,
                      ASTContext& ctx,
                      NonReentrantState& state,
                      bool recordFindings,
                      std::vector<StalePtrFinding>* findings) {
    std::unordered_set<const Stmt*> nested;
    for (const CFGElement& elem : block) {
        if (auto cs = elem.getAs<CFGStmt>()) {
            collectDescendants(cs->getStmt(), nested);
        }
    }

    for (const CFGElement& elem : block) {
        if (auto cs = elem.getAs<CFGStmt>()) {
            const Stmt* s = cs->getStmt();
            if (!s || nested.count(s) > 0) continue;
            evalStmt2553(s, enclosingFn, ctx, state, recordFindings, findings);
        }
    }
}

} // namespace

Rule2023_2553::Rule2023_2553()
    : Rule("MISRA2023-25-5-3",
           "The pointer returned by the C++ Standard Library functions asctime, ctime, gmtime, localtime, localeconv, getenv, setlocale or strerror must not be used following a subsequent call to the same function.",
           MisraStandard::Cpp2023,
           RuleCategory::Mandatory,
           RuleScope::SingleTU) {}

void Rule2023_2553::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(functionDecl(isDefinition()).bind("func"), this);
}

void Rule2023_2553::run(const MatchFinder::MatchResult& result) {
    const auto* fd = result.Nodes.getNodeAs<FunctionDecl>("func");
    if (!fd || !fd->hasBody() || !result.Context || !result.SourceManager) return;
    if (fd->isImplicit() || fd->isDeleted() || fd->isDefaulted()) return;
    if (fd->isDependentContext() || fd->isTemplateInstantiation()) return;

    ASTContext& ctx = *result.Context;
    const SourceManager& sm = *result.SourceManager;
    setContext(&ctx);

    SourceLocation fnLoc = fd->getLocation();
    if (fnLoc.isInvalid()) fnLoc = fd->getBeginLoc();
    if (!Rule::isProjectLocation(fnLoc, sm, store_)) return;

    // Quick pre-scan: skip building CFG if this function never calls any
    // non-reentrant stdlib function.
    struct QuickCheck : SafeASTVisitor<QuickCheck> {
        bool hasTargetCall = false;
        bool VisitCallExpr(CallExpr* ce) {
            if (ce && classifyNonReentrantStdFunc(ce->getDirectCallee()) !=
                          StdNonReentrantFamily::None) {
                hasTargetCall = true;
                return false;
            }
            return true;
        }
    } qc;
    qc.TraverseStmt(fd->getBody());
    if (!qc.hasTargetCall) return;

    auto cfg = buildStandardCFG(fd, ctx);
    if (!cfg) return;

    auto meetFn = [](NonReentrantState& target, const NonReentrantState& incoming) -> bool {
        bool changed = false;
        for (const auto& [vd, incSt] : incoming) {
            auto it = target.find(vd);
            if (it == target.end()) {
                target.emplace(vd, incSt);
                changed = true;
            } else if (incSt.invalidated && !it->second.invalidated) {
                it->second.invalidated = true;
                changed = true;
            }
        }
        return changed;
    };

    auto transferFn = [&](const CFGBlock& block, const NonReentrantState& inState) {
        NonReentrantState state = inState;
        processBlock2553(block, fd, ctx, state, false, nullptr);
        return state;
    };

    auto equalsFn = [](const NonReentrantState& a, const NonReentrantState& b) {
        return a == b;
    };

    auto df = runForwardDataflow<NonReentrantState>(
        *cfg, NonReentrantState{}, meetFn, transferFn, equalsFn);
    if (!df.converged) return;

    auto reachable = getReachableBlocks(*cfg);
    std::set<std::pair<std::string, unsigned>> reportedLines;
    std::vector<StalePtrFinding> findings;

    for (const CFGBlock* block : *cfg) {
        if (!block || reachable.count(block) == 0) continue;
        auto inIt = df.inStates.find(block);
        if (inIt == df.inStates.end()) continue;

        NonReentrantState state = inIt->second;
        findings.clear();
        processBlock2553(*block, fd, ctx, state, true, &findings);

        for (const auto& f : findings) {
            SourceLocation spelling = sm.getSpellingLoc(f.loc);
            if (spelling.isInvalid() || !Rule::isProjectLocation(spelling, sm, store_)) {
                continue;
            }
            std::string canon = Rule::getCanonicalFilePath(spelling, sm);
            unsigned line = sm.getSpellingLineNumber(spelling);
            if (canon.empty() || line == 0) continue;
            if (reportedLines.insert({ProjectFileFilter::normalisePath(canon), line}).second) {
                report(f.loc, f.message);
            }
        }
    }
}

} // namespace misra
