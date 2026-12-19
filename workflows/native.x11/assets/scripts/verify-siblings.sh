#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
link_sdk=${4:?}
link_digest=${5:?}
llc=${6:?}
assets=$(cd "$(dirname "$0")/../sibling-views" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
library="$sdk/share/pipelang-model/libraries/native"
mkdir -p "$work/app/src"
cp "$assets/Entry.pipe" "$work/app/src/"
checksum() {
    sha256sum "$1" | cut -d ' ' -f 1
}
/usr/bin/jq -n --arg root "$library" --arg digest "$(checksum "$library/library.json")" '{
    protocol:"pipelang.source-library-references.v1",
    libraries:[{root:$root,descriptor:"library.json",sha256:$digest}]
}' > "$work/libraries.json"
for source in TemporarySiblingProvider TemporaryReentryProbe; do
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread \
        -I"$sdk/include" -I"$assets" -c "$assets/$source.cpp" -o "$work/$source.o"
done
entries=(DeviceStart DeviceStop PoolStart PoolPrepare SemaphoreStart SemaphoreStop FenceStart FenceStop SingleFence ByteFence SampleFence LinkedStart LinkedStop CommandStart CommandStop RelatedStart RelatedStop PeerFrame BytePeerFrame JoinedFrame Stats)
operations=(siblings_device_start siblings_device_stop siblings_pool_start siblings_pool_prepare siblings_semaphore_start siblings_semaphore_stop siblings_fence_start siblings_fence_stop siblings_single_fence siblings_byte_fence siblings_sample_fence siblings_linked_start siblings_linked_stop siblings_command_start siblings_command_stop siblings_related_start siblings_related_stop siblings_peer siblings_byte_peer siblings_submit_impl siblings_stats)
entries+=(IndexedStageCommand IndexedReadCommand)
operations+=(siblings_indexed_stage siblings_indexed_read)
entries+=(StageCommand ReadCommand StageStop)
operations+=(siblings_stage siblings_read_command siblings_stage_stop)
entries+=(WordStart WordStop)
operations+=(siblings_word_start siblings_word_stop)
entries+=(BorrowingStart HandleArrayStart)
operations+=(siblings_borrowing_start siblings_array_start)
"$cxx" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread -I"$sdk/include" \
    "$assets/TemporaryWordCopy.cpp" -o "$work/word-copy"
env -i "$work/word-copy"
printf 'Checked unaligned word copy and four MiB limit passed.\n'
for profile in debug release; do
    objects=("$work/TemporarySiblingProvider.o" "$work/TemporaryReentryProbe.o")
    for index in "${!entries[@]}"; do
        entry=${entries[$index]}
        operation=${operations[$index]}
        "$compiler" --source "$assets/$entry.pipe" --entry "NativeProof.Siblings.$entry.Run" \
            --target linux-x64 --profile "$profile" --output "$work/$entry.o" \
            --c-interop-cxx "$cxx" --c-interop-symbol "checked_$operation" --c-interop-operation "$operation" \
            --c-interop-include "$sdk/include" --c-interop-include "$assets"
        objects+=("$work/$entry.o")
    done
    /usr/bin/ar rcs "$work/operations.a" "${objects[@]}"
    /usr/bin/jq -n --arg digest "$(checksum "$work/operations.a")" '{
        abi:"pipelang.native-dependency.v1",target:"linux-x64",
        cleanup_operations:["siblings_word_stop","siblings_stage_stop","siblings_device_stop","siblings_pool_prepare","siblings_semaphore_stop","siblings_fence_stop","siblings_linked_stop","siblings_command_stop","siblings_related_stop"],
        archives:[{path:"operations.a",sha256:$digest,operations:[
            "siblings_device_start","siblings_device_stop","siblings_pool_start","siblings_pool_prepare",
            "siblings_semaphore_start","siblings_semaphore_stop","siblings_fence_start","siblings_fence_stop",
            "siblings_single_fence","siblings_byte_fence","siblings_sample_fence","siblings_word_start","siblings_word_stop",
            "siblings_indexed_stage","siblings_indexed_read","siblings_stage","siblings_read_command","siblings_stage_stop",
            "siblings_borrowing_start","siblings_discard_start","siblings_array_start","siblings_array_discard",
            "siblings_linked_start","siblings_linked_stop","siblings_command_start","siblings_command_stop","siblings_related_start","siblings_related_stop","siblings_peer","siblings_byte_peer","siblings_submit_impl","siblings_submit","siblings_stats"]}]
    }' > "$work/native.json"
    "$sdk/bin/pipelang" build --project-root "$work/app" --source-root src --project-entry Entry.pipe \
        --entry SiblingProof.Entry.Run --source-libraries "$work/libraries.json" \
        --target linux-x64 --profile "$profile" --llc "$llc" --linker /usr/bin/ld \
        --native-dependencies "$work/native.json" --native-dependencies-sha256 "$(checksum "$work/native.json")" \
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --output "$work/proof-$profile"
    result=$(env -i "$work/proof-$profile")
    if [[ "$result" != 0 ]]; then
        printf 'Sibling frame/handle-reference proof failed at step %s (%s)\n' "$result" "$profile" >&2
        exit 1
    fi
    printf 'Sibling lineage, alias/stale/type guards, immutable refs, direct fences and reentry passed (%s).\n' "$profile"
