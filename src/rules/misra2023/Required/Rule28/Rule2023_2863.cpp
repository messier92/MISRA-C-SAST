#include "Rule2023_2863.h"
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

using MovedSet = std::set<const VarDecl*>;

struct MoveUseFinding {
    const VarDecl* var = nullptr;
    SourceLocation loc;
};

void collectDesc2863(const Stmt* root, std::unordered_set<const Stmt*>& out) {
    if (!root) return;
    for (const Stmt* child : root->children()) {
        if (!child) continue;
        if (out.insert(child).second) {
            collectDesc2863(child, out);
        }
    }
}

bool isStdMoveCall(const CallExpr* call, const VarDecl*& outMovedVar) {
    if (!call || call->getNumArgs() != 1) return false;
    const FunctionDecl* callee = call->getDirectCallee();
    if (!callee || !callee->getIdentifier() || callee->getName() != "move") {
        return false;
    }
    if (!isGlobalOrStdFunction(callee)) return false;

    const Expr* arg = call->getArg(0)->IgnoreParenImpCasts();
    if (const auto* dre = dyn_cast<DeclRefExpr>(arg)) {
        if (const auto* vd = dyn_cast<VarDecl>(dre->getDecl())) {
            // Moving scalar types (int, pointer, etc.) does not leave them in an
            // unspecified moved-from state; track class/record types.
            QualType qt = vd->getType().getCanonicalType();
            if (!qt.isNull() && qt->isRecordType() && !qt.isConstQualified()) {
                outMovedVar = cast<VarDecl>(vd->getCanonicalDecl());
                return true;
            }
        }
    }
    return false;
}

bool isReinitializingMethodName(llvm::StringRef name) {
    return name == "clear"  ||
           name == "reset"  ||
           name == "assign" ||
           name == "swap";
}

const VarDecl* getDirectVar(const Expr* e) {
    if (!e) return nullptr;
    e = e->IgnoreParenImpCasts();
    if (const auto* dre = dyn_cast<DeclRefExpr>(e)) {
        if (const auto* vd = dyn_cast<VarDecl>(dre->getDecl())) {
            return cast<VarDecl>(vd->getCanonicalDecl());
        }
    }
    return nullptr;
}

void evalStmt2863(const Stmt* stmt,
                  MovedSet& moved,
                  bool recordFindings,
                  std::vector<MoveUseFinding>* findings) {
    if (!stmt || isa<LambdaExpr>(stmt) || isa<UnaryExprOrTypeTraitExpr>(stmt)) {
        return;
    }

    // Reassignment via `operator=` or `=` resets moved-from state AFTER evaluating RHS.
    if (const auto* opCall = dyn_cast<CXXOperatorCallExpr>(stmt)) {
        if (opCall->getOperator() == OO_Equal && opCall->getNumArgs() == 2) {
            evalStmt2863(opCall->getArg(1), moved, recordFindings, findings);
            if (const VarDecl* lhsVar = getDirectVar(opCall->getArg(0))) {
                moved.erase(lhsVar);
                return;
            }
            evalStmt2863(opCall->getArg(0), moved, recordFindings, findings);
            return;
        }
    }

    if (const auto* bo = dyn_cast<BinaryOperator>(stmt)) {
        if (bo->getOpcode() == BO_Assign) {
            evalStmt2863(bo->getRHS(), moved, recordFindings, findings);
            if (const VarDecl* lhsVar = getDirectVar(bo->getLHS())) {
                moved.erase(lhsVar);
                return;
            }
            evalStmt2863(bo->getLHS(), moved, recordFindings, findings);
            return;
        }
    }

    // Reinitializing member calls like `obj.clear()` or `obj.reset()` restore well-defined state.
    if (const auto* mcall = dyn_cast<CXXMemberCallExpr>(stmt)) {
        const CXXMethodDecl* method = mcall->getMethodDecl();
        const VarDecl* objVar = getDirectVar(mcall->getImplicitObjectArgument());
        if (objVar && method && method->getIdentifier() &&
            isReinitializingMethodName(method->getName())) {
            for (unsigned i = 0; i < mcall->getNumArgs(); ++i) {
                evalStmt2863(mcall->getArg(i), moved, recordFindings, findings);
            }
            moved.erase(objVar);
            return;
        }
    }

    // `std::move(x)`: check if `x` is already moved-from, then mark `x` as moved-from!
    if (const auto* call = dyn_cast<CallExpr>(stmt)) {
        const VarDecl* movedVar = nullptr;
        if (isStdMoveCall(call, movedVar)) {
            if (moved.count(movedVar) > 0 && recordFindings && findings) {
                findings->push_back(MoveUseFinding{movedVar, call->getBeginLoc()});
            }
            moved.insert(movedVar);
            return;
        }
    }

    // Any other read/use of a variable currently in `moved` is a use-after-move.
    if (const auto* dre = dyn_cast<DeclRefExpr>(stmt)) {
        if (const auto* vd = dyn_cast<VarDecl>(dre->getDecl())) {
            const auto* canon = cast<VarDecl>(vd->getCanonicalDecl());
            if (moved.count(canon) > 0 && recordFindings && findings) {
                findings->push_back(MoveUseFinding{canon, dre->getLocation()});
                // Avoid cascading duplicate hits for the same moved-from object.
                moved.erase(canon);
            }
        }
        return;
    }

    for (const Stmt* child : stmt->children()) {
        evalStmt2863(child, moved, recordFindings, findings);
    }
}

