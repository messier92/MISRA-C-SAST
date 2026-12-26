// MISRA C++:2023 Required Rules — Phase 5 Modern C++17 & Stdlib Noncompliant Suite
// Covers: 6-7-2, 7-11-1, 8-1-1, 8-2-3, 8-2-5, 9-6-4, 13-3-1, 21-2-1, 21-2-3,
//         28-6-1, and 28-6-3.

#include <cstddef>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace misra2023_phase5_noncompliant {

// 6-7-2: Mutable global variable
int gMutableCounter = 0; // Noncompliant (MISRA2023-6-7-2)

// 7-11-1: Non-nullptr null-pointer constants (0 and NULL)
int testNullPtrConstants() {
    int* p1 = 0;    // Noncompliant (MISRA2023-7-11-1)
    int* p2 = NULL; // Noncompliant (MISRA2023-7-11-1)
    return (p1 == nullptr && p2 == nullptr) ? 0 : 1;
}

// 8-1-1: Non-transient lambda implicitly capturing `this`
class SensorWidget {
public:
    std::function<int()> makeCallback() {
        auto cb = [=]() { return reading_; }; // Noncompliant (MISRA2023-8-1-1)
        return cb;
    }

    std::function<int()> makeRefCallback() {
        return [&]() { return reading_ + 1; }; // Noncompliant (MISRA2023-8-1-1)
    }

private:
    int reading_ = 7;
};

// 8-2-3: Cast removing const or volatile qualification
int testCastRemovesConstVolatile(const int* cp, volatile int* vp) {
    int* p = const_cast<int*>(cp);  // Noncompliant (MISRA2023-8-2-3)
    int* q = const_cast<int*>(vp);  // Noncompliant (MISRA2023-8-2-3)
    return *p + *q;
}

// 8-2-5: Use of reinterpret_cast
std::uintptr_t testReinterpretCast(int* ptr) {
    return reinterpret_cast<std::uintptr_t>(ptr); // Noncompliant (MISRA2023-8-2-5)
}

// 9-6-4: [[noreturn]] function returning on a reachable path
[[noreturn]] void badNoReturnExplicit(int code) {
    if (code == 0) {
        return; // Noncompliant (MISRA2023-9-6-4)
    }
    std::abort();
}

[[noreturn]] void badNoReturnFalloff(int code) {
    if (code > 0) {
        std::abort();
    }
} // Noncompliant (MISRA2023-9-6-4)

// 13-3-1: Improper use of virtual / override / final on overriding methods
class BaseDevice {
public:
    virtual ~BaseDevice() = default;
    virtual int read() const { return 0; }
    virtual int write(int v) { return v; }
    virtual int reset() { return 0; }
};

class DerivedDevice : public BaseDevice {
public:
    int read() const { return 1; }                   // Noncompliant (MISRA2023-13-3-1)
    virtual int write(int v) override { return v; }  // Noncompliant (MISRA2023-13-3-1)
    int reset() override final { return 0; }         // Noncompliant (MISRA2023-13-3-1)
};

// 21-2-1: Prohibited <cstdlib> numeric conversion functions
double testCstdlibConverters(const char* text) {
    int a = std::atoi(text);       // Noncompliant (MISRA2023-21-2-1)
    long b = std::atol(text);      // Noncompliant (MISRA2023-21-2-1)
    long long c = std::atoll(text);// Noncompliant (MISRA2023-21-2-1)
    double d = std::atof(text);    // Noncompliant (MISRA2023-21-2-1)
    return static_cast<double>(a) + static_cast<double>(b) + static_cast<double>(c) + d;
}

// 21-2-3: Prohibited std::system call
int testSystemCall() {
    return std::system("echo hi"); // Noncompliant (MISRA2023-21-2-3)
}

// 28-6-1: std::move argument is const lvalue or rvalue
std::string makeTempString() {
    return std::string("temp");
}

std::string testBadStdMove() {
    const std::string frozen("immutable");
    std::string s1 = std::move(frozen);           // Noncompliant (MISRA2023-28-6-1)
    std::string s2 = std::move(makeTempString()); // Noncompliant (MISRA2023-28-6-1)
    return s1 + s2;
}

// 28-6-3: Use of object while in a potentially moved-from state
std::size_t testUseAfterMove(bool cond) {
    std::string src("payload");
    std::string dst = std::move(src);
    std::size_t bad1 = src.size(); // Noncompliant (MISRA2023-28-6-3)

    std::vector<int> vec = {1, 2, 3};
    std::vector<int> sink;
    if (cond) {
        sink = std::move(vec);
    }
    std::size_t bad2 = vec.size(); // Noncompliant (MISRA2023-28-6-3)

    return dst.size() + sink.size() + bad1 + bad2;
}

} // namespace misra2023_phase5_noncompliant
