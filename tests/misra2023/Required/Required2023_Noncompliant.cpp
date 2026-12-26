// MISRA C++:2023 Required Rules — Adapted & C++17 Upgraded Noncompliant Suite
// Covers: 0-0-1, 0-1-2, 6-4-1, 7-0-2, 7-0-6, 8-2-2, 9-4-2, 12-3-1, 18-3-2,
//         18-4-1, and 19-3-4.

#include <cstdint>
#include <stdexcept>

// 19-3-4: Unparenthesized macro parameter
#define BAD_DOUBLE(x) (x + x) // Noncompliant (MISRA2023-19-3-4)

namespace misra2023_required_noncompliant {

// 0-0-1: Unreachable statement
int testUnreachable(int x) {
    return x + 1;
    int dead = 42; // Noncompliant (MISRA2023-0-0-1)
    return dead;
}

// 0-1-2: Ignored non-void return value
int computeVal(int a) { return a * 2; }
void testIgnoredReturn(int a) {
    computeVal(a); // Noncompliant (MISRA2023-0-1-2)
}

// 6-4-1: Inner-scope variable hiding outer-scope variable
constexpr int outerCount = 1;
int testShadowing() {
    int outerCount = 2; // Noncompliant (MISRA2023-6-4-1)
    return outerCount;
}

// 7-0-2: Non-bool operand to logical operator
int testBoolConversion(int flag) {
    if (!flag) { // Noncompliant (MISRA2023-7-0-2)
        return 1;
    }
    return 0;
}

// 7-0-6: Implicit signedness-changing and narrowing numeric conversions
int testNumericConversions(int32_t s32, uint32_t u32) {
    uint32_t badSign = s32; // Noncompliant (MISRA2023-7-0-6)
    int16_t badNarrow = s32; // Noncompliant (MISRA2023-7-0-6)
    return static_cast<int>(badSign) + static_cast<int>(badNarrow) + static_cast<int>(u32);
}

// 8-2-2: C-style cast
int testCStyleCast(double d) {
    int v = (int)d; // Noncompliant (MISRA2023-8-2-2)
    return v;
}

// 9-4-2: Switch clause without break/throw/return/[[fallthrough]]
int testSwitchFallthrough(int mode) {
    int out = 0;
    switch (mode) { // Noncompliant (MISRA2023-9-4-2)
        case 0:
            out = 10;
        case 1:
            out = 20;
            break;
        default:
            break;
    }
    return out;
}

// 12-3-1: Union keyword used
union BadUnion { // Noncompliant (MISRA2023-12-3-1)
    int i;
    float f;
};

// 18-3-2: Class exception caught by value
class CustomError {};
int testCatchByValue() {
    try {
        throw CustomError();
    } catch (CustomError e) { // Noncompliant (MISRA2023-18-3-2)
        (void)e;
        return 1;
    }
    return 0;
}

// 18-4-1: Destructor exiting with an exception
class ThrowingDtor {
public:
    ~ThrowingDtor() {
        if (flag_ != 0) {
            throw std::runtime_error("dtor error"); // Noncompliant (MISRA2023-18-4-1)
        }
    }
private:
    volatile int flag_ = 0;
};

} // namespace misra2023_required_noncompliant
