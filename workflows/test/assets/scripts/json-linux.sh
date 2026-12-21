#!/usr/bin/env sh
set -eu

script_directory=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
# shellcheck source=../../../build/assets/scripts/platform.sh
. "$script_directory/../../../build/assets/scripts/platform.sh"

test "$PIPELANG_NATIVE_PLATFORM" = linux
: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select a completed native toolchain proof}"
mode=${PIPELANG_JSON_TEST_MODE:?Select normal or sanitizer}
case "$mode" in
    normal) sanitizers=OFF ;;
    sanitizer) sanitizers=ON ;;
    *) echo 'Select normal or sanitizer for PIPELANG_JSON_TEST_MODE' >&2; exit 1 ;;
esac

native="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build/containedexec"
runner="$native/pipelang-contained"
probe="$native/pipelang-containment-probe"
sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
profile=${PIPELANG_CXX_RESOURCE_PROFILE-system}

if [ "${1:-}" != --inside ]; then
    if [ -n "${PIPELANG_JSON_TEST_PROOF:-}" ]; then
        workspace=$PIPELANG_JSON_TEST_PROOF
        case "$workspace/" in
            "$PWD/"*) echo "JSON proof must be outside sources" >&2; exit 1 ;;
            /*) ;;
            *) echo "JSON proof must be absolute" >&2; exit 1 ;;
        esac
        mkdir "$workspace"
    else
        workspace=$(mktemp -d "${TMPDIR:-/tmp}/pipelang-json-test.XXXXXXXX")
    fi
    "$probe" --suite "$runner" "$workspace/containment"
    printf 'JSON proof: %s\n' "$workspace"
    run_native_job "$runner" "$workspace/job" --estate "$workspace" --timeout 3600 -- \
        /usr/bin/env PIPELANG_NATIVE_TOOLCHAIN_PROOF="$PIPELANG_NATIVE_TOOLCHAIN_PROOF" \
        PIPELANG_JSON_TEST_MODE="$mode" PIPELANG_CXX_RESOURCE_PROFILE="$profile" \
        sh "$0" --inside "$workspace" "${PIPELANG_JSON_ARCHIVE:-}" "${PIPELANG_JSON_ARCHIVE_SHA256:-}"
    "$PIPELANG_CMAKE" "-DJSON_PROOF=$workspace" "-DJSON_ARCH=$(uname -m)" "-DJSON_MODE=$mode" \
        -P "$script_directory/json-proof-budget.cmake"
    cat "$workspace/test.output"
    exit
fi

: "${CONTAINED_JOB_SLICE:?JSON tests require verified aggregate containment}"
proof=$2
build="$proof/build"
unit() {
    name=$1
    shift
    if ! "$runner" unit --output "$proof/$name" --estate "$proof" --timeout 900 -- \
        "$@" > "$proof/$name.launcher.log" 2>&1; then
        if [ "$name" = test ] && [ -f "$proof/$name.output" ]; then
            LC_ALL=C awk -v platform="Linux/$(uname -m)" -v mode="$mode" '
                /Test timeout computed to be:/ { maximum = $NF }
                /\*\*\*Timeout[[:space:]]/ {
                    printf "%s %s %s exceeded its test budget (elapsed %s s, maximum %s s)\n",
                        platform, mode, $4, $(NF - 1), maximum
                }
            ' "$proof/$name.output" >&2
        fi
        tail -c 6000 "$proof/$name.output" >&2
        tail -c 3000 "$proof/$name.launcher.log" >&2
        exit 1
    fi
}

digest=$(sha256sum "$manifest" | cut -d' ' -f1)
unit sdk-verify "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$digest"
resource_regression=OFF
if [ "$mode" = normal ] && [ "$(uname -m)" = x86_64 ]; then
    resource_regression=ON
fi

unit configure "$PIPELANG_CMAKE" -S "$PWD/tests/json" -B "$build" \
    "-DCMAKE_PREFIX_PATH=$sdk" "-DCMAKE_CXX_COMPILER=$PIPELANG_CXX" \
    "-DPIPELANG_JSON_RESOURCE_REGRESSION=$resource_regression" \
    "-DPipeLangModel_CXX_RESOURCE_PROFILE=$profile" \
    -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG' \
    "-DPIPELANG_JSON_SANITIZERS=$sanitizers"
unit generate "$PIPELANG_CMAKE" --build "$build" --target json_model_generate --parallel 1
if [ -n "$3" ] && [ -n "$4" ]; then
    unit build /usr/bin/bash "$script_directory/json-binaries.sh" restore "$build" "$3" "$4"
else
    unit build "$PIPELANG_CMAKE" --build "$build" --parallel 1
fi
unit test /usr/bin/env ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    /usr/bin/ctest --test-dir "$build" --parallel 1 --verbose --no-tests=error --output-junit "$proof/results.xml"
unit sdk-verify-after "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$digest"
