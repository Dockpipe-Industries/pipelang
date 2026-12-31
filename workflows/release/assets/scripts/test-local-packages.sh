#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

repo=$1
root=$2
sdk=$3
digest=$4
shift 4
assets="$repo/workflows/release/assets/packages"
model="$sdk/share/pipelang-model"
work="$root/development"
cache="$root/transitive-cache"
first="$work/first"
second="$work/second"
restore="$first/.pipelang/local/restore"
output="$first/.pipelang/local/bin/probe"
config="$first/pipelang.local.json"
receipt="$restore/install.receipt.json"

# The fixture simulates a developer terminal, including when run by hosted CI.
unset CI GITHUB_ACTIONS GITLAB_CI TF_BUILD BUILD_BUILDID JENKINS_URL
mkdir -p "$work/direct/src" "$work/transitive/src"
cd "$work"
for project in "$first" "$second"; do
    mkdir -p "$project/src"
    cp "$root/project/"{pipelang.json,pipelang.lock.json} "$project/"
    cp "$assets/Probe.pipe" "$project/src/"
    pipelang package bind-host --project-root "$project"
done

tracked_inputs() {
    sha256sum "$first/"{pipelang.json,pipelang.lock.json,pipelang.host.json,src/Probe.pipe} \
        "$second/"{pipelang.json,pipelang.lock.json,pipelang.host.json,src/Probe.pipe}
}

cache_inputs() {
    find "$cache" -type f -print0 | sort -z | xargs -0 sha256sum
}

reject_local() {
    local expected=$1
    shift
    if "$@" > rejected.log 2>&1; then
        echo "Unexpected local selection success for $*" >&2
        exit 1
    fi
    if ! grep -Fq -- "$expected" rejected.log; then
        cat rejected.log >&2
        exit 1
    fi
}

tracked_inputs > reviewed
cache_inputs > original-cache
sdk_inputs=(--sdk-prefix "$sdk" --sdk-manifest "$model/sdk-manifest.json" --sdk-manifest-sha256 "$digest")
build=(pipelang build --project-entry Probe.pipe --entry PackageProbe.Program.Run --offline --cache "$cache"
    "${sdk_inputs[@]}" "$@")
install=(pipelang package install --offline --project-root "$first" --local)
local_build=("${build[@]}" --project-root "$first" --local --output "$output")
verified_build=("${build[@]}" --project-root "$first" --output "$work/verified")
"${verified_build[@]}"
test "$(./verified)" = 11
cp verified original-binary
cp "$first/.pipelang/references.json" verified-references
cp "$first/.pipelang/install.receipt" verified-receipt

# The isolated library projects have no registry, signing keys, generated descriptors or build hooks.
jq '.package = {name:"Other",version:"1.0.0",authors:["Team"],description:"Direct",license:"MIT",
    repository:"https://example.org",homepage:"https://example.org",keywords:[],readme:"README.md"}
    | .dependencies = ["Example@1.0.1"] | .publishers |= map(select(.name == "Example"))' \
    "$first/pipelang.json" > direct/pipelang.json
jq '.package.name = "Example" | .package.version = "1.0.1" | .dependencies = [] | .publishers = []' \
    direct/pipelang.json > transitive/pipelang.json
sed 's/return 10;/return 20;/' "$assets/TransitiveOther.pipe" > direct/src/Api.pipe
example=$(jq -r '.packages[0].descriptor_sha256' "$first/pipelang.lock.json")
sed 's/return 1;/return 2;/' "$cache/local/sources-v1/$example/src/Api.pipe" > transitive/src/Api.pipe

jq -n --arg path "$work/transitive" '{protocol:"pipelang.packages.local.v1", overrides:[
    {identity:"Other@1.0.0",publisher:"team",path:"../direct"},
    {identity:"Example@1.0.1",publisher:"team",path:$path}
]}' > selections
jq '.overrides |= .[:1]' selections > "$config"
reject_local 'package.offline_miss Example@1.0.1' "${install[@]}" --cache "$work/empty"
test ! -e "$restore"
"${install[@]}" --cache "$cache" 2> notice
grep -Fq 'Local development packages' notice
grep -Fxq "Local package Other@1.0.0 from $work/direct" notice
jq -e --arg cache "$cache" --arg restore "$restore" '
    (.libraries[1].root | startswith($cache + "/local/sources-v1/")) and
    .libraries[2].root == ($restore + "/sources/Other")' "$restore/references.json"
