// MISRA C++:2008 Rule 18-4-1
// Dynamic heap memory allocation shall not be used.

// The checker flags uses of the malloc, calloc, realloc and free functions, and
// non-placement versions of the new and delete operator. The checker also flags
// uses of the alloca function. Though memory leak cannot happen with the alloca
// function, other issues associated with dynamic memory allocation can still
// occur.

void testMalloc() {
  int *ptr = static_cast<int *>(std::malloc(sizeof(int))); // Noncompliant

  if (ptr != nullptr) {
    *ptr = 10;
    std::free(ptr); // Noncompliant
  }
}

void testCalloc() {
  int *ptr = static_cast<int *>(std::calloc(10U, sizeof(int))); // Noncompliant

  if (ptr != nullptr) {
    ptr[0] = 20;
    std::free(ptr); // Noncompliant
  }
}

void testRealloc() {
  int *ptr = static_cast<int *>(std::malloc(5U * sizeof(int))); // Noncompliant

  if (ptr != nullptr) {
    int *newPtr = static_cast<int *>(
        std::realloc(ptr, 10U * sizeof(int))); // Noncompliant

    if (newPtr != nullptr) {
      ptr = newPtr;
    }

    std::free(ptr); // Noncompliant
  }
}

void testNewDelete() {
  int *ptr = new int(100); // Noncompliant

  delete ptr; // Noncompliant
}

void testNewArrayDelete() {
  int *ptr = new int[10]; // Noncompliant

  delete[] ptr; // Noncompliant
}

void testAlloca() {
  int *ptr = static_cast<int *>(alloca(10U * sizeof(int))); // Noncompliant

  if (ptr != nullptr) {
    ptr[0] = 30;
  }
}

int main() {
  testMalloc();
  testCalloc();
  testRealloc();
  testNewDelete();
  testNewArrayDelete();
  testAlloca();

  return 0;
}
