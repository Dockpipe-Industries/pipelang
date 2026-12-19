#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

expect_zero() {
    local output
    output=$("$@") || return $?
    if [[ "$output" != 0 ]]; then
        printf 'Expected 0 from %s, received %s\n' "$1" "$output" >&2
        return 1
    fi
}


sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../operation" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
link_sdk=${4:?}
link_digest=${5:?}
llc=${6:?}
mkdir -p "$work/app/src"
cp "$assets/Entry.pipe" "$assets/StreamProof.pipe" "$assets/StatusProof.pipe" "$assets/PairProof.pipe" \
    "$assets/SegmentProof.pipe" "$assets/ReferenceProof.pipe" "$assets/AllocatedOutputProof.pipe" "$work/app/src/"
"$cxx" -std=c++20 -Wall -Wextra -Werror -c "$assets/TemporaryCounter.cpp" -o "$work/counter.o"

"$cxx" -std=c++20 -Wall -Wextra -Werror -c "$assets/TemporaryStream.cpp" -o "$work/stream.o"
"$cxx" -std=c++20 -Wall -Wextra -Werror -c "$assets/TemporaryPair.cpp" -o "$work/pair.o"
"$cxx" -std=c++20 -Wall -Wextra -Werror -c "$assets/TemporaryReference.cpp" -o "$work/reference.o"
"$cxx" -std=c++20 -Wall -Wextra -Werror -c "$assets/TemporaryAllocatedOutput.cpp" -o "$work/allocated-output.o"

digest() {
    sha256sum "$1" | cut -d ' ' -f 1
}

compile_operation() {
    local name=$1 operation=$2
    "$compiler" --source "$assets/$name.pipe" --entry "NativeProof.Operation.$name.Run" \
        --target linux-x64 --profile "$profile" --output "$work/$name.o" \
        --c-interop-cxx "$cxx" --c-interop-symbol "checked_$operation" --c-interop-operation "$operation" \
        --c-interop-include "$sdk/include" --c-interop-include "$assets"
}

verify_segment_budget() {
    local app=$1 proof=$2
    local selected status invalidIndex=0
    local -a options
    mkdir "$proof"
    printf '%s\n' 'source evaluation budget exceeded' > "$proof/budget.expected"
    printf '%s\n' 'expected between 1 and 33554432 evaluation steps per segment' > "$proof/option.expected"
    printf '%s\n' '100000' > "$proof/success.expected"

    for selected in default 65536 1; do
        options=()
        if [[ "$selected" != default ]]; then
            options+=("--evaluation-steps-per-segment=$selected")
        fi
        status=0
        env -i "$app" 100000 "${options[@]}" > "$proof/$selected.stdout" 2> "$proof/$selected.stderr" || status=$?
        test "$status" -eq 1
        test ! -s "$proof/$selected.stdout"
        cmp "$proof/budget.expected" "$proof/$selected.stderr"
    done

    for selected in 2097152 33554432; do
        env -i "$app" 100000 "--evaluation-steps-per-segment=$selected" \
            > "$proof/$selected.stdout" 2> "$proof/$selected.stderr"
        cmp "$proof/success.expected" "$proof/$selected.stdout"
        test ! -s "$proof/$selected.stderr"
    done

    for selected in 0 -1 18446744073709551616 '' junk 33554433 1x; do
        status=0
        env -i "$app" 100000 "--evaluation-steps-per-segment=$selected" \
            > "$proof/invalid-$invalidIndex.stdout" 2> "$proof/invalid-$invalidIndex.stderr" || status=$?
        test "$status" -eq 64
        test ! -s "$proof/invalid-$invalidIndex.stdout"
        cmp "$proof/option.expected" "$proof/invalid-$invalidIndex.stderr"
        invalidIndex=$((invalidIndex + 1))
    done
    printf 'Explicit bounded segment evaluation passed for %s\n' "$app"
}

source_lib="$sdk/share/pipelang-model/libraries/native"
cat > "$work/libraries.json" <<REFERENCES
{
  "protocol": "pipelang.source-library-references.v1",
  "libraries": [{
    "root": "$source_lib",
    "descriptor": "library.json",
    "sha256": "$(digest "$source_lib/library.json")"
  }]
}
REFERENCES

