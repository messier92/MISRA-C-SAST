#include "Rule2023_1162.h"
#include "analysis/CFGRunner.h"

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

using InitSet = std::set<const ValueDecl*>;

bool isTrackedScalarLocal(const VarDecl* vd) {
    if (!vd) return false;
    if (!vd->hasLocalStorage() || isa<ParmVarDecl>(vd) || isa<ImplicitParamDecl>(vd)) {
        return false;
    }
    if (vd->isStaticLocal() || vd->isExceptionVariable() || vd->isImplicit()) {
        return false;
    }
    QualType qt = vd->getType().getCanonicalType();
    return !qt.isNull() && qt->isScalarType();
}

const ValueDecl* extractDirectTrackedTarget(const Expr* e,
                                            const std::unordered_set<const ValueDecl*>& tracked) {
    if (!e) return nullptr;
    e = e->IgnoreParenImpCasts();
    if (const auto* dre = dyn_cast<DeclRefExpr>(e)) {
        const auto* vd = dyn_cast_or_null<ValueDecl>(dre->getDecl());
        if (vd) {
            const auto* canon = cast<ValueDecl>(vd->getCanonicalDecl());
            if (tracked.count(canon) > 0) return canon;
        }
    } else if (const auto* me = dyn_cast<MemberExpr>(e)) {
        if (isa<CXXThisExpr>(me->getBase()->IgnoreParenImpCasts())) {
            if (const auto* fd = dyn_cast<FieldDecl>(me->getMemberDecl())) {
                const auto* canon = cast<ValueDecl>(fd->getCanonicalDecl());
                if (tracked.count(canon) > 0) return canon;
            }
        }
    }
    return nullptr;
}

/// Collect every descendant Stmt of `root` (excluding `root` itself) so we can
/// skip subexpression CFGStmts that belong to a larger top-level CFGStmt in the
/// same basic block.
void collectStrictDescendants(const Stmt* root,
                              std::unordered_set<const Stmt*>& out) {
    if (!root) return;
    for (const Stmt* child : root->children()) {
        if (!child) continue;
        if (out.insert(child).second) {
            collectStrictDescendants(child, out);
        }
    }
}

struct UninitFinding {
    const ValueDecl* decl = nullptr;
    SourceLocation   loc;
    bool             isPointerDeref = false;
};

