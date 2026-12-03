// MISRA C++:2008 Rule 11-0-1 — Comprehensive Noncompliant Test Suite
// Member data in non-POD class types shall be private.

#include <cstdint>

namespace rule1101_noncompliant {

// Helper non-POD class (all members private — compliant on its own).
class NonPodMember {
public:
    NonPodMember() : internal_(0) {}
    ~NonPodMember() {}
    int32_t get() const { return internal_; }

private:
    int32_t internal_;
};

// Case 1: Public and protected data members in a non-POD class (user-defined ctor/dtor).
class NonPodAccessLevels {
public:
    NonPodAccessLevels() : pubVal(1), protVal(2), privVal(3) {}
    ~NonPodAccessLevels() {}
    int32_t getPriv() const { return privVal; }

    int32_t pubVal; // Noncompliant
protected:
    int32_t protVal; // Noncompliant
private:
    int32_t privVal; // Compliant
};

// Case 2: Class with user-declared constructor and public data members.
class WithConstructor {
public:
    explicit WithConstructor(const int32_t init) : value(init), secondary(init) {}
    int32_t value; // Noncompliant
    int32_t secondary; // Noncompliant
};

// Case 3: Class with both private and public data members
// (mixed access control makes it non-standard-layout, hence non-POD).
class MixedAccessClass {
private:
    int32_t hidden; // Compliant
public:
    int32_t exposed; // Noncompliant
    int32_t getHidden() const { return hidden; }
};

// Case 4: Struct containing a non-POD data member with implicit public access.
// Having a non-POD field makes the entire struct non-POD, so all default-public
// data members violate Rule 11-0-1.
struct StructWithNonPodMember {
    NonPodMember nestedNonPod; // Noncompliant
    int32_t publicScalar; // Noncompliant
};

// Case 5: Struct with user-declared constructor and default (implicit) public access.
struct StructWithCtor {
    int32_t implicitPublic; // Noncompliant
    explicit StructWithCtor(const int32_t v) : implicitPublic(v) {}
};

// Case 6: Inheritance — POD base with data + derived struct with data.
// Base is POD (compliant), but Derived has data in both Base and Derived
// (non-standard-layout -> non-POD), so Derived's non-private data members violate.
struct PodBase {
    int32_t baseData; // Compliant (PodBase is POD)
};

struct DerivedNonPod : public PodBase {
    int32_t derivedPublic; // Noncompliant
protected:
    int32_t derivedProtected; // Noncompliant
private:
    int32_t derivedPrivate; // Compliant
public:
    int32_t getDerivedPrivate() const { return derivedPrivate; }
};

// Case 7: Nested non-POD class inside a POD outer struct.
struct OuterPodWithNestedNonPod {
    int32_t outerPodField; // Compliant (OuterPodWithNestedNonPod is POD)

    class InnerNonPod {
    public:
        InnerNonPod() : innerPublic(0) {}
        int32_t innerPublic; // Noncompliant
    };
};

// Case 8: Polymorphic class with protected data member.
class PolymorphicBase {
public:
    virtual ~PolymorphicBase() = default;
    virtual int32_t compute() const { return protectedState; }

protected:
    int32_t protectedState = 0; // Noncompliant
};

} // namespace rule1101_noncompliant
