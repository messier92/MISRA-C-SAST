// MISRA C++:2023 Rule 19-0-1 (Required)
// #include directives in a file shall only be preceded by other preprocessor
// directives or comments.

constexpr int precedingDeclaration = 0;

#include <cstdint> // Noncompliant (MISRA2023-19-0-1)
