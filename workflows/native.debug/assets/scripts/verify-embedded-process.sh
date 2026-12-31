#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Run in an empty results directory with verified SDKs and LLVM tools on PATH.
set -euo pipefail

sdk=$1
manifest_digest=$2
kits=$3
fixture=$4
libraries=$5
model="$sdk/share/pipelang-model"
compiler="$model/native-application/pipelang-objectc"
mkdir -p project/src
cp "$fixture" project/src/Child.pipe

digest() {
    sha256sum < "$1" | cut -c1-64
}

describe() {
    local target=$1 kit=$2
    shift 2
    "$compiler" --describe-target --target "$target" \
        --link-sdk-sha256 "$(digest "$kits/$kit/link-sdk.json")" "$@"
}

compile() {
    local target=$1 kit=$2 description=$3
    timeout 50 "$compiler" --project-root "$PWD/project" --project-entry Child.pipe \
        --entry Portable.Child.Consumer.Run --source-libraries "$libraries" \
        --sdk-prefix "$sdk" --sdk-manifest "$model/sdk-manifest.json" \
        --sdk-manifest-sha256 "$manifest_digest" --profile debug --target "$target" \
        --llc "$(command -v llc)" --linker "$(command -v ld.lld)" \
        --target-description "$PWD/$description" --target-description-sha256 "$(digest "$description")" \
        --executable --link-sdk "$kits/$kit" --link-sdk-sha256 "$(digest "$kits/$kit/link-sdk.json")" \
        --output "$PWD/$board/child"
}

expect_refusal() {
    local name=$1 diagnostic=$2 status=0
    shift 2
    compile "$@" >"$board/$name.log" 2>&1 || status=$?
    test "$status" = 1
    grep -F "$diagnostic" "$board/$name.log"
    sha256sum --check --status "$board/child.sha256"
}

while read -r board host; do
    mkdir "$board"
    describe "$board" "$board" >"$board/default.json"
    describe "$board" "$board" --target-capabilities none >"$board/none.json"
    cmp "$board/default.json" "$board/none.json"
    describe "$board" "$board" --target-capabilities filesystem,network,process >"$board/all.json"
    jq -e '.runtime.allowed_capabilities == ["filesystem","network","process"]' "$board/all.json"
    describe "$board" "$board" --target-capabilities process >"$board/process.json"
    compile "$board" "$board" "$board/process.json"
    test -s "$board/child"
    sha256sum "$board/child" >"$board/child.sha256"
    expect_refusal default "target $board lacks capability process" "$board" "$board" "$board/default.json"

    jq '.environment.board = "different-board"' "$board/process.json" >"$board/altered.json"
    expect_refusal altered "target description does not match the canonical build settings for $board" \
        "$board" "$board" "$board/altered.json"
    describe "$board" "$host" --target-capabilities process >"$board/host-kit.json"
    expect_refusal host-kit "link SDK does not match embedded Linux deployment $board" \
        "$board" "$host" "$board/host-kit.json"
    describe "$host" "$board" --target-capabilities process >"$board/board-kit.json"
    expect_refusal board-kit "board link SDK requires an explicit embedded Linux deployment" \
        "$host" "$board" "$board/board-kit.json"
done <<'TARGETS'
industrial-x64 linux-x64
linux-a64-board linux-arm64
rv64-linux-board linux-rv64gc-hosted
TARGETS
