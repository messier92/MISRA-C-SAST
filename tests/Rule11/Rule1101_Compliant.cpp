// MISRA C++:2008 Rule 11-0-1 — Comprehensive Compliant Test Suite
// Member data in non-POD class types shall be private.

#include <cstdint>

namespace rule1101_compliant {

// Case 1: POD struct with implicit public data members.
struct PodPoint {
    int32_t x;
    int32_t y;
};

// Case 2: POD class with explicit public data members and non-virtual methods.
class PodRecord {
public:
    int32_t id;
    int32_t score;

    int32_t total() const {
        return id + score;
    }
};

// Case 3: Non-POD class with explicitly private data members.
class EncapsulatedNonPod {
public:
    explicit EncapsulatedNonPod(const int32_t v) : value_(v) {}
    ~EncapsulatedNonPod() {}

    int32_t getValue() const { return value_; }
    void setValue(const int32_t v) { value_ = v; }

private:
    int32_t value_;
};

// Case 4: Non-POD class relying on implicit default private access.
class DefaultPrivateNonPod {
    int32_t count_;
    int32_t limit_;

public:
    DefaultPrivateNonPod(const int32_t c, const int32_t l) : count_(c), limit_(l) {}
    ~DefaultPrivateNonPod() {}

    int32_t remaining() const { return limit_ - count_; }
};

// Case 5: Non-POD struct with explicitly private data members.
struct PrivateDataStruct {
    explicit PrivateDataStruct(const int32_t v) : member_(v), inner_(v) {}
    ~PrivateDataStruct() {}

    int32_t read() const { return member_ + inner_.getValue(); }

private:
    int32_t member_;
    EncapsulatedNonPod inner_;
};

// Case 6: Non-POD class containing only member functions (no data members).
class InterfaceOnly {
public:
    virtual ~InterfaceOnly() = default;
    virtual int32_t execute(const int32_t input) const = 0;
};

class ConcreteWorker : public InterfaceOnly {
public:
    int32_t execute(const int32_t input) const override {
        return input + 1;
    }
};

// Case 7: Non-POD class with public static data members, typedefs, enums, and methods
// (distinguishing non-static data members from static members and other declarations).
class WithStaticAndTypes {
public:
    using ValueType = int32_t;
    enum class Status : int32_t { Ok = 0, Error = 1 };
    static constexpr int32_t kMaxItems = 16;
    static inline int32_t instanceCount = 0;

    explicit WithStaticAndTypes(const ValueType v) : data_(v) {
        ++instanceCount;
    }
    ~WithStaticAndTypes() {
        --instanceCount;
    }

    ValueType getData() const { return data_; }

private:
    ValueType data_;
};

// Case 8: Inheritance — POD derived struct inheriting from empty base (C++17 POD),
// and non-POD inheritance hierarchy where all data members are private.
struct EmptyTag {};

struct PodDerivedFromEmpty : public EmptyTag {
    int32_t tagValue;
};

class NonPodBaseEncapsulated {
public:
    explicit NonPodBaseEncapsulated(const int32_t b) : baseVal_(b) {}
    virtual ~NonPodBaseEncapsulated() = default;
    virtual int32_t getBaseVal() const { return baseVal_; }

private:
    int32_t baseVal_;
};

class NonPodDerivedEncapsulated : public NonPodBaseEncapsulated {
public:
    NonPodDerivedEncapsulated(const int32_t b, const int32_t d)
        : NonPodBaseEncapsulated(b), derivedVal_(d) {}

    int32_t getSum() const { return getBaseVal() + derivedVal_; }

private:
    int32_t derivedVal_;
};

// Case 9: Nested POD struct inside a non-POD outer class.
class OuterNonPodWithNestedPod {
public:
    struct Config {
        int32_t retries;
        int32_t timeoutMs;
    };

    explicit OuterNonPodWithNestedPod(const Config& cfg) : config_(cfg) {}
    ~OuterNonPodWithNestedPod() {}

    int32_t getTotalConfig() const { return config_.retries + config_.timeoutMs; }

private:
    Config config_;
};

// Case 10: POD class template instantiated with scalar type.
template <typename T>
struct PodPair {
    T first;
    T second;
};

static int32_t exerciseAllCompliantTypes() {
    const PodPoint pt = {1, 2};
    const PodRecord rec = {10, 20};
    EncapsulatedNonPod enc(5);
    enc.setValue(6);
    const DefaultPrivateNonPod defPriv(2, 10);
    const PrivateDataStruct privStruct(7);
    const ConcreteWorker worker;
    const WithStaticAndTypes withStatic(3);
    const PodDerivedFromEmpty podDerived = {{}, 4};
    const NonPodDerivedEncapsulated derivedEnc(1, 2);
    const OuterNonPodWithNestedPod::Config cfg = {3, 100};
    const OuterNonPodWithNestedPod outer(cfg);
    const PodPair<int32_t> pair = {8, 9};

    return pt.x + pt.y + rec.total() + enc.getValue() + defPriv.remaining() +
           privStruct.read() + worker.execute(1) + withStatic.getData() +
           WithStaticAndTypes::kMaxItems + WithStaticAndTypes::instanceCount +
           podDerived.tagValue + derivedEnc.getSum() + outer.getTotalConfig() +
           pair.first + pair.second;
}

} // namespace rule1101_compliant

int main() {
    const int32_t result = rule1101_compliant::exerciseAllCompliantTypes();
    return (result > 0) ? 0 : 1;
}
