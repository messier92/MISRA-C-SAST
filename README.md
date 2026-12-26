# `misra_checker` — MISRA C++:2008 & MISRA C++:2023 Static Analysis Tool

## 1. Overview & Purpose

`misra_checker` is a standalone command-line static analysis tool that checks C++ source code against **69 MISRA C++ guidelines**:

- **39 MISRA C++:2008 rules** across 11 rule groups (`Rule 0`, `Rule 2`, `Rule 3`, `Rule 5`, `Rule 6`, `Rule 7`, `Rule 9`, `Rule 11`, `Rule 15`, `Rule 16`, and `Rule 18`).
- **30 MISRA C++:2023 rules** (**5 Mandatory** + **25 Required**) across 13 chapters (`Chapter 0`, `Chapter 6`, `Chapter 7`, `Chapter 8`, `Chapter 9`, `Chapter 11`, `Chapter 12`, `Chapter 13`, `Chapter 18`, `Chapter 19`, `Chapter 21`, `Chapter 25`, and `Chapter 28`).

Built on **Clang LibTooling** (`LLVM/Clang 18.1.8`), it parses C++17 translation units with the Clang frontend, runs shared CFG/dataflow/lifetime/alias helpers, and outputs consolidated reports in **console plain text**, **HTML**, **JSON**, and **OASIS SARIF 2.1.0**.

### Core Capabilities
- **Direct Standalone `.exe` Usage:** Run `misra_checker.exe` directly on files or directories without needing a PowerShell wrapper or trailing `--` compiler flags (`-std=c++17` and `-I<project-root>` are injected automatically when omitted). `.cxx` and `.hpp` files are skipped automatically.
- **Multi-Standard & Category Filtering:** Select `--standard=2008`, `--standard=2023`, or `--standard=all`, filter by `--category=mandatory|required|advisory|all`, and fine-tune with `--enable-rule`, `--disable-rule`, and `--list-rules`.
- **Three Analysis Tiers:**
  1. **Preprocessor-level (`PPCallbacks` & `Lexer`):** Checks `#include` ordering, conditional compilation (`#if`/`#ifdef`/`#ifndef`), header include guards, and function-like macro parameter parentheses.
  2. **Translation-Unit AST & CFG level:** Runs single-pass Clang `ASTMatchers`, `SafeASTVisitor`, and shared analysis helpers (`CFGRunner`, `AliasOverlap`, `LifetimeAnalysis`, `Cxx17AndStdlibHelpers`) for control-flow, dataflow, uninitialized-read, overlapping-copy, moved-from, and lifetime checks.
  3. **Project-wide Cross-TU level (`GlobalSymbolDatabase`):** Collects plain-value symbol declarations, definitions, and references across all translation units to detect One Definition Rule (ODR), cross-TU type mismatches (`MISRA2023-6-2-2`), unused variables/functions, and multi-file consistency issues.
- **Deviation Governance:** Honors inline `// MISRA-DEVIATION[<rule-id>]: <rationale>` comments on Required/Advisory rules (recording them in `Excluded Findings` and SARIF `suppressions`), while **rejecting** deviations on MISRA C++:2023 Mandatory rules and deviations without a rationale.
- **Deterministic Precedence & Crash Isolation:** Runs translation units in parallel with per-file timeout and Windows SEH crash isolation, writes incremental crash-proof HTML checkpoints, resolves same-line conflicts (`Mandatory` always outranks `Required` and `Advisory`), and exports HTML, JSON, and SARIF 2.1.0 reports.

---

## 2. Build & Environment

- **Platform:** Windows, Visual Studio 2022 / Clang-cl / Ninja, C++17, CMake $\ge$ 3.20.
- **Primary Dependency:** LLVM/Clang 18.1.8 built in `Release` mode (`C:/Program Files/llvm-project/build`).
- **Linked Libraries:** `clangTooling`, `clangASTMatchers`, `clangFrontend`, `clangSerialization`, `clangDriver`, `clangParse`, `clangSema`, `clangAnalysis`, `clangEdit`, `clangAST`, `clangLex`, `clangBasic`, `clangRewrite`, LLVM `Core`/`Support`/`Option`, and Windows system libraries (`version.lib`, `advapi32.lib`, `shell32.lib`, `ole32.lib`).
- **Output Binaries:** `build\Release\misra_checker.exe` (and synced copy at `build\Release\Release\misra_checker.exe`).

