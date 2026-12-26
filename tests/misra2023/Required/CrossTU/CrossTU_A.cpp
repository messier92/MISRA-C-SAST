// MISRA C++:2023 Rule 6-2-2 (Required) — Cross-TU Translation Unit A
// Declares external variable and extern "C" function with one set of types.

extern const int matchingVersion;
extern const int sharedCalibrationLimit;

extern "C" int computeFrameCrc(int len);

namespace misra2023_crosstu_a {

int useCrossTuA() {
    return matchingVersion + sharedCalibrationLimit + computeFrameCrc(4);
}

} // namespace misra2023_crosstu_a
