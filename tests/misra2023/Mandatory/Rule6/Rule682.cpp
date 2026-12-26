// MISRA C++:2023 Rule 6-8-2
// A function must not return a reference or a pointer to a local variable with
// automatic storage duration

// The checker reports a violation of this rule if any of these conditions are
// true: A function returns a pointer or reference to a local nonstatic
// variable. A function returns a lambda that captures a local nonstatic
// variable by reference or by pointer. A function throws a pointer or reference
// to a local variable but does not catch the thrown object within the function
// body.

#include <cstdint>

int32_t *foo() {
  int32_t var = 99;
  return &var; // Noncompliant
}

int32_t &bar() {
  int32_t var = 99;
  return var; // Noncompliant
}

int32_t &bar2(int32_t input) {
  input++;
  return input; // Noncompliant
}

int32_t *foo2() {
  int32_t var = 341;
  int32_t *p2var = &var;

  return p2var; // Compliant
}

auto foo() {
  int32_t var{341};
  return [&var]() {}; // Noncompliant
}

auto bar() {
  int32_t var{341};
  return [y = &var]() {}; // Noncompliant
}

auto func() {
  int32_t var{341};
  return [=]() {}; // Compliant
}

void foo() {
  int32_t error = 0;
  throw &error; // Noncompliant
}

void bar() {
  try {
    int32_t error = 2;
    throw &error; // Compliant
  } catch (...) {
  }
}