add_library(pipelang_tool_support STATIC
    ../support/sha256.cpp ../support/files.cpp ../support/json.cpp ../support/process.cpp ../support/executable.cpp)
target_compile_features(pipelang_tool_support PUBLIC cxx_std_20)
target_link_libraries(pipelang_tool_support PRIVATE pipelang_toolchain_sha256)
if(WIN32)
    target_sources(pipelang_tool_support PRIVATE ../support/process_windows.cpp ../support/files_windows.cpp)
    target_link_libraries(pipelang_tool_support PUBLIC advapi32 psapi)
    target_compile_definitions(pipelang_tool_support PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 NOMINMAX)
endif()
set_target_properties(pipelang_tool_support PROPERTIES CXX_EXTENSIONS OFF)
add_library(pipelang_sdk_tools STATIC manifest.cpp schema.cpp bindings.cpp CompositionPlanAdmission.cpp CompositionLifecycleAdmission.cpp CompiledProjectFiles.cpp source_set.cpp SourceProject.cpp ProjectDocumentation.cpp DocumentationOutput.cpp ResourceBudgetReceipt.cpp package.cpp)
find_package(Threads REQUIRED)
target_link_libraries(pipelang_sdk_tools PUBLIC pipelang_tool_support pipelang_model_compiler PRIVATE Threads::Threads)
add_executable(pipelang-data DataTool.cpp)
target_link_libraries(pipelang-data PRIVATE pipelang_tool_support)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(pipelang-data PRIVATE -static)
elseif(MINGW)
    target_link_options(pipelang-data PRIVATE -municode -static)
endif()
add_dependencies(pipelang_sdk_tools pipelang-data)
add_executable(pipelang-sdk-tool main.cpp inventory.cpp ProjectAnalysis.cpp
    ../model-compiler/analysis/ManagedChildCleanup.cpp)