/// Evaluate a statement/expression in C++ evaluation order, updating `state`
/// (definite-initialization set) and optionally recording uninitialized reads.
void evalStmt(const Stmt* stmt,
              const std::unordered_set<const ValueDecl*>& tracked,
              InitSet& state,
              bool recordFindings,
              std::vector<UninitFinding>* findings,
              bool insideDeref = false) {
    if (!stmt) return;

    // Stop at nested lambdas or local classes.
    if (isa<LambdaExpr>(stmt) || isa<UnaryExprOrTypeTraitExpr>(stmt)) {
        return;
    }

    if (const auto* ds = dyn_cast<DeclStmt>(stmt)) {
        for (const Decl* d : ds->decls()) {
            if (const auto* vd = dyn_cast<VarDecl>(d)) {
                const auto* canon = cast<ValueDecl>(vd->getCanonicalDecl());
                if (vd->hasInit()) {
                    evalStmt(vd->getInit(), tracked, state, recordFindings, findings, false);
                    if (tracked.count(canon) > 0) {
                        state.insert(canon);
                    }
                }
            }
        }
        return;
    }

    if (const auto* bo = dyn_cast<BinaryOperator>(stmt)) {
        if (bo->getOpcode() == BO_Assign) {
            // Evaluate RHS first.
            evalStmt(bo->getRHS(), tracked, state, recordFindings, findings, false);
            if (const ValueDecl* target = extractDirectTrackedTarget(bo->getLHS(), tracked)) {
                state.insert(target);
            } else {
                // Indirect LHS such as `*pi = j` or `arr[i] = j` reads `pi` / `i`.
                evalStmt(bo->getLHS(), tracked, state, recordFindings, findings, false);
            }
            return;
        }
        if (bo->isCompoundAssignmentOp()) {
            evalStmt(bo->getRHS(), tracked, state, recordFindings, findings, false);
            evalStmt(bo->getLHS(), tracked, state, recordFindings, findings, false);
            if (const ValueDecl* target = extractDirectTrackedTarget(bo->getLHS(), tracked)) {
                state.insert(target);
            }
            return;
        }
        evalStmt(bo->getLHS(), tracked, state, recordFindings, findings, false);
        evalStmt(bo->getRHS(), tracked, state, recordFindings, findings, false);
        return;
    }

    if (const auto* uo = dyn_cast<UnaryOperator>(stmt)) {
        if (uo->getOpcode() == UO_AddrOf) {
            // Taking address `&var` (commonly for out-parameters like scanf/init):
            // do not flag as a read, and conservatively treat as initialized.
            if (const ValueDecl* target = extractDirectTrackedTarget(uo->getSubExpr(), tracked)) {
                state.insert(target);
            } else {
                evalStmt(uo->getSubExpr(), tracked, state, recordFindings, findings, false);
            }
            return;
        }
        if (uo->getOpcode() == UO_Deref) {
            evalStmt(uo->getSubExpr(), tracked, state, recordFindings, findings, true);
            return;
        }
        if (uo->isIncrementDecrementOp()) {
            evalStmt(uo->getSubExpr(), tracked, state, recordFindings, findings, false);
            if (const ValueDecl* target = extractDirectTrackedTarget(uo->getSubExpr(), tracked)) {
                state.insert(target);
            }
            return;
        }
        evalStmt(uo->getSubExpr(), tracked, state, recordFindings, findings, false);
        return;
    }

    if (const auto* call = dyn_cast<CallExpr>(stmt)) {
        evalStmt(call->getCallee(), tracked, state, recordFindings, findings, false);
        const FunctionDecl* callee = call->getDirectCallee();
        for (unsigned i = 0; i < call->getNumArgs(); ++i) {
            const Expr* arg = call->getArg(i);
            bool isNonConstLvalRefParam = false;
            if (callee && i < callee->getNumParams()) {
                QualType pType = callee->getParamDecl(i)->getType().getCanonicalType();
                if (pType->isLValueReferenceType() &&
                    !pType->getPointeeType().isConstQualified()) {
                    isNonConstLvalRefParam = true;
                }
            }
            if (isNonConstLvalRefParam) {
                if (const ValueDecl* target = extractDirectTrackedTarget(arg, tracked)) {
                    state.insert(target);
                    continue;
                }
            }
            evalStmt(arg, tracked, state, recordFindings, findings, false);
        }
        return;
    }

    if (const auto* dre = dyn_cast<DeclRefExpr>(stmt)) {
        const auto* vd = dyn_cast_or_null<ValueDecl>(dre->getDecl());
        if (vd) {
            const auto* canon = cast<ValueDecl>(vd->getCanonicalDecl());
            if (tracked.count(canon) > 0 && state.count(canon) == 0) {
                if (recordFindings && findings) {
                    findings->push_back(UninitFinding{canon, dre->getLocation(), insideDeref});
                    // Avoid cascading duplicate reports for the same object in subsequent statements.
                    state.insert(canon);
                }
            }
        }
        return;
    }

    if (const auto* me = dyn_cast<MemberExpr>(stmt)) {
        if (isa<CXXThisExpr>(me->getBase()->IgnoreParenImpCasts())) {
            if (const auto* fd = dyn_cast<FieldDecl>(me->getMemberDecl())) {
                const auto* canon = cast<ValueDecl>(fd->getCanonicalDecl());
                if (tracked.count(canon) > 0 && state.count(canon) == 0) {
                    if (recordFindings && findings) {
                        findings->push_back(UninitFinding{canon, me->getMemberLoc(), insideDeref});
                        state.insert(canon);
                    }
                }
            }
            return;
        }
        evalStmt(me->getBase(), tracked, state, recordFindings, findings, me->isArrow());
        return;
    }

    if (const auto* ic = dyn_cast<ImplicitCastExpr>(stmt)) {
        evalStmt(ic->getSubExpr(), tracked, state, recordFindings, findings, insideDeref);
        return;
    }
    if (const auto* pe = dyn_cast<ParenExpr>(stmt)) {
        evalStmt(pe->getSubExpr(), tracked, state, recordFindings, findings, insideDeref);
        return;
    }

    for (const Stmt* child : stmt->children()) {
        evalStmt(child, tracked, state, recordFindings, findings, false);
    }
}

