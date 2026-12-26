// MISRA C++:2023 Rule 25-5-2
// The pointers returned by the C++ Standard Library functions localeconv,
// getenv, setlocale or strerror must only be used as if they have pointer to
// const-qualified type

// The checker reports a violation when: -
// you assign the output of these functions to a non-const pointer:
// localeconv,
// getenv,
// setlocale,
// strerror
// A violation is also reported if you take the address of any of the preceding
// functions.

#include <clocale>
#include <cstdlib>
#include <cstring>

char *(*globalptr_on_get_env)(const char *) = std::getenv; // Noncompliant

typedef void (*fctptr)(int);

void getfct(fctptr);

void nonconst_buffer(void) {
  char *s1 = std::setlocale(LC_ALL, 0);   // Noncompliant
  struct lconv *conv = std::localeconv(); // Noncompliant
  s1[1] = 'A';                            // Noncompliant
  conv->decimal_point = "^";              // Noncompliant
}

void const_buffer(void) {
  char str[128];
  (void)std::strcpy(str, std::setlocale(LC_ALL, 0)); // Compliant
  const struct lconv *conv = std::localeconv();      // Compliant
  // conv->decimal_point = "^";                    /* Fails compilation */
}

void func(void) {
  const struct lconv *conv = std::localeconv(); // Compliant
  conv->grouping[2] = 'x';                      // Noncompliant
}