done

reject_frame() {
    local entry=$1 name=$2 expected=$3 mutation=$4
    local stem="$work/refuse-$name"
    sed "$mutation" "$assets/$entry.pipe" > "$stem.pipe"
    if "$compiler" --source "$stem.pipe" --entry "NativeProof.Siblings.$entry.Run" \
        --target linux-x64 --profile debug --output "$stem.o" \
        --c-interop-cxx "$cxx" --c-interop-symbol checked_invalid_frame \
        --c-interop-operation invalid_frame --c-interop-include "$sdk/include" \
        --c-interop-include "$assets" > "$stem.log" 2>&1; then
        printf 'Unexpected frame admission for %s\n' "$name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}

reject_frame WordStart transient-string 'wordRef cannot share a transient ByteView' \
    's/WordInput(16, 8)/WordInput(24, 8)/; /ConstRef<cuint> words = 8;/a\        CString label = 16;
    /WordInput info = zeroed();/a\        info.label.SetString(asCString(payload));'
reject_frame WordStart external-byte-count "record's byte length field" \
    's/wordRef(payload, info.bytes)/wordRef(payload, payload.Length)/'
reject_frame WordStart wrong-word-input 'requires a ByteView' \
    's/wordRef(payload, info.bytes)/wordRef(info.bytes, info.bytes)/'
reject_frame WordStart wrong-word-type 'wordRef requires one cuint array' \
    's/ConstRef<cuint> words/ConstRef<cint> words/'
reject_frame SingleFence record-field-type 'Set requires a cint index and exact element type' \
    's/reading.samples.Set(1, result)/reading.samples.Set(1, reading)/'
reject_frame SingleFence record-field-index 'Set requires a cint index and exact element type' \
    's/reading.samples.Set(1, result)/reading.samples.Set(count, result)/'
reject_frame SingleFence record-field-view 'Set requires a local scalar-only record element' \
    's/reading.samples.Set(1, result)/reading.samples.Set(1, reading.samples.At(0))/'
reject_frame SingleFence record-field-pointer 'scalar-only record elements' \
    's/cint status = 0;/Ptr<Device> status = 0;/'
reject_frame SingleFence scalar-count 'scalarRef requires the declared integer type and matching count' \
    's/scalarRef(offset, count)/scalarRef(offset, mode)/'
reject_frame SingleFence scalar-type 'scalarRef requires the declared integer type and matching count' \
    's/scalarRef(offset, count)/scalarRef(count, count)/'
reject_frame SingleFence scalar-address 'scalarRef requires a preceding counted handleRef' \
    's/scalarRef(offset, count)/addressOf(offset)/'
reject_frame SingleFence scalar-unpaired 'invalid or duplicate C parameter offsets' \
    's/ConstRef<Ptr<Fence>> fences, ConstRef<culong> offsets/ConstRef<culong> offsets/'
reject_frame SingleFence omitted-count 'handleRef requires a live borrowed handle' \
    's/handleRef(fence.Child, count)/handleRef(fence.Child)/'
reject_frame SingleFence mismatched-count 'direct handleRef requires the matching preceding count' \
    's/handleRef(fence.Child, count)/handleRef(fence.Child, mode)/'
reject_frame SingleFence wrong-type 'direct handleRef requires the matching preceding count' \
    's/handleRef(fence.Child, count)/handleRef(fence.Owner, count)/'
reject_frame BytePeerFrame integer-float 'writeFloat32 requires a float32' \
    's/writeFloat32(fraction)/writeFloat32(observed)/'
reject_frame BytePeerFrame wide-float 'writeFloat32 requires a float32' \
    's/writeFloat32(fraction)/writeFloat32(0.5)/'
reject_frame BytePeerFrame primary-handle 'pointer metadata requires a matching linked child handle' \
    's/info.pool, source.Child/info.pool, lease.Child/'
reject_frame BytePeerFrame owner-handle 'pointer metadata requires a matching linked child handle' \
    's/info.pool, source.Child/info.pool, source.Owner/'
reject_frame JoinedFrame external-count 'metadata handleRef count must belong to its supplied record' \
    's/handleRef(wait.Child, submit.waitCount)/handleRef(wait.Child, stage)/'
reject_frame JoinedFrame excessive-views 'one through three sibling views' \
    's/LeaseView<CreateFence> fence, cint slot/LeaseView<CreateFence> fence, LeaseView<CreateFence> extra, cint slot/'
reject_frame JoinedFrame wrong-owner 'joined views require paired siblings with the same owner type' \
    's/LeaseView<CreateFence> fence/LeaseView<OpenDevice> fence/'
reject_frame SingleFence nonempty-first 'explicit zero count' \
    's/CheckInputs(fence.Owner, 0, null/CheckInputs(fence.Owner, 1, null/'
reject_frame SingleFence nonempty-second 'explicit zero count' \
    's/0, null, toCUInt(0), null/0, null, toCUInt(1), null/'
reject_frame SingleFence dynamic-second 'explicit zero count' \
    's/0, null, toCUInt(0), null/0, null, count, null/'
reject_frame SingleFence middle-record-pointer 'explicit zero count' \
    's/CheckInputs(fence.Owner, 0, null/CheckInputs(fence.Owner, 0, addressOf(result)/'
reject_frame SingleFence missing-middle-count 'invalid or duplicate C parameter samples' \
    's/cint readings, ConstRef<FenceReading>? samples/ConstRef<FenceReading>? samples/'
reject_frame SingleFence nonempty-null 'explicit zero count' \
    's/CheckOffsets(fence.Owner, toCUInt(0), null)/CheckOffsets(fence.Owner, toCUInt(1), null)/'
reject_frame SingleFence variable-null 'explicit zero count' \
    's/CheckOffsets(fence.Owner, toCUInt(0), null)/CheckOffsets(fence.Owner, count, null)/'
reject_frame SingleFence unchecked-offsets 'explicit zero count' \
    's/CheckOffsets(fence.Owner, toCUInt(0), null)/CheckOffsets(fence.Owner, toCUInt(0), addressOf(count))/'
printf 'Checked sibling and handle reference refusals passed.\n'
reject_frame ByteFence unsigned-offset 'scalar read requires a cint byte offset' \
    's/input.ReadCUInt(0)/input.ReadCUInt(input.Length)/'
reject_frame ByteFence missing-offset 'scalar read requires a ByteView and one cint byte offset' \
    's/input.ReadCUInt(0)/input.ReadCUInt()/'
reject_frame LinkedStart missing-payload 'linked starts require one through four paired resources and ByteView payload' \
    's/LeaseView<CreatePool> source, ByteView payload/LeaseView<CreatePool> source/'
reject_frame LinkedStart unpaired-source 'linked starts require one through four paired resources and ByteView payload' \
    's/LeaseView<CreatePool> source/LeaseView<OpenDevice> source/'
reject_frame LinkedStart wrong-field 'handle requires a matching opaque pointer field and live owner' \
    's/Ptr<Pool> pool = 0/Ptr<Fence> pool = 0/'
printf 'Checked byte reads and linked acquisition refusals passed.\n'
reject_frame PoolStart enum-before-start 'rememberEnum requires a successful paired lease start' \
    '/OwnedOut<Ptr<Pool>> pool = null;/i\        rememberEnum(lease, ChannelRight);'
reject_frame PoolStart enum-integer 'rememberEnum requires a lease start and an imported enum value' \
    's/rememberEnum(lease, ChannelRight)/rememberEnum(lease, 7)/'
reject_frame LinkedStart enum-type 'readEnum requires a paired view and an imported enum constant' \
    's/readEnum(source, ChannelLeft)/readEnum(source, 3)/'
printf 'Typed acquisition metadata refusals passed.\n'
reject_frame CommandStart command-escape 'C local requires its exact scalar type' \
    '/cint index = payload.ReadCInt/a\        Ptr<Command> escaped = commands.At(index);'
reject_frame CommandStart command-owner 'retained output locals require a paired owning lease frame' \
    's/retainedSlots(source)/retainedSlots(device)/'
reject_frame CommandStart command-mutation 'linked slots are read-only' \
    '/layout CommandInfo(8, 8)/s/(8, 8)/(16, 8)/;
     /Ptr<Command> command = 0;/a\        cuint count = 8;
     /CommandInfo info = zeroed();/a\        info.count.SetOutputCount(commands);'
reject_frame SingleFence reserved-numeric-parameter 'identifier is reserved' \
    's/cint mode/cint float32/'
reject_frame SingleFence reserved-unsigned-parameter 'identifier is reserved' \
    's/cint mode/cint uint32/'
reject_frame BorrowingStart reserved-parameter 'identifier is reserved' \
    's/ByteView payload/ByteView module/'
reject_frame BorrowingStart reserved-field 'identifier is reserved' \
    's/Ptr<Semaphore> module = 8/Ptr<Semaphore> class = 8/'
reject_frame BorrowingStart factory-cache 'optional factory handle requires the default null value' \
    's/device.Owner, null, toCUInt(1)/device.Owner, source.Child, toCUInt(1)/'
reject_frame BorrowingStart row-retained 'borrowed row requires a matching CallView child' \
    's/first.Child, "begin"/signal.Child, "begin"/'
reject_frame BorrowingStart row-type 'borrowed row requires a matching CallView child' \
    's/first.Child, "begin"/source.Child, "begin"/'
reject_frame BorrowingStart row-name 'borrowed row requires a constant string' \
    's/"begin"/null/'
reject_frame BorrowingStart borrowed-owner 'CallView requires a linked start with a retained sibling' \
    's/LeaseView<OpenDevice>/CallView<OpenDevice>/'
reject_frame BorrowingStart borrowed-order 'retained siblings must precede CallView parameters' \
    's/CallView<CreateSemaphore> second/LeaseView<CreateSemaphore> second/'
reject_frame BorrowingStart borrowed-limit 'linked starts support at most two CallView parameters' \
    's/LeaseView<CreateSemaphore> signal/CallView<CreateSemaphore> signal/'
reject_frame HandleArrayStart array-count 'handleArrayRef count must belong to its supplied record' \
    's/third.Child, info.count/third.Child, toCUInt(3)/'
reject_frame HandleArrayStart array-type 'handleArrayRef requires matching retained sibling children' \
    's/third.Child, info.count/source.Child, info.count/'
reject_frame HandleArrayStart array-alias 'handleArrayRef requires distinct sibling children' \
    's/third.Child, info.count/first.Child, info.count/'
reject_frame HandleArrayStart array-borrow 'handleArrayRef requires matching retained sibling children' \
    's/LeaseView<CreateSemaphore> third/CallView<CreateSemaphore> third/'
reject_frame HandleArrayStart array-limit 'linked starts require one through four paired resources' \
    's/ByteView payload/LeaseView<CreateSemaphore> fourth, ByteView payload/'
reject_frame RelatedStart related-handle-type 'pointer metadata requires a matching linked child handle' \
    's/info.pool, source.Child/info.pool, signal.Child/'
reject_frame RelatedStart related-count 'metadata handleRef count must belong to its supplied record' \
    's/handleRef(signal.Child, info.count)/handleRef(signal.Child, toCUInt(1))/'
printf 'Linked metadata and count refusals passed.\n'
reject_frame BytePeerFrame word-size 'word output requires its own preceding ByteLength' \
    's/words.ByteLength/toCULong(toCUInt(32))/'
reject_frame BytePeerFrame word-source 'word output requires its own preceding ByteLength' \
    '/FixedArray<culong,2>/a\        FixedArray<culong,3> other = zeroed();
     s/words.ByteLength/other.ByteLength/'
reject_frame BytePeerFrame word-type 'word output requires its own preceding ByteLength' \
    '/FixedArray<culong,2>/a\        FixedArray<cchar,16> other = zeroed();
     s/addressOf(words)/addressOf(other)/'
reject_frame BytePeerFrame word-budget 'native local arrays exceed 16384 bytes' \
    's/FixedArray<culong,2>/FixedArray<culong,2049>/'
reject_frame BytePeerFrame word-alias 'word output requires exclusive storage' \
    's/ErasedPtr<culong> words);/ErasedPtr<culong> words, culong extent, ErasedPtr<culong> second);/
     s/addressOf(words))/addressOf(words), words.ByteLength, addressOf(words))/'
