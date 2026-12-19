cmake_minimum_required(VERSION 3.21.1)
project(ByteGraphContracts LANGUAGES CXX)
include(CTest)
find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED
    PATHS "${PIPELANG_BYTE_GRAPH_SDK}" NO_DEFAULT_PATH)
if(NOT EXISTS "${PIPELANG_BYTE_GRAPH_SOURCE}/sdk/pipeview/model/native/src/NativeBytes.cpp")
    message(FATAL_ERROR "Select the exact SDK source tree for internal arena contracts")
endif()
option(PIPELANG_BYTE_GRAPH_INTERNAL_HEADERS "Use owning source headers before installation" OFF)
add_executable(byte-graph-budget-tests BudgetTests.cpp
    "${PIPELANG_BYTE_GRAPH_SOURCE}/sdk/pipeview/model/native/src/NativeBytes.cpp")
target_include_directories(byte-graph-budget-tests PRIVATE
    "${PIPELANG_BYTE_GRAPH_SOURCE}/sdk/pipeview/model/native/src")
if(PIPELANG_BYTE_GRAPH_INTERNAL_HEADERS)
    target_include_directories(byte-graph-budget-tests BEFORE PRIVATE
        "${PIPELANG_BYTE_GRAPH_SOURCE}/sdk/pipeview/model/native/include")
endif()
target_link_libraries(byte-graph-budget-tests PRIVATE PipeLang::ModelRuntime)
target_compile_options(byte-graph-budget-tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
add_test(NAME byte-graph-budget COMMAND byte-graph-budget-tests)
set_tests_properties(byte-graph-budget PROPERTIES TIMEOUT 30)
