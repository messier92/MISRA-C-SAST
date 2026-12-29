// Translation-Unit Health Gate Fixture — Clean TU
// Parses cleanly (0 Clang errors) and MUST still report its MISRA violations
// and honor valid Required deviations normally.

#include <cstdint>

namespace health_gate_clean {

int* returnsLocalAddress() {
    int localValue = 7;
    return &localValue; // Noncompliant (MISRA2023-6-8-2)
}

std::uintptr_t usesReinterpretCast(int* ptr) {
    return reinterpret_cast<std::uintptr_t>(ptr); // Noncompliant (MISRA2023-8-2-5)
}

int usesCStyleCast(double value) {
    return (int)value; // Noncompliant (MISRA2023-8-2-2)
}

int validDeviatedConstCast(const int* cp) {
    int* p = const_cast<int*>(cp); // MISRA-DEVIATION[MISRA2023-8-2-3]: Verified safe legacy API
    return *p;
}

} // namespace health_gate_clean