printf 'Bounded word output refusals passed.\n'
reject_frame BytePeerFrame float-offset 'scalar read requires a cint byte offset' \
    's/input.ReadFloat32(1)/input.ReadFloat32(toCUInt(1))/'
reject_frame BytePeerFrame float-wide 'toFloat requires a cint or cuint scalar' \
    's/toFloat(input.ReadCInt(8))/toFloat(input.ReadCULong(0))/'
reject_frame BytePeerFrame float-direct 'toFloat32 requires a float scalar' \
    's/toFloat32(toFloat(input.ReadCUInt(4)))/toFloat32(input.ReadCUInt(4))/'
reject_frame BytePeerFrame snapshot-type 'table snapshot requires a matching local record' \
    '/VectorSample first = zeroed();/i\        MeasuredRow otherRow = zeroed();
     s/\[first, second\]/[first, otherRow]/'
reject_frame BytePeerFrame snapshot-pointer 'table snapshot requires a matching local record' \
    '/layout VectorSample(20, 4) {/a\        Ptr<Device> owner = 0;'
reject_frame BytePeerFrame snapshot-reference 'table snapshot requires a matching local record' \
    '/layout VectorSample(20, 4) {/a\        ConstRef<MeasuredRow> nested = 0;'
reject_frame BytePeerFrame table-literal 'tableRef count must belong to its supplied record' \
    's/tableRef(rows, table.count)/tableRef(rows, toCUInt(2))/'
