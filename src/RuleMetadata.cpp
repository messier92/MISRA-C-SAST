#include "RuleMetadata.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace misra {

namespace {

std::string toUpperAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

} // namespace

const std::vector<RuleInfo>& getAllRuleInfos() {
    static const std::vector<RuleInfo> kInfos = {
        // ── MISRA C++:2008 ─────────────────────────────────────
        {"MISRA-0-1-1",
         "Unreachable Code",
         "A project shall not contain unreachable code.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-0-1-3",
         "Unused Variables",
         "A project shall not contain unused variables.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::ProjectWide},
        {"MISRA-0-1-6",
         "Unused Assignments",
         "A project shall not contain instances of non-volatile variables being given values that are never subsequently used.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-0-1-7",
         "Ignored Return Values",
         "The value returned by a function having a non-void return type that is not an overloaded operator shall always be used.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-0-1-8",
         "Side-Effect-Free Functions",
         "All functions with void return type shall have external side effect(s).",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-0-1-9",
         "Dead Operations",
         "There shall be no dead code.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-0-1-10",
         "Unused Defined Functions",
         "Every defined function shall be called at least once.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::ProjectWide},
        {"MISRA-2-10-1",
         "Typographically Unambiguous Identifiers",
         "Different identifiers shall be typographically unambiguous.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-2-10-2",
         "Identifier Hiding Across Nested Scopes",
         "Identifiers declared in an inner scope shall not hide an identifier declared in an outer scope.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-2-10-3",
         "Unique `typedef` Identifiers",
         "A typedef name (including qualification, if any) shall be a unique identifier.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-2-10-4",
         "Unique Class, Union, or Enum Identifiers",
         "A class, union or enum name (including qualification, if any) shall be a unique identifier.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-2-10-6",
         "Type vs. Object/Function Identifier in the Same Scope",
         "If an identifier refers to a type, it shall not also refer to an object or a function in the same scope.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-3-1-1",
         "Header File Inclusion Without ODR Violations",
         "It shall be possible to include any header file in multiple translation units without violating the One Definition Rule.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-3-2-2",
         "One Definition Rule Token-Diff Detection",
         "The One Definition Rule shall not be violated.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::ProjectWide},
        {"MISRA-3-2-3",
         "Single-File Declaration of External Objects",
         "A type, object or function that is used in multiple translation units shall be declared in one and only one file.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::ProjectWide},
        {"MISRA-3-9-1",
         "Token-for-Token Identical Types Across Declarations",
         "The types used for an object, a function return type, or a function parameter shall be token-for-token identical in all declarations and re-declarations.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::ProjectWide},
        {"MISRA-5-0-4",
         "Implicit Integral Conversions Changing Signedness",
         "An implicit integral conversion shall not change the signedness of the underlying type.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-5-0-6",
         "Implicit Conversions Reducing Underlying Type Size",
         "An implicit integral or floating-point conversion shall not reduce the size of the underlying type.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-5-0-8",
         "Explicit Conversions Widening a `cvalue` Expression",
         "An explicit integral or floating-point conversion shall not increase the size of the underlying type of a cvalue expression.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-5-2-4",
         "C-Style and Functional Notation Casts",
         "C-style casts (other than void casts) and functional notation casts (other than explicit constructor calls) shall not be used.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-5-3-1",
         "Boolean Operands for `!`, `&&`, and `||`",
         "Each operand of the ! operator, the logical && or the logical || operators shall have type bool.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-6-2-1",
         "Assignment Operators in Sub-Expressions",
         "Assignment operators shall not be used in sub-expressions.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-6-4-5",
         "Unconditional `throw` or `break` Terminating Switch Clauses",
         "An unconditional throw or break statement shall terminate every non-empty switch-clause.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-6-5-1",
         "Single Non-Floating Loop Counter in `for` Loops",
         "A for loop shall contain a single loop-counter which shall not have floating type.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-6-6-5",
         "Single Point of Exit at the End of a Function",
         "A function shall have a single point of exit at the end of the function.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-7-1-1",
         "Variables Not Modified Shall Be `const` Qualified",
         "A variable which is not modified shall be const qualified.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-7-3-1",
         "Global Namespace Declarations",
         "The global namespace shall only contain main, namespace declarations and extern \"C\" declarations.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-9-3-1",
         "`const` Member Functions Returning Non-`const` Pointers or References to Class Data",
         "Const member functions shall not return non-const pointers or references to class-data.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-9-3-3",
         "Member Functions That Can Be Made `static` or `const`",
         "If a member function can be made static then it shall be made static, otherwise if it can be made const then it shall be made const.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-9-5-1",
         "Unions Shall Not Be Used",
         "Unions shall not be used.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-11-0-1",
         "Member Data in Non-POD Class Types Shall Be Private",
         "Member data in non-POD class types shall be private.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-15-3-5",
         "Class Type Exceptions Shall Be Caught by Reference",
         "A class type exception shall always be caught by reference.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-15-3-6",
         "Exception Handlers Ordered from Most-Derived to Base Class",
         "Where multiple handlers are provided in a single try-catch statement or function-try-block for a derived class and some or all of its bases, the handlers shall be ordered most-derived to base class.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-15-3-7",
         "Ellipsis (`catch-all`) Handler Shall Occur Last",
         "Where multiple handlers are provided in a single try-catch statement or function-try-block, any ellipsis (catch-all) handler shall occur last.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-15-5-1",
         "Class Destructors Shall Not Exit with an Exception",
         "A class destructor shall not exit with an exception.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-16-0-1",
         "`#include` Directives Preceded Only by Preprocessor Directives or Comments",
         "#include directives in a file shall only be preceded by other preprocessor directives or comments.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-16-0-6",
         "Parenthesization of Function-Like Macro Parameters",
         "In the definition of a function-like macro, each instance of a parameter shall be enclosed in parentheses, unless it is used as the operand of # or ##.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-16-2-1",
         "`#define` and `#ifndef` Directives Used Only for Include Guards",
         "The preprocessor shall only be used for file inclusion and include guards.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA-18-4-1",
         "Dynamic Heap Memory Allocation Shall Not Be Used",
         "Dynamic heap memory allocation shall not be used.",
         MisraStandard::Cpp2008, RuleCategory::Required, RuleScope::SingleTU},

        // ── MISRA C++:2023 Mandatory Rules ─────────────────────
        {"MISRA2023-6-8-2",
         "No Returning Reference or Pointer to Local Automatic Variable",
         "A function must not return a reference or a pointer to a local variable with automatic storage duration.",
         MisraStandard::Cpp2023, RuleCategory::Mandatory, RuleScope::SingleTU},
        {"MISRA2023-8-18-1",
         "No Copying Object or Subobject to Overlapping Object",
         "An object or subobject must not be copied to an overlapping object.",
         MisraStandard::Cpp2023, RuleCategory::Mandatory, RuleScope::SingleTU},
        {"MISRA2023-11-6-2",
         "No Reading Value of Object Before Initialization",
         "The value of an object must not be read before it has been set.",
         MisraStandard::Cpp2023, RuleCategory::Mandatory, RuleScope::SingleTU},
        {"MISRA2023-25-5-2",
         "Pointers from `localeconv`, `getenv`, `setlocale`, `strerror` Used Only as `const`",
         "The pointers returned by the C++ Standard Library functions localeconv, getenv, setlocale or strerror must only be used as if they have pointer to const-qualified type.",
         MisraStandard::Cpp2023, RuleCategory::Mandatory, RuleScope::SingleTU},
        {"MISRA2023-25-5-3",
         "No Using Non-Reentrant Standard Library Pointer After Subsequent Call",
         "The pointer returned by the C++ Standard Library functions asctime, ctime, gmtime, localtime, localeconv, getenv, setlocale or strerror must not be used following a subsequent call to the same function.",
         MisraStandard::Cpp2023, RuleCategory::Mandatory, RuleScope::SingleTU},

        // ── MISRA C++:2023 Required Rules (Adapted & C++17 Upgraded) ──
        {"MISRA2023-0-0-1",
         "No Unreachable Statements",
         "A function shall not contain unreachable statements.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-0-1-2",
         "Non-Void Function Return Value Shall Be Used",
         "The value returned by a function having a non-void return type that is not an overloaded operator shall be used.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-6-2-1",
         "One Definition Rule Shall Not Be Violated",
         "The One Definition Rule shall not be violated.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::ProjectWide},
        {"MISRA2023-6-4-1",
         "Inner-Scope Variable Shall Not Hide Outer-Scope Variable",
         "A variable declared in an inner scope shall not hide a variable declared in an outer scope.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-7-0-2",
         "No Implicit Conversion to Type `bool`",
         "There shall be no conversion to type bool.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-7-0-6",
         "Appropriate Numeric Type Assignments and Conversions",
         "Assignment between numeric types shall be appropriate.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-8-2-2",
         "C-Style and Functional Notation Casts Shall Not Be Used",
         "C-style casts and functional notation casts shall not be used.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-9-4-2",
         "Appropriate Switch Statement Structure and Clause Termination",
         "The structure of a switch statement shall be appropriate.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-12-3-1",
         "The `union` Keyword Shall Not Be Used",
         "The union keyword shall not be used.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-18-3-2",
         "Class Type Exceptions Shall Be Caught by Reference",
         "An exception of class type shall be caught by const reference or reference.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-18-4-1",
         "Exception-Unfriendly Functions Shall Not Exit with an Exception",
         "Exception-unfriendly functions shall not exit with an exception.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-19-0-1",
         "`#include` Directives Preceded Only by Preprocessor Directives or Comments",
         "#include directives in a file shall only be preceded by other preprocessor directives or comments.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-19-3-4",
         "Parenthesization of Function-Like Macro Parameters",
         "Parentheses shall be used to ensure macro arguments are expanded appropriately.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},

        // ── MISRA C++:2023 Required Rules (Modern C++17 & Cross-TU) ──
        {"MISRA2023-6-2-2",
         "All Declarations of a Variable or Function Shall Have the Same Type",
         "All declarations of a variable or function shall have the same type.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::ProjectWide},
        {"MISRA2023-6-7-2",
         "Global Variables Shall Not Be Used",
         "Global variables shall not be used.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-7-11-1",
         "`nullptr` Shall Be the Only Form of the Null-Pointer-Constant",
         "nullptr shall be the only form of the null-pointer-constant.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-8-1-1",
         "Non-Transient Lambda Shall Not Implicitly Capture `this`",
         "A non-transient lambda shall not implicitly capture this.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-8-2-3",
         "A Cast Shall Not Remove `const` or `volatile` Qualification",
         "A cast shall not remove any const or volatile qualification from the type accessed via a pointer or by reference.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-8-2-5",
         "`reinterpret_cast` Shall Not Be Used",
         "reinterpret_cast shall not be used.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-9-6-4",
         "A Function Declared `[[noreturn]]` Shall Not Return",
         "A function declared with the [[noreturn]] attribute shall not return.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-13-3-1",
         "Appropriate Use of `virtual`, `override`, and `final` Specifiers",
         "User-declared member functions shall use the virtual, override and final specifiers appropriately.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-21-2-1",
         "The Library Functions `atof`, `atoi`, `atol` and `atoll` Shall Not Be Used",
         "The library functions atof, atoi, atol and atoll from <cstdlib> shall not be used.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-21-2-3",
         "The Library Function `system` Shall Not Be Used",
         "The library function system from <cstdlib> shall not be used.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-28-6-1",
         "The Argument to `std::move` Shall Be a Non-`const` Lvalue",
         "The argument to std::move shall be a non-const lvalue.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU},
        {"MISRA2023-28-6-3",
         "An Object Shall Not Be Used While in a Potentially Moved-From State",
         "An object shall not be used while in a potentially moved-from state.",
         MisraStandard::Cpp2023, RuleCategory::Required, RuleScope::SingleTU}
    };
    return kInfos;
}

std::string canonicalizeRuleId(const std::string& ruleId) {
    if (ruleId.empty()) return "";

    std::string upper = toUpperAscii(ruleId);
    if (upper.rfind("MISRA2023-", 0) == 0) {
        std::string tail = ruleId.substr(10);
        std::replace(tail.begin(), tail.end(), '.', '-');
        return "MISRA2023-" + tail;
    }
    if (upper.rfind("MISRA2023 ", 0) == 0) {
        std::string tail = ruleId.substr(10);
        std::replace(tail.begin(), tail.end(), '.', '-');
        return "MISRA2023-" + tail;
    }
    if (upper.rfind("MISRA C++:2023 ", 0) == 0) {
        std::string tail = ruleId.substr(15);
        std::replace(tail.begin(), tail.end(), '.', '-');
        return "MISRA2023-" + tail;
    }
    if (upper.rfind("MISRA 2023 ", 0) == 0) {
        std::string tail = ruleId.substr(11);
        std::replace(tail.begin(), tail.end(), '.', '-');
        return "MISRA2023-" + tail;
    }
    if (upper.rfind("MISRA ", 0) == 0) {
        std::string tail = ruleId.substr(6);
        std::replace(tail.begin(), tail.end(), '.', '-');
        return "MISRA-" + tail;
    }
    if (upper.rfind("MISRA-", 0) == 0) {
        std::string tail = ruleId.substr(6);
        std::replace(tail.begin(), tail.end(), '.', '-');
        return "MISRA-" + tail;
    }
    return ruleId;
}

const RuleInfo* findRuleInfo(const std::string& ruleId) {
    static const std::unordered_map<std::string, const RuleInfo*> kIndex = []() {
        std::unordered_map<std::string, const RuleInfo*> map;
        for (const auto& info : getAllRuleInfos()) {
            map.emplace(info.ruleId, &info);
        }
        return map;
    }();

    std::string key = canonicalizeRuleId(ruleId);
    auto it = kIndex.find(key);
    if (it != kIndex.end()) {
        return it->second;
    }
    return nullptr;
}

std::string normalizeRuleIdForDisplay(const std::string& ruleId) {
    if (ruleId.rfind("MISRA2023-", 0) == 0) {
        return "MISRA C++:2023 " + ruleId.substr(10);
    }
    if (ruleId.rfind("MISRA-", 0) == 0) {
        return "MISRA " + ruleId.substr(6);
    }
    return ruleId;
}

bool isMisra2023RuleId(const std::string& ruleId) {
    std::string canon = canonicalizeRuleId(ruleId);
    return canon.rfind("MISRA2023-", 0) == 0;
}

std::string standardToString(MisraStandard standard) {
    switch (standard) {
        case MisraStandard::Cpp2008: return "MISRA C++:2008";
        case MisraStandard::Cpp2023: return "MISRA C++:2023";
    }
    return "MISRA C++:2008";
}

std::string categoryToString(RuleCategory category) {
    switch (category) {
        case RuleCategory::Mandatory: return "Mandatory";
        case RuleCategory::Required:  return "Required";
        case RuleCategory::Advisory:  return "Advisory";
    }
    return "Required";
}

} // namespace misra
