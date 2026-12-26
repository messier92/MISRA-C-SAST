// MISRA C++:2023 Mandatory Rules — Comprehensive Compliant Test Suite
// Covers compliant patterns for Rules 6-8-2, 8-18-1, 11-6-2, 25-5-2, and 25-5-3.
// Expected violations under --standard=2023 --category=mandatory: 0.

#include <clocale>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

namespace misra2023_mandatory_compliant {

// ── 6-8-2 Compliant: static local, by-value return, by-value lambda, caught throw ──
const int32_t* returnStaticPtr() {
    static int32_t kVal = 42;
    return &kVal;
}

int32_t returnByValue(int32_t input) {
    input += 1;
    return input;
}

auto returnByValueLambda() {
    int32_t localVal = 10;
    return [localVal]() { return localVal; };
}

void throwAndCatchLocally() {
    try {
        int32_t errCode = 5;
        throw &errCode;
    } catch (...) {
    }
}

// ── 8-18-1 Compliant: disjoint union copy, struct field copy, memmove, non-overlapping memcpy ──
void nonOverlappingCopies() {
    union {
        short i;
        int j;
    } a = {0}, b = {1};
    a = b;

    int buf[8] = {};
    std::memcpy(&buf[0], &buf[4], 4 * sizeof(int));
    std::memmove(&buf[0], &buf[1], 4 * sizeof(int));
    (void)a;
}

// ── 11-6-2 Compliant: definite initialization on all branches and in constructor ──
int definiteLocalInit(int cond) {
    int val;
    if (cond > 0) {
        val = 10;
    } else {
        val = 20;
    }
    return val;
}

class ProperlyInitialized {
public:
    explicit ProperlyInitialized(int flag) : memberA_(0), memberB_('x') {
        if (flag == 0) {
            memberA_ = 1;
            memberB_ = 'a';
        } else {
            memberA_ = 2;
        }
    }

    int sum() const { return memberA_ + static_cast<int>(memberB_); }

private:
    int memberA_;
    char memberB_;
};

// ── 25-5-2 & 25-5-3 Compliant: const pointers + deep copy into std::string before 2nd call ──
int safeEnvAndLocaleUsage() {
    const char* envHome = std::getenv("HOME");
    std::string homeCopy;
    if (envHome != nullptr) {
        homeCopy = envHome;
    }

    const char* envUser = std::getenv("USER");
    std::string userCopy;
    if (envUser != nullptr) {
        userCopy = envUser;
    }

    const struct lconv* lc = std::localeconv();
    int result = (lc != nullptr && homeCopy == userCopy) ? 1 : 0;

    char buf[64] = {};
    const char* loc = std::setlocale(LC_ALL, nullptr);
    if (loc != nullptr) {
        std::strncpy(buf, loc, sizeof(buf) - 1);
    }

    return result + static_cast<int>(buf[0]);
}

} // namespace misra2023_mandatory_compliant