### Building & Testing from Source

```powershell
# 1. Configure CMake (Release build)
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release

# 2. Build misra_checker and all test binaries
cmake --build build

# 3. Run all 3 CTest verification suites:
#    - ViolationStorePrecedenceTest (precedence, formatting, Qt exclusions, cross-TU, deviations, JSON/SARIF)
#    - AnalysisHelpersTest (CFG, alias/union overlap, lifetime escape, C++17/stdlib helpers)
#    - MisraVerificationHarnessTest (end-to-end automated // Noncompliant verification on Mandatory/Required/Deviations)
ctest --test-dir build --output-on-failure
```

---

## 3. Running `misra_checker.exe` Directly

### Command-Line Syntax

```text
misra_checker.exe [options] <source-path-or-directory>... [-- <compiler-flags>...]
```

| Option | Description |
| :--- | :--- |
| `<source-path-or-directory>` | One or more `.cpp`/`.cc`/`.c` files, or a directory path (expanded recursively; `.cxx`, `.hpp`, toolchain, and third-party folders are skipped). |
| `--standard=<2008\|2023\|all>` | Select MISRA standard to run (default: `2008`). |
| `--category=<all\|mandatory\|required\|advisory>` | Filter rules by MISRA category (default: `all`). |
| `--enable-rule=<id>` | Enable only the given rule ID(s) (repeatable or comma-separated, e.g. `MISRA2023-6-8-2`). |
| `--disable-rule=<id>` | Disable specific rule ID(s) (repeatable or comma-separated). |
| `--list-rules` | Print all implemented rules matching `--standard`/`--category` and exit. |
| `--exclude=<pattern>` | Exclude files, wildcards, or directories (repeatable or comma/semicolon-separated, e.g. `"*Test.cpp,\src\legacy"`). |
| `--include-dir=<dir>` | Add an extra `-I<dir>` header search path (repeatable). |
| `--cxx-std=<std>` | Default C++ standard when no `-std=` flag is passed (default: `c++17`). |
| `--project-root=<path>` | Root directory of the project; filters out diagnostics outside `<path>`. |
| `--output=<file>` | Output HTML report path (default: `misra_output.html`, or `<misra_output_folder>\misra_output.html` when set in `.env`). |
| `--json=<file>` | Optional path to export a machine-readable JSON report. |
| `--sarif=<file>` | Optional path to export an OASIS SARIF 2.1.0 report (GitHub / VS Code / CI compatible). |
| `--ignore-deviations` | Ignore inline `MISRA-DEVIATION` comments and report all findings undeviated. |
| `--jobs=<N>` | Number of parallel worker threads (`0` = automatic). |
| `--timeout=<seconds>` | Per-file analysis timeout in seconds (default: `60`). |
| `-p <build-dir>` | Path to a directory containing `compile_commands.json`. |
| `-- <compiler-flags>...` | Optional extra compiler flags forwarded to Clang (not required for standard C++17 scans). |

---

### Usage Examples

#### Scenario A: Run MISRA C++:2023 Directly on a Repository or Folder
```powershell
# List all 30 implemented MISRA C++:2023 rules (5 Mandatory + 25 Required)
.\build\Release\misra_checker.exe --list-rules --standard=2023

# Run all MISRA C++:2023 rules (Mandatory + Required) and export HTML, JSON, and SARIF 2.1.0
.\build\Release\misra_checker.exe C:\path\to\my_cpp_repo `
    --standard=2023 `
    --include-dir=C:\path\to\my_cpp_repo\include `
    --exclude="mock_*.cpp,\generated" `
    --output=misra_output.html `
    --json=misra_report.json `
    --sarif=misra_report.sarif

# Run only the 5 MISRA C++:2023 Mandatory rules
.\build\Release\misra_checker.exe C:\path\to\my_cpp_repo --standard=2023 --category=mandatory

# Run both MISRA C++:2008 and MISRA C++:2023 together (all 69 rules)
.\build\Release\misra_checker.exe C:\path\to\my_cpp_repo --standard=all
```

