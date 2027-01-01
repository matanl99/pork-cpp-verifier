cmake_minimum_required(VERSION 3.28)
project(pork VERSION 0.22.0 LANGUAGES C CXX)  # C: LLVMConfig kör check_include_file

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# ASan/UBSan för hela bygget (preset debug-asan, ./cmasan.sh).
option(ENABLE_SANITIZERS "Enable Address/UB sanitizers" OFF)
# The warnings of pork's own code. PORK_WERROR makes each an error: the
# test round turns it on, so that a build with a warning fails there. It is
# off by default, so that a newer compiler with new warnings still builds.
option(PORK_WERROR "Treat the compiler warnings of pork's code as errors" OFF)
set(PORK_WARNINGS -Wall -Wextra -Wpedantic)
if(PORK_WERROR)
  list(APPEND PORK_WARNINGS -Werror)
endif()
if(ENABLE_SANITIZERS)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# --- Kärna: ren logik, inga clang-beroenden ---
# summaries/std.txt byggs in i binären (lånemodellens std-sammanfattningar).
configure_file(summaries/std.txt ${CMAKE_CURRENT_BINARY_DIR}/generated/std.txt COPYONLY)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/summaries/std.txt PORK_STD_SUMMARIES)
configure_file(core/StdSummaries.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/StdSummaries.cpp @ONLY)
# summaries/std-alloc.txt is built into the binary (STN-271).
configure_file(summaries/std-alloc.txt ${CMAKE_CURRENT_BINARY_DIR}/generated/std-alloc.txt COPYONLY)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/summaries/std-alloc.txt PORK_STD_ALLOC)
configure_file(core/StdAllocText.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/StdAllocText.cpp @ONLY)

# summaries/stack.txt is built into the binary (SLV-251, the stack summary data).
configure_file(summaries/stack.txt ${CMAKE_CURRENT_BINARY_DIR}/generated/stack.txt COPYONLY)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/summaries/stack.txt PORK_STACK_SUMMARY)
configure_file(core/StackSummary.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/StackSummary.cpp @ONLY)
# summaries/heap.txt is built into the binary (SLV-259, the heap summary data).
configure_file(summaries/heap.txt ${CMAKE_CURRENT_BINARY_DIR}/generated/heap.txt COPYONLY)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/summaries/heap.txt PORK_HEAP_SUMMARY)
configure_file(core/HeapSummaryText.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/HeapSummaryText.cpp @ONLY)
add_library(pork_core STATIC
  core/Classify.cpp
  core/Stone.cpp
  core/Reasons.cpp
  core/Analyse.cpp
  core/Bronze.cpp
  core/Silver.cpp
  core/ProofBatch.cpp
  core/Gold.cpp
  core/Diamond.cpp
  core/Shield.cpp
  core/ShieldClasses.cpp
  core/LoanSummaries.cpp
  core/Flow.cpp
  core/Assumptions.cpp
  core/Receipt.cpp
  core/StackUsage.cpp
  core/HeapSummary.cpp
  core/StdAlloc.cpp
  core/Allocation.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/StackSummary.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/HeapSummaryText.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/StdSummaries.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/StdAllocText.cpp)
target_include_directories(pork_core PUBLIC core)
target_compile_options(pork_core PRIVATE ${PORK_WARNINGS})

# --- Utgående adapter: textrapport ---
# summaries/std.trust byggs in i binären (inbyggd std-trust, --no-std-trust).
configure_file(summaries/std.trust ${CMAKE_CURRENT_BINARY_DIR}/generated/std.trust COPYONLY)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/summaries/std.trust PORK_STD_TRUST)
configure_file(adapters/text/StdTrust.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/StdTrust.cpp @ONLY)
# docs/help/HLP-*.md byggs in i binären (pork --explain). Each file is
# copied as well, so that a change of it configures again.
file(GLOB PORK_HELP_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/docs/help/HLP-*.md)
list(SORT PORK_HELP_FILES)
set(PORK_HELP_ENTRIES "")
foreach(help ${PORK_HELP_FILES})
  get_filename_component(help_id ${help} NAME_WE)
  configure_file(${help} ${CMAKE_CURRENT_BINARY_DIR}/generated/help/${help_id}.md COPYONLY)
  file(READ ${help} help_text)
  string(APPEND PORK_HELP_ENTRIES "      {\"${help_id}\", R\"pork_help(${help_text})pork_help\"},\n")
endforeach()
configure_file(adapters/text/HelpEntries.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/HelpEntries.cpp @ONLY)
add_library(pork_text STATIC adapters/text/TextReport.cpp adapters/text/TrustFile.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/StdTrust.cpp ${CMAKE_CURRENT_BINARY_DIR}/generated/HelpEntries.cpp)
target_include_directories(pork_text PUBLIC adapters/text)
target_link_libraries(pork_text PUBLIC pork_core)
target_compile_options(pork_text PRIVATE ${PORK_WARNINGS})

# --- Inkommande adapter: clang/LibTooling ---
find_package(Clang REQUIRED CONFIG)
# Pork är skrivet och prövat mot en major-version av clang: AST:n och CFG:n kan
# ändra form mellan versioner, och då måste korpusen och oraklen godkänna den
# nya innan domarna gäller. Byt version medvetet, inte av en slump i PATH.
set(PORK_CLANG_MAJOR 23)
if(NOT LLVM_VERSION_MAJOR EQUAL PORK_CLANG_MAJOR)
  message(FATAL_ERROR "Pork requires LLVM/Clang ${PORK_CLANG_MAJOR} (found ${LLVM_PACKAGE_VERSION} in ${Clang_DIR}). "
                      "Set Clang_DIR and LLVM_DIR to a Clang ${PORK_CLANG_MAJOR} installation.")
endif()

# Verktyget måste hitta clangs inbyggda headers (stddef.h m.fl.) när det
# analyserar kod som inkluderar standardbiblioteket.
execute_process(
  COMMAND clang -print-resource-dir
  OUTPUT_VARIABLE PORK_CLANG_RESOURCE_DIR
  OUTPUT_STRIP_TRAILING_WHITESPACE
  COMMAND_ERROR_IS_FATAL ANY)
# Den clang som står först i PATH måste vara samma major-version: annars
# analyseras koden med en annan versions inbyggda headers.
get_filename_component(PORK_RESOURCE_VERSION "${PORK_CLANG_RESOURCE_DIR}" NAME)
if(NOT PORK_RESOURCE_VERSION MATCHES "^${PORK_CLANG_MAJOR}(\\.|$)")
  message(FATAL_ERROR "clang on PATH has resource directory ${PORK_CLANG_RESOURCE_DIR}, "
                      "not Clang ${PORK_CLANG_MAJOR}. Put Clang ${PORK_CLANG_MAJOR}'s clang first on PATH.")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(throw_tables ${CMAKE_CURRENT_BINARY_DIR}/generated/StdThrowTables.inc)
add_custom_command(OUTPUT ${throw_tables}
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/throw_tables.py
          ${CMAKE_CURRENT_SOURCE_DIR}/summaries/std-throws.txt ${throw_tables}
  DEPENDS tools/throw_tables.py summaries/std-throws.txt
  VERBATIM)

