#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

repo=$1
root=$2
sdk=$3
digest=$4
shift 4
model="$sdk/share/pipelang-model"
provider="$model/native-application/platform.json"
work="$root/application"
example="$repo/examples/native/application"
mkdir -p "$work/project/src" "$work/away"
cd "$work/project"
cp "$repo/workflows/release/assets/application/Arguments.pipe" src/
cp "$root/project/"{local.pem,local.floor,pipelang.lock.json} .
cp "$example/src/Service.pipe" "$repo/workflows/release/assets/application/Probe.pipe" src/
cp "$repo/workflows/packages/assets/consumer/Consumer.pipe" src/
cp -R "$example/data" "$example/application.json" .
jq '.sdk_imports = {libraries: ["PipeLang.Native", "PipeLang.Networking"]}' "$root/manifest" > pipelang.json

build=(pipelang build --project-root "$PWD" --cache "$work/cache" "$@"
    --sdk-prefix "$sdk" --sdk-manifest "$model/sdk-manifest.json" --sdk-manifest-sha256 "$digest"
    --native-dependencies "$provider" --native-dependencies-sha256 "$(sha256sum < "$provider" | cut -d' ' -f1)")
stage=("${build[@]}" --project-entry Probe.pipe --entry Qualification.Probe.Run --process-entry
    --stage application.json)

# Exercise an empty cache, a warm cache and a lock-only rebuild.
for mode in cold warm offline; do
    restore=(--origin "$root/registry/primary")
    if [[ $mode == offline ]]; then
        restore=(--offline)
    fi
    "${stage[@]}" "${restore[@]}" --output "$work/$mode"
    if [[ $mode == cold ]]; then
        grep -Fxq downloads=1 .pipelang/install.receipt
    else
        grep -Fxq downloads=0 .pipelang/install.receipt
    fi
    cmp "$root/reviewed" pipelang.lock.json
    (cd "$work/$mode" && sha256sum --check --strict SHA256SUMS)
    test -x "$work/$mode/sample"
    "$work/$mode/sample" --show | cmp data/core-tools.v1.json -
done

reject_stage() {
    local destination=${2:-"$work/rejected"}
    if "${stage[@]}" --offline --output "$destination" > "$work/rejection.log" 2>&1; then
        echo "Unexpected staging success: $1" >&2
        exit 1
    fi
    if ! grep -Fq "$1" "$work/rejection.log"; then
        cat "$work/rejection.log" >&2
        exit 1
    fi
    test ! -e "$work/rejected"
}

mv data/core-tools.v1.json "$work/saved"
reject_stage application.copy_failed
ln -s "$work/saved" data/core-tools.v1.json
reject_stage application.copy_failed
unlink data/core-tools.v1.json
printf 'changed' > data/core-tools.v1.json
reject_stage application.digest_mismatch
mv "$work/saved" data/core-tools.v1.json
mv data "$work/data"
ln -s "$work/data" data
reject_stage application.copy_failed
unlink data
mv "$work/data" data

for path in ../escape /etc/hosts data//bad SHA256SUMS sha256sums NUL.txt data./file pipelang.local.json data/pipelang.local.json data/PipeLang.Local.json; do
    jq --arg path "$path" '.assets[0].path = $path' "$example/application.json" > application.json
    reject_stage application.invalid_asset
done
jq '.assets += .assets | .assets[1].path = "DATA/core-tools.v1.json"' \
    "$example/application.json" > application.json
reject_stage application.invalid_asset
jq '.assets += .assets' "$example/application.json" > application.json
reject_stage application.copy_failed
cp "$example/application.json" .
reject_stage application.destination_unavailable "$work/cold"
(cd "$work/cold" && sha256sum --check --strict SHA256SUMS)
ln -s "$work/away" "$work/alias"
reject_stage application.invalid_parent "$work/alias/new"
test ! -e "$work/away/new"

if "${build[@]}" --offline --project-entry Consumer.pipe --entry Consumer.Program.Run \
    --process-entry --output "$work/bad" > "$work/signature.log" 2>&1; then
    exit 1
fi
grep -Fq -- "--process-entry requires (Array<string>, CancellationToken)" "$work/signature.log"
test ! -e "$work/bad"
status_build=("${build[@]}" --offline --project-entry Probe.pipe --entry Qualification.Probe.Status)
"${status_build[@]}" --output "$work/legacy"
"${status_build[@]}" --process-entry --output "$work/status"

"${build[@]}" --offline --project-entry Arguments.pipe --entry Qualification.Arguments.Run \
    --process-entry --output "$work/arguments"

mv "$work/offline" "$work/relocated"
cd "$work/away"
app="$work/relocated/sample"
expect() {
    local expected=$1 output=$2 error=$3 status=0
    shift 3
    "$@" > stdout 2> stderr || status=$?
    if [[ $status != "$expected" ]]; then
        cat stderr >&2
        echo "Unexpected application status $status, expected $expected" >&2
        exit 1
    fi
    printf '%s' "$output" | cmp - stdout
    printf '%s' "$error" | cmp - stderr
}

expect 0 '' '' "$work/arguments" '' 'café 雪' 'a "quote" here' --cancel
expect 1 '' '' "$work/arguments" exit-one
expect 0 $'42\n' '' "$work/legacy" value
for binary in "$work/legacy" "$work/status"; do
    expect 1 '' $'failed\n' "$binary" failure
    expect 2 '' $'cancelled\n' "$binary" cancelled
done
expect 1 '' $'process exit status must be between 0 and 255\n' "$work/status" invalid
expect 1 '' '' "$work/status" status
expect 0 '' '' "$work/status" --cancel --cancel-body-on-readable-fd=9 --byte-graph-bytes=1 ''
expect 0 $'sample 1.0\n' '' "$app" --version
expect 2 '' $'usage: sample --version | --show | --port PORT\n' "$app" --bad
expect 0 '' '' "$app" 'cert path' key ca "$(printf '%064d' 1)" 8080 --port 0
expect 0 '' '' env DOCKPIPE_ARGS_JSON='["--version"]' "$app" --workflow-arguments
expect 1 '' $'missing workflow arguments\n' env -u DOCKPIPE_ARGS_JSON "$app" --workflow-arguments

env -i "$app" --show | cmp "$example/data/core-tools.v1.json" -
printf 'tampered' >> "$work/warm/data/core-tools.v1.json"
if (cd "$work/warm" && sha256sum --check --strict SHA256SUMS > /dev/null 2>&1); then
    exit 1
fi
mv "$work/warm/data/core-tools.v1.json" missing
if "$work/warm/sample" --show > stdout 2> stderr; then
    exit 1
fi
test ! -s stdout
test -s stderr

bash "$repo/workflows/release/assets/scripts/test-application-shutdown.sh" "$app"
