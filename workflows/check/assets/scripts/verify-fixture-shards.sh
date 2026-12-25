#!/usr/bin/env bash
# Ensure each registered group is scheduled. A missing job cannot write a
# failed fixture receipt. Keep these checks alongside the per-job checks.
set -euo pipefail

workflows=${1:-.github/workflows}
inventory=workflows/test/assets/scripts/portable-fixtures.txt
groups=$(awk '{print $1}' "$inventory" | sort -u | jq -Rsc 'split("\n")[:-1]')
desktop=$(jq -c 'map(if startswith("compiler-") then "compiler"
                      elif startswith("libraries-") then "libraries-runtime"
                      else . end) | unique' <<< "$groups")

# Both POSIX matrices are JSON literals. The Windows workflow uses a
# single inline YAML array of bare names.
mapfile -t posix < <(sed -n '/^  test:$/,/^    steps:$/s/^ *\x27\(\[.*\]\)\x27.*/\1/p' "$workflows/ci-posix.yml")
windows=$(sed -n '/^  test:$/,/^    steps:$/s/^ *shard: \[\(.*\)\]$/\1/p' "$workflows/ci-windows.yml")
[[ ${#posix[@]} == 2 ]]
jq -e --argjson required "$groups" 'sort == $required' <<< "${posix[0]}" >/dev/null
jq -e --argjson required "$desktop" 'sort == $required' <<< "${posix[1]}" >/dev/null
jq -eR --argjson required "$desktop" 'split(",") | map(gsub(" "; "")) | sort == $required' <<< "$windows" >/dev/null
grep -Fxq '          PIPELANG_NATIVE_TEST_SHARD: injection' "$workflows/ci.yml"

# Both consumers must run for each restored SDK. A green matrix with one
# destination removed would otherwise still satisfy the aggregate check.
exchange=$(sed -n '/^  package-exchange:$/,/^  stage-dev-sdk:$/p' "$workflows/ci.yml")
mapfile -t destinations < <(sed -n '/^        producer: >-$/,/^    steps:$/s/^ *\x27\(\[.*\]\)\x27.*/\1/p' <<< "$exchange")
[[ ${#destinations[@]} == 2 ]]
expected=$(printf '%s\n' {linux,macos,windows}-{arm64,x64} | jq -Rsc 'split("\n")[:-1]')
jq -e --argjson required "$expected" 'sort == ($required - ["macos-x64"])' <<< "${destinations[0]}" >/dev/null
jq -e --argjson required "$expected" 'sort == $required' <<< "${destinations[1]}" >/dev/null
grep -Fq "fromJSON(needs.change-scope.outputs.matrix == 'dev' &&" <<< "$exchange"
grep -Fq "needs.package-exchange.result == 'success'" "$workflows/ci.yml"
grep -Fq -- "--workflow-file workflows/release/settings.yml" <<< "$exchange"
windows_openapi=$(sed -n '/Verify installed contracts and HTML on Windows/,/^        run:/p' <<< "$exchange")
grep -Fxq '        shell: powershell' <<< "$windows_openapi"
for workflow in workflows/release/exchange.yml workflows/test/openapi.yml; do
    [[ $(grep -Fc -- "--workflow-file $workflow" <<< "$exchange") == 2 ]]
done
grep -Fxq '          test "$EXCHANGE" = success' "$workflows/ci.yml"
arm_relocation=$(sed -n '/^  macos-arm64:$/,/^  macos-arm64-hosted-performance:$/p' "$workflows/ci.yml")
grep -Fq 'for probe in hosted standalone; do' <<< "$arm_relocation"
grep -Fq 'macos-arm64 $probe breakpoint, locals, step, exit and relocated source verified' <<< "$arm_relocation"
grep -Fq '$PIPELANG_NATIVE_PACKAGE_PROOF/libraries/debugger/verified.txt' <<< "$arm_relocation"
