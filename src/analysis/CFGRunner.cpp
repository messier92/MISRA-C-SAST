#include "CFGRunner.h"

#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/Stmt.h"

#include <queue>

using namespace clang;

namespace misra {
namespace analysis {

std::unique_ptr<CFG> buildStandardCFG(const FunctionDecl* fd, ASTContext& ctx) {
    if (!fd || !fd->hasBody()) return nullptr;
    Stmt* body = fd->getBody();
    if (!body) return nullptr;

    CFG::BuildOptions opts;
    opts.PruneTriviallyFalseEdges = true;
    opts.AddInitializers          = true;
    opts.AddImplicitDtors         = false;
    opts.AddTemporaryDtors        = false;
    opts.AddEHEdges               = false;

    return CFG::buildCFG(fd, body, &ctx, opts);
}

const CFG* FunctionCFGCache::getOrBuildCFG(const FunctionDecl* fd,
                                           ASTContext& ctx) {
    if (!fd || !fd->hasBody()) return nullptr;
    auto it = cache_.find(fd);
    if (it != cache_.end()) {
        return it->second.get();
    }
    auto cfg = buildStandardCFG(fd, ctx);
    const CFG* raw = cfg.get();
    cache_.emplace(fd, std::move(cfg));
    return raw;
}

void FunctionCFGCache::clear() {
    cache_.clear();
}

std::unordered_set<const CFGBlock*> getReachableBlocks(const CFG& cfg) {
    std::unordered_set<const CFGBlock*> visited;
    std::queue<const CFGBlock*> worklist;

    const CFGBlock* entry = &cfg.getEntry();
    visited.insert(entry);
    worklist.push(entry);

    while (!worklist.empty()) {
        const CFGBlock* cur = worklist.front();
        worklist.pop();

        for (auto it = cur->succ_begin(); it != cur->succ_end(); ++it) {
            const CFGBlock* succ = it->getReachableBlock();
            if (succ && visited.insert(succ).second) {
                worklist.push(succ);
            }
        }
    }
    return visited;
}

namespace {

bool blockEndsWithReturnOrNoReturn(const CFGBlock* block) {
    if (!block) return false;
    if (block->hasNoReturnElement()) return true;

    for (auto it = block->rbegin(); it != block->rend(); ++it) {
        if (auto cfgStmt = it->getAs<CFGStmt>()) {
            const Stmt* s = cfgStmt->getStmt();
            if (!s) continue;
            if (isa<ReturnStmt>(s) || isa<CXXThrowExpr>(s)) {
                return true;
            }
            if (const auto* call = dyn_cast<CallExpr>(s)) {
                if (const FunctionDecl* callee = call->getDirectCallee()) {
                    if (callee->isNoReturn()) {
                        return true;
                    }
                }
            }
            break;
        }
    }
    return false;
}

} // namespace

bool hasReachableExitWithoutReturn(const CFG& cfg) {
    auto reachable = getReachableBlocks(cfg);
    const CFGBlock* exitBlock = &cfg.getExit();
    if (reachable.count(exitBlock) == 0) {
        return false;
    }

    for (auto predIt = exitBlock->pred_begin(); predIt != exitBlock->pred_end(); ++predIt) {
        const CFGBlock* pred = predIt->getReachableBlock();
        if (!pred || reachable.count(pred) == 0) continue;
        if (!blockEndsWithReturnOrNoReturn(pred)) {
            return true;
        }
    }
    return false;
}

} // namespace analysis
} // namespace misra