# summaries/attributes.txt is built into the binary (STN-251, known attributes and pragmas).
configure_file(summaries/attributes.txt ${CMAKE_CURRENT_BINARY_DIR}/generated/attributes.txt COPYONLY)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/summaries/attributes.txt PORK_KNOWN_ATTRIBUTES)
configure_file(adapters/clang/KnownAttributes.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/KnownAttributes.cpp @ONLY)
# summaries/intrinsics.txt is built into the binary (STN-269, the value intrinsics), one string per name.
configure_file(summaries/intrinsics.txt ${CMAKE_CURRENT_BINARY_DIR}/generated/intrinsics.txt COPYONLY)
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/summaries/intrinsics.txt pork_intrinsic_lines REGEX "^[A-Za-z_][A-Za-z0-9_]*$")
list(TRANSFORM pork_intrinsic_lines PREPEND "    \"")
list(TRANSFORM pork_intrinsic_lines APPEND "\",")
list(JOIN pork_intrinsic_lines "\n" PORK_VALUE_INTRINSICS)
configure_file(adapters/clang/ValueIntrinsics.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/ValueIntrinsics.cpp @ONLY)
# summaries/x86_builtins.txt is built into the binary (SLV-255, the models of x86 builtins).
configure_file(summaries/x86_builtins.txt ${CMAKE_CURRENT_BINARY_DIR}/generated/x86_builtins.txt COPYONLY)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/summaries/x86_builtins.txt PORK_X86_BUILTINS)
configure_file(adapters/clang/X86Builtins.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/X86Builtins.cpp @ONLY)
# summaries/intrinsic-memory.txt is built into the binary (STN-273, the loads and stores at a position).
configure_file(summaries/intrinsic-memory.txt ${CMAKE_CURRENT_BINARY_DIR}/generated/intrinsic-memory.txt COPYONLY)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/summaries/intrinsic-memory.txt PORK_INTRINSIC_MEMORY)
configure_file(adapters/clang/IntrinsicMemory.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/IntrinsicMemory.cpp @ONLY)
add_library(pork_clang STATIC
  ${throw_tables}
  adapters/clang/LocalCheck.cpp
  adapters/clang/PorkHeader.cpp
  adapters/clang/DeclaredEffect.cpp
  adapters/clang/ContractFiles.cpp
  adapters/clang/Attributes.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/KnownAttributes.cpp
  adapters/clang/Intrinsics.cpp
  adapters/clang/VectorPlace.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/ValueIntrinsics.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/X86Builtins.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/generated/IntrinsicMemory.cpp
  adapters/clang/LockRegions.cpp
  adapters/clang/CheckerStatements.cpp
  adapters/clang/CheckerStreams.cpp
  adapters/clang/CheckerEffects.cpp
  adapters/clang/CheckerExpressions.cpp
  adapters/clang/LocalOwner.cpp
  adapters/clang/CaughtThrows.cpp
  adapters/clang/Allocation.cpp
  adapters/clang/ResetOwner.cpp
  adapters/clang/OwnerMethods.cpp
  adapters/clang/OwningField.cpp
  adapters/clang/Alignment.cpp
  adapters/clang/StrictConversions.cpp
  adapters/clang/ArrayOwner.cpp
  adapters/clang/ArrayMethods.cpp
  adapters/clang/ClosedRegion.cpp
  adapters/clang/CStorage.cpp
  adapters/clang/CheckerCalls.cpp
  adapters/clang/RangeCheck.cpp
  adapters/clang/ThreadFlow.cpp
  adapters/clang/CheckerSharing.cpp
  adapters/clang/CheckerIterators.cpp
  adapters/clang/Initialization.cpp
  adapters/clang/OwnerOrigins.cpp
  adapters/clang/PositionIntervals.cpp
  adapters/clang/LoanCheck.cpp
  adapters/clang/LoanCheckerState.cpp
  adapters/clang/LoanSummaryText.cpp
  adapters/clang/LoanSummaryDump.cpp
  adapters/clang/LoanCheckerExpressions.cpp
  adapters/clang/LoanCheckerCalls.cpp
  adapters/clang/LoanCheckerEmptiness.cpp
  adapters/clang/LoanCheckerData.cpp
  adapters/clang/LoanLiveness.cpp
  adapters/clang/CTranslate.cpp
  adapters/clang/TranslatorRun.cpp
  adapters/clang/TranslatorArrays.cpp
  adapters/clang/TranslatorSimd.cpp
  adapters/clang/TranslatorComparison.cpp
  adapters/clang/TranslatorContainers.cpp
  adapters/clang/TranslatorHarness.cpp
  adapters/clang/TranslatorOracle.cpp
  adapters/clang/TranslatorOwners.cpp
  adapters/clang/TranslatorHeap.cpp
  adapters/clang/TranslatorShared.cpp
  adapters/clang/TranslatorVectors.cpp
  adapters/clang/TranslatorContracts.cpp
  adapters/clang/TranslatorViews.cpp
  adapters/clang/TranslatorUnions.cpp
  adapters/clang/TranslatorStringStreams.cpp
  adapters/clang/TranslatorTasks.cpp
  adapters/clang/TranslatorAlgorithms.cpp
  adapters/clang/TranslatorSequenceEdits.cpp
  adapters/clang/TranslatorModifying.cpp
  adapters/clang/TranslatorNumeric.cpp
  adapters/clang/TranslatorOrdering.cpp
  adapters/clang/TranslatorIterators.cpp
  adapters/clang/TranslatorValues.cpp
  adapters/clang/TranslatorSearch.cpp
  adapters/clang/TranslatorOutput.cpp
  adapters/clang/TranslatorArrayIterators.cpp
  adapters/clang/TranslatorExpressions.cpp
  adapters/clang/TranslatorCalls.cpp
  adapters/clang/TranslatorChrono.cpp
  adapters/clang/TranslatorComplex.cpp
  adapters/clang/TranslatorRandom.cpp
  adapters/clang/TranslatorMdspan.cpp
  adapters/clang/TranslatorStatements.cpp
  adapters/clang/LoopCandidates.cpp
  adapters/clang/TranslatorInduction.cpp
  adapters/clang/TranslatorLoops.cpp
  adapters/clang/TranslatorStdFunction.cpp
  adapters/clang/CStdTypes.cpp
  adapters/clang/FlowBuild.cpp
  adapters/clang/FlowTypeQueries.cpp
  adapters/clang/FlowAggregates.cpp
  adapters/clang/Crtp.cpp
  adapters/clang/NativeInteger.cpp
  adapters/clang/ClangFactsSource.cpp
  adapters/clang/StackGraph.cpp)