#### Scenario B: Scan a CMake Repository Using `compile_commands.json`
```powershell
cmake -B C:\path\to\my_cpp_repo\build -S C:\path\to\my_cpp_repo -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

.\build\Release\misra_checker.exe C:\path\to\my_cpp_repo\src `
    -p C:\path\to\my_cpp_repo\build `
    --project-root=C:\path\to\my_cpp_repo `
    --standard=2023 `
    --sarif=misra_report.sarif
```

#### Scenario C: Run Against the Built-In Test Suites
```powershell
# Run MISRA C++:2023 Mandatory, Required, and Deviation suites
.\build\Release\misra_checker.exe tests\misra2023\Mandatory --standard=2023 --category=mandatory
.\build\Release\misra_checker.exe tests\misra2023\Required --standard=2023 --category=required
.\build\Release\misra_checker.exe tests\misra2023\Deviations --standard=2023

# Run MISRA C++:2008 rule group test suites
.\build\Release\misra_checker.exe tests\Rule0 --standard=2008
.\build\Release\misra_checker.exe tests\Rule11 --standard=2008
.\build\Release\misra_checker.exe tests\Rule18 --standard=2008

# Run all 69 rules (2008 + 2023) across all 56 MISRA test fixtures under tests/
.\build\Release\misra_checker.exe tests --standard=all --exclude="*Test.cpp" --json=tests.json --sarif=tests.sarif
```

> **Exit Code:** `misra_checker.exe` returns `0` when zero confirmed violations are found, and `1` when one or more confirmed violations are reported.

---

### Inline Deviation Governance (`MISRA-DEVIATION`)

For **Required** and **Advisory** rules, engineers may document an approved deviation on the offending line or the immediately preceding line:

```cpp
// Same-line deviation (Required rule -> moved to Excluded Findings & SARIF suppressions)
return reinterpret_cast<std::uintptr_t>(ptr); // MISRA-DEVIATION[MISRA2023-8-2-5]: Hardware register MMIO pointer cast

// Preceding-line deviation
// MISRA-DEVIATION[MISRA2023-8-2-3]: Legacy C driver API requires non-const pointer
int* p = const_cast<int*>(cp);
```

- **Mandatory Rules Cannot Be Deviated:** Any `MISRA-DEVIATION` targeting a MISRA C++:2023 **Mandatory** rule (`6-8-2`, `8-18-1`, `11-6-2`, `25-5-2`, `25-5-3`) is ignored and remains a confirmed violation.
- **Rationale Required:** A deviation comment with an empty rationale after `:` is rejected.
- **Baseline Override:** Pass `--ignore-deviations` to report all findings without applying inline deviations.

---

### CI/CD Integration (`run_misra_ci.ps1` & Native CLI)

You can invoke `misra_checker.exe` directly in GitLab CI / GitHub Actions using `--standard`, `--exclude`, `--json`, and `--sarif`, or use the included `run_misra_ci.ps1` wrapper for legacy PowerShell pipelines.

```yaml
stages:
  - static_analysis

misra_cpp_check:
  stage: static_analysis
  tags:
    - windows
  script:
    - .\build\Release\misra_checker.exe "$CI_PROJECT_DIR"
        --standard=2023
        --exclude="test.h,*Test.cpp,\src\legacy\exclude"
        --output="$CI_PROJECT_DIR\misra_output.html"
        --json="$CI_PROJECT_DIR\misra_report.json"
        --sarif="$CI_PROJECT_DIR\misra_report.sarif"
  artifacts:
    when: always
    paths:
      - misra_output.html
      - misra_report.json
      - misra_report.sarif
    expire_in: 30 days
```

---

## 4. Architecture & Data Flow

