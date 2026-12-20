#!/usr/bin/env sh
set -eu
platform_directory=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$platform_directory/platform.sh"
if [ -n "${PIPELANG_NATIVE_TOOL_PATH:-}" ]; then
    PATH=$PIPELANG_NATIVE_TOOL_PATH
    export PATH
fi
: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select an absolute fresh native-toolchain proof directory}"
case "$PIPELANG_NATIVE_TOOLCHAIN_PROOF" in
    /*) ;;
    *) echo 'Native proof must be absolute' >&2; exit 1 ;;
esac
case "$PIPELANG_NATIVE_TOOLCHAIN_PROOF/" in
    "$PWD/"*) echo 'Native proof must be outside sources' >&2; exit 1 ;;
esac
estate=${PIPELANG_DISK_SCRATCH:-$PIPELANG_NATIVE_TOOLCHAIN_PROOF}
if [ -n "${PIPELANG_DISK_SCRATCH:-}" ]; then
    test "$estate/proof" = "$PIPELANG_NATIVE_TOOLCHAIN_PROOF"
fi
native_objects=${PIPELANG_BUILD_NATIVE_OBJECT_PROOF:-ON}
case "$native_objects" in
    ON|OFF) ;;
    *) echo 'PIPELANG_BUILD_NATIVE_OBJECT_PROOF must be ON or OFF' >&2; exit 1 ;;
esac
native_shared_runtime=${PIPELANG_BUILD_LINUX_SHARED_RUNTIME:-OFF}
case "$native_shared_runtime" in
    ON|OFF) ;;
    *) echo 'PIPELANG_BUILD_LINUX_SHARED_RUNTIME must be ON or OFF' >&2; exit 1 ;;
esac
build=${PIPELANG_NATIVE_BUILD_DIRECTORY:-$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build}
runner=${PIPELANG_NATIVE_RUNNER:-}
if [ -z "$runner" ]; then
    script_directory=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
    if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
        . "$script_directory/bootstrap-macos.sh"
    elif [ -n "${PIPELANG_NATIVE_BOOTSTRAP_ARCHIVE:-}" ]; then
        . "$script_directory/bootstrap-native.sh"
    else
        . "$script_directory/bootstrap-source.sh"
    fi
fi
: "${PIPELANG_NATIVE_RUNNER_SHA256:?Pin the independently qualified native runner SHA256}"
actual_hash=$(sha256sum "$runner" | cut -d' ' -f1)
test "$actual_hash" = "$PIPELANG_NATIVE_RUNNER_SHA256"
if [ "${1:-}" != --inside ]; then
    mkdir "$PIPELANG_NATIVE_TOOLCHAIN_PROOF"
    run_native_job "$runner" "$PIPELANG_NATIVE_TOOLCHAIN_PROOF/job" \
            --estate "$estate" --timeout 3600 -- \
            /usr/bin/env PIPELANG_NATIVE_TOOLCHAIN_PROOF="$PIPELANG_NATIVE_TOOLCHAIN_PROOF" \
            PIPELANG_PACKAGE_SOURCE_DIRECTORY="${PIPELANG_PACKAGE_SOURCE_DIRECTORY:-}" \
            PIPELANG_PACKAGE_ARCHIVE="${PIPELANG_PACKAGE_ARCHIVE:-}" \
            PIPELANG_DISK_SCRATCH="${PIPELANG_DISK_SCRATCH:-}" \
            PIPELANG_NATIVE_BUILD_DIRECTORY="$build" PIPELANG_NATIVE_RUNNER="$runner" \
            PIPELANG_BUILD_NATIVE_OBJECT_PROOF="$native_objects" PIPELANG_BUILD_LINUX_SHARED_RUNTIME="$native_shared_runtime" \
            PIPELANG_NATIVE_TOOL_PATH="${PIPELANG_NATIVE_TOOL_PATH:-}" PIPELANG_NATIVE_TRACE_EXEC="${PIPELANG_NATIVE_TRACE_EXEC:-0}" \
            PIPELANG_NATIVE_RUNNER_SHA256="$PIPELANG_NATIVE_RUNNER_SHA256" sh "$0" --inside
    exit
fi
if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
    : "${PIPELANG_MACOS_COORDINATOR:?Native workflow requires a macOS coordinator}"
else
    : "${CONTAINED_JOB_SLICE:?Build requires verified aggregate containment}"
fi
proof=$PIPELANG_NATIVE_TOOLCHAIN_PROOF
DOCKPIPE_EVENT_LOG="$proof/operation-events.jsonl"
export DOCKPIPE_EVENT_LOG
mkdir "$proof/units"
unit() {
    unit_with_deadline 900 "$@"
}
unit_with_deadline() {
    deadline=$1
    shift
    name=$1
    shift
    prefix="$proof/units/$name"
    if [ -n "${PIPELANG_DISK_SCRATCH:-}" ]; then
        set -- /usr/bin/env TMPDIR="$PIPELANG_DISK_SCRATCH/temp" XDG_CACHE_HOME="$PIPELANG_DISK_SCRATCH/cache" "$@"
    fi
    if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] && [ "${PIPELANG_NATIVE_TRACE_EXEC:-0}" = 1 ]; then
        set -- /bin/sh "$platform_directory/trace-executions.sh" "$prefix.exec" "$@"
    fi
    if "$runner" unit --output "$prefix" --estate "$estate" --timeout "$deadline" -- "$@" > "$prefix.launcher.log" 2>&1; then
        echo "$name: passed"
        return
    fi
    report_native_test_timeout "$deadline" "$name" "$prefix"
    tail -c 6000 "$prefix.output" >&2
    tail -c 3000 "$prefix.launcher.log" >&2
    exit 1
}
set -- -S sdk/pipeview/model -B "$build" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" \
    -DPIPELANG_BUILD_SDK_TOOL_TESTS=ON -DPIPELANG_BUILD_CLASS_INHERITANCE_TESTS=ON \
    "-DPIPELANG_BUILD_NATIVE_OBJECT_PROOF=$native_objects" \
    "-DPIPELANG_BUILD_LINUX_SHARED_RUNTIME=$native_shared_runtime"
unit configure "$PIPELANG_CMAKE" "$@"
# Stage the expensive targets so cold hosted builds fit the same per-unit deadline.
unit build-model-compiler "$PIPELANG_CMAKE" --build "$build" --parallel 1 --target pipelang_model_compiler
unit build-sdk-tool-tests "$PIPELANG_CMAKE" --build "$build" --parallel 1 --target pipelang-sdk-tool-tests
unit build-legacy-and-json "$PIPELANG_CMAKE" --build "$build" --parallel 1 \
    --target pipelang_legacy_compiler pipelang_json_reader
unit build-sdk-clients "$PIPELANG_CMAKE" --build "$build" --parallel 1 \
    --target pipelang-sdk-tool pipelang-package-tests pipelang-composition-sdk-tests
if [ "$native_objects" = ON ]; then
    unit build-application-runtime "$PIPELANG_CMAKE" --build "$build" --parallel 1 \
        --target pipelang_native_app_runtime
fi
unit build "$PIPELANG_CMAKE" --build "$build" --parallel 1
set -- "$PIPELANG_CMAKE" --install "$build" --prefix "$proof/sdk"
if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] && [ "$(uname -m)" = x86_64 ]; then
    # The install unit starts with a clean environment, independent of the coordinator.
    set -- /usr/bin/env PIPELANG_PACKAGE_SOURCE_DIRECTORY="${PIPELANG_PACKAGE_SOURCE_DIRECTORY:-}" \
        PIPELANG_PACKAGE_ARCHIVE="${PIPELANG_PACKAGE_ARCHIVE:-}" PATH="$PATH" "$@"
fi
unit install "$@"
if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] && [ "$(uname -m)" = x86_64 ]; then
    stream_manifest="$proof/sdk/share/pipelang-model/sdk-manifest.json"
    stream_digest=$(sha256sum "$stream_manifest" | cut -d' ' -f1)
    unit byte-stream-sdk-verify "$proof/sdk/bin/pipelang-sdk-tool" verify --prefix "$proof/sdk" \
        --manifest "$stream_manifest" --sha256 "$stream_digest"
    mkdir "$proof/byte-stream-source"
    cp tests/installed-byte-stream/* "$proof/byte-stream-source/"
    unit byte-stream-configure "$PIPELANG_CMAKE" -S "$proof/byte-stream-source" -B "$proof/byte-stream-build" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DPIPELANG_STREAM_TEST_SDK="$proof/sdk"
    unit byte-stream-build "$PIPELANG_CMAKE" --build "$proof/byte-stream-build" --parallel 1
    linux_x64_test_unit 10 byte-stream-run "$proof/byte-stream-build/installed-byte-stream" "$proof/byte-stream-fixture"
fi
if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] && [ -f "$PIPELANG_NATIVE_TOOLCHAIN_PROOF-bootstrap/build.exec" ]; then
    unit bootstrap-exec-audit "$proof/sdk/bin/pipelang-sdk-tool" audit-exec --trace "$PIPELANG_NATIVE_TOOLCHAIN_PROOF-bootstrap/build.exec" --output "$proof/bootstrap.exec.audit.json"
fi
unit inventory "$proof/sdk/bin/pipelang-sdk-tool" inventory --source-root "$PWD" --output "$proof/inventory.json"
unit sdk-tests "$build/sdk-tools/pipelang-sdk-tool-tests" "$PWD" "$proof/sdk" "$proof/sdk-tests"
unit resource-budget-tests "$build/sdk-tools/pipelang-resource-budget-tests" "$proof/resource-budget-tests"
unit resource-budget-sdk-tests "$build/sdk-tools/pipelang-resource-budget-tests" --sdk "$proof/sdk" "$proof/resource-budget-sdk-tests"
linux_x64_test_unit 2 composition-planner-tests "$build/sdk-tools/pipelang-composition-planner-tests"
linux_x64_test_unit 2 composition-lifecycle-tests "$build/sdk-tools/pipelang-composition-lifecycle-tests"
unit composition-sdk-tests "$build/sdk-tools/pipelang-composition-sdk-tests" "$proof/sdk" "$proof/composition-sdk-tests"
linux_x64_test_unit 2 composition-factory-profile-tests "$build/sdk-tools/pipelang-composition-factory-profile-tests"
linux_x64_test_unit 2 di-scope-tests "$build/sdk-tools/pipelang-di-scope-tests"
linux_x64_test_unit 2 di-execution-tests "$build/sdk-tools/pipelang-di-execution-tests"
for lifecycle_test in ResourceJournal AsyncScopeExecution TaskGroupRuntime OrdinaryExecutionAllocation; do
    linux_x64_test_unit 2 "di-$lifecycle_test-tests" "$build/sdk-tools/pipelang-di-$lifecycle_test-tests"
done
linux_x64_test_unit 2 object-root-set-tests "$build/sdk-tools/pipelang-object-root-set-tests"
unit package-tests "$build/sdk-tools/pipelang-package-tests" "$proof/package-tests"
unit legacy-compiler-tests "$build/legacy-compiler/pipelang-legacy-compiler-tests" "$PWD" "$proof/legacy-compiler-tests" "$proof/sdk/bin/pipelang-native"
unit materialize-tests "$build/legacy-compiler/pipelang-materialize-tests" "$proof/materialize-tests" "$proof/sdk/bin/pipelang-native"
unit diagnostic-tests "$build/legacy-compiler/pipelang-diagnostic-tests" "$proof/diagnostic-tests" "$proof/sdk/bin/pipelang-native"
unit operation-tests "$build/legacy-compiler/pipelang-operation-tests" "$proof/operation-tests" "$proof/sdk/bin/pipelang-native"
unit companion-tests "$build/sdk-tools/pipelang-companion-tests" "$PWD" "$proof/sdk" "$proof/companion-tests"
unit companion-generated-build "$PIPELANG_CXX" -std=c++17 -Wall -Wextra -Werror -O2 \
    -I"$proof/companion-tests" "$proof/companion-tests/emitted_probe.cpp" -o "$proof/companion-tests/emitted-probe"
linux_x64_test_unit 2 companion-generated-run "$proof/companion-tests/emitted-probe"
unit scalar-tests "$build/scalar-compiler/pipelang-scalar-tests" "$PWD" "$proof/sdk" "$proof/scalar-tests"
unit scalar-generated-build "$PIPELANG_CXX" -std=c++17 -Wall -Wextra -Werror -O2 \
    "$proof/scalar-tests/generated/runtime.cpp" -o "$proof/scalar-tests/generated/runtime-test"
linux_x64_test_unit 2 scalar-generated-run "$proof/scalar-tests/generated/runtime-test"
if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] && [ "${PIPELANG_NATIVE_TRACE_EXEC:-0}" = 1 ]; then
    PIPELANG_NATIVE_TRACE_EXEC=0
    for trace in "$proof"/units/*.exec; do
        name=$(basename "$trace" .exec)
        unit "$name-exec-audit" "$proof/sdk/bin/pipelang-sdk-tool" audit-exec --trace "$trace" --output "$trace.audit.json"
    done
fi
