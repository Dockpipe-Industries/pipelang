# shellcheck shell=sh
compiler_platform="$PIPELANG_NATIVE_PLATFORM/$(uname -m)"
compile_compiler_fixture() {
    compiler_sanitizer_deadline=3
    case "$compiler_platform/$1" in
        linux/aarch64/class-inheritance) compiler_sanitizer_deadline=25 ;;
        linux/aarch64/execution_segments_di_*) compiler_sanitizer_deadline=6 ;;
        linux/x86_64/class-inheritance|macos/x86_64/class-inheritance) compiler_sanitizer_deadline=5 ;;
        linux/x86_64/*|linux/aarch64/*|macos/x86_64/*|macos/arm64/*) ;;
        *) compile_fixture "$@"; return ;;
    esac
    compile_fixture_with_deadlines 2 "$compiler_sanitizer_deadline" "$@"
}
compile_fixture_with_linux_x64_or_macos_arm64_deadlines() {
    case "$compiler_platform" in
        linux/x86_64|macos/arm64) compile_compiler_fixture "$@" ;;
        *) compile_fixture "$@" ;;
    esac
}
compiler_test_unit() {
    case "$compiler_platform" in
        linux/x86_64|linux/aarch64|macos/x86_64|macos/arm64) unit_with_deadline "$@" ;;
        *)
            shift
            unit "$@"
            ;;
    esac
}
class_oracle="$build/model-compiler/pipelang-class-inheritance-compiler-tests"
unit class-inheritance-generate "$class_oracle" "$PWD" "$proof/class-inheritance"
for fixture in ClassInheritance ClassModules; do
    unit "$fixture-transport" "$class_oracle" --transport "$sdk/bin/pipelang-modelc" "$proof/class-inheritance/$fixture.request.json" "$proof/class-inheritance/$fixture.actual.json"
    unit "$fixture-verify" "$class_oracle" --verify "$proof/class-inheritance/$fixture.expected.json" "$proof/class-inheritance/$fixture.actual.json"
done
compile_compiler_fixture class-inheritance tests/native-models/class_inheritance_runtime.cpp "$proof/class-inheritance"
compiler_intelligence_deadline=3
if [ "$compiler_platform" = linux/x86_64 ]; then
    compiler_intelligence_deadline=2
fi
compiler_test_unit "$compiler_intelligence_deadline" compiler-intelligence "$build/model-compiler/pipelang-compiler-intelligence-tests"
compiler_test_unit 2 source-formatting "$build/model-compiler/pipelang-source-formatting-tests"

unit generic-member-generate "$build/model-compiler/pipelang-generic-member-compiler-tests" "$PWD" "$proof/generic-member"
compile_compiler_fixture generic_member_calls tests/native-models/generic_member_calls_runtime.cpp "$proof/generic-member"
compile_compiler_fixture static_methods_objects tests/native-models/static_methods_source.cpp "$proof/generic-member/static-objects"
compile_compiler_fixture static_methods_project tests/native-models/static_methods_source.cpp "$proof/generic-member/static-project" \
    -DPIPELANG_STATIC_PROJECT=1
set -- "$proof/generic-member/static-compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Static methods compiled fixture has no implementation units' >&2
    exit 1
fi
compile_compiler_fixture static_methods_compiled tests/native-models/static_methods_source.cpp "$proof/generic-member/static-compiled" \
    -DPIPELANG_STATIC_PROJECT=1 "$@"
unit var-inference-generate "$build/model-compiler/pipelang-var-inference-compiler-tests" "$PWD" "$proof/var-inference"
compile_compiler_fixture var_inference_objects tests/native-models/var_inference_source.cpp "$proof/var-inference/objects"
compile_compiler_fixture var_inference_project tests/native-models/var_inference_source.cpp "$proof/var-inference/project" \
    -DPIPELANG_VAR_PROJECT=1
set -- "$proof/var-inference/compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Var inference compiled fixture has no implementation units' >&2
    exit 1
fi
compile_compiler_fixture var_inference_compiled tests/native-models/var_inference_source.cpp "$proof/var-inference/compiled" \
    -DPIPELANG_VAR_PROJECT=1 "$@"
unit bounded-calls-generate "$build/model-compiler/pipelang-bounded-calls-compiler-tests" "$PWD" "$proof/bounded-calls"
compile_compiler_fixture bounded_calls_objects tests/native-models/bounded_calls_source.cpp "$proof/bounded-calls/objects"
compile_compiler_fixture bounded_calls_project tests/native-models/bounded_calls_source.cpp "$proof/bounded-calls/project" \
    -DPIPELANG_BOUNDED_PROJECT=1
# The oracle requires a fresh output directory and emits every declared implementation unit.
# Keep each path a separate argument, including when the proof directory contains spaces.
set -- "$proof/bounded-calls/compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Bounded calls compiled fixture has no implementation units' >&2
    exit 1
fi
compile_compiler_fixture bounded_calls_compiled tests/native-models/bounded_calls_source.cpp "$proof/bounded-calls/compiled" \
    -DPIPELANG_BOUNDED_PROJECT=1 "$@"
unit member-bindings-generate "$build/model-compiler/pipelang-member-bindings-compiler-tests" "$PWD" "$proof/member-bindings"
compile_compiler_fixture member_bindings_objects tests/native-models/member_bindings_source.cpp "$proof/member-bindings/objects"
compile_compiler_fixture member_bindings_project tests/native-models/member_bindings_source.cpp "$proof/member-bindings/project" \
    -DPIPELANG_BINDING_PROJECT=1
# Link every implementation emitted into the fresh compiler-oracle output.
set -- "$proof/member-bindings/compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Member bindings compiled fixture has no implementation units' >&2
    exit 1
fi
compile_compiler_fixture member_bindings_compiled tests/native-models/member_bindings_source.cpp "$proof/member-bindings/compiled" \
    -DPIPELANG_BINDING_PROJECT=1 "$@"
unit async-finally-generate "$build/model-compiler/pipelang-async-finally-compiler-tests" "$PWD" "$proof/async-finally"
compile_compiler_fixture async_finally_source tests/native-models/async_finally_source.cpp "$proof/async-finally/objects"
compile_compiler_fixture async_finally_project tests/native-models/async_finally_source.cpp "$proof/async-finally/project" \
    -DPIPELANG_ASYNC_FINALLY_PROJECT=1
set -- "$proof/async-finally/compiled"/Implementation_*.cpp
if [ ! -f "$1" ]; then
    echo 'Async finally compiled fixture has no implementation units' >&2
    exit 1
fi
compile_compiler_fixture async_finally_compiled tests/native-models/async_finally_source.cpp "$proof/async-finally/compiled" \
    -DPIPELANG_ASYNC_FINALLY_PROJECT=1 "$@"
compile_compiler_fixture async_finally_probe tests/native-models/async_finally_probe.cpp "$proof/async-finally/probe"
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
unit async-finally-scaling-compiler "$build/model-compiler/pipelang-async-finally-scaling-compiler-tests" "$PWD" "$proof/async-finally-scaling"
case "$compiler_platform" in
    linux/x86_64|macos/arm64) async_finally_storage_deadline=2 ;;
    *) async_finally_storage_deadline=900 ;;
esac
unit_with_deadline "$async_finally_storage_deadline" async-finally-storage "$build/model-compiler/pipelang-async-finally-storage-tests"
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
