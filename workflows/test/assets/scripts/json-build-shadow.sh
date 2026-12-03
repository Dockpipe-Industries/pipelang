#!/usr/bin/env bash
set -euo pipefail

: "${RUNNER_TEMP:?Select the runner temporary directory}"
candidate="$RUNNER_TEMP/json-build-candidate"

fingerprint() {
    : "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the verified Linux SDK}"
    : "${PIPELANG_JSON_TEST_MODE:?Select the JSON test mode}"
    : "${PIPELANG_CXX_RESOURCE_PROFILE:?Select the C++ resource profile}"
    sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
    printf '%s\n' "$PIPELANG_JSON_TEST_MODE" "$PIPELANG_CXX_RESOURCE_PROFILE"
    printf 'runner %s %s\n' "${ImageOS:-local}" "${ImageVersion:-local}"
    uname -sm
    sha256sum < "$sdk/share/pipelang-model/sdk-manifest.json"
    sha256sum < "$sdk/bin/pipelang-modelc"
    sha256sum /usr/bin/cmake /usr/bin/c++ /usr/bin/ld
    dpkg-query -W -f='${binary:Package}\t${Version}\n' | LC_ALL=C sort
    git ls-files -z -- tests/json workflows/test/json.config.yml \
        workflows/test/assets/scripts/json-linux.sh workflows/test/assets/scripts/json-build-shadow.sh \
        workflows/test/assets/scripts/json-proof-budget.cmake \
        workflows/build/assets/scripts/platform.sh tooling/bootstrap-dockpipe.cmake \
        .github/workflows/ci.yml .github/workflows/ci-posix.yml .github/workflows/ci-json-linux.yml |
        xargs -0 -r sha256sum
}

case "${1:-}" in
    fingerprint)
        inputs="$RUNNER_TEMP/json-build-inputs.txt"
        fingerprint > "$inputs"
        digest=$(sha256sum "$inputs" | cut -d' ' -f1)
        printf 'digest=%s\n' "$digest" >> "${GITHUB_OUTPUT:?Set the workflow output file}"
        ;;
    report)
        : "${JSON_FINGERPRINT:?Select the current input fingerprint}"
        status=miss
        if [ "${JSON_CACHE_HIT:-}" = true ]; then
            status=invalid
            if [ -f "$candidate/inputs.sha256" ] &&
               [ -f "$candidate/build.sha256" ] &&
               [ -f "$candidate/build.tar.gz" ] &&
               [ "$(cat "$candidate/inputs.sha256")" = "$JSON_FINGERPRINT" ] &&
               [ "$(sha256sum "$candidate/build.tar.gz" | cut -d' ' -f1)" = "$(cat "$candidate/build.sha256")" ]; then
                status=verified
            fi
        fi
        printf 'JSON build candidate: %s (%s). Running a fresh build and all tests.\n' "$status" "$JSON_FINGERPRINT" |
            tee -a "${GITHUB_STEP_SUMMARY:?Set the workflow summary file}"
        ;;
    seal)
        : "${JSON_FINGERPRINT:?Select the current input fingerprint}"
        : "${PIPELANG_JSON_TEST_PROOF:?Select the completed JSON proof}"
        build="$PIPELANG_JSON_TEST_PROOF/build"
        test -s "$PIPELANG_JSON_TEST_PROOF/results.xml"
        ctest --test-dir "$build" --show-only=json-v1 > "$PIPELANG_JSON_TEST_PROOF/test-inventory.json"
        jq -er '.tests[].command[0]' "$PIPELANG_JSON_TEST_PROOF/test-inventory.json" > "$PIPELANG_JSON_TEST_PROOF/executables.txt"
        set --
        while IFS= read -r executable; do
            name=${executable##*/}
            test "$executable" = "$build/$name"
            test -x "$executable"
            set -- "$@" "$name"
        done < "$PIPELANG_JSON_TEST_PROOF/executables.txt"
        test "$#" -gt 0
        mkdir "$candidate"
        tar -C "$build" -czf "$candidate/build.tar.gz" -- "$@"
        sha256sum "$candidate/build.tar.gz" | cut -d' ' -f1 > "$candidate/build.sha256"
        printf '%s\n' "$JSON_FINGERPRINT" > "$candidate/inputs.sha256"
        ;;
    *) echo 'Usage: json-build-shadow.sh fingerprint|report|seal' >&2; exit 1 ;;
esac