target_include_directories(pipelang-sdk-tool PRIVATE ../support)
target_link_libraries(pipelang-sdk-tool PRIVATE pipelang_sdk_tools PipeLang::ModelRuntime)
option(PIPELANG_BUILD_NATIVE_OBJECT_PROOF "Include the PipeLang native object compiler" ON)
if(PIPELANG_BUILD_NATIVE_OBJECT_PROOF)
    add_executable(pipelang-objectc
        PackageTargetLock.cpp
        ../model-compiler/native-ir/PackageEffects.cpp
        ../model-compiler/native-ir/TargetCapabilities.cpp
        ../model-compiler/native-ir/ApplicationLink.cpp
        ../model-compiler/native-ir/NativeDependencySet.cpp
        ../model-compiler/native-ir/NativeLinkedSignatures.cpp
        ../model-compiler/native-ir/CInteropObject.cpp
        ../model-compiler/native-ir/CppOwner.cpp
        ../model-compiler/native-ir/CppJob.cpp
        ../model-compiler/native-ir/CppService.cpp
        ../model-compiler/native-ir/CppSession.cpp
        ../model-compiler/native-ir/CppSnapshot.cpp
        ../model-compiler/native-ir/CppFactory.cpp
        ../model-compiler/native-ir/CppScalarMethod.cpp
        ../model-compiler/native-ir/CppValueContext.cpp
        ../model-compiler/native-ir/CppCheckedFunction.cpp
        ../model-compiler/native-ir/CppStaticModelFunction.cpp
        ../model-compiler/native-ir/CppScope.cpp
        ../model-compiler/native-ir/ObjectMain.cpp
        ../model-compiler/native-ir/ScalarLowering.cpp
        ../model-compiler/native-ir/LlvmIrEmitter.cpp
        ../model-compiler/native-ir/IntegerInitializerRuns.cpp
        ../model-compiler/native-ir/Target.cpp)
    target_include_directories(pipelang-objectc PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../sdk/pipeview/model/native/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../sdk/pipeview/model/native/include")
    target_link_libraries(pipelang-objectc PRIVATE pipelang_sdk_tools)
    set_target_properties(pipelang-objectc PROPERTIES CXX_EXTENSIONS OFF)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-objectc PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # Keep the host lowering compiler within the bounded SDK build profile.
        # LLVM still applies the selected optimization profile to PipeLang code.
        get_filename_component(lowering_resource_profile
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../sdk/pipeview/model/compiler-profiles/gnu-conservative-gc.rsp" ABSOLUTE)
        # Collect GCC's temporary trees more often for this translation unit.
        # Keep the installed consumer profile and the optimizer level unchanged.
        set_property(SOURCE ../model-compiler/native-ir/ScalarLowering.cpp APPEND PROPERTY
            COMPILE_OPTIONS "$<$<CONFIG:Release>:-O2;@${lowering_resource_profile};--param=ggc-min-expand=3>")
        set_property(SOURCE ../model-compiler/native-ir/ScalarLowering.cpp APPEND PROPERTY
            OBJECT_DEPENDS "${lowering_resource_profile}")
    elseif(APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang" AND
           (CMAKE_OSX_ARCHITECTURES MATCHES "(^|;)arm64(;|$)" OR
            (NOT CMAKE_OSX_ARCHITECTURES AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm64")))
        # The macOS ARM64 build exceeds its containment budget even at -O1.
        # The selected LLVM profile still controls the generated PipeLang code.
        set_property(SOURCE ../model-compiler/native-ir/ScalarLowering.cpp APPEND PROPERTY
            COMPILE_OPTIONS "$<$<CONFIG:Release>:-O0>")
    endif()
endif()
foreach(target pipelang_tool_support pipelang_sdk_tools pipelang-sdk-tool)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endforeach()
option(PIPELANG_BUILD_SDK_TOOL_TESTS "Build native SDK admission/publication tests" OFF)
if(PIPELANG_BUILD_SDK_TOOL_TESTS)
    add_executable(pipelang-composition-sdk-tests ../../../tests/native-models/CompositionSdkTests.cpp)
    target_link_libraries(pipelang-composition-sdk-tests PRIVATE pipelang_sdk_tools)
    add_executable(pipelang-composition-planner-tests ../../../tests/native-models/CompositionPlannerTests.cpp)
    target_link_libraries(pipelang-composition-planner-tests PRIVATE pipelang_model_compiler)
    add_executable(pipelang-composition-lifecycle-tests ../../../tests/native-models/CompositionLifecycleTests.cpp)
    target_link_libraries(pipelang-composition-lifecycle-tests PRIVATE pipelang_model_compiler)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-composition-lifecycle-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_executable(pipelang-composition-factory-profile-tests ../../../tests/native-models/CompositionFactoryProfileTests.cpp)
    target_link_libraries(pipelang-composition-factory-profile-tests PRIVATE pipelang_model_compiler)
    add_executable(pipelang-di-scope-tests ../../../tests/native-di/ScopeStateTests.cpp)
    target_link_libraries(pipelang-di-scope-tests PRIVATE PipeLang::ModelRuntime)
    add_executable(pipelang-di-execution-tests ../../../tests/native-di/ExecutionOwnerTests.cpp)
    target_link_libraries(pipelang-di-execution-tests PRIVATE PipeLang::ModelRuntime)
    foreach(test IN ITEMS ResourceJournal AsyncScopeExecution TaskGroupRuntime OrdinaryExecutionAllocation)
        add_executable("pipelang-di-${test}-tests" "../../../tests/native-di/${test}Tests.cpp")
        target_link_libraries("pipelang-di-${test}-tests" PRIVATE PipeLang::ModelRuntime Threads::Threads)
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options("pipelang-di-${test}-tests" PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
    endforeach()
    add_executable(pipelang-object-root-set-tests ../../../tests/native-models/object_root_set_runtime.cpp)
    target_link_libraries(pipelang-object-root-set-tests PRIVATE PipeLang::ModelRuntime)
    target_compile_definitions(pipelang-object-root-set-tests PRIVATE PIPELANG_EXPECT_ROOT_FASTPATH=1)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-object-root-set-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    foreach(target pipelang-composition-factory-profile-tests pipelang-di-scope-tests pipelang-di-execution-tests)
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
    endforeach()
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-composition-sdk-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        target_compile_options(pipelang-composition-planner-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_executable(pipelang-resource-budget-tests ../../../tests/native-models/ResourceBudgetTests.cpp)
    target_link_libraries(pipelang-resource-budget-tests PRIVATE pipelang_sdk_tools Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-resource-budget-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_executable(pipelang-companion-tests ../../../tests/native-models/compiler_companion_tests.cpp)
    target_link_libraries(pipelang-companion-tests PRIVATE pipelang_sdk_tools)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-companion-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_executable(pipelang-repository-check ../../../tooling/native-check/main.cpp)
    target_link_libraries(pipelang-repository-check PRIVATE pipelang_tool_support pipelang_yaml)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-repository-check PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_executable(pipelang-package-tests ../../../tests/native-models/package_tests.cpp)
    target_link_libraries(pipelang-package-tests PRIVATE pipelang_sdk_tools)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-package-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_executable(pipelang-model-compat-tests ../../../tests/native-models/model_compat_tests.cpp)
    target_link_libraries(pipelang-model-compat-tests PRIVATE pipelang_tool_support)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-model-compat-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_executable(pipelang-sdk-tool-tests ../../../tests/native-models/sdk_tools_tests.cpp ../../../tests/native-models/ProjectTests.cpp ../../../tests/native-models/DocumentationTests.cpp ../../../tests/native-models/NativeNumericExportTests.cpp ../../../tests/native-models/NativeNumericRecordFixture.cpp
        ../../../tests/native-models/NativeNumericResultFixture.cpp ../../../tests/native-models/NativeNumericArrayFixture.cpp ../../../tests/native-models/NativeNumericFloatingFixture.cpp ../../../tests/native-models/NativeNumericEnvironmentFixture.cpp ../../../tests/native-models/NativeNumericCountedArrayFixture.cpp ../../../tests/native-models/NativeNumericIntegerFixture.cpp ../../../tests/native-models/NativeObservationFixture.cpp ../../../tests/native-models/NativeActiveNumericFixture.cpp ../../../tests/native-models/NativeExponentFixture.cpp ../../../tests/native-models/NativeByteTextFixture.cpp ../../../tests/native-models/NativeNumericHeaderFixture.cpp ../../../tests/native-models/CompiledProjectTests.cpp ../../../tests/native-models/CompiledOwnerFixture.cpp ../../../tests/native-models/CompiledImplementationUnitTests.cpp ../../../tests/native-models/ProjectModuleTests.cpp ../../../tests/native-models/ProjectFacetFixture.cpp)
    target_sources(pipelang-sdk-tool-tests PRIVATE
        ../../../tests/native-models/CoffImportTests.cpp
        ../../../tests/native-models/LinkedRuntimeFixture.cpp
        ../../../tests/native-models/CompilerProfileTests.cpp)
    target_link_libraries(pipelang-sdk-tool-tests PRIVATE pipelang_sdk_tools)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-sdk-tool-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endif()
if(PIPELANG_BUILD_SDK_TOOL_TESTS)
    add_executable(pipelang-extended-tests ../../../tests/native-models/extended_compiler_tests.cpp)
    target_link_libraries(pipelang-extended-tests PRIVATE pipelang_tool_support)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(pipelang-extended-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endif()

# Numeric manifest admission shares the language-owned static evaluation bound.
target_include_directories(pipelang_sdk_tools PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../sdk/pipeview/model/native/include")
if(PIPELANG_BUILD_SDK_TOOL_TESTS)
    target_sources(pipelang-sdk-tool-tests PRIVATE
        ../../../tests/native-models/NativeStructuredValueFixture.cpp
        ../../../tests/native-models/NativeFixedArrayFixture.cpp
        ../../../tests/native-models/NativeForLoopFixture.cpp)
endif()

if(PIPELANG_BUILD_SDK_TOOL_TESTS)
    add_executable(pipelang-context-source-profile-tests ../../../tests/native-models/ContextOwnerSourceProfileTests.cpp)
    target_link_libraries(pipelang-context-source-profile-tests PRIVATE pipelang_model_compiler)
    foreach(suite ContextOwnership ContextPublication)
        add_executable("pipelang-${suite}-tests" "../../../tests/native-models/${suite}Tests.cpp")
        target_link_libraries("pipelang-${suite}-tests" PRIVATE PipeLang::ModelRuntime Threads::Threads)
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options("pipelang-${suite}-tests" PRIVATE -Wall -Wextra -Wpedantic -Werror)
        endif()
    endforeach()
endif()
