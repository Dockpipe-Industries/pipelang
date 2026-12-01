#!/bin/sh
set -eu

operation=${1:-}
case "$operation" in
    build|test:?*|package) ;;
    *) printf '%s\n' 'Usage: ci-m6.sh build|test:<shard>|package' >&2; exit 1 ;;
esac

job_directory=$(mktemp -d "${RUNNER_TEMP:?}/pipelang-m6.XXXXXXXX")
PIPELANG_NATIVE_TOOLCHAIN_PROOF="$job_directory/native"
PIPELANG_CI_SDK_ARCHIVE=${DOCKPIPE_M6_ARTIFACT_PATH:?}
export PIPELANG_NATIVE_TOOLCHAIN_PROOF PIPELANG_CI_SDK_ARCHIVE

sw_vers -productVersion
xcrun --find clang++
xcrun --sdk macosx --show-sdk-version
cmake --version
cmake -DOUTPUT_DIRECTORY="$job_directory/dockpipe" -P tooling/bootstrap-dockpipe.cmake
DOCKPIPE_BIN="$job_directory/dockpipe/dockpipe"
export DOCKPIPE_BIN

if [ "$operation" = build ]; then
    "$DOCKPIPE_BIN" --workflow-file workflows/build/config.yml
    "$DOCKPIPE_BIN" --workflow-file workflows/check/config.yml
    sh workflows/build/assets/scripts/ci-sdk-bundle.sh create
    exit 0
fi

PIPELANG_CI_SDK_SHA256=${DOCKPIPE_M6_ARTIFACT_SHA256:?} \
    sh workflows/build/assets/scripts/ci-sdk-bundle.sh restore

case "$operation" in
    test:*)
        PIPELANG_NATIVE_TEST_SHARD=${operation#test:} \
            "$DOCKPIPE_BIN" --workflow-file workflows/test/config.yml
        ;;
    package)
        containment="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build/containedexec"
        "$containment/pipelang-containment-probe" --suite "$containment/pipelang-contained" \
            "$PIPELANG_NATIVE_TOOLCHAIN_PROOF/installed-containment"
        "$DOCKPIPE_BIN" --workflow-file workflows/release/config.yml
        ;;
esac