reject_frame BytePeerFrame table-other 'tableRef count must belong to its supplied record' \
    '/MeasuredTable table = zeroed();/a\        MeasuredTable other = zeroed();
     s/tableRef(rows, table.count)/tableRef(rows, other.count)/'
reject_frame BytePeerFrame table-shape 'tableRef requires a matching initialized record array' \
    's/ConstRef<MeasuredRow> rows/ConstRef<cuint> rows/'
reject_frame BytePeerFrame slice-count 'byte input requires its matching Length argument' \
    's/body.Length, body/input.Length, body/'
reject_frame BytePeerFrame slice-offset 'ByteView slice requires a view, cint offset and cint length' \
    's/input.Slice(4, 4)/input.Slice(input.Length, 4)/'
reject_frame BytePeerFrame slice-local 'local ByteView requires a synchronous frame slice' \
    's/input.Slice(4, 4)/input/'
reject_frame WordStart slice-retained 'local ByteView requires a synchronous frame slice' \
    '/WordInput info = zeroed();/a\        ByteView local = payload.Slice(0, 4);'
reject_frame BytePeerFrame data-length 'byte data requires toInt of its matching Length' \
    's/body, toInt(body.Length)/body, toInt(input.Length)/'
reject_frame BytePeerFrame tail-swapped 'byte input requires its matching Length argument' \
    's/toCUInt(4), input.Length, input/input.Length, toCUInt(4), input/'
