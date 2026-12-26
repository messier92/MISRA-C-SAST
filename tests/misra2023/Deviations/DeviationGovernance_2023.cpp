// MISRA C++:2023 Deviation Governance Test Fixture
// Verifies:
//   1. Valid same-line Required deviation -> moved to Excluded Findings
//   2. Valid preceding-line Required deviation -> moved to Excluded Findings
//   3. Required deviation without rationale -> rejected (stays Confirmed)
//   4. Attempted Mandatory deviation -> rejected (Mandatory rules cannot be deviated)

#include <cstdint>

namespace misra2023_deviations {

std::uintptr_t validSameLineDeviation(int* ptr) {
    return reinterpret_cast<std::uintptr_t>(ptr); // MISRA-DEVIATION[MISRA2023-8-2-5]: Hardware register MMIO pointer cast
}

int validPrecedingLineDeviation(const int* cp) {
    // MISRA-DEVIATION[MISRA2023-8-2-3]: Legacy C driver API requires non-const pointer
    int* p = const_cast<int*>(cp);
    return *p;
}

std::uintptr_t invalidEmptyRationaleDeviation(int* ptr) {
    return reinterpret_cast<std::uintptr_t>(ptr); // MISRA-DEVIATION[MISRA2023-8-2-5]:
}

int* illegalMandatoryDeviation() {
    int localVal = 42;
    return &localVal; // MISRA-DEVIATION[MISRA2023-6-8-2]: Attempting illegal suppression of mandatory rule
}

} // namespace misra2023_deviations
