// Translation-Unit Health Gate Fixture — Parse-Degraded TU (Missing Include)
// Fails to parse due to a missing header and unresolved types.
// Under the TU health gate, this file MUST report 0 confirmed violations and
// 0 excluded findings, and MUST be listed as Not Analyzed (parse-degraded)
// with its Clang diagnostics preserved.

#include "nonexistent_external_sdk_header.h"
#include <cstdint>

namespace health_gate_degraded {

int brokenFunction(ExternalSdkHandle* handle) {
    ExternalSdkConfig localCfg;
    int localVal = 1;
    int* p = &localVal;
    std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(p); // MISRA-DEVIATION[MISRA2023-8-2-5]: Should be gated, not excluded
    int castVal = (int)addr;
    return handle->process(localCfg) + castVal;
}

} // namespace health_gate_degraded
