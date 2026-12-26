#include "analysis/AliasOverlap.h"
#include "analysis/CFGRunner.h"
#include "analysis/Cxx17AndStdlibHelpers.h"
#include "analysis/LifetimeAnalysis.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Tooling/Tooling.h"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::cerr << "Assertion failed at " << __FILE__ << ":" << __LINE__ \
                      << ": " << #cond << "\n";                                \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

using namespace clang;
using namespace misra::analysis;

namespace {

std::unique_ptr<ASTUnit> buildTestAST(const std::string& code) {
    std::vector<std::string> args = {"-std=c++17", "-ffreestanding", "-w"};
    auto ast = clang::tooling::buildASTFromCodeWithArgs(code, args, "test.cpp");
    REQUIRE(ast != nullptr);
    return ast;
}

const FunctionDecl* findFuncByName(ASTContext& ctx, const std::string& name) {
    struct Finder : RecursiveASTVisitor<Finder> {
        std::string target;
        const FunctionDecl* found = nullptr;
        bool VisitFunctionDecl(FunctionDecl* fd) {
            if (fd && fd->hasBody() && fd->getNameAsString() == target) {
                found = fd;
                return false;
            }
            return true;
        }
    } f;
    f.target = name;
    f.TraverseDecl(ctx.getTranslationUnitDecl());
    return f.found;
}

/// 1. Test CFGRunner: caching, reachability, missing-return detection, and
///    forward worklist dataflow (definite initialization across if/else).
void testCFGRunnerAndDataflow() {
    const std::string code = R"cpp(
        int missingReturn(int x) {
            if (x > 0) {
                return 1;
            }
        }

        int completeReturn(int x) {
            if (x > 0) {
                return 1;
            } else {
                return 2;
            }
        }

        int definiteInit(int cond) {
            int bothInit;
            int oneInit;
            if (cond) {
                bothInit = 1;
                oneInit = 1;
            } else {
                bothInit = 2;
            }
            return bothInit + oneInit;
        }
    )cpp";

    auto ast = buildTestAST(code);
    ASTContext& ctx = ast->getASTContext();

    FunctionCFGCache cache;
    const FunctionDecl* fnMissing = findFuncByName(ctx, "missingReturn");
    const FunctionDecl* fnComplete = findFuncByName(ctx, "completeReturn");
    const FunctionDecl* fnDefInit = findFuncByName(ctx, "definiteInit");
    REQUIRE(fnMissing && fnComplete && fnDefInit);

    const CFG* cfgMissing1 = cache.getOrBuildCFG(fnMissing, ctx);
    const CFG* cfgMissing2 = cache.getOrBuildCFG(fnMissing, ctx);
    REQUIRE(cfgMissing1 != nullptr);
    REQUIRE(cfgMissing1 == cfgMissing2); // Cache hit
    REQUIRE(hasReachableExitWithoutReturn(*cfgMissing1));

    const CFG* cfgComplete = cache.getOrBuildCFG(fnComplete, ctx);
    REQUIRE(cfgComplete != nullptr);
    REQUIRE(!hasReachableExitWithoutReturn(*cfgComplete));

    // Forward definite-initialization dataflow (intersection meet):
    const CFG* cfgInit = cache.getOrBuildCFG(fnDefInit, ctx);
    REQUIRE(cfgInit != nullptr);

    using InitSet = std::set<std::string>;
    auto meet = [](InitSet& target, const InitSet& incoming) -> bool {
        InitSet inter;
        for (const auto& k : target) {
            if (incoming.count(k) > 0) inter.insert(k);
        }
        bool changed = (inter != target);
        target = std::move(inter);
        return changed;
    };
    auto transfer = [](const CFGBlock& block, const InitSet& inState) -> InitSet {
        InitSet state = inState;
        for (const CFGElement& elem : block) {
            if (auto cs = elem.getAs<CFGStmt>()) {
                if (const auto* bo = dyn_cast_or_null<BinaryOperator>(cs->getStmt())) {
                    if (bo->getOpcode() == BO_Assign) {
                        if (const auto* dre = dyn_cast_or_null<DeclRefExpr>(
                                bo->getLHS()->IgnoreParenImpCasts())) {
                            state.insert(dre->getDecl()->getNameAsString());
                        }
                    }
                }
            }
        }
        return state;
    };
    auto eq = [](const InitSet& a, const InitSet& b) { return a == b; };

