#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Source in a contained job. Keep the trace beside the unit receipt.
# shellcheck disable=SC2154
provider_unit() {
    local name=$1
    shift
    local trace="$proof/units/$name.exec"
    local audit="$proof/units/$name.audit.json"

    unit "$name" /bin/sh workflows/build/assets/scripts/trace-executions.sh "$trace" "$@"
    unit "$name-audit" "$sdk/bin/pipelang-sdk-tool" audit-exec --trace "$trace" --output "$audit"
    if ! jq -e '
        .status == "passed" and (.executables | length > 0) and
        all(.executables[]; test("(^|/)(cmake|ctest|cpack)([0-9.-]*)$"; "i") | not)
    ' "$audit" >/dev/null; then
        echo "Unexpected build tool or empty trace in $audit" >&2
        exit 1
    fi
    printf 'Verified %s execution trace without CMake, CTest or CPack\n' "$name"
}
