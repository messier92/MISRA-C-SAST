# CMake generated Testfile for 
# Source directory: C:/Users/HanLo/Projects/misra
# Build directory: C:/Users/HanLo/Projects/misra/build
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test([=[ViolationStorePrecedenceTest]=] "C:/Users/HanLo/Projects/misra/build/Release/violation_store_test.exe")
set_tests_properties([=[ViolationStorePrecedenceTest]=] PROPERTIES  _BACKTRACE_TRIPLES "C:/Users/HanLo/Projects/misra/CMakeLists.txt;216;add_test;C:/Users/HanLo/Projects/misra/CMakeLists.txt;0;")
add_test([=[AnalysisHelpersTest]=] "C:/Users/HanLo/Projects/misra/build/Release/analysis_helpers_test.exe")
set_tests_properties([=[AnalysisHelpersTest]=] PROPERTIES  _BACKTRACE_TRIPLES "C:/Users/HanLo/Projects/misra/CMakeLists.txt;264;add_test;C:/Users/HanLo/Projects/misra/CMakeLists.txt;0;")
add_test([=[MisraVerificationHarnessTest]=] "C:/Users/HanLo/Projects/misra/build/Release/misra_verify_harness.exe")
set_tests_properties([=[MisraVerificationHarnessTest]=] PROPERTIES  _BACKTRACE_TRIPLES "C:/Users/HanLo/Projects/misra/CMakeLists.txt;285;add_test;C:/Users/HanLo/Projects/misra/CMakeLists.txt;0;")
