// MISRA C++:2023 Required Rules — Phase 5 Modern C++17 & Stdlib Compliant Suite
// Expected violations under --standard=2023 --category=required: 0.

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace misra2023_phase5_compliant {

// 6-7-2 compliant: const and constexpr file-scope constants are permitted.
constexpr int kMaxChannels = 8;
const double kScaleFactor = 1.5;

// 7-11-1 compliant: always use nullptr for null pointers.
int testNullPtrCompliant() {
    int* p = nullptr;
    return (p == nullptr) ? kMaxChannels : 0;
}

// 8-1-1 compliant: transient lambdas and explicit [this] / [*this] capture.
class SafeWidget {
public:
    int computeTransient() const {
        std::vector<int> vals = {1, 2, 3};
        int total = 0;
        static_cast<void>(std::for_each(vals.begin(), vals.end(), [&](int v) {
            total += v + offset_;
        }));
        return total;
    }

    std::function<int()> makeExplicitThisCallback() const {
        auto cb = [this]() { return offset_; };
        return cb;
    }

    std::function<int()> makeCopyThisCallback() const {
        return [*this]() { return offset_; };
    }

private:
    int offset_ = 4;
};

// 8-2-3 & 8-2-5 compliant: static_cast and const_cast that only adds const.
double testSafeCasts(int* mutablePtr, int value) {
    const int* addedConst = const_cast<const int*>(mutablePtr);
    double widened = static_cast<double>(*addedConst + value) * kScaleFactor;
    return widened;
}

// 9-6-4 compliant: [[noreturn]] function terminates via std::abort or throw on all paths.
[[noreturn]] void safeNoReturn(int code) {
    if (code == 0) {
        throw std::runtime_error("fatal zero");
    }
    std::abort();
}

// 13-3-1 compliant: virtual on base, override or final (never combined) on derived.
class SafeBase {
public:
    virtual ~SafeBase() = default;
    virtual int read() const { return 0; }
    virtual int reset() { return 0; }
};

class SafeDerived : public SafeBase {
public:
    int read() const override { return 1; }
    int reset() final { return 0; }
};

// 21-2-1 compliant: use strtol / strtod instead of atoi / atof.
double testSafeStringParse(const char* text) {
    char* endPtr = nullptr;
    long v = std::strtol(text, &endPtr, 10);
    double d = std::strtod(text, &endPtr);
    return static_cast<double>(v) + d;
}

// 28-6-1 & 28-6-3 compliant: move non-const lvalue, and reassign/clear before reuse.
std::size_t testSafeMoveAndReassign(bool cond) {
    std::string src("hello");
    std::string dst = std::move(src);
    src = "reinitialized";
    std::size_t n1 = src.size();

    std::vector<int> vec = {1, 2, 3};
    std::vector<int> sink;
    if (cond) {
        sink = std::move(vec);
    }
    vec.clear();
    vec.push_back(42);
    std::size_t n2 = vec.size();

    return dst.size() + sink.size() + n1 + n2;
}

} // namespace misra2023_phase5_compliant
