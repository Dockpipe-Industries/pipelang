#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
proof=$3
llc=${6:?Select the installed LLVM compiler}
assets=$(cd "$(dirname "$0")/../job-bytes" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
work="$proof/results"
mkdir -p "$work"
for profile in debug release; do
    "$compiler" --project-root "$assets" --source-root src --project-entry Collector.pipe \
        --entry ByteQueueProof.Collector.Run --host-symbol bytequeueproof_collector \
        --host-method Admit --host-method Rejected --host-method ChunkCount --host-method Chunk --target linux-x64 --profile "$profile" \
        --llc "$llc" --output "$work/receiver-$profile.o"
    for projection in Collector SmallCollector; do
        "$compiler" --project-root "$assets" --source-root src --project-entry Collector.pipe \
            --entry ByteQueueProof.Collector --cpp-owner "$assets/$projection.json" \
            --output "$work/$projection-$profile.cpp"
    done
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -O2 \
        -I "$sdk/include" -I "$assets" "$work/Collector-$profile.cpp" "$work/SmallCollector-$profile.cpp" \
        "$assets/TemporaryQueuedBytesTest.cpp" "$work/receiver-$profile.o" \
        "$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a" \
        -ldl -o "$work/bytes-$profile"
    timeout 30 "$work/bytes-$profile"
    printf 'Full-width queued input and bounded byte graph results passed (%s).\n' "$profile"
done
refuse() {
    local name=$1 filter=$2 diagnostic=$3
    /usr/bin/jq "$filter" "$assets/Collector.json" > "$work/$name.json"
    if "$compiler" --project-root "$assets" --source-root src --project-entry Collector.pipe \
        --entry ByteQueueProof.Collector --cpp-owner "$work/$name.json" --output "$work/refused-$name.cpp" \
        > "$work/$name.log" 2>&1; then
        printf 'Invalid byte job projection was accepted: %s\n' "$name" >&2
        exit 1
    fi
    cat "$work/$name.log"
    if ! rg -Fq "$diagnostic" "$work/$name.log" || [[ -e "$work/refused-$name.cpp" ]]; then
        printf 'Byte job refusal changed unexpectedly: %s\n' "$name" >&2
        exit 1
    fi
}
refuse no-profile 'del(.maximumResultBytes)' 'queued byte result requires an unsigned maximumResultBytes profile'
refuse fractional-profile '.maximumResultBytes = 1.5' 'queued byte result requires an unsigned maximumResultBytes profile'
refuse boolean-profile '.maximumResultBytes = true' 'queued byte result requires an unsigned maximumResultBytes profile'
refuse zero-profile '.maximumResultBytes = 0' 'queued job maximumResultBytes must be between 1 and 33554432'
refuse excessive-profile '.maximumResultBytes = 33554433' 'queued job maximumResultBytes must be between 1 and 33554432'
refuse unrelated-profile 'del(.byteResult)' 'queued job maximumResultBytes requires a byte snapshot result'
refuse signed-input '.arguments[0].type = "std::int64_t"' 'queued unsigned input requires uint64_t or size_t'
refuse scalar-callback '.callbacks[0].kind = "byteLength"' 'queued unsigned input requires an unsignedWords callback'
mkdir -p "$work/reversed/src"
cp "$assets"/src/*.pipe "$work/reversed/src/"
sed -e 's/High/Temporary/g' -e 's/Low/High/g' -e 's/Temporary/Low/g' \
    "$assets/src/UnsignedWords.pipe" > "$work/reversed/src/UnsignedWords.pipe"
if "$compiler" --project-root "$work/reversed" --source-root src --project-entry Collector.pipe \
    --entry ByteQueueProof.Collector --cpp-owner "$assets/Collector.json" --output "$work/reversed.cpp" \
    > "$work/reversed.log" 2>&1; then
    printf '%s\n' 'Reversed unsigned word schema was accepted.' >&2
    exit 1
fi
cat "$work/reversed.log"
rg -Fq 'unsignedWords requires two uint32 fields High then Low' "$work/reversed.log"
[[ ! -e "$work/reversed.cpp" ]]
refuse fractional-chunks '.byteResult.maximumChunks = 1.5' 'queued byte snapshot maximumChunks requires an unsigned integer'
refuse zero-chunks '.byteResult.maximumChunks = 0' 'queued byte snapshot maximumChunks must be between 1 and 4096'
refuse excessive-chunks '.byteResult.maximumChunks = 4097' 'queued byte snapshot maximumChunks must be between 1 and 4096'