target_include_directories(pork_clang PUBLIC adapters/clang)
# contracts/pork_string.h ordagrant i pork (CTranslate, kPorkStringC): texten
# hamnar i C-programmet och därmed i cachenyckeln.
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/contracts/pork_string.h PORK_STRING_H)
configure_file(adapters/clang/PorkStringText.inc.in ${CMAKE_CURRENT_BINARY_DIR}/generated/PorkStringText.inc @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS contracts/pork_string.h)
# STN-128: pork's annotation headers as this pork was built with them. Only a
# file with exactly this text is pork's (PorkHeader.cpp, annotationHeader).
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/include/pork/annotations.hpp PORK_ANNOTATIONS_HPP)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/include/pork/annotations.h PORK_ANNOTATIONS_H)
configure_file(adapters/clang/PorkAnnotationsText.inc.in ${CMAKE_CURRENT_BINARY_DIR}/generated/PorkAnnotationsText.inc @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS include/pork/annotations.hpp include/pork/annotations.h)
target_include_directories(pork_clang PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_include_directories(pork_clang SYSTEM PUBLIC ${CLANG_INCLUDE_DIRS} ${LLVM_INCLUDE_DIRS})
target_link_libraries(pork_clang PUBLIC pork_core clang-cpp LLVM PRIVATE pork_process)
target_compile_options(pork_clang PRIVATE ${PORK_WARNINGS})
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(pork_clang PRIVATE -fno-rtti)
endif()

# --- Gemensamt för bevisare som körs som egen process (cbmc, esbmc) ---
add_library(pork_process STATIC adapters/process/ProverProcess.cpp)
target_include_directories(pork_process PUBLIC adapters/process)
target_include_directories(pork_process SYSTEM PUBLIC ${LLVM_INCLUDE_DIRS})
target_link_libraries(pork_process PUBLIC pork_core PRIVATE LLVM)
target_compile_options(pork_process PRIVATE ${PORK_WARNINGS})
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(pork_process PRIVATE -fno-rtti)
endif()

# --- Utgående adapter: CBMC (Silver), extern process ---
add_library(pork_cbmc STATIC adapters/cbmc/CbmcProver.cpp adapters/cbmc/HuntFirstProver.cpp adapters/cbmc/GpuHuntProver.cpp adapters/cbmc/Prepass.cpp adapters/cbmc/FloatInterval.cpp adapters/cbmc/ContractSymbols.cpp)
target_include_directories(pork_cbmc PUBLIC adapters/cbmc)
target_include_directories(pork_cbmc SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_link_libraries(pork_cbmc PUBLIC pork_core PRIVATE pork_process LLVM)
target_compile_options(pork_cbmc PRIVATE ${PORK_WARNINGS})
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(pork_cbmc PRIVATE -fno-rtti)
endif()

# --- Utgående adapter: ESBMC (Silver), extern process ---
add_library(pork_esbmc STATIC adapters/esbmc/EsbmcProver.cpp adapters/esbmc/CppProbeRunner.cpp
            adapters/esbmc/CppQuery.cpp
            adapters/esbmc/CppProofCache.cpp)
target_include_directories(pork_esbmc PUBLIC adapters/esbmc)
target_include_directories(pork_esbmc SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_link_libraries(pork_esbmc PUBLIC pork_core pork_process PRIVATE LLVM)
target_compile_options(pork_esbmc PRIVATE ${PORK_WARNINGS})
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(pork_esbmc PRIVATE -fno-rtti)
endif()

# --- Utgående adapter: nåbarhet genom slumpkörning (Silver, före cbmc/esbmc), cc + egen körmiljö ---
add_library(pork_fuzz STATIC adapters/fuzz/FuzzReachProver.cpp adapters/fuzz/CompileCheckProver.cpp)
target_include_directories(pork_fuzz PUBLIC adapters/fuzz)
target_include_directories(pork_fuzz SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_link_libraries(pork_fuzz PUBLIC pork_core PRIVATE pork_process LLVM)
target_compile_options(pork_fuzz PRIVATE ${PORK_WARNINGS})
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(pork_fuzz PRIVATE -fno-rtti)
endif()

# --- Utgående adapter: Frama-C/Eva (Silver, första pass före cbmc/esbmc), extern process ---
add_library(pork_eva STATIC adapters/eva/EvaProver.cpp adapters/eva/WithEvaProver.cpp)
target_include_directories(pork_eva PUBLIC adapters/eva)
target_include_directories(pork_eva SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_link_libraries(pork_eva PUBLIC pork_core PRIVATE pork_process LLVM)
target_compile_options(pork_eva PRIVATE ${PORK_WARNINGS})
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(pork_eva PRIVATE -fno-rtti)
endif()

# --- Adapter runt en bevisare: svaren sparas på disk ---
add_library(pork_cache STATIC adapters/cache/CachingProver.cpp adapters/cache/ContractReadings.cpp)
target_include_directories(pork_cache PUBLIC adapters/cache)
target_include_directories(pork_cache SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_link_libraries(pork_cache PUBLIC pork_core PRIVATE LLVM)
target_compile_options(pork_cache PRIVATE ${PORK_WARNINGS})
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(pork_cache PRIVATE -fno-rtti)
endif()

# --- Kompositionsrot ---
# contracts/ as seen from the directory of the binary: a source tree that is
# moved or copied together with its build directory keeps finding its own.
file(RELATIVE_PATH PORK_CONTRACTS_REL "${CMAKE_CURRENT_BINARY_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/contracts")
find_package(tomlplusplus 3.3 CONFIG REQUIRED)
add_executable(pork app/main.cpp app/Config.cpp app/ShieldRun.cpp app/ShieldInventory.cpp app/ShieldReport.cpp
               app/SilverRace.cpp)
option(PORK_OPENCL "Build the experimental OpenCL witness search helper" OFF)
if(PORK_OPENCL)
  find_package(OpenCL REQUIRED)
  add_executable(pork-gpu-hunt adapters/opencl/Hunt.cpp)
  target_include_directories(pork-gpu-hunt SYSTEM PRIVATE ${CLANG_INCLUDE_DIRS} ${LLVM_INCLUDE_DIRS})
  target_link_libraries(pork-gpu-hunt PRIVATE clang-cpp LLVM OpenCL::OpenCL)
  target_compile_options(pork-gpu-hunt PRIVATE ${PORK_WARNINGS})
  target_compile_definitions(pork PRIVATE PORK_OPENCL=1)
  add_dependencies(pork pork-gpu-hunt)
endif()
target_link_libraries(pork PRIVATE pork_process pork_clang pork_cbmc pork_esbmc pork_eva pork_fuzz pork_cache pork_text
  tomlplusplus::tomlplusplus)
target_compile_definitions(pork PRIVATE PORK_CLANG_RESOURCE_DIR="${PORK_CLANG_RESOURCE_DIR}"
  PORK_SHIELD_BUILDER="${CMAKE_CURRENT_SOURCE_DIR}/app/shield_build.py"
  PORK_VERSION="${PROJECT_VERSION}"
  PORK_CONTRACTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/contracts"
  PORK_CONTRACTS_REL="${PORK_CONTRACTS_REL}")
target_compile_options(pork PRIVATE ${PORK_WARNINGS})

# --- Tester ---
enable_testing()
add_executable(exit_plans tests/clang/ExceptionalExitTest.cpp)
target_link_libraries(exit_plans PRIVATE pork_clang)
target_include_directories(exit_plans PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(exit_plans PRIVATE PORK_CLANG_RESOURCE_DIR="${PORK_CLANG_RESOURCE_DIR}")
add_test(NAME exit_proofs COMMAND Python3::Interpreter -I
  ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exit_proofs.py $<TARGET_FILE:exit_plans>
  ${CMAKE_CURRENT_SOURCE_DIR}/corpus/1429_exit_guards.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/corpus/1430_exit_calls.cpp)
set_tests_properties(exit_proofs PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 180)

add_executable(native_integer_plans tests/native_integer_plans.cpp)
target_link_libraries(native_integer_plans PRIVATE pork_clang)
target_compile_definitions(native_integer_plans PRIVATE PORK_CLANG_RESOURCE_DIR="${PORK_CLANG_RESOURCE_DIR}")
add_test(NAME native_integer_domain COMMAND Python3::Interpreter -I
  ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_native_integer.py $<TARGET_FILE:native_integer_plans>)

find_package(GTest REQUIRED)
add_executable(pork_unit_tests
  tests/unit/AllocationTest.cpp
  tests/unit/ClassifyTest.cpp
  tests/unit/StoneTest.cpp
  tests/unit/OwnerSlotTest.cpp
  tests/unit/ReceiptTest.cpp
  tests/unit/StackUsageTest.cpp
  tests/unit/HeapSummaryTest.cpp
  tests/unit/ContractReadingsTest.cpp
  tests/unit/LoanSummariesTest.cpp
  tests/unit/FlowTest.cpp
  tests/unit/AnalyseTest.cpp
  tests/unit/CachingProverTest.cpp
  tests/unit/CbmcProverTest.cpp
  tests/unit/EsbmcProverTest.cpp
  tests/unit/EsbmcCppQueryTest.cpp
  tests/unit/EsbmcCppProofCacheTest.cpp
  tests/unit/EvaProverTest.cpp
  tests/unit/FuzzReachProverTest.cpp
  tests/unit/CompileCheckProverTest.cpp
  tests/unit/BronzeTest.cpp
  tests/unit/SilverTest.cpp
  tests/unit/GoldTest.cpp
  tests/unit/DiamondTest.cpp
  tests/unit/ShieldTest.cpp
  tests/unit/TextReportTest.cpp
  tests/unit/ShieldReportTest.cpp
  app/ShieldReport.cpp
  tests/unit/ShieldInventoryTest.cpp
  tests/unit/ShieldClassesTest.cpp
  tests/unit/LevelsTest.cpp
  app/ShieldInventory.cpp
  tests/unit/AssumptionsTest.cpp
  tests/unit/HuntFirstProverTest.cpp
  tests/unit/TrustFileTest.cpp
  tests/unit/PorkStringTest.cpp
  tests/unit/MathContractsTest.cpp
  tests/unit/ProverProcessTest.cpp
  tests/unit/MacroFormsTest.cpp
  tests/unit/StdintGroupTest.cpp
  tests/unit/IncludeGroupTest.cpp
  tests/unit/WindowsConditionTest.cpp)
target_link_libraries(pork_unit_tests PRIVATE pork_core pork_text pork_cache pork_cbmc pork_esbmc pork_eva pork_fuzz pork_process LLVM GTest::gtest_main)
target_compile_definitions(pork_unit_tests PRIVATE PORK_CONTRACTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/contracts")
target_include_directories(pork_unit_tests SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_include_directories(pork_unit_tests PRIVATE app)
# The unit tests keep the compiler's default warnings, as errors with
# PORK_WERROR.
if(PORK_WERROR)
  target_compile_options(pork_unit_tests PRIVATE -Werror)
endif()
include(GoogleTest)
gtest_discover_tests(pork_unit_tests)
# Exercise the adapter without pulling Clang into the core unit tests.
add_executable(pork_clang_tests tests/clang/FlowBuildTest.cpp tests/clang/LibraryOriginTest.cpp
  tests/clang/TranslationHarnessTest.cpp tests/clang/StackGraphTest.cpp tests/clang/IntrinsicMemoryTest.cpp)
target_link_libraries(pork_clang_tests PRIVATE pork_clang GTest::gtest_main)
target_compile_definitions(pork_clang_tests PRIVATE PORK_INCLUDE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/include"
  PORK_CLANG_RESOURCE_DIR="${PORK_CLANG_RESOURCE_DIR}")
add_dependencies(pork_clang_tests exit_plans)
gtest_discover_tests(pork_clang_tests)
add_test(NAME throw_tables COMMAND Python3::Interpreter -I
  ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_throw_tables.py)

# Korpusen i två delar: utan Silver (sekunder, parallellt) och Silver-fallen
# (cbmc, ett i taget, nästan all tid). `ctest -LE silver` hoppar över allt som
# kör en bevisare: räcker när varken Silver, översättningen till C, Bronzes
# beroendeorakel eller bevisarna är berörda.
add_test(NAME corpus
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_corpus.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus --part=plain)
add_test(NAME corpus_silver
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_corpus.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus --part=silver)
# Regelkatalogen (spec/): korpusens `// rules:` får bara nämna regler som finns.
add_test(NAME corpus_rules
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_corpus.py
          --rules ${CMAKE_CURRENT_SOURCE_DIR}/corpus ${CMAKE_CURRENT_SOURCE_DIR}/spec)
add_test(NAME corpus_oracle
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_corpus_oracle.py)
add_test(NAME stack_summary_tool
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_stack_summary.py)
set_tests_properties(stack_summary_tool PROPERTIES SKIP_RETURN_CODE 77)
# STN-256: the adapter knows pork's annotations only as the enum Annotation;
# their texts and the reading of attributes stay in PorkHeader.cpp.
add_test(NAME annotation_queries
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_annotation_queries.py
          ${CMAKE_CURRENT_SOURCE_DIR}/adapters)
add_test(NAME annotation_queries_self
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_annotation_queries.py --self-test)
# STN-269: the generated list of value intrinsics keeps its exclusions.
add_test(NAME intrinsics_list COMMAND Python3::Interpreter -I
  ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_intrinsics_list.py)
add_test(NAME library_origin COMMAND Python3::Interpreter -I
  ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_library_origin.py)
add_test(NAME shield_cli COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shield.py $<TARGET_FILE:pork>)
set_tests_properties(shield_cli PROPERTIES LABELS silver)
if(PORK_OPENCL)
  # Needs an OpenCL device at run time and is skipped without one. Clear
  # PORK_OPENCL_TEST_ARGS for a device without double precision.
  set(PORK_OPENCL_TEST_ARGS "--fp64" CACHE STRING "Arguments of the OpenCL hardware check")
  separate_arguments(PORK_OPENCL_TEST_ARGS_LIST NATIVE_COMMAND "${PORK_OPENCL_TEST_ARGS}")
  add_test(NAME gpu_hunt COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_gpu_hunt.py
    $<TARGET_FILE:pork> --skip-without-device ${PORK_OPENCL_TEST_ARGS_LIST})
  set_tests_properties(gpu_hunt PROPERTIES LABELS gpu SKIP_RETURN_CODE 77 TIMEOUT 900 RUN_SERIAL TRUE)
endif()
add_test(NAME shield_archive COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shield_archive.py $<TARGET_FILE:pork>)
add_test(NAME shield_build COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shield_build.py)
# SHD-15, SHD-16: a product that links the C library statically.
add_test(NAME shield_std COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shield_std.py $<TARGET_FILE:pork>)
# SHD-17: a static archive as a product of its own.
add_test(NAME shield_library COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shield_library.py $<TARGET_FILE:pork>)
# Proves the runtime with cbmc (twice: build and replay).
add_test(NAME shield_runtime COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_shield_runtime.py)
set_tests_properties(shield_runtime PROPERTIES LABELS silver)
add_test(NAME contract_proof COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_contract_proof.py)
set_tests_properties(contract_proof PROPERTIES LABELS silver)
# The showcase files give the verdicts their comments describe.
add_test(NAME showcase COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_showcase.py $<TARGET_FILE:pork>)
add_test(NAME showcase_silver
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_showcase.py $<TARGET_FILE:pork> --prover)
set_tests_properties(showcase_silver PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
add_test(NAME language_promises
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_language_promises.py $<TARGET_FILE:pork>)
add_test(NAME local_owner_scalar_flow
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_scalar_owner.py $<TARGET_FILE:pork>)
add_test(NAME local_owner_array_field
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_array_field.py $<TARGET_FILE:pork>)
add_test(NAME local_owner_chain_model
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_chain_model.py)
add_test(NAME local_owner_prefix
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_owner_prefix.py ${CMAKE_CXX_COMPILER})
add_test(NAME local_owner_paths
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_owner_paths.py $<TARGET_FILE:pork>)
add_test(NAME silver_owners
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_silver_owners.py $<TARGET_FILE:pork>)
set_tests_properties(silver_owners PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
add_test(NAME array_effects
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_array_effects.py $<TARGET_FILE:pork>)
add_test(NAME lock_regions
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_lock_regions.py $<TARGET_FILE:pork>)
add_test(NAME array_flow
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_array_flow.py $<TARGET_FILE:pork>)
add_test(NAME owner_effects
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_owner_effects.py $<TARGET_FILE:pork>)
# The Silver half of owner_effects: its own test, so that -LE silver leaves it out.
add_test(NAME owner_effects_silver
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_owner_effects.py $<TARGET_FILE:pork> --silver)
set_tests_properties(owner_effects_silver PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
add_test(NAME owner_methods
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_owner_methods.py $<TARGET_FILE:pork>)
add_test(NAME local_owner_review
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_owner_review.py $<TARGET_FILE:pork>)
add_test(NAME thread_flow
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_thread_flow.py $<TARGET_FILE:pork>)
add_test(NAME thread_flow_silver
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_thread_flow.py $<TARGET_FILE:pork> --silver)
set_tests_properties(thread_flow_silver PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
add_test(NAME thread_flow_receipt
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_thread_receipt.py
          $<TARGET_FILE:pork> ${CMAKE_CXX_COMPILER} ${CMAKE_AR})

# STN-244: check local ownership with and without the option.
add_test(NAME ownership_example
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/examples/ownership/check.py $<TARGET_FILE:pork>)
add_test(NAME local_owners
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_local_owners.py $<TARGET_FILE:pork>)

# Compare the loan model with the local rules across the corpus.
add_test(NAME corpus_loans
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_loans.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus)

# --reasons-out (docs/reasons.md): the same report with and without the flag,
# today's reason first, a deterministic file, and the `// reasons:` lines.
add_test(NAME corpus_reasons
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_reasons.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus)

# Receipts (STN-228): a library's receipt with --receipt-out, and a program
# that sees only its header analysed with --receipt.
add_test(NAME local_owner_receipt
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_owner_receipt.py
          $<TARGET_FILE:pork> ${CMAKE_CXX_COMPILER} ${CMAKE_AR})
add_test(NAME receipt
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_receipt.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/receipt ${CMAKE_CXX_COMPILER} ${CMAKE_AR})
# STN-228, STN-258: a receipt names a trusted function with a declared
# effect, and the client trusts it itself.
add_test(NAME receipt_effect
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_receipt_effect.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CXX_COMPILER} ${CMAKE_AR})
add_test(NAME receipt_silver
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_receipt_silver.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/receipt_silver ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_tests_properties(receipt_silver PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
# DIA-8: a changed reference re-proves a replacement that was Silver via
# PORK_EQUIVALENT (the Silver cache and the receipt).
add_test(NAME silver_via_cache
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_silver_via_cache.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_tests_properties(silver_via_cache PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
# SLV-2: units with plain char signed and unsigned are not joined in a proof.
add_test(NAME char_mix
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_char_mix.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/char_mix ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_tests_properties(char_mix PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
# cmake/Pork.cmake: receipts of library targets through FetchContent.
add_test(NAME static_same_file_name
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_static_same_file_name.py $<TARGET_FILE:pork>)
# SLV-21: a function with a contract in two contract files stops the run.
add_test(NAME contract_twice
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_contract_twice.py $<TARGET_FILE:pork>)
add_test(NAME contracts_dir
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_contracts_dir.py $<TARGET_FILE:pork>)
add_test(NAME io_errors
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_io_errors.py $<TARGET_FILE:pork>)
add_test(NAME cmake_receipt
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_cmake_receipt.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake_receipt ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
set_tests_properties(cmake_receipt PROPERTIES LABELS slow SKIP_RETURN_CODE 77)

# --verdicts-out (docs/verdicts.md): the same report with and without the flag,
# the verdict of each line, and a kind for every assumption. corpus_verdicts:
# every case at Stone; corpus_verdicts_silver: the cases with Silver's forms.
add_test(NAME corpus_verdicts
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_verdicts.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus)
add_test(NAME corpus_verdicts_silver
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_verdicts.py --silver
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus)
set_tests_properties(corpus_verdicts_silver PROPERTIES LABELS silver)

# The help entries (docs/help/): each verdict an entry quotes is on a line
# that names the entry. help: the Stone and Bronze cases; help_silver: all,
# and every entry has a case (a timeout has none it gives for certain).
add_test(NAME help
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_help.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/corpus/602_help_entries.cpp
          ${CMAKE_CURRENT_SOURCE_DIR}/corpus/979_assert_gnu_c.c)
add_test(NAME help_silver
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_help.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/corpus/602_help_entries.cpp
          ${CMAKE_CURRENT_SOURCE_DIR}/corpus/603_silver_help_entries.cpp
          ${CMAKE_CURRENT_SOURCE_DIR}/corpus/979_assert_gnu_c.c --all --without-case HLP-TIMEOUT-1 --without-case HLP-TIMEOUT-2 --without-case HLP-TIMEOUT-3 --without-case HLP-TIMEOUT-4 --without-case HLP-TIMEOUT-5)
set_tests_properties(help_silver PROPERTIES LABELS silver)

# --jobs: TU:er analyseras parallellt, domarna ska vara desamma som i en tråd.
# Ett urval (fallen med flera TU:er och var åttonde fil, sekunder); hela
# korpusen tar minuter och har etiketten slow (`ctest -LE slow` hoppar över).
add_test(NAME jobs_same_verdicts
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_jobs.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus)
add_test(NAME jobs_same_verdicts_all
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_jobs.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus --all)
set_tests_properties(jobs_same_verdicts_all PROPERTIES LABELS slow)

add_test(NAME corpus_esbmc
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_corpus.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus --silver-prover=esbmc)

# Self-test of the equivalence check (tests/check_equivalence.py): an equal
# function is compared and counted, a changed translation is DIFFERENT, a
# call through a contract is trusted, the reachability version is skipped,
# an equality no path reaches is vacuous, and a failed generation is an error.
add_test(NAME equivalence_selftest
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_equivalence_selftest.py
          $<TARGET_FILE:pork>)
set_tests_properties(equivalence_selftest PROPERTIES LABELS silver SKIP_RETURN_CODE 77)

# The C translation built with gcc against the original built with g++
# (UBSan, ASan, _GLIBCXX_ASSERTIONS), with random inputs from the proof
# harness (tests/check_native.py): a difference, or the original failing
# where the C version passed, fails the test.
file(GLOB PORK_NATIVE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/corpus/2[0-9]_silver*.cpp
     ${CMAKE_CURRENT_SOURCE_DIR}/corpus/38_silver_string.cpp)
add_test(NAME equivalence_native
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_native.py
          $<TARGET_FILE:pork> ${PORK_NATIVE_SOURCES})
set_tests_properties(equivalence_native PROPERTIES LABELS slow SKIP_RETURN_CODE 77)

# Körningsorakel (P-e): korpusfall med körningar (#ifdef PORK_RUN) körs med
# ASan/UBSan/_GLIBCXX_DEBUG och MSan. Stone + larm = hål.
add_test(NAME corpus_runtime
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_runtime.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus)
# Självtest: med en felaktig rad (push_back ogiltigförklarar inte) ska ett hål hittas.
add_test(NAME corpus_runtime_selftest
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_runtime.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/runtime
          --summaries ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/override.summaries)
set_tests_properties(corpus_runtime_selftest PROPERTIES PASS_REGULAR_EXPRESSION "HOLE 1,")
# Self-test: the ThreadSanitizer mode sees data races that ASan does not.
add_test(NAME corpus_runtime_tsan
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_runtime.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/runtime_tsan --list)
# Both races caught, on every schedule (a loaded machine included).
set_tests_properties(corpus_runtime_tsan PROPERTIES PASS_REGULAR_EXPRESSION "HOLE 0, caught 2,")
# Självtest: ett körningsnamn som passar två överlagringar, och ett program som
# kraschar vid listningen, fäller testet (granskning 1).
add_test(NAME corpus_runtime_ambiguous
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_runtime.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/runtime_ambiguous)
set_tests_properties(corpus_runtime_ambiguous PROPERTIES PASS_REGULAR_EXPRESSION "names functions on lines 4, 5")
# Silver against exhaustive runs: small programs with contracts, each with a
# reference check written by hand that runs every pair of 8-bit inputs
# (tests/check_exhaustive.py). Silver proved + an allowed input breaks the
# contract = FALSE-ACCEPT.
file(GLOB PORK_EXHAUSTIVE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/tests/exhaustive/*.cpp)
add_test(NAME exhaustive
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exhaustive.py
          $<TARGET_FILE:pork> ${PORK_EXHAUSTIVE_SOURCES}
          --results-out ${CMAKE_CURRENT_BINARY_DIR}/exhaustive_results.tsv)
set_tests_properties(exhaustive PROPERTIES LABELS silver FIXTURES_SETUP exhaustive_results)
# The proving power against a reviewed baseline (tests/exhaustive/baseline.tsv):
# ok or caught that becomes timeout, unsupported, imprecise or missing fails.
# A timeout runs once more; the baseline is updated by hand after review.
add_test(NAME exhaustive_baseline
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exhaustive_baseline.py
          ${CMAKE_CURRENT_SOURCE_DIR}/tests/exhaustive/baseline.tsv
          ${CMAKE_CURRENT_BINARY_DIR}/exhaustive_results.tsv --rerun $<TARGET_FILE:pork>)
set_tests_properties(exhaustive_baseline PROPERTIES LABELS silver FIXTURES_REQUIRED exhaustive_results)
# Self tests of the comparison, on the baseline itself (no Silver).
set(PORK_EXHAUSTIVE_BASELINE ${CMAKE_CURRENT_SOURCE_DIR}/tests/exhaustive/baseline.tsv)
add_test(NAME exhaustive_baseline_same
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exhaustive_baseline.py
          ${PORK_EXHAUSTIVE_BASELINE} ${PORK_EXHAUSTIVE_BASELINE})
set_tests_properties(exhaustive_baseline_same PROPERTIES PASS_REGULAR_EXPRESSION "summary: same 46")
add_test(NAME exhaustive_baseline_timeout
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exhaustive_baseline.py
          ${PORK_EXHAUSTIVE_BASELINE} ${PORK_EXHAUSTIVE_BASELINE} --simulate spread=timeout)
set_tests_properties(exhaustive_baseline_timeout PROPERTIES PASS_REGULAR_EXPRESSION "REGRESSED +1_promotion.cpp spread: ok -> timeout")
add_test(NAME exhaustive_baseline_unsupported
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exhaustive_baseline.py
          ${PORK_EXHAUSTIVE_BASELINE} ${PORK_EXHAUSTIVE_BASELINE} --simulate distance_wrong=unsupported)
set_tests_properties(exhaustive_baseline_unsupported PROPERTIES PASS_REGULAR_EXPRESSION "REGRESSED +1_promotion.cpp distance_wrong: caught -> unsupported")
# an improvement in one function does not hide a regression in another
add_test(NAME exhaustive_baseline_hidden
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exhaustive_baseline.py
          ${PORK_EXHAUSTIVE_BASELINE} ${PORK_EXHAUSTIVE_BASELINE}
          --simulate charge_capped_twice=ok --simulate spread=timeout)
set_tests_properties(exhaustive_baseline_hidden PROPERTIES PASS_REGULAR_EXPRESSION "summary: REGRESSED 1, improved 1, same 44")
add_test(NAME exhaustive_baseline_missing
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exhaustive_baseline.py
          ${PORK_EXHAUSTIVE_BASELINE} ${PORK_EXHAUSTIVE_BASELINE} --drop as_signed)
set_tests_properties(exhaustive_baseline_missing PROPERTIES PASS_REGULAR_EXPRESSION "REGRESSED +4_bits.cpp as_signed: ok -> missing")
# Self test, without Silver: a pretended Silver verdict for a contract the
# reference breaks shall be a FALSE-ACCEPT with its witness.
add_test(NAME exhaustive_selftest
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exhaustive.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/exhaustive/1_promotion.cpp
          --skip-pork --pretend-silver distance_wrong)
set_tests_properties(exhaustive_selftest PROPERTIES PASS_REGULAR_EXPRESSION
  "FALSE-ACCEPT 1_promotion.cpp distance_wrong[^\n]*\n  witness \\(a b values\\): 0 1 a=0 b=1 r=4294967295")
# Korsorakel mot Clang Static Analyzer: en varning vars väg bara går genom
# godkända funktioner är ett kandidathål (tests/check_analyzer.py).
add_test(NAME corpus_analyzer
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_analyzer.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus)
# Självtest: ett känt falsklarm utan markering ger HOLE, med markering false.
add_test(NAME corpus_analyzer_selftest
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_analyzer.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/analyzer)
set_tests_properties(corpus_analyzer_selftest PROPERTIES PASS_REGULAR_EXPRESSION "HOLE 1, explained 0, runtime 0, false 1,")
# --flow (Bronze steg 1, docs/bronze.md): härlett flöde mot `// flow:`-rader.
# SLV-19: the invariant of a class template is instantiated in time for
# clang's unused-function check.
add_test(NAME invariant_unused
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_invariant_unused.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/invariant_unused)
# PORK_POST(T r, cond) utan r i villkoret: ingen -Wunused-parameter från makrot.
add_test(NAME throws_if
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_throws_if.py $<TARGET_FILE:pork>)
add_test(NAME pre_bool
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_pre_bool.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pre_bool)
add_test(NAME local_owners_silver
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_owner_proofs.py $<TARGET_FILE:pork>)
set_tests_properties(local_owners_silver PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
# A hand-written unique owner through the whole chain: Stone, Bronze,
# Silver and Gold, each function at the level its `// expect:` names.
add_test(NAME unique_owner
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_unique_owner.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/unique_owner ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_tests_properties(unique_owner PROPERTIES LABELS silver SKIP_RETURN_CODE 77)

add_test(NAME find_bound
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_find_bound.py $<TARGET_FILE:pork>)
set_tests_properties(find_bound PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 180)
add_test(NAME product_hints
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_product_hints.py $<TARGET_FILE:pork>)
set_tests_properties(product_hints PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 90)

add_test(NAME proved_for
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_proved_for.py $<TARGET_FILE:pork>)
set_tests_properties(proved_for PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 180)
add_test(NAME small_witness
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_small_witness.py $<TARGET_FILE:pork>)
set_tests_properties(small_witness PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 120)
add_test(NAME silver_coordination
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_silver_coordination.py $<TARGET_FILE:pork>)
set_tests_properties(silver_coordination PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 150)
add_test(NAME native_integer_inputs COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_native_inputs.py $<TARGET_FILE:native_integer_plans>)
set_tests_properties(native_integer_inputs PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 150)
add_test(NAME native_silver COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_native_silver.py $<TARGET_FILE:pork>)
set_tests_properties(native_silver PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 120)
add_test(NAME esbmc_cpp_proof COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_cpp_proof.py $<TARGET_FILE:pork>)
set_tests_properties(esbmc_cpp_proof PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 90)
add_test(NAME esbmc_cpp COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_esbmc_cpp.py $<TARGET_FILE:pork>)
set_tests_properties(esbmc_cpp PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 90)
# Independent suite for standalone Silver (tests/standalone_silver/README.md).
# The native tests report "skipped" only while Pork says that the mode is unknown.
set(STANDALONE_SILVER ${CMAKE_CURRENT_SOURCE_DIR}/tests/standalone_silver)
add_test(NAME standalone_silver_oracle COMMAND Python3::Interpreter -I ${STANDALONE_SILVER}/check_oracle.py)
add_test(NAME standalone_silver_selftest COMMAND Python3::Interpreter -I ${STANDALONE_SILVER}/check_selftest.py)
set_tests_properties(standalone_silver_oracle standalone_silver_selftest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)
add_test(NAME standalone_silver_esbmc_direct COMMAND Python3::Interpreter -I ${STANDALONE_SILVER}/check_esbmc_direct.py)
foreach(profile native cpp-prove)
  add_test(NAME standalone_silver_faults_simulated_${profile} COMMAND Python3::Interpreter -I
    ${STANDALONE_SILVER}/check_faults.py $<TARGET_FILE:pork> --group simulated --profile ${profile})
  add_test(NAME standalone_silver_faults_esbmc_${profile} COMMAND Python3::Interpreter -I
    ${STANDALONE_SILVER}/check_faults.py $<TARGET_FILE:pork> --group esbmc --profile ${profile})
  # A generous time limit: no case is expected to run out of time here.
  add_test(NAME standalone_silver_verdicts_${profile} COMMAND Python3::Interpreter -I
    ${STANDALONE_SILVER}/check_verdicts.py $<TARGET_FILE:pork> --profile ${profile} --pork-flag=--silver-timeout=30)
  set_tests_properties(standalone_silver_faults_simulated_${profile} standalone_silver_faults_esbmc_${profile}
    standalone_silver_verdicts_${profile} PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 600)
endforeach()
add_test(NAME standalone_silver_verdicts_ordinary COMMAND Python3::Interpreter -I
  ${STANDALONE_SILVER}/check_verdicts.py $<TARGET_FILE:pork> --profile ordinary)
# The same expectations when the standalone proof competes in the race.
add_test(NAME standalone_silver_verdicts_race COMMAND Python3::Interpreter -I
  ${STANDALONE_SILVER}/check_verdicts.py $<TARGET_FILE:pork> --profile ordinary
  --pork-flag=--silver-racers=minisat,esbmc-cpp-native)
set_tests_properties(standalone_silver_esbmc_direct standalone_silver_verdicts_ordinary
  standalone_silver_verdicts_race PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 600)
add_test(NAME caught_throw_events COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_caught_throw_events.py $<TARGET_FILE:pork>)
set_tests_properties(caught_throw_events PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 600)
add_test(NAME silver_race COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_silver_race.py $<TARGET_FILE:pork>)
set_tests_properties(silver_race PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 120)
add_test(NAME silver_race_native COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_silver_race_native.py $<TARGET_FILE:pork>)
set_tests_properties(silver_race_native PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 300)
add_test(NAME silver_budget
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_silver_budget.py $<TARGET_FILE:pork>)
set_tests_properties(silver_budget PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 120)
add_test(NAME silver_counterexample
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_counterexample.py $<TARGET_FILE:pork>)
set_tests_properties(silver_counterexample PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 300)
add_test(NAME pork_gold
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_gold.py $<TARGET_FILE:pork>)
set_tests_properties(pork_gold PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
add_test(NAME contract_mutations
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_contract_mutations.py $<TARGET_FILE:pork>)
set_tests_properties(contract_mutations PROPERTIES LABELS silver SKIP_RETURN_CODE 77)
add_test(NAME post_unused
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_post_unused.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/post_unused)
add_test(NAME silver_slices COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_slices.py $<TARGET_FILE:pork>)
set_tests_properties(silver_slices PROPERTIES LABELS silver TIMEOUT 420)
add_test(NAME silver_invariant_exit COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_invariant_exit.py $<TARGET_FILE:pork>)
set_tests_properties(silver_invariant_exit PROPERTIES LABELS silver TIMEOUT 300)
add_test(NAME silver_portfolio COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_portfolio.py $<TARGET_FILE:pork>)
set_tests_properties(silver_portfolio PROPERTIES LABELS silver TIMEOUT 180)
add_test(NAME inclusive_search COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_inclusive.py $<TARGET_FILE:pork>)
set_tests_properties(inclusive_search PROPERTIES LABELS silver TIMEOUT 180)
add_test(NAME loop_generator
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_loop_generator.py $<TARGET_FILE:pork>)
set_tests_properties(loop_generator PROPERTIES LABELS silver TIMEOUT 180)
add_test(NAME induction_stats
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_induction_stats.py $<TARGET_FILE:pork>)
set_tests_properties(induction_stats PROPERTIES LABELS silver TIMEOUT 150 SKIP_RETURN_CODE 77)
add_test(NAME accumulator_induction
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_accumulator_induction.py $<TARGET_FILE:pork>)
set_tests_properties(accumulator_induction PROPERTIES LABELS silver TIMEOUT 180)
# SLV-145: --silver-findings=all skriver varje fynd under domen.
add_test(NAME silver_findings
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_silver_findings.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/silver_findings)
set_tests_properties(silver_findings PROPERTIES LABELS silver)
add_test(NAME silver_unchecked
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_silver_unchecked.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/silver_unchecked)
set_tests_properties(silver_unchecked PROPERTIES LABELS silver)
# --color: färg bara på en terminal, per ström, NO_COLOR, never/always (pty).
add_test(NAME system_includes
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_system_includes.py $<TARGET_FILE:pork>)
add_test(NAME color
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_color.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/color)
add_test(NAME ai_output
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_ai_output.py $<TARGET_FILE:pork>)
set_tests_properties(ai_output PROPERTIES LABELS silver TIMEOUT 180)
add_test(NAME short_output
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_short_output.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/short_output)
add_test(NAME two_commands
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_two_commands.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/two_commands)
# STN-4: `type X` för en klass i en systemheader; varningar för poster utan verkan.
add_test(NAME type_trust
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_type_trust.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/type_trust)
add_test(NAME flow
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_flow.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/flow)
# Beroendeoraklet (docs/bronze.md steg 3): försöker motbevisa --flow med två
# körningar per utdata i Silvers C (hoppas över utan bevisaren). Självtestet
# tappar ett beroende per utdata: då ska hålen synas.
add_test(NAME flow_oracle
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_flow.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/flow --oracle)
add_test(NAME flow_oracle_esbmc
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_flow.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/flow --oracle --silver-prover=esbmc)
add_test(NAME flow_oracle_selftest
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_flow.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/flow --oracle --selftest)
set_tests_properties(flow_oracle_selftest PROPERTIES FAIL_REGULAR_EXPRESSION "HOLE 0$")
set_tests_properties(corpus_silver corpus_esbmc flow_oracle flow_oracle_esbmc flow_oracle_selftest
  PROPERTIES LABELS silver)
# Constexpr-orakel: korpusens körningar (och PORK_CONSTEXPR_CASE) utvärderas av
# kompilatorn i en kopia där funktionerna är constexpr. Stone + UB = hål.
add_test(NAME corpus_constexpr
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_constexpr.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/corpus)
add_test(NAME corpus_constexpr_selftest
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_constexpr.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/constexpr
          --summaries ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/override.summaries)
set_tests_properties(corpus_constexpr_selftest PROPERTIES PASS_REGULAR_EXPRESSION "HOLE 1, caught 0, runtime 1,")
# Självtest: en kompilator som dör utan diagnos är ett verktygsfel, inte ok (granskning).
add_test(NAME corpus_constexpr_killed
  COMMAND ${CMAKE_COMMAND} -E env PORK_CONSTEXPR_CLANG=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/fake_clang_killed.sh
          ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_constexpr.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/constexpr_cannot)
set_tests_properties(corpus_constexpr_killed PROPERTIES PASS_REGULAR_EXPRESSION "without a diagnostic")
add_test(NAME corpus_constexpr_cannot
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_constexpr.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/constexpr_cannot)
set_tests_properties(corpus_constexpr_cannot PROPERTIES PASS_REGULAR_EXPRESSION "cannot evaluate")
add_test(NAME corpus_runtime_listing
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_runtime.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/runtime_listing)
set_tests_properties(corpus_runtime_listing PROPERTIES PASS_REGULAR_EXPRESSION "listing the runs failed")

# --summaries: en felaktig fil stoppar körningen med rad och orsak, en
# giltig fil ersätter inbyggda regler.
add_test(NAME summaries_bad_file
  COMMAND pork --no-std-trust --loans=report --summaries=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/bad.summaries
          -p ${CMAKE_CURRENT_SOURCE_DIR}/corpus ${CMAKE_CURRENT_SOURCE_DIR}/corpus/51_loan_model.cpp)
set_tests_properties(summaries_bad_file PROPERTIES
  PASS_REGULAR_EXPRESSION "bad.summaries:2: unknown effect 'read'")
# Ett kompileringsfel: ingen analys av den ofullständiga AST:n, status 2.
# --print-std-trust skriver ut den inbyggda std-trust utan källfiler.
# --dump-loan-summary: the final loan summary, for debugging and review.
add_test(NAME loan_dump
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_loan_dump.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/loan_dump)
add_test(NAME print_std_trust COMMAND pork --print-std-trust)
set_tests_properties(print_std_trust PROPERTIES PASS_REGULAR_EXPRESSION "\ntype std::vector\nstd::vector::\\*\n")
# pork på sin egen kärna: koden måste gå att kompilera med clang, inte bara med
# kompilatorn som bygger pork (gcc godtog std::pair med en ofullständig typ i
# FlowGraph, clang inte, och självanalysen gav bara "compilation failed").
add_test(NAME self_analysis
  COMMAND pork -p ${CMAKE_BINARY_DIR} --only=${CMAKE_CURRENT_SOURCE_DIR}/core
          ${CMAKE_CURRENT_SOURCE_DIR}/core/Flow.cpp ${CMAKE_CURRENT_SOURCE_DIR}/core/Classify.cpp)
set_tests_properties(self_analysis PROPERTIES
  PASS_REGULAR_EXPRESSION ": (stone|not-stone)" FAIL_REGULAR_EXPRESSION "compilation failed")
add_test(NAME compile_error
  COMMAND pork --no-std-trust ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/compile_error.cpp -- -std=c++23)
set_tests_properties(compile_error PROPERTIES
  PASS_REGULAR_EXPRESSION "pork: compilation failed" FAIL_REGULAR_EXPRESSION "Assertion")
add_test(NAME summaries_override
  COMMAND pork --no-std-trust --loans=report --summaries=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/override.summaries
          -p ${CMAKE_CURRENT_SOURCE_DIR}/corpus ${CMAKE_CURRENT_SOURCE_DIR}/corpus/51_loan_model.cpp)
set_tests_properties(summaries_override PROPERTIES
  PASS_REGULAR_EXPRESSION "vector_push_breaks[^\n]*\n  loans: ok")

# std-sammanfattningarna mot körning: genererade program "låna, operation,
# använd" granskas av pork och körs med -D_GLIBCXX_DEBUG + ASan/UBSan. pork
# ok men körningen larmar = osund rad i summaries/std.txt (eller checkern).
# Tar några minuter: `ctest -LE runtime` hoppar över.
add_test(NAME summaries_runtime
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_summaries.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_BINARY_DIR}/summaries_runtime --jobs 16)
# Självtest: med en medvetet felaktig regel måste osunda fall hittas.
add_test(NAME summaries_runtime_selftest
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_summaries.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_BINARY_DIR}/summaries_runtime_selftest --jobs 4
          --only vector.push_back --summaries ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/override.summaries)
# En felaktig `fills`-rad måste ge en läsning av oinitierat minne (MSan).
add_test(NAME summaries_runtime_init_selftest
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_summaries.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_BINARY_DIR}/summaries_runtime_init_selftest --jobs 4
          --only init. --summaries ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/fills.summaries)
set_tests_properties(summaries_runtime summaries_runtime_selftest summaries_runtime_init_selftest PROPERTIES LABELS runtime)
set_tests_properties(summaries_runtime_selftest summaries_runtime_init_selftest PROPERTIES PASS_REGULAR_EXPRESSION "unsound [1-9]")

# Test groups. The tests below use every core themselves (a thread per core),
# so they run one at a time, also under `ctest -j`: in parallel they only
# compete. `big`: the corpus tests of every commit; they share one pork pass
# over the corpus (tests/pork_cache.py). `heavy`: the oracles that compile or
# analyse every case, for a group of commits:
#   ctest -LE "silver|slow|heavy" -j8    per commit
#   ctest -LE "silver|slow" -j8          per group of commits
set_property(TEST corpus corpus_loans corpus_runtime corpus_reasons corpus_verdicts jobs_same_verdicts
  APPEND PROPERTY LABELS big)
set_property(TEST corpus_constexpr corpus_analyzer summaries_runtime summaries_runtime_selftest
  summaries_runtime_init_selftest APPEND PROPERTY LABELS heavy)
set_tests_properties(corpus corpus_loans corpus_runtime corpus_reasons corpus_verdicts jobs_same_verdicts
  corpus_constexpr corpus_analyzer summaries_runtime summaries_runtime_selftest summaries_runtime_init_selftest
  corpus_silver corpus_esbmc flow_oracle flow_oracle_esbmc flow_oracle_selftest jobs_same_verdicts_all
  PROPERTIES RUN_SERIAL TRUE)

add_test(NAME position_intervals
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_position_intervals.py $<TARGET_FILE:pork>)

# STN-128: only pork's own annotation header, by its text, is exempt.
add_test(NAME annotation_copy
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_annotation_copy.py
          $<TARGET_FILE:pork> ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME late_annotations
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_late_annotations.py $<TARGET_FILE:pork>)

add_test(NAME config
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_config.py $<TARGET_FILE:pork>)
add_test(NAME default_levels
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_levels.py $<TARGET_FILE:pork>)
add_test(NAME all_levels
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_levels.py $<TARGET_FILE:pork> --all)
set_tests_properties(all_levels PROPERTIES LABELS silver SKIP_RETURN_CODE 77)

add_test(NAME pork_diamond
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_diamond.py $<TARGET_FILE:pork>)
set_tests_properties(pork_diamond PROPERTIES LABELS silver SKIP_RETURN_CODE 77)

add_test(NAME silver_prepass
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_prepass.py $<TARGET_FILE:pork>)
set_tests_properties(silver_prepass PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 180)

add_test(NAME silver_float_interval
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_float_interval.py $<TARGET_FILE:pork>)
set_tests_properties(silver_float_interval PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 180)

add_test(NAME silver_string_prepass
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_string_prepass.py $<TARGET_FILE:pork>)
set_tests_properties(silver_string_prepass PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 180)

add_test(NAME silver_string_scan
  COMMAND Python3::Interpreter -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_string_scan.py $<TARGET_FILE:pork>)
set_tests_properties(silver_string_scan PROPERTIES LABELS silver SKIP_RETURN_CODE 77 TIMEOUT 240)

# Ignore both implicit files, even when a test runs from a project directory.
get_property(pork_tests DIRECTORY PROPERTY TESTS)
set_property(TEST ${pork_tests} APPEND PROPERTY ENVIRONMENT_MODIFICATION
  "PORK_NO_CONFIG=set:1")
