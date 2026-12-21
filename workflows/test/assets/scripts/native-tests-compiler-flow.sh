# shellcheck shell=sh
unit execution-segments-generate "$build/model-compiler/pipelang-execution-segments-compiler-tests" "$PWD" "$proof/execution-segments"
compile_compiler_fixture execution_segments_objects tests/native-models/execution_segments_source.cpp "$proof/execution-segments/objects"
compile_compiler_fixture execution_segments_project tests/native-models/execution_segments_source.cpp "$proof/execution-segments/project" \
    -DPIPELANG_SEGMENTS_PROJECT=1
set -- "$proof/execution-segments/compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Execution segments compiled fixture has no implementation units' >&2
    exit 1
fi
compile_compiler_fixture execution_segments_compiled tests/native-models/execution_segments_source.cpp "$proof/execution-segments/compiled" \
    -DPIPELANG_SEGMENTS_PROJECT=1 "$@"
compile_compiler_fixture execution_segments_di_project tests/native-models/execution_segments_di.cpp "$proof/execution-segments/di_project" \
    -DPIPELANG_SEGMENTS_PROJECT=1
set -- "$proof/execution-segments/di_compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Execution segments DI compiled fixture has no implementation units' >&2
    exit 1
fi
compile_compiler_fixture execution_segments_di_compiled tests/native-models/execution_segments_di.cpp "$proof/execution-segments/di_compiled" \
    -DPIPELANG_SEGMENTS_PROJECT=1 "$@"
unit independent-tokens-generate "$build/model-compiler/pipelang-independent-tokens-compiler-tests" "$PWD" "$proof/independent-tokens"
compile_compiler_fixture independent_tokens_source tests/native-models/independent_tokens_source.cpp "$proof/independent-tokens/objects"
compile_compiler_fixture independent_tokens_project tests/native-models/independent_tokens_source.cpp "$proof/independent-tokens/project" \
    -DPIPELANG_TOKENS_PROJECT=1
set -- "$proof/independent-tokens/compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Independent tokens compiled fixture has no implementation units' >&2
    exit 1
fi
compile_compiler_fixture independent_tokens_compiled tests/native-models/independent_tokens_source.cpp "$proof/independent-tokens/compiled" \
    -DPIPELANG_TOKENS_PROJECT=1 "$@"
compile_compiler_fixture independent_tokens_di_project tests/native-models/independent_tokens_di.cpp "$proof/independent-tokens/di_project" \
    -DPIPELANG_TOKENS_PROJECT=1
set -- "$proof/independent-tokens/di_compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Independent tokens DI compiled fixture has no implementation units' >&2
    exit 1
fi
compile_fixture_with_linux_x64_or_macos_arm64_deadlines independent_tokens_di_compiled tests/native-models/independent_tokens_di.cpp "$proof/independent-tokens/di_compiled" \
    -DPIPELANG_TOKENS_PROJECT=1 "$@"
empty_interfaces="$proof/empty-source-interfaces"
empty_source=tests/native-models/empty-source-interfaces/empty_source_interface_source.cpp
empty_types=tests/native-models/empty-source-interfaces/empty_source_interface_types.cpp
unit empty-source-interface-generate "$build/model-compiler/pipelang-empty-source-interface-compiler-tests" "$PWD" "$empty_interfaces"
compile_fixture_with_linux_x64_or_macos_arm64_deadlines empty_interfaces_objects "$empty_source" "$empty_interfaces/objects"
compile_fixture_with_linux_x64_or_macos_arm64_deadlines empty_interfaces_project "$empty_source" "$empty_interfaces/project"
compile_fixture_with_linux_x64_or_macos_arm64_deadlines empty_interfaces_project_types "$empty_types" "$empty_interfaces/project"
set -- "$empty_interfaces/compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Empty source interface compiled fixture has no implementation units' >&2
    exit 1
fi
compile_fixture_with_linux_x64_or_macos_arm64_deadlines empty_interfaces_compiled "$empty_source" "$empty_interfaces/compiled" "$@"
compile_fixture_with_linux_x64_or_macos_arm64_deadlines empty_interfaces_compiled_types "$empty_types" "$empty_interfaces/compiled"
unit loop-flow-generate "$build/model-compiler/pipelang-loop-flow-compiler-tests" "$PWD" "$proof/loop-flow"
compile_fixture_with_linux_x64_or_macos_arm64_deadlines loop_flow_objects tests/native-models/loop_flow_source.cpp "$proof/loop-flow/objects"
compile_fixture_with_linux_x64_or_macos_arm64_deadlines loop_flow_project tests/native-models/loop_flow_source.cpp "$proof/loop-flow/project" \
    -DPIPELANG_LOOP_FLOW_PROJECT=1
set -- "$proof/loop-flow/compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Loop flow compiled fixture has no implementation units' >&2
    exit 1
fi
compile_fixture_with_linux_x64_or_macos_arm64_deadlines loop_flow_compiled tests/native-models/loop_flow_source.cpp "$proof/loop-flow/compiled" \
    -DPIPELANG_LOOP_FLOW_PROJECT=1 "$@"