runtime=libpipelang_native_app_runtime.so.19
shared="$work/shared"
if [[ -f "$sdk/share/pipelang-model/native-application/$runtime" ]]; then
    stage="$assets/../../../native.debug/assets/scripts/stage-linux-shared-sdk.sh"
    mkdir "$shared"
    /bin/bash "$stage" "$sdk" "$cxx" "$shared/plain"
    /bin/bash "$stage" --native-dependencies "$sdk" "$cxx" "$shared/sdk"
fi

for profile in debug release; do
    compile_operation AllocatedOutput allocated_output
    compile_operation AllocatedCounts allocated_counts
    compile_operation RecordQuery record_query
    compile_operation ReferenceStart reference_start
    compile_operation ReferenceMismatch reference_mismatch
    compile_operation ReferenceStop reference_stop
    compile_operation ReferenceCounts reference_counts
    compile_operation PairName pair_name
    compile_operation PairNameCount pair_name_count
    compile_operation PairLoss pair_loss
    compile_operation PairWide pair_wide
    compile_operation PairStart pair_start
    compile_operation PairAttach pair_attach
    compile_operation PairNamedAttach pair_named_attach
    compile_operation PairTableAttach pair_table_attach
    compile_operation PairIndexedAttach pair_indexed_attach
    compile_operation PairDetach pair_detach
    compile_operation PairFrame pair_frame
    compile_operation PairStop pair_stop
    compile_operation PairTrace pair_trace
    compile_operation NamedStart named_start
    compile_operation StatusStart status_start
    compile_operation StatusStop status_stop
    compile_operation StreamStart stream_start
    compile_operation StreamFrame stream_frame
    compile_operation StreamReleases stream_releases
    compile_operation CounterStart counter_start
    compile_operation CounterFrame counter_frame
    compile_operation CounterStop counter_stop
    compile_operation CloseCount close_count
    compile_operation CounterText counter_text
    /usr/bin/ar rcs "$work/operations.a" "$work/NamedStart.o" "$work/StatusStart.o" "$work/StatusStop.o" "$work/stream.o" "$work/StreamStart.o" \
        "$work/StreamFrame.o" "$work/StreamReleases.o" "$work/counter.o" "$work/CounterStart.o" \
        "$work/CounterFrame.o" "$work/CounterStop.o" "$work/CloseCount.o" "$work/CounterText.o" \
        "$work/pair.o" "$work/PairAttach.o" "$work/PairNamedAttach.o" "$work/PairTableAttach.o" "$work/PairIndexedAttach.o" "$work/PairDetach.o" "$work/PairStart.o" "$work/PairFrame.o" "$work/PairStop.o" "$work/PairTrace.o" \
        "$work/PairName.o" "$work/PairNameCount.o" "$work/PairLoss.o" "$work/PairWide.o" \
        "$work/reference.o" "$work/ReferenceStart.o" "$work/ReferenceMismatch.o" \
        "$work/ReferenceStop.o" "$work/ReferenceCounts.o" \
        "$work/allocated-output.o" "$work/AllocatedOutput.o" "$work/AllocatedCounts.o" "$work/RecordQuery.o"
    cat > "$work/native.json" <<MANIFEST
{
  "abi": "pipelang.native-dependency.v1",
  "target": "linux-x64",
  "cleanup_operations": ["pair_stop", "pair_detach", "status_stop", "status_start", "close_count"],
  "archives": [{
    "path": "operations.a",
    "sha256": "$(digest "$work/operations.a")",
    "operations": ["counter_start", "counter_frame", "counter_stop", "close_count", "counter_text",
      "stream_start", "stream_frame", "stream_releases", "status_start", "status_stop", "named_start",
      "pair_start", "pair_attach", "pair_named_attach", "pair_table_attach", "pair_indexed_attach", "pair_detach", "pair_frame", "pair_stop", "pair_trace", "pair_name", "pair_name_count", "pair_loss", "pair_wide",
      "reference_start", "reference_mismatch", "reference_stop", "reference_counts",
      "allocated_output", "allocated_counts", "record_query"]
  }]
}
MANIFEST
    if [[ "$profile" == debug ]]; then
        source "$assets/../scripts/verify-cleanup.sh"
    fi
    application=("$sdk/bin/pipelang" build --project-root "$work/app" --project-entry Entry.pipe \
        --source-libraries "$work/libraries.json" \
        --target linux-x64 --profile "$profile" --llc "$llc" --linker /usr/bin/ld \
        --native-dependencies "$work/native.json" --native-dependencies-sha256 "$(digest "$work/native.json")" \
        )
    build=("${application[@]}" --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")
    "${build[@]}" --entry OperationProof.AllocatedOutputProof.Run --output "$work/allocated-output-$profile"
    allocated_result=$(env -i "$work/allocated-output-$profile")
    if [[ "$allocated_result" != 0 ]]; then
        printf 'Allocated-output lifetime failed at step %s in %s\n' "$allocated_result" "$profile" >&2
        exit 1
    fi
    printf 'Allocated output cleanup and lexical record queries passed in %s\n' "$profile"
    "${build[@]}" --entry OperationProof.ReferenceProof.Run --output "$work/reference-$profile"
    reference_result=$(env -i "$work/reference-$profile")
    if [[ "$reference_result" != 0 ]]; then
        printf 'Status resource lease failed at step %s in %s\n' "$reference_result" "$profile" >&2
        exit 1
    fi
    printf 'Status resource references, identity mismatch, rollback and stale close passed in %s\n' "$profile"
    "${build[@]}" --entry OperationProof.SegmentProof.Run --output "$work/segment-$profile"
    verify_segment_budget "$work/segment-$profile" "$work/segment-static-$profile-checks"
    "${build[@]}" --entry OperationProof.PairProof.Run --output "$work/pair-$profile"
    pair_result=$(env -i "$work/pair-$profile")
    if [[ "$pair_result" != 0 ]]; then
        printf 'Paired parent/child lease failed at step %s in %s\n' "$pair_result" "$profile" >&2
        exit 1
    fi
    "${build[@]}" --entry OperationProof.PairProof.AbandonParent --output "$work/abandon-parent-$profile"
    expect_zero env -i "$work/abandon-parent-$profile"
    printf "Parent-only abandonment passed in %s\n" "$profile"
    printf 'Paired acquisition, rollback, signed cleanup and abandoned retirement passed in %s\n' "$profile"
    "${build[@]}" --entry OperationProof.StatusProof.Run --output "$work/status-$profile"
    status_result=$(env -i "$work/status-$profile")
    if [[ "$status_result" != 0 ]]; then
        printf 'Signed cleanup failed at step %s in %s\n' "$status_result" "$profile" >&2
        exit 1
    fi
    printf 'Signed cleanup, rollback, competing ticket types and stale close passed in %s\n' "$profile"
    "${build[@]}" --entry OperationProof.StreamProof.Run --output "$work/stream-$profile"
    stream_result=$(env -i "$work/stream-$profile")
    if [[ "$stream_result" != 0 ]]; then
        printf 'Checked stream failed at step %s in %s\n' "$stream_result" "$profile" >&2
        exit 1
    fi
    printf 'Independent identifiers and bounded byte views passed in %s\n' "$profile"
    "${build[@]}" --entry OperationProof.Entry.Run --output "$work/consumer-$profile"
    "${build[@]}" --entry OperationProof.Entry.Cancel --output "$work/cancel-$profile"
    "${build[@]}" --entry OperationProof.Entry.Worker --output "$work/worker-$profile"
    expect_zero "$work/worker-$profile"
    mkfifo "$work/ready-$profile"
    cancelled=$("$work/cancel-$profile" --cancel-body-on-readable-fd=9 9<> "$work/ready-$profile")
    if [[ "$cancelled" != 0 ]]; then
        printf 'Operation cancellation failed at step %s in %s\n' "$cancelled" "$profile" >&2
        exit 1
    fi
    result=$(env -i "$work/consumer-$profile")
    if [[ "$result" != 0 ]]; then
        printf 'Operation consumer failed at %s in %s\n' "$result" "$profile" >&2
        exit 1
    fi
    printf 'Worker refusal, cancelled publication and shutdown cleanup passed in %s\n' "$profile"
    printf 'Ordinary PipeLang checked operation consumer passed in %s\n' "$profile"

    if [[ -d "$shared/sdk" ]]; then
        /bin/bash "$assets/../scripts/verify-shared-operation.sh" "$shared" "$profile" "${application[@]}"
        cleanup_bundle="$work/cleanup-shared-$profile"
        mkdir -p "$cleanup_bundle/relocated"
        "${application[@]}" --linux-shared-runtime --entry OperationProof.StatusProof.Run \
            --link-sdk "$shared/sdk" --link-sdk-sha256 "$(<"$shared/sdk/link-sdk.sha256")" \
            --output "$cleanup_bundle/consumer"
        cmp "$shared/sdk/$runtime" "$cleanup_bundle/$runtime"
        cp "$cleanup_bundle/consumer" "$cleanup_bundle/$runtime" "$cleanup_bundle/relocated/"
        expect_zero env -i "$cleanup_bundle/relocated/consumer"
        printf 'Shared terminal resource cleanup passed in %s\n' "$profile"

        pair_bundle="$work/pair-shared-$profile"
        mkdir -p "$pair_bundle/relocated"
        "${application[@]}" --linux-shared-runtime --entry OperationProof.PairProof.Run \
            --link-sdk "$shared/sdk" --link-sdk-sha256 "$(<"$shared/sdk/link-sdk.sha256")" \
            --output "$pair_bundle/consumer"
        cmp "$shared/sdk/$runtime" "$pair_bundle/$runtime"
        readelf -lW "$pair_bundle/consumer" | grep -F GNU_EH_FRAME
        cp "$pair_bundle/consumer" "$pair_bundle/$runtime" "$pair_bundle/relocated/"
        expect_zero env -i "$pair_bundle/relocated/consumer"
        printf 'Shared paired lease relocation and shutdown cleanup passed in %s\n' "$profile"
        segment_bundle="$work/segment-shared-$profile"
        mkdir -p "$segment_bundle/relocated"
        "${application[@]}" --linux-shared-runtime --entry OperationProof.SegmentProof.Run \
            --link-sdk "$shared/sdk" --link-sdk-sha256 "$(<"$shared/sdk/link-sdk.sha256")" \
            --output "$segment_bundle/consumer"
        cmp "$shared/sdk/$runtime" "$segment_bundle/$runtime"
        cp "$segment_bundle/consumer" "$segment_bundle/$runtime" "$segment_bundle/relocated/"
        verify_segment_budget "$segment_bundle/relocated/consumer" "$work/segment-shared-$profile-checks"
        allocated_bundle="$work/allocated-shared-$profile"
        mkdir -p "$allocated_bundle/relocated"
        "${application[@]}" --linux-shared-runtime --entry OperationProof.AllocatedOutputProof.Run \
            --link-sdk "$shared/sdk" --link-sdk-sha256 "$(<"$shared/sdk/link-sdk.sha256")" \
            --output "$allocated_bundle/consumer"
        cmp "$shared/sdk/$runtime" "$allocated_bundle/$runtime"
        cp "$allocated_bundle/consumer" "$allocated_bundle/$runtime" "$allocated_bundle/relocated/"
        expect_zero env -i "$allocated_bundle/relocated/consumer"



    fi
done

refuse_operation() {
    local label=$1 source=$2 entry=$3 operation=$4 expected=$5
    local object="$work/$label.o"
    if "$compiler" --source "$source" --entry "$entry" --target linux-x64 --profile release \
        --output "$object" --c-interop-cxx "$cxx" --c-interop-symbol checked_invalid \
        --c-interop-operation "$operation" --c-interop-include "$sdk/include" \
        --c-interop-include "$assets" > "$work/$label.log" 2>&1; then
        printf 'Unexpectedly compiled %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$expected" "$work/$label.log"
    test ! -e "$object"
}

sed 's/asCString(name)/asCString(0)/' "$assets/NamedStart.pipe" > "$work/start-not-view.pipe"
refuse_operation start-not-view "$work/start-not-view.pipe" NativeProof.Operation.NamedStart.Run \
    invalid_start 'asCString requires a synchronous byte view'
sed 's/ByteView name/ByteView name, cint extra/' "$assets/NamedStart.pipe" > "$work/start-extra.pipe"
refuse_operation start-extra "$work/start-extra.pipe" NativeProof.Operation.NamedStart.Run \
    invalid_start 'unsupported C entry parameter ByteView'

refuse_operation operation-name "$assets/CounterStart.pipe" NativeProof.Operation.CounterStart.Run \
    BadName 'invalid native dependency operation'
refuse_operation reference-no-owner "$assets/ReferenceNoOwner.pipe" NativeProof.Operation.ReferenceNoOwner.Run \
    reference_invalid 'no owner'
sed 's/layout ProofReading(8, 4)/layout ProofReading(12, 4)/' "$assets/CounterFrame.pipe" > "$work/padded.pipe"
refuse_operation operation-padding "$work/padded.pipe" NativeProof.Operation.CounterFrame.Run \
    padded 'packet output requires a complete contiguous cint layout'
sed 's/CounterConnect("primary", initial)/CounterConnect(initial, initial)/' "$assets/StatusStart.pipe" > "$work/nonliteral.pipe"
refuse_operation operation-nonliteral "$work/nonliteral.pipe" NativeProof.Operation.StatusStart.Run \
    nonliteral 'CString input requires null or a text literal without embedded NUL'
sed 's/public static cint Run()/public static cint Run(Ptr<ProofCounter> unsafe)/; /include "TemporaryCounter.h";/a\    opaque ProofCounter;' \
    "$assets/CloseCount.pipe" > "$work/pointer.pipe"
refuse_operation operation-pointer "$work/pointer.pipe" NativeProof.Operation.CloseCount.Run \
    pointer 'checked operation requires zero parameters or one cint'
sed 's/writeCString(CounterLabel(mode));/CString text = CounterLabel(mode);/' \
    "$assets/CounterText.pipe" > "$work/borrowed.pipe"
refuse_operation operation-borrowed "$work/borrowed.pipe" NativeProof.Operation.CounterText.Run \
    borrowed 'borrowed C return requires immediate consumption'
sed 's/sample.initial = CounterInitial(lease.Owner);/writeCInt(1);/' \
    "$assets/CounterFrame.pipe" > "$work/mixed.pipe"
refuse_operation operation-mixed "$work/mixed.pipe" NativeProof.Operation.CounterFrame.Run \
    mixed 'record output cannot be mixed with packet writes'
sed 's/CounterTextInputs(null,/CounterTextInputs(mode,/' \
    "$assets/CounterText.pipe" > "$work/string-input.pipe"
refuse_operation operation-string-input "$work/string-input.pipe" NativeProof.Operation.CounterText.Run \
    input 'CString input requires null or a text literal'
sed 's/block, block.Length/block, toInt(block.Length)/' "$assets/StreamFrame.pipe" > "$work/unpaired.pipe"
refuse_operation operation-unpaired "$work/unpaired.pipe" NativeProof.Operation.StreamFrame.Run \
    unpaired 'byte input requires its matching Length argument'
sed 's/StreamRelease(handle);/StreamRelease(seed);/' "$assets/StreamStart.pipe" > "$work/replaced.pipe"
refuse_operation operation-replaced "$work/replaced.pipe" NativeProof.Operation.StreamStart.Run \
    replaced 'C argument type mismatch'
sed 's/ConstRef<StreamOptions>/Ref<StreamOptions>/' "$assets/StreamStart.pipe" > "$work/mutable.pipe"
refuse_operation operation-mutable "$work/mutable.pipe" NativeProof.Operation.StreamStart.Run \
    mutable 'C signature mismatch'

sed 's/writeCInt(rows.At(0).initial);/cuint flagsDuringBorrow = CounterFlags(mode);/' \
    "$assets/CounterText.pipe" > "$work/nested-foreign.pipe"
refuse_operation nested-foreign "$work/nested-foreign.pipe" NativeProof.Operation.CounterText.Run nested_foreign \
    'C calls are forbidden during a native borrow'

# A paired lease must preserve both the child identity and its original parent.
sed -e '/opaque PairOwner;/a\    constant culong PairNoChild;' \
    -e 's/ChildClose(owner, child)/ChildClose(owner, PairNoChild)/' \
    "$assets/PairStart.pipe" > "$work/pair-child-identity.pipe"
refuse_operation pair-child-identity "$work/pair-child-identity.pipe" NativeProof.Operation.PairStart.Run \
    pair_invalid 'numeric lease requires the original entry owner and returned identifier'
sed 's/ParentClose(owner);/ParentClose(mode);/' "$assets/PairStart.pipe" > "$work/pair-parent-identity.pipe"
refuse_operation pair-parent-identity "$work/pair-parent-identity.pipe" NativeProof.Operation.PairStart.Run \
    pair_invalid 'C argument type mismatch'

# Paired frames retain checked numeric and local-buffer admission.
sed 's/toCUInt(word)/toCUInt(flags)/' "$assets/PairFrame.pipe" > "$work/pair-narrow-type.pipe"
# Move the existing signed flag declaration before the rewritten narrowing expression.
sed -i '/clong flags = PairFlags(lease.Owner);/d; /culong word = PairWord(lease.Owner, mode);/a\        clong flags = PairFlags(lease.Owner);' \
    "$work/pair-narrow-type.pipe"
refuse_operation pair-narrow-type "$work/pair-narrow-type.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'checked narrowing requires a cint'
sed 's/addressOf(buffer), buffer.Length/addressOf(buffer), 3/' "$assets/PairFrame.pipe" > "$work/pair-buffer-length.pipe"
refuse_operation pair-buffer-length "$work/pair-buffer-length.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'buffer length'
sed 's/FixedArray<cchar, 4> buffer = zeroed()/FixedArray<cchar, 4> buffer = 0/' \
    "$assets/PairFrame.pipe" > "$work/pair-buffer-initializer.pipe"
refuse_operation pair-buffer-initializer "$work/pair-buffer-initializer.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'local character buffers require zeroed()'
sed 's/identifier != lease.Identifier/identifier < lease.Identifier/' \
    "$assets/PairFrame.pipe" > "$work/pair-identifier-order.pipe"
refuse_operation pair-identifier-order "$work/pair-identifier-order.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'C interop operators require owned scalars'

sed 's/asCString(name)/asCString(0)/' "$assets/PairName.pipe" > "$work/pair-name-input.pipe"
refuse_operation pair-name-input "$work/pair-name-input.pipe" NativeProof.Operation.PairName.Run \
    pair_invalid 'asCString requires a synchronous byte view'

sed 's/CStringTable names/ByteView names/' "$assets/PairTableAttach.pipe" > "$work/table-input.pipe"
refuse_operation table-input "$work/table-input.pipe" NativeProof.Operation.PairTableAttach.Run \
    table_invalid 'dynamic SetStrings requires a CStringTable'
sed 's/names.At(0)/names.At(true)/' "$assets/PairTableAttach.pipe" > "$work/table-index.pipe"
refuse_operation table-index "$work/table-index.pipe" NativeProof.Operation.PairTableAttach.Run \
    table_invalid 'SetString requires a CStringTable and cint index'

# External child-loss retirement is terminal and belongs only to paired frames.
sed '/endLease(lease);/d; s/return reason;/return endLeaseAfterChildLoss(lease, 17);/' \
    "$assets/StatusStop.pipe" > "$work/pair-loss-unpaired.pipe"
refuse_operation pair-loss-unpaired "$work/pair-loss-unpaired.pipe" NativeProof.Operation.StatusStop.Run \
    pair_invalid 'child loss requires a paired frame and a nonnegative cint result'
sed 's/endLeaseAfterChildLoss(lease, 17)/endLeaseAfterChildLoss(lease, -1)/' \
    "$assets/PairLoss.pipe" > "$work/pair-loss-negative.pipe"
refuse_operation pair-loss-negative "$work/pair-loss-negative.pipe" NativeProof.Operation.PairLoss.Run \
    pair_invalid 'child loss requires a paired frame and a nonnegative cint result'

sed 's/writeCULong(word)/writeCULong(flags)/' "$assets/PairWide.pipe" > "$work/pair-write-unsigned.pipe"
refuse_operation pair-write-unsigned "$work/pair-write-unsigned.pipe" NativeProof.Operation.PairWide.Run \
    pair_invalid 'writeCULong requires a culong'
sed 's/writeCLong(flags)/writeCLong(word)/' "$assets/PairWide.pipe" > "$work/pair-write-signed.pipe"
refuse_operation pair-write-signed "$work/pair-write-signed.pipe" NativeProof.Operation.PairWide.Run \
    pair_invalid 'writeCLong requires a clong'
sed 's/writeFloat(1.0000000000000002)/writeFloat(command)/' "$assets/PairWide.pipe" > "$work/pair-write-float.pipe"
refuse_operation pair-write-float "$work/pair-write-float.pipe" NativeProof.Operation.PairWide.Run \
    pair_invalid 'writeFloat requires a float'
sed 's/writeCUInt(mask)/writeCUInt(command)/' "$assets/PairWide.pipe" > "$work/pair-write-uint.pipe"
refuse_operation pair-write-uint "$work/pair-write-uint.pipe" NativeProof.Operation.PairWide.Run \
    pair_invalid 'writeCUInt requires a cuint'
sed 's/clong flags, cuint mask)/clong flags, cuint mask, cint extra)/' \
    "$assets/PairWide.pipe" > "$work/pair-wide-field-count.pipe"
refuse_operation pair-wide-field-count "$work/pair-wide-field-count.pipe" NativeProof.Operation.PairWide.Run \
    pair_invalid 'checked lease operation requires a returned handle, void or cint release and a supported payload'

/bin/bash "$assets/../scripts/verify-hosted-operation.sh" "$sdk" "$cxx" "$work/hosted-operation" "$llc"

# Output allocations cannot alias another slot or leak a typed view out of its scope.
sed -e '/OwnedOut<byte,culong> data = null;/a\        OwnedOut<byte,culong> other = null;' \
    -e 's/ReleaseBytes(data)/ReleaseBytes(other)/' \
    "$assets/AllocatedOutput.pipe" > "$work/allocated-wrong-slot.pipe"
refuse_operation allocated-wrong-slot "$work/allocated-wrong-slot.pipe" NativeProof.Operation.AllocatedOutput.Run \
    allocated_invalid 'finally must release exactly the acquired output slot'
sed 's/OwnedOut<byte,culong> data = null/OwnedOut<byte,cint> data = null/' \
    "$assets/AllocatedOutput.pipe" > "$work/allocated-wrong-type.pipe"
refuse_operation allocated-wrong-type "$work/allocated-wrong-type.pipe" NativeProof.Operation.AllocatedOutput.Run \
    allocated_invalid 'expected an unused owned output slot of the declared type'
sed 's/OwnedOut<byte,culong> data = null/OwnedOut<byte,culong> data = 0/' \
    "$assets/AllocatedOutput.pipe" > "$work/allocated-initializer.pipe"
refuse_operation allocated-initializer "$work/allocated-initializer.pipe" NativeProof.Operation.AllocatedOutput.Run \
    allocated_invalid 'owned output slots must start null'
sed 's/writeCULong(words.At(index));/culong escaped = words;/' \
    "$assets/AllocatedOutput.pipe" > "$work/allocated-escape.pipe"
refuse_operation allocated-escape "$work/allocated-escape.pipe" NativeProof.Operation.AllocatedOutput.Run \
    allocated_invalid 'C local requires its exact scalar type'
sed '/cint status = 1;/a\        borrow (View<culong> premature = data, 0, 4) {}' \
    "$assets/AllocatedOutput.pipe" > "$work/allocated-before-acquire.pipe"
refuse_operation allocated-before-acquire "$work/allocated-before-acquire.pipe" NativeProof.Operation.AllocatedOutput.Run \
    allocated_invalid 'borrow must come from a live acquired record'
sed '/if (status != 0)/i\        writeCULong(words.At(0));' \
    "$assets/AllocatedOutput.pipe" > "$work/allocated-expired.pipe"
refuse_operation allocated-expired "$work/allocated-expired.pipe" NativeProof.Operation.AllocatedOutput.Run \
    allocated_invalid 'unknown or expired C interop name words'

# A synchronous identifier binding copies only the selected local record.
sed 's/words.Set(0, toCLong(mode))/words.Set(0, mode)/' \
    "$assets/PairFrame.pipe" > "$work/pair-field-element.pipe"
refuse_operation pair-field-element "$work/pair-field-element.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'Set requires a cint index and exact element type'
sed 's/words.Set(0, toCLong(mode))/words.Set(toCLong(0), toCLong(mode))/' \
    "$assets/PairFrame.pipe" > "$work/pair-field-index.pipe"
refuse_operation pair-field-index "$work/pair-field-index.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'Set requires a cint index and exact element type'
sed 's/addressWithIdentifier(record, record.nested.child, lease.Identifier)/addressWithIdentifier(mode, record.nested.child, lease.Identifier)/' \
    "$assets/PairFrame.pipe" > "$work/pair-bind-target.pipe"
refuse_operation pair-bind-target "$work/pair-bind-target.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'addressWithIdentifier requires a local record and synchronous reference'
sed -e '/PairOuter record = zeroed();/a\        PairOuter other = zeroed();' \
    -e 's/addressWithIdentifier(record, record.nested.child, lease.Identifier)/addressWithIdentifier(record, other.nested.child, lease.Identifier)/' \
    "$assets/PairFrame.pipe" > "$work/pair-bind-storage.pipe"
refuse_operation pair-bind-storage "$work/pair-bind-storage.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'identifier field must belong to the supplied record'
sed 's/addressWithIdentifier(record, record.nested.child, lease.Identifier)/addressWithIdentifier(record, record.nested.words, lease.Identifier)/' \
    "$assets/PairFrame.pipe" > "$work/pair-bind-field.pipe"
refuse_operation pair-bind-field "$work/pair-bind-field.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'identifier field must belong to the supplied record'
sed 's/addressWithIdentifier(record, record.nested.child, lease.Identifier)/addressWithIdentifier(record, record.nested.child, word)/' \
    "$assets/PairFrame.pipe" > "$work/pair-bind-source.pipe"
refuse_operation pair-bind-source "$work/pair-bind-source.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'identifier requires a matching unsigned field and live lease'

# Typed scalar element input preserves count units and the exact literal shape.
sed 's/PairHints(lease.Owner, hints, hints.Length)/PairHints(lease.Owner, hints, 5)/' \
    "$assets/PairFrame.pipe" > "$work/pair-hints-length.pipe"
refuse_operation pair-hints-length "$work/pair-hints-length.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'element input requires a fixed array and its matching Length'
sed 's/PairHints(lease.Owner, hints, hints.Length)/PairHints(lease.Owner, buffer, buffer.Length)/' \
    "$assets/PairFrame.pipe" > "$work/pair-hints-element.pipe"
refuse_operation pair-hints-element "$work/pair-hints-element.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'element input requires a fixed array and its matching Length'
sed 's/\[PairNoChild, PairHint, PairNoChild, PairWideHint, PairHint\]/[PairNoChild, PairHint, PairNoChild, PairWideHint]/' \
    "$assets/PairFrame.pipe" > "$work/pair-hints-extent.pipe"
refuse_operation pair-hints-extent "$work/pair-hints-extent.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'fixed scalar array requires its exact extent and element type'
sed 's/\[PairNoChild, PairHint, PairNoChild, PairWideHint, PairHint\]/[PairNoChild, mode, PairNoChild, PairWideHint, PairHint]/' \
    "$assets/PairFrame.pipe" > "$work/pair-hints-initializer.pipe"
refuse_operation pair-hints-initializer "$work/pair-hints-initializer.pipe" NativeProof.Operation.PairFrame.Run \
    pair_invalid 'fixed scalar array requires its exact extent and element type'

/bin/bash "$(dirname "$0")/verify-byte-graph-launcher.sh" "$sdk" "$cxx" "$work/byte-graph" "$link_sdk" "$link_digest" "$llc"

sed 's/cint group, cint index/cuint group, cint index/;s/group != 5/group != toCUInt(5)/' \
    "$assets/PairIndexedAttach.pipe" > "$work/unsigned-selector.pipe"
refuse_operation unsigned-selector "$work/unsigned-selector.pipe" NativeProof.Operation.PairIndexedAttach.Run \
    indexed_invalid 'checked lease view start supports'