void processBlock2863(const CFGBlock& block,
                      MovedSet& moved,
                      bool recordFindings,
                      std::vector<MoveUseFinding>* findings) {
    std::unordered_set<const Stmt*> nested;
    for (const CFGElement& elem : block) {
        if (auto cs = elem.getAs<CFGStmt>()) {
            collectDesc2863(cs->getStmt(), nested);
        }
    }
    for (const CFGElement& elem : block) {
        if (auto cs = elem.getAs<CFGStmt>()) {
            const Stmt* s = cs->getStmt();
            if (!s || nested.count(s) > 0) continue;
            evalStmt2863(s, moved, recordFindings, findings);
        }
    }
}

} // namespace

Rule2023_2863::Rule2023_2863()
    : Rule("MISRA2023-28-6-3",
           "An object shall not be used while in a potentially moved-from state.",
           MisraStandard::Cpp2023,
           RuleCategory::Required,
           RuleScope::SingleTU) {}

void Rule2023_2863::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(functionDecl(isDefinition()).bind("func"), this);
}

void Rule2023_2863::run(const MatchFinder::MatchResult& result) {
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

    // Quick pre-scan: skip building CFG if this function never calls `std::move`.
    struct MovePreScan : SafeASTVisitor<MovePreScan> {
        bool hasMove = false;
        bool VisitCallExpr(CallExpr* ce) {
            const VarDecl* dummy = nullptr;
            if (isStdMoveCall(ce, dummy)) {
                hasMove = true;
                return false;
            }
            return true;
        }
    } pre;
    pre.TraverseStmt(fd->getBody());
    if (!pre.hasMove) return;

    auto cfg = buildStandardCFG(fd, ctx);
    if (!cfg) return;

    // Union meet: an object is in a *potentially* moved-from state if moved on ANY incoming path.
    auto meetFn = [](MovedSet& target, const MovedSet& incoming) -> bool {
        bool changed = false;
        for (const VarDecl* v : incoming) {
            if (target.insert(v).second) changed = true;
        }
        return changed;
    };

    auto transferFn = [](const CFGBlock& block, const MovedSet& inState) {
        MovedSet state = inState;
        processBlock2863(block, state, false, nullptr);
        return state;
    };

    auto equalsFn = [](const MovedSet& a, const MovedSet& b) { return a == b; };

    auto df = runForwardDataflow<MovedSet>(*cfg, MovedSet{}, meetFn, transferFn, equalsFn);
    if (!df.converged) return;

    auto reachable = getReachableBlocks(*cfg);
    std::vector<MoveUseFinding> findings;
    std::set<std::pair<std::string, unsigned>> reportedLines;

    for (const CFGBlock* block : *cfg) {
        if (!block || reachable.count(block) == 0) continue;
        auto inIt = df.inStates.find(block);
        if (inIt == df.inStates.end()) continue;

        MovedSet state = inIt->second;
        findings.clear();
        processBlock2863(*block, state, true, &findings);

        for (const auto& f : findings) {
            SourceLocation spelling = sm.getSpellingLoc(f.loc);
            if (spelling.isInvalid() || !Rule::isProjectLocation(spelling, sm, store_)) {
                continue;
            }
            std::string canon = Rule::getCanonicalFilePath(spelling, sm);
            unsigned line = sm.getSpellingLineNumber(spelling);
            if (canon.empty() || line == 0) continue;
            if (reportedLines.insert({ProjectFileFilter::normalisePath(canon), line}).second) {
                report(f.loc,
                       "Object '" + f.var->getNameAsString() +
                       "' is used while in a potentially moved-from state [MISRA2023-28-6-3]");
            }
        }
    }
}

} // namespace misra