void processBlockElements(const CFGBlock& block,
                          const std::unordered_set<const ValueDecl*>& tracked,
                          InitSet& state,
                          bool recordFindings,
                          std::vector<UninitFinding>* findings) {
    // Identify subexpressions belonging to a larger CFGStmt in the same block
    // so each statement is evaluated exactly once in proper C++ order.
    std::unordered_set<const Stmt*> nestedStmts;
    for (const CFGElement& elem : block) {
        if (auto cs = elem.getAs<CFGStmt>()) {
            collectStrictDescendants(cs->getStmt(), nestedStmts);
        }
    }

    for (const CFGElement& elem : block) {
        if (auto initElem = elem.getAs<CFGInitializer>()) {
            if (const CXXCtorInitializer* ci = initElem->getInitializer()) {
                if (ci->isMemberInitializer() && ci->getMember()) {
                    const auto* canon = cast<ValueDecl>(ci->getMember()->getCanonicalDecl());
                    if (ci->getInit()) {
                        evalStmt(ci->getInit(), tracked, state, recordFindings, findings, false);
                    }
                    if (tracked.count(canon) > 0) {
                        state.insert(canon);
                    }
                }
            }
            continue;
        }
        if (auto cs = elem.getAs<CFGStmt>()) {
            const Stmt* s = cs->getStmt();
            if (!s || nestedStmts.count(s) > 0) continue;
            evalStmt(s, tracked, state, recordFindings, findings, false);
        }
    }
}

} // namespace

Rule2023_1162::Rule2023_1162()
    : Rule("MISRA2023-11-6-2",
           "The value of an object must not be read before it has been set.",
           MisraStandard::Cpp2023,
           RuleCategory::Mandatory,
           RuleScope::SingleTU) {}

void Rule2023_1162::registerMatchers(MatchFinder& finder) {
    finder.addMatcher(functionDecl(isDefinition()).bind("func"), this);
}