    auto df = runForwardDataflow<InitSet>(*cfgInit, InitSet{}, meet, transfer, eq);
    REQUIRE(df.converged);

    const InitSet& exitIn = df.inStates.at(&cfgInit->getExit());
    REQUIRE(exitIn.count("bothInit") == 1); // Initialized on BOTH branches
    REQUIRE(exitIn.count("oneInit") == 0);  // Missing on else branch
}

/// 2. Test AliasOverlap: union member overlap vs. distinct union copy, plus
///    overlapping vs. non-overlapping memcpy byte ranges.
void testAliasOverlap() {
    const std::string code = R"cpp(
        extern "C" void* memcpy(void* dst, const void* src, unsigned long long n);
        struct Pair { int x; int y; };

        void testOps() {
            union { short i; int j; } a = {0}, b = {1};
            a.j = a.i; // SameUnionDifferentMembers
            a = b;     // NoOverlap

            Pair p = {1, 2};
            p.x = p.y; // NoOverlap (struct, not union)

            int buf[8] = {};
            memcpy(&buf[0], &buf[1], 8); // Overlapping: [0,8) vs [4,12)
            memcpy(&buf[0], &buf[2], 8); // Non-overlapping: [0,8) vs [8,16)
            memcpy(buf + 1, buf + 2, 8); // Overlapping: [4,12) vs [8,16)
        }
    )cpp";

    auto ast = buildTestAST(code);
    ASTContext& ctx = ast->getASTContext();
    const FunctionDecl* fn = findFuncByName(ctx, "testOps");
    REQUIRE(fn != nullptr);

    struct Collector : RecursiveASTVisitor<Collector> {
        std::vector<std::pair<const Expr*, const Expr*>> assigns;
        std::vector<const CallExpr*> calls;
        bool VisitExpr(Expr* e) {
            const Expr* lhs = nullptr;
            const Expr* rhs = nullptr;
            if (extractAssignmentOperands(e, lhs, rhs)) {
                assigns.emplace_back(lhs, rhs);
            }
            return true;
        }
        bool VisitCallExpr(CallExpr* ce) {
            if (ce && !isa<CXXOperatorCallExpr>(ce)) {
                calls.push_back(ce);
            }
            return true;
        }
    } col;
    col.TraverseStmt(fn->getBody());

    REQUIRE(col.assigns.size() == 3);
    REQUIRE(checkUnionMemberOverlap(col.assigns[0].first, col.assigns[0].second, ctx) ==
            OverlapKind::SameUnionDifferentMembers);
    REQUIRE(checkUnionMemberOverlap(col.assigns[1].first, col.assigns[1].second, ctx) ==
            OverlapKind::NoOverlap);
    REQUIRE(checkUnionMemberOverlap(col.assigns[2].first, col.assigns[2].second, ctx) ==
            OverlapKind::NoOverlap);

    REQUIRE(col.calls.size() == 3);
    REQUIRE(checkMemoryRangeOverlap(col.calls[0]->getArg(0), col.calls[0]->getArg(1),
                                    col.calls[0]->getArg(2), ctx) ==
            OverlapKind::OverlappingMemoryRange);
    REQUIRE(checkMemoryRangeOverlap(col.calls[1]->getArg(0), col.calls[1]->getArg(1),
                                    col.calls[1]->getArg(2), ctx) ==
            OverlapKind::NoOverlap);
    REQUIRE(checkMemoryRangeOverlap(col.calls[2]->getArg(0), col.calls[2]->getArg(1),
                                    col.calls[2]->getArg(2), ctx) ==
            OverlapKind::OverlappingMemoryRange);
}

