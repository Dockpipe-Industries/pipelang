#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../metadata" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
compile_metadata() {
    "$compiler" --source "$1" --entry "NativeProof.$2.Run" --target linux-x64 \
        --profile "$3" --output "$4" --c-interop-symbol metadata_create \
        --c-interop-cxx "$cxx" --c-interop-include "$assets"
}
for profile in debug release; do
    compile_metadata "$assets/Metadata.pipe" Metadata "$profile" "$work/$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -UNDEBUG \
        -I"$assets" "$assets/TemporaryMetadataTest.cpp" "$work/$profile.o" -o "$work/test-$profile"
    env -i "$work/test-$profile"
    printf 'Nested immutable metadata, scalar ABI, cleanup and publication passed (%s).\n' "$profile"
done
reject_metadata() {
    local name=$1 expected=$2 mutation=$3
    local stem="$work/refuse-$name"
    sed "$mutation" "$assets/Metadata.pipe" > "$stem.pipe"
    if compile_metadata "$stem.pipe" Metadata debug "$stem.o" > "$stem.log" 2>&1; then
        printf 'Unexpected metadata acceptance for %s\n' "$name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}
reject_metadata repeated-field 'cannot bind a field twice' \
    's/request.features, features/request.queues, features/'
reject_metadata reused-storage 'overlaps protected storage' \
    's/ConstRef<MetadataFeatures> features/ConstRef<MetadataQueue> features/;s/request.features, features/request.features, queue/'
reject_metadata wrong-field 'matching ConstRef field' \
    's/queue.priorities, priority/queue.count, priority/'
reject_metadata wrong-scalar 'matching ConstRef field' \
    '/float32 priority =/a\        cint wrong = 1;
     s/queue.priorities, priority/queue.priorities, wrong/'
reject_metadata nonlocal 'named local record or scalar' \
    's/queue.priorities, priority/queue.priorities, toFloat32(1.0)/'
reject_metadata entry-local 'distinct local records' \
    's/float requested/float32 requested/;s/float32 priority = toFloat32(requested);/float32 priority = requested;/;s/queue.priorities, priority/queue.priorities, requested/'
reject_metadata locked-scalar 'outside an acquired resource' \
    '/code = InspectMetadata/a\            priority = toFloat32(0.5);'
reject_metadata locked-nested 'outside an acquired resource' \
    '/code = InspectMetadata/a\            queue.count = toCUInt(2);'
reject_metadata escape 'read-only pointer fields' \
    '/queue.count = toCUInt(2);/a\        queue.priorities = queue.priorities;'
reject_metadata wrong-conversion 'toFloat32 requires a float scalar' \
    's/toFloat32(requested)/toFloat32(mode)/'
reject_metadata wrong-abi 'C layout mismatch for MetadataQueue.priorities' \
    's/ConstRef<float32> priorities/ConstRef<float> priorities/;s/float32 priority = toFloat32(requested)/float priority = requested/;s/priority = toFloat32(0.5)/priority = 0.5/'
# Local bytes and copied argument records share the existing 16 KiB ceiling.
reject_metadata capacity 'native local arrays exceed 16384 bytes' \
    '/MetadataQueue queue = zeroed();/a\        FixedArray<MetadataFeatures,4096> oversized = zeroed();'
reject_metadata copy-capacity 'native record and array storage exceeds 16384 bytes' \
    '/MetadataQueue queue = zeroed();/a\        FixedArray<MetadataFeatures,4068> nearLimit = zeroed();'
# Thirty-three nested record copies exceed the compiler's depth 32 guard, while
# the total byte count stays far below 16 KiB. Distinct local roots avoid aliases.
cat > "$work/depth.pipe" <<'SOURCE'
module NativeProof;
extern C {
    include "TemporaryMetadataDepth.h";
    opaque MetadataResource;
    opaque MetadataAllocator;
    layout MetadataDepthNode(8, 8) {
        ConstRef<MetadataDepthNode> next = 0;
    }
    acquire DestroyMetadata cint CreateMetadataDepth(ConstRef<MetadataDepthNode> request,
        ConstRef<MetadataAllocator>? allocator, OwnedOut<Ptr<MetadataResource>> output) succeeds == 0;
    release void DestroyMetadata(Ptr<MetadataResource> resource, ConstRef<MetadataAllocator>? allocator);
}
public Class Metadata {
    public static cint Run() {
SOURCE
for index in $(seq 0 33); do
    printf '        MetadataDepthNode node%s = zeroed();\n' "$index" >> "$work/depth.pipe"
done
cat >> "$work/depth.pipe" <<'SOURCE'
        OwnedOut<Ptr<MetadataResource>> resource = null;
        cint status = 0;
        using (status = CreateMetadataDepth(
SOURCE
for index in $(seq 0 32); do
    printf '            addressWithRecord(node%s, node%s.next,\n' "$index" "$index" >> "$work/depth.pipe"
done
printf '                node33' >> "$work/depth.pipe"
for index in $(seq 0 32); do
    printf ')' >> "$work/depth.pipe"
done
cat >> "$work/depth.pipe" <<'SOURCE'
            , null, resource)) {
        } finally {
            DestroyMetadata(resource, null);
        }
        return 0;
    }
}
SOURCE
if compile_metadata "$work/depth.pipe" Metadata debug "$work/depth.o" > "$work/depth.log" 2>&1; then
    printf 'Unexpected metadata depth acceptance\n' >&2
    exit 1
fi
grep -F 'addressWithRecord metadata depth exceeds 32' "$work/depth.log"
test ! -e "$work/depth.o"
printf 'Checked metadata contracts and refusal controls passed.\n'
