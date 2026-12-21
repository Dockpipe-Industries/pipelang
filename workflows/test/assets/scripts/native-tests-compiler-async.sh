# shellcheck shell=sh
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

unit async-finally-scaling-compiler "$build/model-compiler/pipelang-async-finally-scaling-compiler-tests" "$PWD" "$proof/async-finally-scaling"
case "$compiler_platform" in
    linux/x86_64|macos/arm64) async_finally_storage_deadline=2 ;;
    *) async_finally_storage_deadline=900 ;;
esac
unit_with_deadline "$async_finally_storage_deadline" async-finally-storage "$build/model-compiler/pipelang-async-finally-storage-tests"
