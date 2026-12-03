// MISRA C++:2008 Rule 0-1-10
// Every defined function shall be called at least once

// The checker detects situations where a static function is defined but not
// called at all in its translation unit.

static void func1() {}

static void func2() { // Noncompliant
}

void func3();

int main() {
  func1();
  return 0;
}