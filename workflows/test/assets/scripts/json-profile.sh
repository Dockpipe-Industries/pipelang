#!/usr/bin/env sh
set -eu

script_directory=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
. "$script_directory/../../../build/assets/scripts/platform.sh"
test "$PIPELANG_NATIVE_PLATFORM" = linux
: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the verified SDK proof}"
: "${PIPELANG_JSON_TEST_PROOF:?Select the successful normal JSON proof}"
: "${PIPELANG_JSON_BASELINE_SOURCE:?Select the baseline source directory}"
: "${PIPELANG_JSON_PROFILE_PROOF:?Select a fresh absolute profile proof path}"

proof=$PIPELANG_JSON_PROFILE_PROOF
sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
runner="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build/containedexec/pipelang-contained"
if [ "${1:-}" != --inside ]; then
    if ! grep -qx "PIPELANG_JSON_SANITIZERS:BOOL=OFF" "$PIPELANG_JSON_TEST_PROOF/build/CMakeCache.txt"; then
        echo "Profiling requires the normal installed JSON build" >&2
        exit 1
    fi
    case "$proof/" in
        "$PWD/"*|[!/]*) echo "Profile proof must be absolute and outside sources" >&2; exit 1 ;;
    esac
    mkdir "$proof"
    run_native_job "$runner" "$proof/job" --estate "$proof" --timeout 600 -- \
        /usr/bin/env PIPELANG_NATIVE_TOOLCHAIN_PROOF="$PIPELANG_NATIVE_TOOLCHAIN_PROOF" \
        PIPELANG_JSON_TEST_PROOF="$PIPELANG_JSON_TEST_PROOF" \
        PIPELANG_JSON_BASELINE_SOURCE="$PIPELANG_JSON_BASELINE_SOURCE" \
        PIPELANG_JSON_PROFILE_PROOF="$proof" /bin/sh "$0" --inside
    cat "$proof/profile.txt"
    exit
fi

: "${CONTAINED_JOB_SLICE:?Profiling requires verified aggregate containment}"
build="$proof/build"
unit() {
    label=$1
    maximum=$2
    shift 2
    "$runner" unit --output "$proof/$label" --estate "$proof" --timeout "$maximum" -- "$@" \
        > "$proof/$label.launcher.log" 2>&1 || {
        tail -c 4000 "$proof/$label.output" >&2
        tail -c 3000 "$proof/$label.launcher.log" >&2
        exit 1
    }
}

fixture="$PWD/tests/json/fixtures/net-201-control.json"
digest=$(sha256sum "$fixture" | cut -d' ' -f1)
test "$digest" = 71dd91feeeb7cbd53c6c4f90df1f20ec17cad032b43c50256b466d5b8c392a3c
{
    uname -sm
    lscpu | sed -n -e "/^CPU(s):/p" -e "/^Model name:/p"
    "$PIPELANG_CXX" --version
    git rev-parse HEAD
    if [ -f "$PIPELANG_JSON_BASELINE_SOURCE/.pipelang-baseline-revision" ]; then
        cat "$PIPELANG_JSON_BASELINE_SOURCE/.pipelang-baseline-revision"
    else
        git -C "$PIPELANG_JSON_BASELINE_SOURCE" rev-parse HEAD
    fi
    sha256sum "$fixture" "$PIPELANG_JSON_TEST_PROOF/build/generated/Model.hpp" \
        "$PIPELANG_JSON_TEST_PROOF/build/libjson_model_implementation.a" "$sdk/lib/libpipelang_json_reader.a"
} > "$proof/profile.txt"
unit configure 90 "$PIPELANG_CMAKE" -S tests/json/profile -B "$build" \
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$sdk" "-DCMAKE_CXX_COMPILER=$PIPELANG_CXX" \
    "-DPIPELANG_JSON_BASELINE_SOURCE=$PIPELANG_JSON_BASELINE_SOURCE" \
    "-DPIPELANG_JSON_NORMAL_BUILD=$PIPELANG_JSON_TEST_PROOF/build"
unit build 180 "$PIPELANG_CMAKE" --build "$build" --parallel 1
for attempt in 1 2 3 4 5; do
    case "$attempt" in
        1|3|5) variants="baseline installed" ;;
        *) variants="installed baseline" ;;
    esac
    for variant in $variants; do
        for sample in small large boundary text; do
            label="native-$sample-$variant-$attempt"
            unit "$label" 45 "$build/native_profile_$variant" "$sample" "$fixture"
            printf '%s ' "$label" >> "$proof/profile.txt"
            cat "$proof/$label.output" >> "$proof/profile.txt"
        done
        for size in 73 131072 1048576; do
            case "$size" in
                73) repeats=125 ;;
                131072) repeats=35 ;;
                1048576) repeats=12 ;;
            esac
            label="typed-$size-$variant-$attempt"
            unit "$label" 45 "$build/typed_profile_$variant" "$size" "$repeats"
            printf '%s ' "$label" >> "$proof/profile.txt"
            cat "$proof/$label.output" >> "$proof/profile.txt"
        done
    done
done