```text
argv (directory / files / -p compile_commands.json)
  └─ main() [src/main.cpp]:
       ├─ Parses CLI options (--standard, --category, --enable-rule, --disable-rule,
       │  --exclude, --include-dir, --cxx-std, --output, --json, --sarif, --ignore-deviations)
       ├─ Discovers eligible .cpp/.c/.cc files (skipping .cxx, .hpp, external dirs, --exclude)
       ├─ Initializes shared ViolationStore and GlobalSymbolDatabase
       ├─ Queries RuleRegistry for enabled MISRA 2008 / 2023 checkers
       └─ Runs isolated parallel ClangTool workers (with timeout + Windows SEH protection):
            └─ MisraChecker (ASTFrontendAction) [src/MisraChecker.cpp]
                 └─ CreateASTConsumer(ci, file):
                      ├─ Attaches MisraPPCallbacks (preprocessor tracking)
                      └─ Returns MisraConsumer
                           └─ HandleTranslationUnit(ctx):
                                ├─ Scopes AST traversal to project declarations only
                                ├─ Registers all enabled rules on ONE shared MatchFinder
                                └─ finder.matchAST(ctx) (single AST pass per TU)
                                     ├─ Shared helpers [src/analysis/*]: CFG, Alias, Lifetime, C++17/Stdlib
                                     ├─ File-level rules    → Rule::report() → ViolationStore
                                     └─ Project-level rules → GlobalSymbolDatabase::add*()
  └─ Post-TU Project Evaluation [src/main.cpp]:
       ├─ db.evaluateAll(store)  (cross-TU 0-1-3, 0-1-10, 3-2-2, 3-2-3, 3-9-1, 6-2-1, 6-2-2)
       └─ store.finalize(outputPath) + optional writeJsonReport() / writeSarifReport():
            ├─ Evaluates inline deviations (rejecting Mandatory) & Qt false-positive exclusions
            ├─ Applies category-aware precedence (Mandatory > Required > Advisory)
            └─ Outputs console summary, HTML report, and optional JSON / SARIF 2.1.0 files
```

---

## 5. Source Layout

```text
run_misra_ci.ps1                      # Legacy PowerShell CI wrapper (optional)
src/
├── main.cpp                          # Standalone CLI, parallel SEH/timeout runner, report export
├── MisraChecker.h / .cpp             # ASTFrontendAction, single-pass MatchFinder ASTConsumer
├── Rule.h / .cpp                     # Abstract Rule base class, standard/category metadata, report()
├── RuleMetadata.h / .cpp             # Static catalog of all 69 MISRA 2008 & 2023 rule definitions
├── RuleRegistry.h / .cpp             # Central rule factory & standard/category/ID filter
├── ViolationStore.h / .cpp           # Storage, deviation governance, precedence, HTML/JSON/SARIF output
├── ProjectFileFilter.h / .cpp        # Path canonicalisation, .cxx/.hpp skip, --exclude glob/dir filter
├── GlobalSymbolDatabase.h / .cpp     # Cross-TU symbol database (2008 + MISRA2023-6-2-2)
├── analysis/                         # Shared static analysis helpers
│   ├── CFGRunner.h / .cpp            # Clang CFG builder, reachability, generic forward dataflow
│   ├── AliasOverlap.h / .cpp         # Assignment/union/memory-range overlap analysis
│   ├── LifetimeAnalysis.h / .cpp     # Local variable escape (return, lambda capture, uncaught throw)
│   └── Cxx17AndStdlibHelpers.h / .cpp# C++17 attributes, stdlib const-return & non-reentrant classifiers
└── rules/
    ├── Rule0/ .. Rule18/             # 39 MISRA C++:2008 rule checkers
    └── misra2023/
        ├── Mandatory/                # 5 Mandatory rules (Rule6, Rule8, Rule11, Rule25)
        └── Required/                 # Dedicated 2023 Required checkers (Rule6, 7, 8, 9, 13, 21, 28)
tests/
├── ViolationStorePrecedenceTest.cpp  # CTest #1: Precedence, formatting, deviations, cross-TU, JSON/SARIF
├── AnalysisHelpersTest.cpp           # CTest #2: Shared CFG, alias, lifetime, C++17 helper unit tests
├── MisraVerificationHarnessTest.cpp  # CTest #3: Automated end-to-end // Noncompliant harness
├── Rule0/ .. Rule18/                 # MISRA C++:2008 rule fixtures
└── misra2023/
    ├── Mandatory/                    # Mandatory rule fixtures + Compliant_Mandatory2023.cpp
    ├── Required/                     # Required & Modern C++17 fixtures + CrossTU/ + Compliant files
    └── Deviations/                   # DeviationGovernance_2023.cpp
```

---

## 6. Implemented Rules (69 Total)

### A. MISRA C++:2023 Mandatory Rules (5 Rules — Cannot Be Deviated)

