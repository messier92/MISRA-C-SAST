// MISRA C++:2023 Rule 11-6-2
// The value of an object must not be read before it has been set

// The checker reports a violation when:
// Non-initialized variable: A variable is read before initialization.
// Non-initialized member: A class member is not initialized in the class
// constructor: Non-initialized pointer: A pointer is dereferenced before
// initialization.

int get_sensor_value(void) {
  extern int getsensor(void);
  int command;
  int val;

  command = getsensor();
  if (command == 2) {
    val = getsensor();
  }

  return val; // Noncompliant
}

class MyClass {
public:
  explicit MyClass(int);

private:
  int _i;
  char _c;
};

MyClass::MyClass(int flag) {
  if (flag == 0) {
    _i = 0;
    _c = 'a';
  } else {
    _i = 1;
  }
} // Noncompliant

#include <stdlib.h>

int *assign_pointer(int *prev) {
  int j = 42;
  int *pi;

  if (prev == NULL) {
    pi = (int *)malloc(sizeof(int));
    if (pi == NULL)
      return NULL;
  }

  *pi = j; // Noncompliant

  return pi;
}