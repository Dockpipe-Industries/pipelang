#!/usr/bin/env sh
set -eu
platform_directory=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$platform_directory/../../../build/assets/scripts/platform.sh"
script_directory=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PIPELANG_NATIVE_TOOLCHAIN_PROOF=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:-$(readlink -f bin/native-current)}
: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Run the build workflow first}"
build=${PIPELANG_NATIVE_BUILD_DIRECTORY:-$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build}
PIPELANG_NATIVE_RUNNER=${PIPELANG_NATIVE_RUNNER:-$build/containedexec/pipelang-contained}
PIPELANG_NATIVE_RUNNER_SHA256=${PIPELANG_NATIVE_RUNNER_SHA256:-$(sha256sum "$PIPELANG_NATIVE_RUNNER" | cut -d' ' -f1)}
if [ -z "${PIPELANG_NATIVE_PACKAGE_PROOF:-}" ]; then
    workspace=$(mktemp -d "${TMPDIR:-/tmp}/pipelang-native-package.XXXXXXXX")
    PIPELANG_NATIVE_PACKAGE_PROOF="$workspace/proof"
fi
export PIPELANG_NATIVE_TOOLCHAIN_PROOF PIPELANG_NATIVE_PACKAGE_PROOF PIPELANG_NATIVE_RUNNER PIPELANG_NATIVE_RUNNER_SHA256
sh "$script_directory/native-sdk.sh"
if [ -x "$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk/share/pipelang-model/native-application/pipelang-objectc" ]; then
    # Retain native consumer identities in the job log after scratch cleanup.
    tail -n 3 "$PIPELANG_NATIVE_PACKAGE_PROOF/units/relocated-crypto.output"
    tail -n 3 "$PIPELANG_NATIVE_PACKAGE_PROOF/units/relocated-application.output"
fi
if [ "${PIPELANG_ISOLATE_APPLICATION:-0}" = 1 ]; then
    # Only the relocated tree crosses this boundary. The SDK, source,
    # registry and caches are absent even if the program tries absolute paths.
    application="$PIPELANG_NATIVE_PACKAGE_PROOF/package-consumer/application/relocated"
    docker run --rm --network none --read-only --cap-drop ALL --pids-limit 64 \
        --cpus 1 --memory 256m --user "$(id -u):$(id -g)" --workdir /tmp \
        --mount "type=bind,source=$application,target=/opt/sample,readonly" \
        ubuntu:24.04@sha256:68ee22004a9109b44973313b02ff7b1de250f1de0f5ecb628d73f579aaff33ac \
        /opt/sample/sample --show > "$PIPELANG_NATIVE_PACKAGE_PROOF/isolated-output"
    cmp examples/native/application/data/core-tools.v1.json "$PIPELANG_NATIVE_PACKAGE_PROOF/isolated-output"
fi
if [ "${GITHUB_ACTIONS:-}" = true ]; then
    "$PIPELANG_CMAKE" "-DPROOF=$PIPELANG_NATIVE_PACKAGE_PROOF" -P "$script_directory/verify-installed-probes.cmake"
    cat "$PIPELANG_NATIVE_PACKAGE_PROOF/libraries/faults/verified.txt"
    cat "$PIPELANG_NATIVE_PACKAGE_PROOF/libraries/qualified.sha256"
    if [ ! -f "$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.deferred" ]; then
        test -s "$PIPELANG_NATIVE_PACKAGE_PROOF/libraries/debugger/verified.txt"
        cat "$PIPELANG_NATIVE_PACKAGE_PROOF/libraries/debugger/verified.txt"
        test -s "$PIPELANG_NATIVE_PACKAGE_PROOF/application/archives.sha256"
        cat "$PIPELANG_NATIVE_PACKAGE_PROOF/application/archives.sha256"
    fi
    if [ -f "$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.deferred" ]; then
        cat "$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.deferred"
        echo "LLDB verification requires the hosted macOS ARM64 SDK relocation job."
    else
        cat "$PIPELANG_NATIVE_PACKAGE_PROOF/sqlite.sha256"
    fi
fi
if [ -n "${PIPELANG_DISK_SCRATCH:-}" ]; then
    printf 'Private measurement package: %s/package\n' "$PIPELANG_NATIVE_PACKAGE_PROOF"
    exit 0
fi
mkdir -p bin
test ! -e bin/native-package || test -L bin/native-package
ln -sfn "$PIPELANG_NATIVE_PACKAGE_PROOF/package" bin/native-package
printf 'Native package: %s/package\n' "$PIPELANG_NATIVE_PACKAGE_PROOF"