/// 3. Test LifetimeAnalysis: returning address/reference to local, lambda
///    captures by ref/ptr vs. by value, and uncaught vs. caught throw &local.
void testLifetimeAnalysis() {
    const std::string code = R"cpp(
        int* retAddrLocal() {
            int var = 99;
            return &var;
        }
        int& retRefLocal() {
            int var = 99;
            return var;
        }
        int& retRefParam(int input) {
            input++;
            return input;
        }
        int* retIndirectPtr() {
            int var = 341;
            int* p2var = &var;
            return p2var;
        }
        int* retStaticLocal() {
            static int svar = 1;
            return &svar;
        }
        auto retLambdaByRef() {
            int var = 1;
            return [&var]() { return var; };
        }
        auto retLambdaInitPtr() {
            int var = 1;
            return [y = &var]() { return y; };
        }
        auto retLambdaByVal() {
            int var = 1;
            return [=]() { return var; };
        }
        void throwUncaughtLocal() {
            int error = 0;
            throw &error;
        }
        void throwCaughtLocal() {
            try {
                int error = 2;
                throw &error;
            } catch (...) {
            }
        }
    )cpp";

    auto ast = buildTestAST(code);
    ASTContext& ctx = ast->getASTContext();

    auto getFirstReturn = [&](const FunctionDecl* fd) -> const ReturnStmt* {
        struct RF : RecursiveASTVisitor<RF> {
            const ReturnStmt* ret = nullptr;
            bool TraverseLambdaExpr(LambdaExpr*) { return true; }
            bool VisitReturnStmt(ReturnStmt* r) { ret = r; return false; }
        } rf;
        rf.TraverseStmt(fd->getBody());
        return rf.ret;
    };
    auto getFirstThrow = [&](const FunctionDecl* fd) -> const CXXThrowExpr* {
        struct TF : RecursiveASTVisitor<TF> {
            const CXXThrowExpr* th = nullptr;
            bool VisitCXXThrowExpr(CXXThrowExpr* t) { th = t; return false; }
        } tf;
        tf.TraverseStmt(fd->getBody());
        return tf.th;
    };

    {
        const FunctionDecl* f = findFuncByName(ctx, "retAddrLocal");
        auto res = findEscapingLocalInReturnExpr(getFirstReturn(f)->getRetValue(), f);
        REQUIRE(res.kind == LocalEscapeKind::ReturnAddressOfLocal);
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "retRefLocal");
        auto res = findEscapingLocalInReturnExpr(getFirstReturn(f)->getRetValue(), f);
        REQUIRE(res.kind == LocalEscapeKind::ReturnReferenceToLocal);
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "retRefParam");
        auto res = findEscapingLocalInReturnExpr(getFirstReturn(f)->getRetValue(), f);
        REQUIRE(res.kind == LocalEscapeKind::ReturnReferenceToLocal);
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "retIndirectPtr");
        auto res = findEscapingLocalInReturnExpr(getFirstReturn(f)->getRetValue(), f);
        REQUIRE(!res.escaped());
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "retStaticLocal");
        auto res = findEscapingLocalInReturnExpr(getFirstReturn(f)->getRetValue(), f);
        REQUIRE(!res.escaped());
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "retLambdaByRef");
        auto res = findEscapingLocalInReturnExpr(getFirstReturn(f)->getRetValue(), f);
        REQUIRE(res.kind == LocalEscapeKind::ReturnLambdaCapturingLocalByRef);
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "retLambdaInitPtr");
        auto res = findEscapingLocalInReturnExpr(getFirstReturn(f)->getRetValue(), f);
        REQUIRE(res.kind == LocalEscapeKind::ReturnLambdaCapturingLocalAddress);
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "retLambdaByVal");
        auto res = findEscapingLocalInReturnExpr(getFirstReturn(f)->getRetValue(), f);
        REQUIRE(!res.escaped());
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "throwUncaughtLocal");
        auto res = findEscapingLocalInThrowExpr(getFirstThrow(f), f);
        REQUIRE(res.kind == LocalEscapeKind::ThrowAddressOfLocal);
    }
    {
        const FunctionDecl* f = findFuncByName(ctx, "throwCaughtLocal");
        auto res = findEscapingLocalInThrowExpr(getFirstThrow(f), f);
        REQUIRE(!res.escaped());
    }
}