"${local_build[@]}"
test "$("$output")" = 21

cp selections "$config"
"${install[@]}" --cache "$work/empty"
test -z "$(find "$work/empty" -type f -print -quit)"
"${local_build[@]}"
test "$("$output")" = 22
jq -e --arg sdk "$digest" --arg pin "$(sha256sum "$first/pipelang.lock.json" | cut -d' ' -f1)" '
    .protocol == "pipelang.packages.local-receipt.v1" and .lock_sha256 == $pin and
    .host_sdk_sha256 == $sdk and [.overrides[].identity] == ["Other@1.0.0","Example@1.0.1"] and
    all(.overrides[]; .locked_publisher == "team" and .local_descriptor_sha256 != .locked_descriptor_sha256)
' "$receipt"
cp "$receipt" before-edit
sed -i 's/return 2;/return 3;/' transitive/src/Api.pipe
"${local_build[@]}"
test "$("$output")" = 23
jq -se '.[0].overrides[0] == .[1].overrides[0] and
    .[0].overrides[1].local_descriptor_sha256 != .[1].overrides[1].local_descriptor_sha256' before-edit "$receipt"
cmp verified-references "$first/.pipelang/references.json"
cmp verified-receipt "$first/.pipelang/install.receipt"
"${build[@]}" --project-root "$second" --output "$work/unaffected"
test "$(./unaffected)" = 11
test ! -e "$second/.pipelang/local"
cmp original-cache <(cache_inputs)

# With a qualified host, the override still targets the publisher SDK.
mkdir bound bound-source
source_sdk=$(printf '%s' other-sdk | sha256sum | cut -d' ' -f1)
for input in pipelang.json pipelang.lock.json; do
    jq --arg pin "$source_sdk" '.sdk_sha256 = $pin' "$first/$input" > "bound/$input"
done
pipelang package bind-host --project-root "$work/bound"
jq '.overrides |= .[1:]' selections > bound/pipelang.local.json
reject_local package.registry_or_sdk_mismatch pipelang package install --local --offline \
    --project-root "$work/bound" --cache "$cache"
jq --arg pin "$source_sdk" '.sdk_sha256 = $pin' transitive/pipelang.json > bound-source/pipelang.json
cp -R transitive/src bound-source/
jq '.overrides |= .[1:] | .overrides[0].path = "../bound-source"' selections > bound/pipelang.local.json
pipelang package install --local --offline --project-root "$work/bound" --cache "$cache"
jq -e --arg sdk "$digest" --arg root "$work/bound/.pipelang/local/restore" '
    .libraries[0].sdk_manifest_sha256 == $sdk and .libraries[1].root == ($root + "/sources/Example")
' bound/.pipelang/local/restore/references.json

# Exercise SDK calls directly, without the installed launcher's CI guard.
probe="$first/.pipelang/local/cancel"
platform="$model/native-application/platform.json"
mkdir -p cancel/src "$probe"
cp "$assets/Cancel.pipe" "$assets/WaitingProjectFiles.pipe" cancel/src/
pipelang build --project-root "$work/cancel" --project-entry Cancel.pipe --entry PackageProbe.Cancel.Run \
    --source-libraries "$root/libraries.json" --resource-budget "$repo/tooling/packages/compiler-budget.json" \
    --native-dependencies "$platform" --native-dependencies-sha256 "$(sha256sum < "$platform" | cut -d' ' -f1)" \
    --process-entry "${sdk_inputs[@]}" "$@" --output "$work/cancel-probe"
CI=true PIPELANG_APPLICATION_STEPS=33554432 ./cancel-probe "$first" "$model/sdk-manifest.json"
test -z "$(find "$probe" -mindepth 1 -print -quit)"
test ! -e "$first/.pipelang/local/pending.probe"

# The fixture waits inside SourceNames until cancellation or its bounded deadline.
PIPELANG_APPLICATION_STEPS=33554432 ./cancel-probe "$first" &
worker=$!
for _ in {1..500}; do
    if ! kill -0 "$worker" 2>/dev/null; then
        break
    fi
    if [[ -f "$probe/ready" ]]; then
        kill -TERM "$worker"
        break
    fi
    sleep 0.02
done
wait "$worker"
test -f "$probe/ready"
test ! -e "$probe/references.json"