| Chapter | Rule ID | Description | Scope |
| :--- | :--- | :--- | :--- |
| **Chapter 6** | `MISRA2023-6-8-2` | A function must not return a reference or a pointer to a local variable with automatic storage duration. | TU / AST + Lifetime |
| **Chapter 8** | `MISRA2023-8-18-1` | An object or subobject must not be copied to an overlapping object. | TU / AST + Alias |
| **Chapter 11** | `MISRA2023-11-6-2` | The value of an object must not be read before it has been set. | TU / CFG Dataflow |
| **Chapter 25** | `MISRA2023-25-5-2` | Pointers returned by `localeconv`, `getenv`, `setlocale`, or `strerror` must only be used as pointer to `const`. | TU / AST + Stdlib |
| **Chapter 25** | `MISRA2023-25-5-3` | Pointers returned by `asctime`, `ctime`, `gmtime`, `localtime`, `localeconv`, `getenv`, `setlocale`, or `strerror` must not be used after a subsequent call to the same function. | TU / CFG Dataflow |

### B. MISRA C++:2023 Required Rules (25 Rules)

| Chapter | Rule ID | Description | Scope |
| :--- | :--- | :--- | :--- |
| **Chapter 0** | `MISRA2023-0-0-1` | A function shall not contain unreachable statements. | TU / CFG |
| | `MISRA2023-0-1-2` | The value returned by a non-void, non-operator function shall be used. | TU / AST |
| **Chapter 6** | `MISRA2023-6-2-1` | The One Definition Rule shall not be violated. | Project + TU |
| | `MISRA2023-6-2-2` | All declarations of a variable or function shall have the same type. | Project + Cross-TU |
| | `MISRA2023-6-4-1` | A variable declared in an inner scope shall not hide a variable declared in an outer scope. | TU / AST |
| | `MISRA2023-6-7-2` | Global variables shall not be used (`const`/`constexpr` permitted). | TU / AST |
| **Chapter 7** | `MISRA2023-7-0-2` | There shall be no conversion to type `bool`. | TU / AST |
| | `MISRA2023-7-0-6` | Assignment between numeric types shall be appropriate. | TU / AST |
| | `MISRA2023-7-11-1` | `nullptr` shall be the only form of the null-pointer-constant. | TU / AST |
| **Chapter 8** | `MISRA2023-8-1-1` | A non-transient lambda shall not implicitly capture `this`. | TU / AST |
| | `MISRA2023-8-2-2` | C-style casts and functional notation casts shall not be used. | TU / AST |
| | `MISRA2023-8-2-3` | A cast shall not remove any `const` or `volatile` qualification from the type accessed via a pointer or reference. | TU / AST |
| | `MISRA2023-8-2-5` | `reinterpret_cast` shall not be used. | TU / AST |
| **Chapter 9** | `MISRA2023-9-4-2` | The structure of a `switch` statement shall be appropriate (C++17 `[[fallthrough]]` and `return` supported). | TU / AST |
| | `MISRA2023-9-6-4` | A function declared with the `[[noreturn]]` attribute shall not return. | TU / CFG |
| **Chapter 12** | `MISRA2023-12-3-1` | The `union` keyword shall not be used. | TU / AST |
| **Chapter 13** | `MISRA2023-13-3-1` | User-declared member functions shall use `virtual`, `override`, and `final` appropriately. | TU / AST |
| **Chapter 18** | `MISRA2023-18-3-2` | An exception of class type shall be caught by reference. | TU / AST |
| | `MISRA2023-18-4-1` | Exception-unfriendly functions (e.g. destructors) shall not exit with an exception. | TU / AST |
| **Chapter 19** | `MISRA2023-19-0-1` | `#include` directives in a file shall only be preceded by other preprocessor directives or comments. | Preprocessor + AST |
| | `MISRA2023-19-3-4` | Parentheses shall be used to ensure macro arguments are expanded appropriately. | Preprocessor |
| **Chapter 21** | `MISRA2023-21-2-1` | `atof`, `atoi`, `atol`, and `atoll` from `<cstdlib>` shall not be used. | TU / AST |
| | `MISRA2023-21-2-3` | `system` from `<cstdlib>` shall not be used. | TU / AST |
| **Chapter 28** | `MISRA2023-28-6-1` | The argument to `std::move` shall be a non-`const` lvalue. | TU / AST |
| | `MISRA2023-28-6-3` | An object shall not be used while in a potentially moved-from state. | TU / CFG Dataflow |

### C. MISRA C++:2008 Rules (39 Rules)

