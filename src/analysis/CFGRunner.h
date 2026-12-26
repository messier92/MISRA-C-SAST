#ifndef MISRA_ANALYSIS_CFG_RUNNER_H
#define MISRA_ANALYSIS_CFG_RUNNER_H

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/Analysis/CFG.h"

#include <memory>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace misra {
namespace analysis {

/// Result of running a forward dataflow analysis over a Clang CFG.
template <typename State>
struct ForwardDataflowResult {
    std::unordered_map<const clang::CFGBlock*, State> inStates;
    std::unordered_map<const clang::CFGBlock*, State> outStates;
    bool converged = true;
};

/// Shared per-TU cache for Clang CFGs so multiple rules analyzing the same
/// function reuse one CFG build instead of rebuilding it repeatedly.
class FunctionCFGCache {
public:
    /// Build (or return cached) CFG for `fd`. Returns nullptr if `fd` has no
    /// body or CFG construction fails.
    const clang::CFG* getOrBuildCFG(const clang::FunctionDecl* fd,
                                    clang::ASTContext& ctx);

    void clear();

private:
    std::unordered_map<const clang::FunctionDecl*, std::unique_ptr<clang::CFG>> cache_;
};

/// Build a standalone CFG for `fd` with standardized options (pruning trivially
/// false edges, including constructor member initializers).
std::unique_ptr<clang::CFG> buildStandardCFG(const clang::FunctionDecl* fd,
                                             clang::ASTContext& ctx);

/// Return all blocks reachable from `cfg.getEntry()`.
std::unordered_set<const clang::CFGBlock*>
getReachableBlocks(const clang::CFG& cfg);

/// Return true if control flow can reach `cfg.getExit()` from `cfg.getEntry()`
/// along a reachable path that does not end in a `ReturnStmt`, `CXXThrowExpr`,
/// or a call to a `noreturn` function.
bool hasReachableExitWithoutReturn(const clang::CFG& cfg);

/// Generic forward worklist dataflow solver over `cfg`.
///
/// - `entryState`: initial state at `&cfg.getEntry()`.
/// - `meetFn(State& target, const State& incoming) -> bool`:
///       merges `incoming` into `target`, returning true if `target` changed.
/// - `transferBlockFn(const clang::CFGBlock& block, const State& inState) -> State`:
///       computes the outgoing state for `block` given its incoming state.
/// - `equalsFn(const State& a, const State& b) -> bool`:
///       returns true if two states are identical (used for fixed-point check).
template <typename State, typename MeetFn, typename TransferBlockFn, typename EqualsFn>
ForwardDataflowResult<State> runForwardDataflow(
    const clang::CFG& cfg,
    const State& entryState,
    MeetFn&& meetFn,
    TransferBlockFn&& transferBlockFn,
    EqualsFn&& equalsFn,
    size_t maxSteps = 4096) {
    ForwardDataflowResult<State> result;

    const clang::CFGBlock* entry = &cfg.getEntry();
    auto reachable = getReachableBlocks(cfg);

    result.inStates[entry] = entryState;
    result.outStates[entry] = transferBlockFn(*entry, entryState);

    std::queue<const clang::CFGBlock*> worklist;
    std::unordered_set<const clang::CFGBlock*> inQueue;

    for (auto it = entry->succ_begin(); it != entry->succ_end(); ++it) {
        const clang::CFGBlock* succ = it->getReachableBlock();
        if (succ && reachable.count(succ) > 0 && inQueue.insert(succ).second) {
            worklist.push(succ);
        }
    }

    size_t steps = 0;
    while (!worklist.empty()) {
        if (++steps > maxSteps) {
            result.converged = false;
            break;
        }

        const clang::CFGBlock* block = worklist.front();
        worklist.pop();
        inQueue.erase(block);

        // Compute incoming state by meeting all reachable predecessors that
        // already have an outgoing state.
        bool hasPred = false;
        State mergedIn{};
        for (auto predIt = block->pred_begin(); predIt != block->pred_end(); ++predIt) {
            const clang::CFGBlock* pred = predIt->getReachableBlock();
            if (!pred || reachable.count(pred) == 0) continue;
            auto outIt = result.outStates.find(pred);
            if (outIt == result.outStates.end()) continue;

            if (!hasPred) {
                mergedIn = outIt->second;
                hasPred = true;
            } else {
                meetFn(mergedIn, outIt->second);
            }
        }
        if (!hasPred) continue;

        result.inStates[block] = mergedIn;
        State newOut = transferBlockFn(*block, mergedIn);

        auto prevOutIt = result.outStates.find(block);
        bool changed = (prevOutIt == result.outStates.end()) ||
                       !equalsFn(prevOutIt->second, newOut);
        if (changed) {
            result.outStates[block] = std::move(newOut);
            for (auto succIt = block->succ_begin(); succIt != block->succ_end(); ++succIt) {
                const clang::CFGBlock* succ = succIt->getReachableBlock();
                if (succ && reachable.count(succ) > 0 && inQueue.insert(succ).second) {
                    worklist.push(succ);
                }
            }
        }
    }

    return result;
}

} // namespace analysis
} // namespace misra

#endif // MISRA_ANALYSIS_CFG_RUNNER_H