# A rejected request must leave the last successful snapshot and the registry untouched.
cp "$receipt" successful
reject_local package.local_forbidden_in_ci env CI=true "${install[@]}" --cache "$cache"
reject_local package.local_forbidden_in_ci env GITHUB_ACTIONS=true "${local_build[@]}"
reject_local '--local cannot be used with --stage' "${local_build[@]}" --stage application.json
reject_local '--local requires --output' "${verified_build[@]}" --local
reject_local 'cannot overlap local development state' "${install[@]}" --cache "$restore"
reject_local 'cannot overlap local development state' "${install[@]}" --cache "$first/.pipelang"
for command in add update bind-host describe pack sign publish upload promote; do
    reject_local '--local is only allowed' pipelang package "$command" --local --project-root "$first"
done

invalid_selection() {
    local expected=$1 filter=$2
    jq "$filter" selections > "$config"
    reject_local "$expected" "${install[@]}" --cache "$cache"
}

invalid_selection package.invalid_local_selection '.protocol = "unknown"'
invalid_selection package.invalid_local_selection '.overrides = []'
invalid_selection package.duplicate_local_selection '.overrides += [.overrides[0]]'
invalid_selection package.local_not_locked '.overrides[0].identity = "Other@2.0.0"'
invalid_selection package.local_not_locked '.overrides[0].identity = "Absent@1.0.0"'
invalid_selection package.local_publisher_mismatch '.overrides[0].publisher = "wrong"'
invalid_selection package.local_identity_mismatch '.overrides[0].path = "../transitive"'
invalid_selection package.invalid_local_path '.overrides[0].path = ""'
ln -s direct alias
invalid_selection package.invalid_local_path '.overrides[0].path = "../alias"'
invalid_selection package.missing_local_path '.overrides[0].path = "../missing"'
cp selections "$config"
cp direct/pipelang.json original
jq '.dependencies = []' original > direct/pipelang.json
reject_local package.local_dependencies_changed "${local_build[@]}"
jq '.publishers[0].publisher = "wrong"' original > direct/pipelang.json
reject_local package.local_publisher_mismatch "${local_build[@]}"
jq '.sdk_sha256 = ("0" * 64)' original > direct/pipelang.json
reject_local package.registry_or_sdk_mismatch "${local_build[@]}"
mv original direct/pipelang.json
ln -s Api.pipe direct/src/Alias.pipe
reject_local package.unsafe_entry "${local_build[@]}"
unlink direct/src/Alias.pipe
cp direct/src/Api.pipe direct/src/api.pipe
reject_local package.duplicate_source "${local_build[@]}"
unlink direct/src/api.pipe

# Malformed and duplicate JSON members are independent parser fixtures.
printf '{' > "$config"
reject_local package.invalid_local_json "${local_build[@]}"
cp "$first/pipelang.lock.json" saved-lock
printf '\n' >> "$first/pipelang.lock.json"
reject_local package.host_input_mismatch "${local_build[@]}"
mv saved-lock "$first/pipelang.lock.json"
sed 's/"protocol":/"protocol":"ignored","protocol":/' selections > "$config"
reject_local package.invalid_local_json "${local_build[@]}"
jq '.script = "unexpected"' selections > "$config"
reject_local package.invalid_local_json "${local_build[@]}"
cmp successful "$receipt"
test -z "$(find "$first/.pipelang/local" -maxdepth 1 -name 'pending.*' -print -quit)"

# Even malformed local configuration is inert without the flag. Deletion never selects stale bytes.
CI=true "${verified_build[@]}"
test "$(./verified)" = 11
unlink "$config"
reject_local package.missing_local_selection "${install[@]}" --cache "$cache"
reject_local package.offline_miss pipelang package install --project-root "$first" --offline --cache "$work/empty"
pipelang package install --project-root "$first" --offline --cache "$cache"
"${verified_build[@]}"
test "$(./verified)" = 11
cmp original-binary verified
cmp verified-references "$first/.pipelang/references.json"
cmp verified-receipt "$first/.pipelang/install.receipt"
cmp reviewed <(tracked_inputs)
cmp original-cache <(cache_inputs)
test -z "$(find direct transitive -type f ! -name Api.pipe ! -name pipelang.json -print -quit)"

# Keep receipts and comparison evidence, but release the test executables
# before the remaining SDK qualification units run.
rm -- "$work/cancel-probe" "$work/unaffected" "$work/original-binary" "$work/verified" "$output"