| Group | Rule ID | MISRA C++:2008 Rule Description | Scope |
| :--- | :--- | :--- | :--- |
| **Rule 0** | `MISRA-0-1-1` | A project shall not contain unreachable code. | TU / CFG |
| | `MISRA-0-1-3` | A project shall not contain unused variables. | Project + TU |
| | `MISRA-0-1-6` | A project shall not contain instances of non-volatile variables being given values that are never subsequently used. | TU / CFG |
| | `MISRA-0-1-7` | The value returned by a function having a non-void return type that is not an overloaded operator shall always be used. | TU / AST |
| | `MISRA-0-1-8` | All functions with void return type shall have external side effect(s). | TU / AST |
| | `MISRA-0-1-9` | There shall be no dead code. | TU / CFG |
| | `MISRA-0-1-10` | Every defined function shall be called at least once. | Project + TU |
| **Rule 2** | `MISRA-2-10-1` | Different identifiers shall be typographically unambiguous. | TU / AST |
| | `MISRA-2-10-2` | Identifiers declared in an inner scope shall not hide an identifier declared in an outer scope. | TU / AST |
| | `MISRA-2-10-3` | A typedef name (including qualification, if any) shall be a unique identifier. | TU / AST |
| | `MISRA-2-10-4` | A class, union or enum name (including qualification, if any) shall be a unique identifier. | TU / AST |
| | `MISRA-2-10-6` | If an identifier refers to a type, it shall not also refer to an object or a function in the same scope. | TU / AST |
| **Rule 3** | `MISRA-3-1-1` | It shall be possible to include any header file in multiple translation units without violating the One Definition Rule. | Header / AST |
| | `MISRA-3-2-2` | The One Definition Rule shall not be violated. | Project + TU |
| | `MISRA-3-2-3` | A type, object or function that is used in multiple translation units shall be declared in one and only one file. | Project + TU |
| | `MISRA-3-9-1` | The types used for an object, a function return type, or a function parameter shall be token-for-token identical in all declarations and re-declarations. | Project + TU |
| **Rule 5** | `MISRA-5-0-4` | An implicit integral conversion shall not change the signedness of the underlying type. | TU / AST |
| | `MISRA-5-0-6` | An implicit integral or floating-point conversion shall not reduce the size of the underlying type. | TU / AST |
| | `MISRA-5-0-8` | An explicit integral or floating-point conversion shall not increase the size of the underlying type of a cvalue expression. | TU / AST |
| | `MISRA-5-2-4` | C-style casts (other than void casts) and functional notation casts (other than explicit constructor calls) shall not be used. | TU / AST |
| | `MISRA-5-3-1` | Each operand of the `!` operator, the logical `&&` or the logical `\|\|` operators shall have type `bool`. | TU / AST |
| **Rule 6** | `MISRA-6-2-1` | Assignment operators shall not be used in sub-expressions. | TU / AST |
| | `MISRA-6-4-5` | An unconditional `throw` or `break` statement shall terminate every non-empty switch-clause. | TU / AST |
| | `MISRA-6-5-1` | A `for` loop shall contain a single loop-counter which shall not have floating type. | TU / AST |
| | `MISRA-6-6-5` | A function shall have a single point of exit at the end of the function. | TU / AST |
| **Rule 7** | `MISRA-7-1-1` | A variable which is not modified shall be `const` qualified. | TU / AST |
| | `MISRA-7-3-1` | The global namespace shall only contain `main`, namespace declarations and `extern "C"` declarations. | TU / AST |
| **Rule 9** | `MISRA-9-3-1` | `const` member functions shall not return non-`const` pointers or references to class-data. | TU / AST |
| | `MISRA-9-3-3` | If a member function can be made `static` then it shall be made `static`, otherwise if it can be made `const` then it shall be made `const`. | TU / AST |
| | `MISRA-9-5-1` | Unions shall not be used. | TU / AST |
| **Rule 11** | `MISRA-11-0-1` | Member data in non-POD class types shall be private. | TU / AST |
| **Rule 15** | `MISRA-15-3-5` | A class type exception shall always be caught by reference. | TU / AST |
| | `MISRA-15-3-6` | Where multiple handlers are provided in a single `try-catch` statement or function-try-block for a derived class and some or all of its bases, the handlers shall be ordered most-derived to base class. | TU / AST |
| | `MISRA-15-3-7` | Where multiple handlers are provided in a single `try-catch` statement or function-try-block, any ellipsis (catch-all) handler shall occur last. | TU / Lexer + AST |
| | `MISRA-15-5-1` | A class destructor shall not exit with an exception. | TU / AST |
| **Rule 16** | `MISRA-16-0-1` | `#include` directives in a file shall only be preceded by other preprocessor directives or comments. | Preprocessor + AST |
| | `MISRA-16-0-6` | In the definition of a function-like macro, each instance of a parameter shall be enclosed in parentheses, unless it is used as the operand of `#` or `##`. | Preprocessor |
| | `MISRA-16-2-1` | The preprocessor shall only be used for file inclusion and include guards. | Preprocessor |
| **Rule 18** | `MISRA-18-4-1` | Dynamic heap memory allocation shall not be used. | TU / AST |

