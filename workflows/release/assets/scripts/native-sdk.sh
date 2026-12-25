#!/usr/bin/env sh
set -eu
platform_directory=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$platform_directory/../../../build/assets/scripts/platform.sh"
if [ -n "${PIPELANG_NATIVE_TOOL_PATH:-}" ]; then
    PATH=$PIPELANG_NATIVE_TOOL_PATH
    export PATH
fi
: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select a completed native toolchain build}"
: "${PIPELANG_NATIVE_PACKAGE_PROOF:?Select a fresh absolute packaging proof directory}"
: "${PIPELANG_NATIVE_RUNNER:?Select the independently qualified absolute C++ runner}"
: "${PIPELANG_NATIVE_RUNNER_SHA256:?Pin the independently qualified runner SHA256}"
runner=$PIPELANG_NATIVE_RUNNER
estate=${PIPELANG_DISK_SCRATCH:-$PIPELANG_NATIVE_PACKAGE_PROOF}
if [ -n "${PIPELANG_DISK_SCRATCH:-}" ]; then
    test "$estate/proof" = "$PIPELANG_NATIVE_PACKAGE_PROOF"
fi
test "$(sha256sum "$runner" | cut -d' ' -f1)" = "$PIPELANG_NATIVE_RUNNER_SHA256"
case "$PIPELANG_NATIVE_PACKAGE_PROOF/" in
    "$PWD/"*) echo 'Package proof must be outside sources' >&2; exit 1 ;;
    /*) ;;
    *) echo 'Package proof must be absolute' >&2; exit 1 ;;
esac
build=${PIPELANG_NATIVE_BUILD_DIRECTORY:-$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build}
if [ "${1:-}" != --inside ]; then
    mkdir "$PIPELANG_NATIVE_PACKAGE_PROOF"
    # The pinned M6 workflow has no SQLite input channel. Its same-run SDK
    # must pass the dependent ARM64 relocation job before staging (#350).
    if [ "${GITHUB_ACTIONS:-}" = true ] && [ "${RUNNER_ENVIRONMENT:-}" = self-hosted ] &&
        [ "${GITHUB_REPOSITORY:-}" = Dockpipe-Industries/pipelang ] && [ "$(uname -sm)" = 'Darwin arm64' ] &&
        [ -z "${PIPELANG_SQLITE_AMALGAMATION_ARCHIVE:-}" ]; then
        printf 'SQLite qualification requires the separate macos-arm64 / SQLite relocation job.\n' \
            > "$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.deferred"
    elif ! "$PIPELANG_CMAKE" "-DOUTPUT=$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.zip" \
            -P "$platform_directory/sqlite-input.cmake"; then
        printf 'SQLite input qualification failed.\n' > "$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.failed"
    fi
    if [ ! -f "$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.deferred" ]; then
        "$PIPELANG_CMAKE" "-DOUTPUT=$PIPELANG_NATIVE_PACKAGE_PROOF/zlib.tar.gz" \
            -P "$platform_directory/archive-input.cmake"
    fi
    if [ "${GITHUB_ACTIONS:-}" = true ]; then
        # The non-interactive M6 cannot authorize LLDB. Its exact bundle
        # must pass both debugger probes on the hosted ARM64 runner.
        if [ -f "$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.deferred" ]; then
            PIPELANG_TEST_DEBUGGER=0
        else
            PIPELANG_TEST_DEBUGGER=1
        fi
    fi
    run_native_job "$runner" "$PIPELANG_NATIVE_PACKAGE_PROOF/job" --estate "$estate" --timeout 3600 -- \
        /usr/bin/env PIPELANG_NATIVE_TOOLCHAIN_PROOF="$PIPELANG_NATIVE_TOOLCHAIN_PROOF" \
        PIPELANG_DISK_SCRATCH="${PIPELANG_DISK_SCRATCH:-}" \
        PIPELANG_TEST_DEBUGGER="${PIPELANG_TEST_DEBUGGER:-0}" \
        PIPELANG_NATIVE_PACKAGE_PROOF="$PIPELANG_NATIVE_PACKAGE_PROOF" PIPELANG_NATIVE_BUILD_DIRECTORY="$build" \
        PIPELANG_NATIVE_RUNNER="$runner" PIPELANG_NATIVE_RUNNER_SHA256="$PIPELANG_NATIVE_RUNNER_SHA256" \
        PIPELANG_NATIVE_TOOL_PATH="${PIPELANG_NATIVE_TOOL_PATH:-}" sh "$0" --inside
    exit
fi
if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
    : "${PIPELANG_MACOS_COORDINATOR:?Native workflow requires a macOS coordinator}"
else
    : "${CONTAINED_JOB_SLICE:?Packaging requires verified aggregate containment}"
fi
proof=$PIPELANG_NATIVE_PACKAGE_PROOF
DOCKPIPE_EVENT_LOG="$proof/operation-events.jsonl"
export DOCKPIPE_EVENT_LOG
sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
tool="$sdk/bin/pipelang-sdk-tool"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
expected=$(sha256sum "$manifest" | cut -d' ' -f1)
mkdir "$proof/units"
unit() {
    unit_name=$1
    shift
    prefix="$proof/units/$unit_name"
    if [ -n "${PIPELANG_DISK_SCRATCH:-}" ]; then
        set -- /usr/bin/env TMPDIR="$PIPELANG_DISK_SCRATCH/temp" XDG_CACHE_HOME="$PIPELANG_DISK_SCRATCH/cache" "$@"
    fi
    if [ "$PIPELANG_NATIVE_PLATFORM" = linux ]; then
        trace=execve
        if [ "$unit_name" = stage-cleanup ]; then
            # The staged bundle has moved. The first directory removal is the
            # empty scratch tree. Linux ARM64 implements removal with unlinkat.
            case "$(uname -m)" in
                x86_64) removal="rmdir" ;;
                aarch64) removal="unlinkat" ;;
                *) exit 1 ;;
            esac
            trace="execve,renameat2,$removal"
            set -- -e "inject=$removal:error=EIO:when=1" "$@"
        fi
        set -- /usr/bin/strace -f -e "trace=$trace" -s 4096 -o "$prefix.exec" "$@"
    fi
    if "$runner" unit --output "$prefix" --estate "$estate" --timeout 900 -- \
        "$@" > "$prefix.launcher.log" 2>&1; then
        echo "$unit_name: passed"
        return
    fi
    tail -c 6000 "$prefix.output" >&2
    tail -c 3000 "$prefix.launcher.log" >&2
    exit 1
}
unit archive "$tool" sdk-package --prefix "$sdk" --manifest "$manifest" --sha256 "$expected" --output "$proof/package"
unit independent-archive-reader "$PIPELANG_CMAKE" -E tar tf "$proof/package/pipelang-native-sdk.tar"
package_manifest="$proof/package/sdk-package.json"
package_hash=$(sha256sum "$package_manifest" | cut -d' ' -f1)
unit deny-publication "$build/sdk-tools/pipelang-package-tests" --deny-publication "$package_manifest" "$package_hash" "$proof/relocated-sdk"
unit extract "$tool" sdk-extract --manifest "$package_manifest" --sha256 "$package_hash" --output "$proof/relocated-sdk"
if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] &&
    [ -x "$sdk/share/pipelang-model/native-application/pipelang-objectc" ]; then
    llc=/usr/bin/llc
    if [ -n "${PIPELANG_NATIVE_TOOL_PATH:-}" ]; then
        llc=$(command -v llc)
    fi
    unit relocated-packages /bin/bash "$platform_directory/test-installed-packages.sh" \
        "$PWD" "$proof/relocated-sdk" "$proof/package-consumer" "$PIPELANG_CXX" "$expected" "$llc"

    # A post-commit cleanup error must leave a successful, verifiable publication.
    application="$proof/package-consumer/application"
    mkdir "$application/linked"
    cp "$application/relocated/sample" "$application/linked/program"
    unit stage-cleanup "$proof/relocated-sdk/share/pipelang-model/native-application/pipelang-packages" \
        stage "$application/project" application.json "$application/linked" "$application" published
    grep -Fq '(INJECTED)' "$proof/units/stage-cleanup.exec"
    grep -Fxq 'warning: application published but scratch cleanup failed' "$proof/units/stage-cleanup.output"
    cmp "$application/relocated/SHA256SUMS" "$application/published/SHA256SUMS"
    (cd "$application/published" && sha256sum --check --strict SHA256SUMS)
fi
if [ -x "$sdk/share/pipelang-model/native-application/pipelang-objectc" ]; then
    unit relocated-crypto "$PIPELANG_CMAKE" "-Dsdk=$proof/relocated-sdk" "-Dexpected=$expected" \
        "-Dcompiler=$PIPELANG_CXX" "-Dwork=$proof/crypto" "-Dllc=${llc:-}" \
        -P "$platform_directory/test-installed-crypto.cmake"
    unit relocated-application "$PIPELANG_CMAKE" "-Dsdk=$proof/relocated-sdk" "-Dwork=$proof/application" \
        "-Dcompiler=$PIPELANG_CXX" "-Dexpected=$expected" "-Dllc=${llc:-}" \
        -P "$platform_directory/test-portable-application.cmake"
    if [ "$PIPELANG_NATIVE_PLATFORM" = linux ]; then
        # Both consumers have completed. Keep their receipts and relocated
        # application, but release the private static link inputs before the
        # separate installed SDK suite builds its own test executables.
        rm -r -- "$proof/package-consumer/link"
    fi
fi
unit relocated-legacy-cli "$build/legacy-compiler/pipelang-legacy-compiler-tests" "$PWD" "$proof/legacy-cli" "$proof/relocated-sdk/bin/pipelang-native"
unit relocated-materializer "$build/legacy-compiler/pipelang-materialize-tests" "$proof/materializer" "$proof/relocated-sdk/bin/pipelang-native"
unit relocated-diagnostics "$build/legacy-compiler/pipelang-diagnostic-tests" "$proof/diagnostics" "$proof/relocated-sdk/bin/pipelang-native"
unit relocated-operations "$build/legacy-compiler/pipelang-operation-tests" "$proof/operations" "$proof/relocated-sdk/bin/pipelang-native"
unit relocated-scalars "$build/scalar-compiler/pipelang-scalar-tests" "$PWD" "$proof/relocated-sdk" "$proof/scalars"
unit relocated-scalar-build "$PIPELANG_CXX" -std=c++17 -Wall -Wextra -Werror -O2 "$proof/scalars/generated/runtime.cpp" -o "$proof/scalars/generated/test"
unit relocated-scalar-run "$proof/scalars/generated/test"
unit relocated-extended "$build/sdk-tools/pipelang-extended-tests" "$PWD" "$proof/relocated-sdk" "$proof/extended"
if [ -x "$proof/relocated-sdk/share/pipelang-model/native-application/pipelang-objectc" ]; then
    library_llc=/usr/bin/llc
    if [ -n "${PIPELANG_NATIVE_TOOL_PATH:-}" ] && [ "$PIPELANG_NATIVE_PLATFORM" = linux ]; then
        library_llc=$(command -v llc)
    fi
    unit installed-libraries "$PIPELANG_CMAKE" "-DSDK=$proof/relocated-sdk" "-DDIGEST=$expected" \
        "-DTEST_DEBUGGER=${PIPELANG_TEST_DEBUGGER:-0}" "-DLLC=$library_llc" "-DWORK=$proof/libraries" "-DCXX=$PIPELANG_CXX" -P "$platform_directory/installed-libraries.cmake"
    if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] && [ "${PIPELANG_TEST_DEBUGGER:-0}" = 1 ]; then
        # strace and LLDB cannot both own a tracee. Only the debugger runs
        # separately. Compilation remains under the normal exec audit.
        prefix="$proof/units/source-debugger"
        "$runner" unit --output "$prefix" --estate "$estate" --timeout 150 -- \
            "$PIPELANG_CMAKE" "-DWORK=$proof/libraries" -P "$platform_directory/installed-debugger.cmake" \
            > "$prefix.launcher.log" 2>&1 || {
                tail -c 6000 "$prefix.output" >&2
                exit 1
            }
        cat "$prefix.output"
    fi
fi
if [ -f "$proof/sqlite.failed" ]; then
    cat "$proof/sqlite.failed" >&2
    exit 1
fi
if [ -f "$proof/sqlite.zip" ]; then
    unit installed-sqlite "$PIPELANG_CMAKE" "-DSDK=$proof/relocated-sdk" "-DDIGEST=$expected" \
        "-DWORK=$proof" "-DCXX=$PIPELANG_CXX" -P "$platform_directory/installed-sqlite.cmake"
fi
# The SDK consumer retains multiple installed copies for its rejection
# cases. Run it after the library and SQLite probes release their builds
# so the two sets of disposable binaries never share the disk peak.
unit relocated-sdk-consumer "$build/sdk-tools/pipelang-sdk-tool-tests" "$PWD" "$proof/relocated-sdk" "$proof/consumer"
unit relocated-sdk-verify "$proof/relocated-sdk/bin/pipelang-sdk-tool" verify --prefix "$proof/relocated-sdk" \
    --manifest "$proof/relocated-sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$expected"
for trace in "$proof"/units/*.exec; do
    test -f "$trace" || continue
    audit_name=$(basename "$trace" .exec)
    "$runner" unit --output "$proof/units/$audit_name-exec-audit" --estate "$estate" --timeout 60 -- \
        "$tool" audit-exec --trace "$trace" --output "$trace.audit.json" > "$proof/units/$audit_name-exec-audit.launcher.log" 2>&1
done
