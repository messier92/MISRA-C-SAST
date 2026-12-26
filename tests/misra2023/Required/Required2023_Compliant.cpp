// MISRA C++:2023 Required Rules — C++17 Compliant Test Suite
// Expected violations under --standard=2023 --category=required: 0.

#include <cstdint>
#include <stdexcept>
#include <variant>

#define SAFE_DOUBLE(x) ((x) + (x))

namespace misra2023_required_compliant {

int computeVal(int a) {
    return a * 2;
}

// 0-0-1 & 0-1-2 compliant: all code reachable, return values used or cast to void.
int testReachableAndUsed(int a) {
    [[maybe_unused]] int saved = computeVal(a);
    static_cast<void>(computeVal(a));
    return SAFE_DOUBLE(a);
}

// 6-4-1 & 6-7-2 compliant: distinct variable names across scopes, constexpr file-scope constant.
constexpr int moduleLevelVar = 10;
int testNoShadowing() {
    int localLevelVar = moduleLevelVar + 1;
    return localLevelVar;
}

// 7-0-2 compliant: explicit boolean comparisons.
int testExplicitBool(int flag) {
    if (flag == 0) {
        return 1;
    }
    return 0;
}

// 7-0-6 & 8-2-2 compliant: explicit C++ static_cast without implicit narrowing or signedness change.
int testSafeConversions(int32_t s32, double d) {
    uint32_t u32 = static_cast<uint32_t>(s32);
    int16_t s16 = static_cast<int16_t>(s32);
    int v = static_cast<int>(d);
    return static_cast<int>(u32) + static_cast<int>(s16) + v;
}

// 9-4-2 compliant (C++17 upgraded!): [[fallthrough]], return, break, and throw all terminate cleanly.
int testCxx17Switch(int mode) {
    int out = 0;
    switch (mode) {
        case 0:
            out = 10;
            [[fallthrough]];
        case 1:
            out += 20;
            break;
        case 2:
            return 99;
        case 3:
            throw std::runtime_error("bad mode");
        default:
            break;
    }
    return out;
}

// 12-3-1 compliant: C++17 std::variant instead of union.
int testVariantInsteadOfUnion() {
    std::variant<int32_t, float> v = int32_t{42};
    return std::get<int32_t>(v);
}

// 18-3-2 & 18-4-1 compliant: catch by const reference, non-throwing destructor.
class SafeError {};
class SafeResource {
public:
    ~SafeResource() noexcept {
        try {
            if (flag_ != 0) {
                throw SafeError();
            }
        } catch (const SafeError&) {
        }
    }
private:
    volatile int flag_ = 0;
};

int testCatchByConstRef() {
    try {
        throw SafeError();
    } catch (const SafeError& e) {
        (void)e;
        return 1;
    }
    return 0;
}

} // namespace misra2023_required_compliant
