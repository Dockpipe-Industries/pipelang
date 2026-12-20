# shellcheck shell=sh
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
