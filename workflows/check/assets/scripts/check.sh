#!/usr/bin/env sh
set -eu
platform_directory=$(CDPATH="" cd -- "$(dirname -- "$0")" && pwd)
. "$platform_directory/../../../build/assets/scripts/platform.sh"
script_directory=$(CDPATH="" cd -- "$(dirname -- "$0")" && pwd)
PIPELANG_NATIVE_TOOLCHAIN_PROOF=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:-$(readlink -f bin/native-current)}
build=${PIPELANG_NATIVE_BUILD_DIRECTORY:-$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build}
PIPELANG_NATIVE_RUNNER=${PIPELANG_NATIVE_RUNNER:-$build/containedexec/pipelang-contained}
PIPELANG_NATIVE_RUNNER_SHA256=${PIPELANG_NATIVE_RUNNER_SHA256:-$(sha256sum "$PIPELANG_NATIVE_RUNNER" | cut -d' ' -f1)}
if [ -z "${PIPELANG_NATIVE_CHECK_PROOF:-}" ]; then
    workspace=$(mktemp -d "${TMPDIR:-/tmp}/pipelang-native-check.XXXXXXXX")
    PIPELANG_NATIVE_CHECK_PROOF="$workspace/proof"
fi
export PIPELANG_NATIVE_TOOLCHAIN_PROOF PIPELANG_NATIVE_RUNNER PIPELANG_NATIVE_RUNNER_SHA256 PIPELANG_NATIVE_CHECK_PROOF
if [ -n "${PIPELANG_NATIVE_TOOL_PATH:-}" ]; then
    PATH=$PIPELANG_NATIVE_TOOL_PATH
    export PATH
fi
: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the native build containing the C++ repository checker}"
: "${PIPELANG_NATIVE_CHECK_PROOF:?Select a fresh absolute repository-check proof}"
: "${PIPELANG_NATIVE_RUNNER:?Select the qualified native runner}"
: "${PIPELANG_NATIVE_RUNNER_SHA256:?Pin the qualified native runner SHA256}"
test "$(sha256sum "$PIPELANG_NATIVE_RUNNER" | cut -d' ' -f1)" = "$PIPELANG_NATIVE_RUNNER_SHA256"
build=${PIPELANG_NATIVE_BUILD_DIRECTORY:-$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build}
proof=$PIPELANG_NATIVE_CHECK_PROOF
case "$proof/" in
    "$PWD/"*) echo 'Check proof must be outside sources' >&2; exit 1 ;;
    /*) ;;
    *) echo 'Check proof must be absolute' >&2; exit 1 ;;
esac
if [ "${1:-}" != --inside ]; then
    mkdir "$proof"
    run_native_job "$PIPELANG_NATIVE_RUNNER" "$proof/job" --estate "$proof" --timeout 900 -- \
        /usr/bin/env PIPELANG_CHECK_NATIVE_TOOLCHAIN=1 PIPELANG_NATIVE_TOOLCHAIN_PROOF="$PIPELANG_NATIVE_TOOLCHAIN_PROOF" \
        PIPELANG_NATIVE_BUILD_DIRECTORY="$build" PIPELANG_NATIVE_CHECK_PROOF="$proof" \
        PIPELANG_NATIVE_RUNNER="$PIPELANG_NATIVE_RUNNER" PIPELANG_NATIVE_RUNNER_SHA256="$PIPELANG_NATIVE_RUNNER_SHA256" \
        PIPELANG_NATIVE_TOOL_PATH="${PIPELANG_NATIVE_TOOL_PATH:-}" DOCKPIPE_BIN="$DOCKPIPE_BIN" sh "$0" --inside
    exit
fi
if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
    : "${PIPELANG_MACOS_COORDINATOR:?Native workflow requires a macOS coordinator}"
else
    : "${CONTAINED_JOB_SLICE:?Repository checks require verified aggregate containment}"
fi
run_check_unit() {
    unit_name=$1
    deadline=$2
    shift 2
    prefix="$proof/$unit_name"
    "$PIPELANG_NATIVE_RUNNER" unit --output "$prefix" --estate "$proof" --timeout "$deadline" -- \
        "$@" > "$prefix.launcher.log" 2>&1 || {
        check_result=$?
        if [ -f "$prefix.output" ]; then
            tail -c 6000 "$prefix.output" >&2 || true
        fi
        tail -c 3000 "$prefix.launcher.log" >&2 || true
        exit "$check_result"
    }
}

set -- "$build/sdk-tools/pipelang-repository-check" --source-root "$PWD" --dockpipe "$DOCKPIPE_BIN" \
    --output "$proof/contracts"
if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
    run_check_unit check 600 "$@"
    exit 0
fi
run_check_unit check 600 \
    /bin/sh "$script_directory/../../../build/assets/scripts/trace-executions.sh" "$proof/check.exec" "$@"
run_check_unit exec-audit 60 \
    "$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk/bin/pipelang-sdk-tool" audit-exec \
    --trace "$proof/check.exec" --output "$proof/check.exec.audit.json"
