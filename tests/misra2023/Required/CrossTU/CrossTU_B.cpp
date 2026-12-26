// MISRA C++:2023 Rule 6-2-2 (Required) — Cross-TU Translation Unit B
// Re-declares `sharedCalibrationLimit` and `computeFrameCrc` with conflicting types.

extern const int matchingVersion;
extern const double sharedCalibrationLimit; // Noncompliant (MISRA2023-6-2-2)

extern "C" double computeFrameCrc(double len); // Noncompliant (MISRA2023-6-2-2)

namespace misra2023_crosstu_b {

double useCrossTuB() {
    return static_cast<double>(matchingVersion) + sharedCalibrationLimit + computeFrameCrc(4.0);
}

} // namespace misra2023_crosstu_b
