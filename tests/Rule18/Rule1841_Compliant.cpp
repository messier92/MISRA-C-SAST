// MISRA C++:2008 Rule 18-4-1 — Compliant & Edge-Case Tests
// Covers placement new, placement operator delete, ordinary stack allocation,
// and unrelated user functions / class methods with similar names.

#include <cstddef>
#include <cstdint>
#include <new>

namespace rule1841_compliant {

struct SensorData {
    explicit SensorData(const int32_t value) : reading_(value) {}
    ~SensorData() = default;
    int32_t getReading() const { return reading_; }

private:
    int32_t reading_;
};

// Unrelated functions in a user namespace sharing names with C allocation APIs.
namespace custom_pool {

void* malloc(const std::size_t bytes) {
    static unsigned char pool[64] = {};
    return (bytes <= sizeof(pool)) ? static_cast<void*>(pool) : nullptr;
}

void free(void* const ptr) {
    if (ptr != nullptr) {
        *static_cast<unsigned char*>(ptr) = 0U;
    }
}

void* calloc(const std::size_t count, const std::size_t size) {
    return custom_pool::malloc(count * size);
}

void* realloc(void* const ptr, const std::size_t bytes) {
    (void)bytes;
    return ptr;
}

} // namespace custom_pool

// Unrelated class methods sharing names with allocation APIs.
class FixedBuffer {
public:
    void* malloc(const std::size_t bytes) {
        lastSize_ = bytes;
        return (bytes <= sizeof(storage_)) ? static_cast<void*>(storage_) : nullptr;
    }

    void free(void* const ptr) {
        if (ptr != nullptr) {
            lastSize_ = 0U;
        }
    }

private:
    std::size_t lastSize_ = 0U;
    unsigned char storage_[64] = {};
};

// Compliant: ordinary stack allocation (scalars, structs, fixed arrays).
static int32_t testStackAllocation() {
    const int32_t stackScalar = 42;
    const int32_t stackArray[4] = {1, 2, 3, 4};
    const SensorData stackObj(stackScalar);
    return stackObj.getReading() + stackArray[0];
}

// Compliant: placement new and placement array new into pre-allocated storage,
// paired with explicit destructor invocation and placement operator delete.
static int32_t testPlacementNewAndDelete() {
    alignas(SensorData) unsigned char rawBuf[sizeof(SensorData)] = {};
    SensorData* const obj = new (static_cast<void*>(rawBuf)) SensorData(99);
    const int32_t val = obj->getReading();
    obj->~SensorData();
    ::operator delete(static_cast<void*>(obj), static_cast<void*>(rawBuf));

    alignas(int32_t) unsigned char arrBuf[sizeof(int32_t) * 4U] = {};
    int32_t* const arr = new (static_cast<void*>(arrBuf)) int32_t[4];
    arr[0] = val;
    const int32_t firstVal = arr[0];
    ::operator delete[](static_cast<void*>(arr), static_cast<void*>(arrBuf));
    return firstVal;
}

// Compliant: unrelated namespace-qualified functions and member methods.
static int32_t testUnrelatedSimilarNames() {
    void* const p1 = custom_pool::malloc(16U);
    void* const p2 = custom_pool::calloc(2U, 8U);
    void* const p3 = custom_pool::realloc(p1, 32U);
    custom_pool::free(p2);
    custom_pool::free(p3);

    FixedBuffer fb;
    void* const m1 = fb.malloc(8U);
    fb.free(m1);
    return (m1 != nullptr) ? 1 : 0;
}

static int32_t runAllCompliantCases() {
    return testStackAllocation() +
           testPlacementNewAndDelete() +
           testUnrelatedSimilarNames();
}

} // namespace rule1841_compliant

int main() {
    const int32_t total = rule1841_compliant::runAllCompliantCases();
    return (total > 0) ? 0 : 1;
}