### Same-Line Reporting Precedence

When multiple rules flag the same `(file, line)`, `ViolationStore::applyPrecedence()` selects the highest-priority finding:

1. **MISRA C++:2023 Mandatory rules** (Rank `0` — always outrank all Required and Advisory rules across both standards).
2. **MISRA C++:2023 Required chapter order:** `18 > 28/21 > 8 > 7 > 6 > 19 > 13/12 > 9 > 0`.
3. **MISRA C++:2008 rule group order:** `15 > 18 > 5 > 3 > 16 > 7 > 9 > 11 > 2 > 6 > 0` (*exception: any Rule `0-1-x` outranks Rule `6-6-5`*).
4. **Advisory rules** (Rank `12`).

---

## 7. Implementation Reports

Detailed design, AST/CFG/preprocessor detection logic, and test verification results for every rule group/chapter are documented in:

- [Rule0_ImplementationReport.txt](Rule0_ImplementationReport.txt) (MISRA 2008 Rule 0 + MISRA 2023 Chapter 0)
- [Rule2_ImplementationReport.txt](Rule2_ImplementationReport.txt) (MISRA 2008 Rule 2)
- [Rule3_ImplementationReport.txt](Rule3_ImplementationReport.txt) (MISRA 2008 Rule 3)
- [Rule5_ImplementationReport.txt](Rule5_ImplementationReport.txt) (MISRA 2008 Rule 5)
- [Rule6_ImplementationReport.txt](Rule6_ImplementationReport.txt) (MISRA 2008 Rule 6 + MISRA 2023 Chapter 6)
- [Rule7_ImplementationReport.txt](Rule7_ImplementationReport.txt) (MISRA 2008 Rule 7 + MISRA 2023 Chapter 7)
- [Rule8_ImplementationReport.txt](Rule8_ImplementationReport.txt) (MISRA 2023 Chapter 8)
- [Rule9_ImplementationReport.txt](Rule9_ImplementationReport.txt) (MISRA 2008 Rule 9 + MISRA 2023 Chapter 9)
- [Rule11_ImplementationReport.txt](Rule11_ImplementationReport.txt) (MISRA 2008 Rule 11 + MISRA 2023 Chapter 11)
- [Rule12_ImplementationReport.txt](Rule12_ImplementationReport.txt) (MISRA 2023 Chapter 12)
- [Rule13_ImplementationReport.txt](Rule13_ImplementationReport.txt) (MISRA 2023 Chapter 13)
- [Rule15_ImplementationReport.txt](Rule15_ImplementationReport.txt) (MISRA 2008 Rule 15)
- [Rule16_ImplementationReport.txt](Rule16_ImplementationReport.txt) (MISRA 2008 Rule 16)
- [Rule18_ImplementationReport.txt](Rule18_ImplementationReport.txt) (MISRA 2008 Rule 18 + MISRA 2023 Chapter 18)
- [Rule19_ImplementationReport.txt](Rule19_ImplementationReport.txt) (MISRA 2023 Chapter 19)
- [Rule21_ImplementationReport.txt](Rule21_ImplementationReport.txt) (MISRA 2023 Chapter 21)
- [Rule25_ImplementationReport.txt](Rule25_ImplementationReport.txt) (MISRA 2023 Chapter 25)
- [Rule28_ImplementationReport.txt](Rule28_ImplementationReport.txt) (MISRA 2023 Chapter 28)