void Rule2023_1162::run(const MatchFinder::MatchResult& result) {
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

    // 1. Gather tracked local scalar variables and (for constructors) scalar fields.
    std::unordered_set<const ValueDecl*> tracked;
    std::vector<const FieldDecl*> trackedCtorFields;
    InitSet entryState;

    struct LocalCollector : SafeASTVisitor<LocalCollector> {
        std::unordered_set<const ValueDecl*>& tracked;
        explicit LocalCollector(std::unordered_set<const ValueDecl*>& t) : tracked(t) {}
        bool TraverseLambdaExpr(LambdaExpr*) { return true; }
        bool TraverseCXXRecordDecl(CXXRecordDecl*) { return true; }
        bool VisitVarDecl(VarDecl* vd) {
            if (isTrackedScalarLocal(vd)) {
                tracked.insert(cast<ValueDecl>(vd->getCanonicalDecl()));
            }
            return true;
        }
    } localCol(tracked);
    localCol.TraverseStmt(fd->getBody());

    const auto* ctor = dyn_cast<CXXConstructorDecl>(fd);
    bool checkCtorFields = ctor &&
                           !ctor->isDelegatingConstructor() &&
                           !ctor->isCopyOrMoveConstructor() &&
                           ctor->getParent() != nullptr;
    if (checkCtorFields) {
        const CXXRecordDecl* cls = ctor->getParent();
        for (const FieldDecl* field : cls->fields()) {
            if (!field || field->isImplicit() || field->isUnnamedBitfield()) continue;
            if (field->hasInClassInitializer()) continue;
            QualType qt = field->getType().getCanonicalType();
            if (!qt.isNull() && qt->isScalarType()) {
                const auto* canon = cast<FieldDecl>(field->getCanonicalDecl());
                tracked.insert(canon);
                trackedCtorFields.push_back(canon);
            }
        }
        for (const CXXCtorInitializer* ci : ctor->inits()) {
            if (ci && ci->isMemberInitializer() && ci->getMember()) {
                const auto* canon = cast<ValueDecl>(ci->getMember()->getCanonicalDecl());
                if (tracked.count(canon) > 0) {
                    entryState.insert(canon);
                }
            }
        }
    }

    if (tracked.empty()) return;

    // 2. Build CFG and solve definite-initialization via forward intersection dataflow.
    auto cfg = buildStandardCFG(fd, ctx);
    if (!cfg) return;

    auto meetFn = [](InitSet& target, const InitSet& incoming) -> bool {
        InitSet inter;
        for (const ValueDecl* d : target) {
            if (incoming.count(d) > 0) inter.insert(d);
        }
        bool changed = (inter != target);
        target = std::move(inter);
        return changed;
    };

    auto transferFn = [&](const CFGBlock& block, const InitSet& inState) -> InitSet {
        InitSet state = inState;
        processBlockElements(block, tracked, state, false, nullptr);
        return state;
    };

    auto equalsFn = [](const InitSet& a, const InitSet& b) { return a == b; };

    auto df = runForwardDataflow<InitSet>(*cfg, entryState, meetFn, transferFn, equalsFn);
    if (!df.converged) return;

    // 3. Replay each reachable block with its converged incoming state to collect
    //    uninitialized reads.
    auto reachable = getReachableBlocks(*cfg);
    std::vector<UninitFinding> findings;
    std::set<const ValueDecl*> reportedDecls;

    for (const CFGBlock* block : *cfg) {
        if (!block || reachable.count(block) == 0) continue;
        auto inIt = df.inStates.find(block);
        if (inIt == df.inStates.end()) continue;

        InitSet state = inIt->second;
        findings.clear();
        processBlockElements(*block, tracked, state, true, &findings);

        for (const UninitFinding& f : findings) {
            if (!f.decl || !reportedDecls.insert(f.decl).second) continue;
            std::string name = f.decl->getNameAsString();
            std::string msg = f.isPointerDeref
                ? "Pointer '" + name + "' may be dereferenced before it has been initialized [MISRA2023-11-6-2]"
                : "Object '" + name + "' may be read before its value has been set [MISRA2023-11-6-2]";
            report(f.loc, msg);
        }
    }

    // 4. For constructors, verify all tracked scalar/pointer members are definitely
    //    initialized along every path reaching the constructor exit.
    if (checkCtorFields && !trackedCtorFields.empty()) {
        const CFGBlock* exitBlock = &cfg->getExit();
        auto exitIt = df.inStates.find(exitBlock);
        if (reachable.count(exitBlock) > 0 && exitIt != df.inStates.end()) {
            const InitSet& exitState = exitIt->second;
            std::vector<std::string> uninitMembers;
            for (const FieldDecl* field : trackedCtorFields) {
                if (exitState.count(field) == 0) {
                    uninitMembers.push_back(field->getNameAsString());
                }
            }
            if (!uninitMembers.empty()) {
                std::string listStr;
                for (size_t i = 0; i < uninitMembers.size(); ++i) {
                    if (i > 0) listStr += ", ";
                    listStr += "'" + uninitMembers[i] + "'";
                }
                SourceLocation endLoc = ctor->getBody()->getEndLoc();
                if (endLoc.isInvalid()) endLoc = ctor->getLocation();
                report(endLoc,
                       "Constructor leaves member variable(s) " + listStr +
                       " uninitialized on at least one execution path [MISRA2023-11-6-2]");
            }
        }
    }
}

} // namespace misra