reject_frame BytePeerFrame tail-wide 'byte input requires its matching Length argument' \
    's/toCULong(input.Length), input/toCULong(toCUInt(8)), input/'
reject_frame BytePeerFrame tail-signed 'invalid or duplicate C parameter data' \
    's/cuint length, ConstBytes data/cint length, ConstBytes data/'
reject_frame BytePeerFrame tail-missing 'invalid or duplicate C parameter data' \
    's/Ptr<Device> device, cuint offset, cuint length, ConstBytes data/ConstBytes data/'
reject_frame BytePeerFrame bytes-first 'byte input requires its matching Length argument' \
    's/input, input.Length, toCUInt(12)/input, toCUInt(8), toCUInt(12)/'
reject_frame BytePeerFrame enum-value 'fixed scalar array requires its exact extent and element type' \
    's/\[MeasureLast, MeasureFirst\]/[MeasureLast, toCUInt(3)]/'
reject_frame BytePeerFrame enum-count 'fixed scalar array requires its exact extent and element type' \
    's/FixedArray<MeasureMode,2>/FixedArray<MeasureMode,3>/'
reject_frame BytePeerFrame enum-shape 'tableRef requires a matching initialized record array or enum array' \
    's/ConstRef<MeasureMode> modes/ConstRef<cuint> modes/'
