// MISRA C++:2023 Rule 8-18-1
// An object or subobject must not be copied to an overlapping object

// The checker reports a violation when: -
// A member of a union is copied to another member of the union -.
// The source and destination arguments of memcpy point to the same arr in a a
// way that results in an overlapping copy.

void func(void) {
  union {
    short i;
    int j;
  } a = {0}, b = {1};

  a.j = a.i; // Noncompliant
  a = b;     // Compliant
}