/// 4. Test Cxx17AndStdlibHelpers: C++17 attributes, forwarding references,
///    and standard library non-reentrant / const-return / overlap-copy classification.
void testCxx17AndStdlibHelpers() {
    const std::string code = R"cpp(
        namespace std {
            char* getenv(const char*);
            char* setlocale(int, const char*);
            char* strerror(int);
            char* asctime(const void*);
            char* ctime(const long*);
            void* gmtime(const long*);
            void* localtime(const long*);
            char* strrchr(const char*, int);
            void* memcpy(void*, const void*, unsigned long long);
            void* memmove(void*, const void*, unsigned long long);
        }
        namespace custom_ns {
            char* getenv(const char*);
        }

        [[nodiscard]] int compute([[maybe_unused]] int x) {
            switch (x) {
                case 1:
                    [[fallthrough]];
                default:
                    return 0;
            }
        }

        template <typename T>
        void fwdFunc(T&& fwdParam, int&& rvalParam) {
            (void)fwdParam;
            (void)rvalParam;
        }
    )cpp";

    auto ast = buildTestAST(code);
    ASTContext& ctx = ast->getASTContext();

    // Attributes
    const FunctionDecl* computeFn = findFuncByName(ctx, "compute");
    REQUIRE(computeFn != nullptr);
    REQUIRE(hasNodiscardAttr(computeFn));
    REQUIRE(hasMaybeUnusedAttr(computeFn->getParamDecl(0)));

    struct FallthroughFinder : RecursiveASTVisitor<FallthroughFinder> {
        bool found = false;
        bool VisitStmt(Stmt* s) {
            if (hasFallthroughAttr(s)) found = true;
            return true;
        }
    } ff;
    ff.TraverseStmt(computeFn->getBody());
    REQUIRE(ff.found);

    // Forwarding reference vs. concrete rvalue reference
    const FunctionDecl* fwdFn = findFuncByName(ctx, "fwdFunc");
    REQUIRE(fwdFn != nullptr);
    REQUIRE(isForwardingReference(fwdFn->getParamDecl(0)));
    REQUIRE(!isForwardingReference(fwdFn->getParamDecl(1)));

    // Standard library classifications
    struct FuncMap : RecursiveASTVisitor<FuncMap> {
        std::unordered_map<std::string, const FunctionDecl*> byQual;
        bool VisitFunctionDecl(FunctionDecl* fd) {
            if (fd && fd->getIdentifier()) {
                byQual[fd->getQualifiedNameAsString()] = fd;
            }
            return true;
        }
    } fm;
    fm.TraverseDecl(ctx.getTranslationUnitDecl());

    REQUIRE(classifyConstReturnStdFunc(fm.byQual["std::getenv"]) == StdNonReentrantFamily::Getenv);
    REQUIRE(classifyConstReturnStdFunc(fm.byQual["std::setlocale"]) == StdNonReentrantFamily::Setlocale);
    REQUIRE(classifyConstReturnStdFunc(fm.byQual["std::strerror"]) == StdNonReentrantFamily::Strerror);
    REQUIRE(classifyConstReturnStdFunc(fm.byQual["std::asctime"]) == StdNonReentrantFamily::None);
    REQUIRE(classifyConstReturnStdFunc(fm.byQual["custom_ns::getenv"]) == StdNonReentrantFamily::None);

    REQUIRE(classifyNonReentrantStdFunc(fm.byQual["std::asctime"]) == StdNonReentrantFamily::AsctimeCtime);
    REQUIRE(classifyNonReentrantStdFunc(fm.byQual["std::ctime"]) == StdNonReentrantFamily::AsctimeCtime);
    REQUIRE(classifyNonReentrantStdFunc(fm.byQual["std::gmtime"]) == StdNonReentrantFamily::GmtimeLocaltime);
    REQUIRE(classifyNonReentrantStdFunc(fm.byQual["std::localtime"]) == StdNonReentrantFamily::GmtimeLocaltime);
    REQUIRE(classifyNonReentrantStdFunc(fm.byQual["custom_ns::getenv"]) == StdNonReentrantFamily::None);

    REQUIRE(isPointerPropagatingStdFunc(fm.byQual["std::strrchr"]));
    REQUIRE(!isPointerPropagatingStdFunc(fm.byQual["std::getenv"]));

    REQUIRE(isRawOverlapCopyFunc(fm.byQual["std::memcpy"]));
    REQUIRE(!isRawOverlapCopyFunc(fm.byQual["std::memmove"]));

    REQUIRE(isPointerToConstQualified(ctx.getPointerType(ctx.CharTy.withConst())));
    REQUIRE(!isPointerToConstQualified(ctx.getPointerType(ctx.CharTy)));
}

} // namespace

int main() {
    testCFGRunnerAndDataflow();
    testAliasOverlap();
    testLifetimeAnalysis();
    testCxx17AndStdlibHelpers();

    std::cout << "All Phase 2 analysis helper unit tests passed successfully.\n";
    return 0;
}