printf 'Counted immutable record table refusals passed.\n'

reject_frame BytePeerFrame unsigned-word-offset 'scalar read requires a cint byte offset' \
    's/input.ReadCULong(0)/input.ReadCULong(input.Length)/'
reject_frame BytePeerFrame missing-word-offset 'scalar read requires a ByteView and one cint byte offset' \
    's/input.ReadCULong(0)/input.ReadCULong()/'
printf 'Unsigned long input offset refusals passed.\n'

bash "$(dirname "$0")/verify-mapped-bytes.sh" "$sdk" "$cxx" "$work/mapped" "$link_sdk" "$link_digest" "$llc"

reject_frame ReadCommand read-only-discard 'Discard requires a live writable staged slot' \
    '/stagedSlot(pool);/a\        slot.Discard();'
reject_frame StageCommand multiple-staged 'stagedSlot requires a checked single-handle frame' \
    's/Ptr<Command>,1/Ptr<Command>,2/g'
reject_frame PoolPrepare discard-batch 'Discard requires a live writable staged slot' \
    '/retainedSlots(pool);/a\        commands.Discard();'

reject_frame IndexedStageCommand indexed-zero 'stagedSlot capacity must be a literal' \
    's/stagedSlot(pool, index, 2)/stagedSlot(pool, index, 0)/'
reject_frame IndexedStageCommand indexed-wide 'stagedSlot capacity must be a literal' \
    's/stagedSlot(pool, index, 2)/stagedSlot(pool, index, 65)/'
reject_frame IndexedStageCommand indexed-runtime 'stagedSlot capacity must be a literal' \
    's/stagedSlot(pool, index, 2)/stagedSlot(pool, index, mode)/'
reject_frame IndexedReadCommand indexed-type 'stagedSlot index must be a cint' \
    's/stagedSlot(pool, index, 2)/stagedSlot(pool, toCUInt(index), 2)/'
reject_frame IndexedReadCommand indexed-readonly 'Discard requires a live writable staged slot' \
    '/stagedSlot(pool, index, 2);/a\            slot.Discard();'
