#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
proof=$3
link_sdk=${4:?}
link_digest=${5:?}
llc=${6:?}
assets=$(cd "$(dirname "$0")/../static-units" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
project="$proof/project"
mkdir -p "$project/src"
cp "$assets/src/"*.pipe "$project/src/"
printf '{"tokens":135}\n' > "$proof/limit.json"
common=(--project-root "$project" --project-entry Entry.pipe --entry PacketConsumer.Entry.Run
    --target linux-x64 --llc "$llc" --executable --linker /usr/bin/ld
    --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")
refuse() {
    local name=$1
    local reason=$2
    shift 2
    if "$compiler" "${common[@]}" "$@" --output "$proof/$name" > "$proof/$name.log" 2>&1; then
        printf 'Unexpected static unit acceptance for %s\n' "$name" >&2
        exit 1
    fi
    test ! -e "$proof/$name"
    grep -F "$reason" "$proof/$name.log"
}
# Compare the smallest successful segment budget with the same calls
# compiled as a single source project. Replenishing it at a unit boundary
# would let the imported version complete at a lower limit.
minimum_steps() {
    local application=$1
    local low=1 high=1024 selected status output
    while ((low < high)); do
        selected=$(((low + high) / 2))
        status=0
        output=$(env -i "$application" "--evaluation-steps-per-segment=$selected" 2>&1) || status=$?
        if [[ $status == 0 && "$output" == 0 ]]; then
            high=$selected
        elif [[ $status == 1 && "$output" == "source evaluation budget exceeded" ]]; then
            low=$((selected + 1))
        else
            printf 'Unexpected evaluation outcome %s at %s steps: %s\n' "$status" "$selected" "$output" >&2
            return 1
        fi
    done
    if ((low == 1 || low == 1024)); then
        return 1
    fi
    printf '%s\n' "$low"
}

refuse combined 'aggregate module token resource budget exceeded' --resource-budget "$proof/limit.json"
refuse missing 'one reachable source fragment' --static-unit Missing
refuse entry 'cannot supply the consuming project entry' --static-unit PacketConsumer
for profile in debug release; do
    "$compiler" "${common[@]}" --profile "$profile" --static-unit CheckedPackets \
        --resource-budget "$proof/limit.json" --output "$proof/proof-$profile"
    result=$(env -i "$proof/proof-$profile")
    test "$result" = 0
    "$compiler" "${common[@]}" --profile "$profile" --output "$proof/combined-$profile"
    expected=$(minimum_steps "$proof/combined-$profile")
    actual=$(minimum_steps "$proof/proof-$profile")
    test "$actual" = "$expected"
    printf 'Nested calls shared the same %s-step minimum (%s).\n' "$actual" "$profile"
done
sed -i 's/Packet.Total(bytes)/Packet.Total(5)/' "$project/src/Entry.pipe"
refuse mismatch "no exact matching method overload for 'Total'" --static-unit CheckedPackets
cp "$assets/src/Entry.pipe" "$project/src/Entry.pipe"
sed -i 's/Packet.Total(bytes)/Packet.Read(bytes, 0)/' "$project/src/Entry.pipe"
refuse hidden "no exact matching method overload for 'Read'" --static-unit CheckedPackets
cp "$assets/src/Entry.pipe" "$project/src/Entry.pipe"
sed -i '/public Class Packet {/a\    private int state;' "$project/src/Packet.pipe"
refuse stateful 'one fieldless ordinary class' --static-unit CheckedPackets
cp "$assets/src/Packet.pipe" "$project/src/Packet.pipe"
sed -i '/public Class Packet {/a\    public Packet() {}' "$project/src/Packet.pipe"
refuse constructor 'synchronous static methods' --static-unit CheckedPackets
cp "$assets/src/Packet.pipe" "$project/src/Packet.pipe"
printf '{"tokens":88}\n' > "$proof/narrow.json"
refuse oversized 'token resource budget exceeded' --static-unit CheckedPackets --resource-budget "$proof/narrow.json"

values="$proof/values"
mkdir -p "$values/src"
cp "$(dirname "$assets")/unit-values/src/"*.pipe "$values/src/"
common=(--project-root "$values" --project-entry Entry.pipe --entry ValueConsumer.Entry.Run
    --target linux-x64 --llc "$llc" --executable --linker /usr/bin/ld
    --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")
units=(--static-unit ValueUnit.Parser --static-unit ValueUnit.Decoder)
for profile in debug release; do
    "$compiler" "${common[@]}" "${units[@]}" --profile "$profile" --output "$proof/values-$profile"
    observed=$(env -i "$proof/values-$profile")
    test "$observed" = 0
    printf 'Shared arrays, records, enums and typed result outcomes passed (%s).\n' "$profile"
done
cp "$values/src/Decoder.pipe" "$proof/optional-decoder.pipe"
sed -i 's/public Class Decoder/public model Class Decoder/; s/public static /public pure /g' "$values/src/Decoder.pipe"
for profile in debug release; do
    "$compiler" "${common[@]}" "${units[@]}" --profile "$profile" --output "$proof/optional-model-$profile"
    observed=$(env -i "$proof/optional-model-$profile")
    test "$observed" = 0
    printf 'Fieldless pure optional input, output and nested result outcomes passed (%s).\n' "$profile"
done
cp "$proof/optional-decoder.pipe" "$values/src/Decoder.pipe"
sed -i '/public Class Decoder {/a\    public static Decoder? Echo(Decoder? value) {\n        return value;\n    }\n' "$values/src/Decoder.pipe"
refuse optional-object 'static unit cannot transport object references' "${units[@]}"
cp "$proof/optional-decoder.pipe" "$values/src/Decoder.pipe"
sed -i '/public Class Decoder {/a\    public static Queue<int>? Echo(Queue<int>? value) {\n        return value;\n    }\n' "$values/src/Decoder.pipe"
refuse optional-unsupported 'unsupported static unit value type: Optional<Queue<int>>' "${units[@]}"
cp "$proof/optional-decoder.pipe" "$values/src/Decoder.pipe"
refuse duplicate "duplicate static unit selector" "${units[@]}" --static-unit ValueUnit.Parser
refuse ambiguous "selector must identify exactly one class" --static-unit ValueUnit
sed -i 's/Decoder.Read(Packet(/Decoder.Read(OtherPacket(/' "$values/src/Entry.pipe"
refuse nominal "no exact matching method overload for 'Read'" "${units[@]}"

rounding="$(dirname "$assets")/unit-rounding"
runtime="$sdk/share/pipelang-model/native-application"
for profile in debug release; do
    "$compiler" --project-root "$rounding" --project-entry Entry.pipe \
        --entry RoundingConsumer.Entry.Run --host-symbol proof_unit_rounding \
        --static-unit RoundingUnit.Conversion --target linux-x64 --llc "$llc" \
        --profile "$profile" --output "$proof/rounding-$profile.o"
    "$2" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread -frounding-math \
        -I"$sdk/include" "$rounding/TemporaryUnitRounding.cpp" "$proof/rounding-$profile.o" \
        "$runtime/libpipelang_native_app_runtime.a" -ldl -o "$proof/rounding-$profile"
    env -i /usr/bin/timeout 20 "$proof/rounding-$profile"
    printf 'Hosted helper preserved binary32 rounding guards (%s).\n' "$profile"
done

group="$(dirname "$assets")/unit-group"
common=(--project-root "$group" --project-entry Entry.pipe --entry PacketClient.Entry.Run
    --target linux-x64 --llc "$llc" --executable --linker /usr/bin/ld
    --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")
units=(--static-unit Packet.Encoding.Decoder,Packet.Words.Reader)
for profile in debug release; do
    "$compiler" "${common[@]}" "${units[@]}" --profile "$profile" --output "$proof/group-$profile"
    "$compiler" "${common[@]}" --profile "$profile" --output "$proof/ordinary-$profile"
    observed=$(env -i "$proof/group-$profile")
    test "$observed" = 0
    actualSteps=$(minimum_steps "$proof/group-$profile")
    expectedSteps=$(minimum_steps "$proof/ordinary-$profile")
    test "$actualSteps" = "$expectedSteps"
    printf 'Connected helpers share symbols and evaluation budget (%s).\n' "$profile"
done
refuse overlap "duplicate static unit selector" "${units[@]}" --static-unit Packet.Words.Reader
refuse disconnected "outside the entry import closure" --static-unit Packet.Words.Reader,Packet.Encoding.Decoder
refuse split "imported module was not supplied" --static-unit Packet.Encoding.Decoder --static-unit Packet.Words.Reader

# One emitted module owns its debug types. Preserve authored files,
# parameters and subprograms when several helpers share those types.
readelf --debug-dump=info "$proof/group-debug" > "$proof/group.info"
readelf --debug-dump=decodedline "$proof/group-debug" > "$proof/group.lines"
test "$(grep -c 'DW_AT_producer.*PipeLang$' "$proof/group.info")" = 1
grep -q 'DW_AT_name.*Packet.Encoding.Decoder.Scale$' "$proof/group.info"
grep -q 'DW_TAG_formal_parameter' "$proof/group.info"
grep -q 'DW_AT_name.*Packet.Words.Reader.Read$' "$proof/group.info"
for file in Decoder Reader Entry; do
    grep -q "$file.pipe" "$proof/group.lines"
done
printf 'Shared compilation unit retained helper locations and parameters.\n'

pure="$proof/pure"
mkdir -p "$pure/src"
cp "$group/src/"*.pipe "$pure/src/"
reader="$pure/src/Reader.pipe"
sed -i 's/public Class Reader/public model Class Reader/
    s/public static int Read/public pure int Read/
    s/return int.FromUInt32(bytes.At(0));/return Decode(bytes.At(0));/
    /^public model Class Reader {/a\    private pure int Decode(uint32 word) {\n        return int.FromUInt32(word);\n    }\n' "$reader"
common=(--project-root "$pure" --project-entry Entry.pipe --entry PacketClient.Entry.Run
    --target linux-x64 --llc "$llc" --executable --linker /usr/bin/ld
    --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")
for profile in debug release; do
    "$compiler" "${common[@]}" --profile "$profile" --output "$proof/model-ordinary-$profile"
    "$compiler" "${common[@]}" "${units[@]}" --profile "$profile" --output "$proof/model-unit-$profile"
    observed=$(env -i "$proof/model-unit-$profile")
    test "$observed" = 0
    actualSteps=$(minimum_steps "$proof/model-unit-$profile")
    expectedSteps=$(minimum_steps "$proof/model-ordinary-$profile")
    test "$actualSteps" = "$expectedSteps"
    printf 'Fieldless pure helper and nested call budgets passed (%s).\n' "$profile"
done
cp "$reader" "$proof/original-reader.pipe"
sed -i 's/public pure int Read/public int Read/' "$reader"
refuse effect 'fieldless model units require pure methods' "${units[@]}"
cp "$proof/original-reader.pipe" "$reader"
sed -i '/public model Class Reader {/a\    public Reader() {}' "$reader"
refuse initializer 'fieldless model units require pure methods' "${units[@]}"
cp "$proof/original-reader.pipe" "$reader"
sed -i '/public model Class Reader {/a\    private int state;' "$reader"
refuse stateful 'static unit requires one fieldless' "${units[@]}"
cp "$proof/original-reader.pipe" "$reader"
sed -i '/public Class Decoder {/a\    public static Reader Echo(Reader value) {\n        return value;\n    }\n' "$pure/src/Decoder.pipe"
refuse reference 'unsupported static unit value type' "${units[@]}"

receiver="$(dirname "$assets")/receiver-values"
for profile in debug release; do
    "$compiler" --project-root "$receiver" --project-entry Entry.pipe \
        --entry ReceiverValues.Entry.Run --host-symbol proof_receiver_values \
        --host-method Sequences --host-method Check --host-method CheckBranch --target linux-x64 --llc "$llc" \
        --profile "$profile" --output "$proof/receiver-$profile.o"
    "$2" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread -I"$sdk/include" \
        "$receiver/TemporaryReceiverValues.cpp" "$proof/receiver-$profile.o" \
        "$runtime/libpipelang_native_app_runtime.a" -ldl -o "$proof/receiver-$profile"
    env -i /usr/bin/timeout 30 "$proof/receiver-$profile"
    # Hosted debug keeps every charge, but shares one external relocation.
    readelf -rW "$proof/receiver-$profile.o" > "$proof/receiver-$profile.relocations"
    steps=$(awk '$5 == "pipelang_native_v19_step" { count++ } END { print count + 0 }' \
        "$proof/receiver-$profile.relocations")
    if [[ "$profile" == debug ]]; then
        test "$steps" -eq 1

        # Inspect the prelink object. The linked runtime has its own debug data.
        readelf -SW "$proof/receiver-debug.o" > "$proof/receiver.sections"
        if grep -Eq '[.]debug_pub(names|types)[[:space:]]' "$proof/receiver.sections"; then
            echo "Hosted receiver duplicated DWARF names in the bounded object" >&2
            exit 1
        fi
        readelf --debug-dump=info "$proof/receiver-debug.o" > "$proof/receiver.info"
        readelf --debug-dump=decodedline "$proof/receiver-debug.o" > "$proof/receiver.lines"
        grep -q 'DW_AT_name.*ReceiverValues.Entry.Run$' "$proof/receiver.info"
        grep -q 'DW_TAG_formal_parameter' "$proof/receiver.info"
        grep -q 'DW_AT_name.*[[:space:]]before$' "$proof/receiver.info"
        grep -Eq 'Entry[.]pipe[[:space:]]+[1-9][0-9]*[[:space:]]+0x' "$proof/receiver.lines"
        printf 'Hosted debug retained parameters, locals and lines without duplicate name indexes.\n'

    else
        test "$steps" -gt 1
    fi
    printf 'Hosted %s step relocations: %d\n' "$profile" "$steps"
    printf 'Hosted immutable array versions and queue/stack prefixes passed (%s).\n' "$profile"
done

# Large release receivers share only the external poll relocation.
# Execute the same receiver witness with a long, checked prefix.
large="$proof/large-receiver"
mkdir -p "$large/src"
cp "$receiver/src/"*.pipe "$large/src/"
awk '
    { print }
    /public int Run\(\)/ {
        print "        int prefix = 0;"
        for (i = 0; i < 1050; ++i)
            print "        prefix = prefix + 1;"
        print "        if (prefix != 1050)"
        print "            return -3;"
    }
' "$receiver/src/Entry.pipe" > "$large/src/Entry.pipe"
"$compiler" --project-root "$large" --project-entry Entry.pipe \
    --entry ReceiverValues.Entry.Run --host-symbol proof_receiver_values \
    --host-method Sequences --host-method Check --host-method CheckBranch --target linux-x64 --llc "$llc" \
    --profile release --output "$proof/large-release.o"
readelf -rW "$proof/large-release.o" > "$proof/large-release.relocations"
test "$(awk '$5 == "pipelang_native_v19_step" { count++ } END { print count + 0 }' \
    "$proof/large-release.relocations")" -eq 1
"$2" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread -I"$sdk/include" \
    "$receiver/TemporaryReceiverValues.cpp" "$proof/large-release.o" \
    "$runtime/libpipelang_native_app_runtime.a" -ldl -o "$proof/large-release"
env -i /usr/bin/timeout 30 "$proof/large-release"
printf 'Hosted large release receiver shared one step relocation.\n'

leaf="$(dirname "$assets")/scalar-leaf"
for profile in debug release; do
    "$compiler" --project-root "$leaf" --project-entry Entry.pipe --entry ScalarLeaf.Entry.Run \
        --host-symbol proof_scalar_leaf --host-method Empty --host-method Arithmetic \
        --target linux-x64 --llc "$llc" --profile "$profile" --output "$proof/scalar-leaf-$profile.o"
    "$2" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread -I"$sdk/include" \
        "$leaf/TemporaryScalarLeaf.cpp" "$proof/scalar-leaf-$profile.o" \
        "$runtime/libpipelang_native_app_runtime.a" -ldl -o "$proof/scalar-leaf-$profile"
    env -i /usr/bin/timeout 30 "$proof/scalar-leaf-$profile" > "$proof/scalar-leaf-$profile.out"
done
cmp "$proof/scalar-leaf-debug.out" "$proof/scalar-leaf-release.out"
printf 'Scalar leaf ticks, empty loops, arithmetic failures and cancellation matched every budget.\n'

modules="$proof/modules"
mkdir -p "$modules/src"
cp "$assets/modules/"*.pipe "$modules/src/"
common=(--project-root "$modules" --project-entry Entry.pipe --entry Client.Entry.Run
    --target linux-x64 --llc "$llc" --executable --linker /usr/bin/ld
    --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")
# The two module closures must each fit the limit, including imported signatures.
printf '{"tokens":165}\n' > "$proof/module-limit.json"
refuse module-combined 'aggregate module token resource budget exceeded' --resource-budget "$proof/module-limit.json"
refuse module-missing 'must name an imported module' --module-unit Unknown
refuse module-entry 'cannot supply the project entry' --module-unit Client
for profile in debug release; do
    "$compiler" "${common[@]}" --profile "$profile" --output "$proof/ordinary-$profile"
    "$compiler" "${common[@]}" --profile "$profile" --module-unit Totals \
        --resource-budget "$proof/module-limit.json" --output "$proof/module-$profile"
    observed=$(env -i "$proof/module-$profile")
    test "$observed" = 0
    expected=$(minimum_steps "$proof/ordinary-$profile")
    actual=$(minimum_steps "$proof/module-$profile")
    test "$actual" = "$expected"
    printf 'Separate stateful module shared %s steps (%s).\n' "$actual" "$profile"
done
sed -i 's/first.Advance(5)/first.Twice(5)/' "$modules/src/Entry.pipe"
refuse module-private "Entry.pipe:11: unknown or private object method" --module-unit Totals
cp "$assets/modules/Entry.pipe" "$modules/src/"
sed -i 's/return total;/return missingValue;/' "$modules/src/Accumulator.pipe"
refuse module-body "missingValue" --module-unit Totals

# Grow only the implementation. Its unchanged consumer signature still fits.
cp "$assets/modules/Accumulator.pipe" "$modules/src/"
for attempt in {1..7}; do
    sed -i '/return total;/i\        total = ArithmeticPolicy.Add(total, 0);' "$modules/src/Accumulator.pipe"
done
refuse module-closure 'Accumulator.pipe:1: aggregate module token resource budget exceeded' \
    --module-unit Totals --resource-budget "$proof/module-limit.json"

cp "$assets/modules/Accumulator.pipe" "$modules/src/"
printf '{"expressions":32}\n' > "$proof/module-expressions.json"
refuse module-expressions 'aggregate module expression resource budget exceeded' \
    --module-unit Totals --resource-budget "$proof/module-expressions.json"

# The implementation owns 127 declarations and imports one. The consumer
# imports only Accumulator from Totals and still pays for Arithmetic.
bounded=(--bounded-module-unit Totals)
refuse conflicting-units 'choose only one module unit' "${bounded[@]}" --module-unit Totals
for number in {1..126}; do
    printf 'public Class Detail%s { public static int Read() => %s; }\n' "$number" "$number"
done >> "$modules/src/Accumulator.pipe"
declaration_error='aggregate module declaration resource budget exceeded'
refuse aggregate-declarations "$declaration_error" --module-unit Totals
printf '{"declarations":127}\n' > "$proof/implementation-limit.json"
refuse implementation-declarations "$declaration_error" "${bounded[@]}" \
    --resource-budget "$proof/implementation-limit.json"
for profile in debug release; do
    "$compiler" "${common[@]}" "${bounded[@]}" --profile "$profile" --output "$proof/bounded-$profile"
    observed=$(env -i "$proof/bounded-$profile")
    test "$observed" = 0
    actualSteps=$(minimum_steps "$proof/bounded-$profile")
    expectedSteps=$(minimum_steps "$proof/ordinary-$profile")
    test "$actualSteps" = "$expectedSteps"
    printf 'Independent module closures preserved execution across 129 declarations (%s).\n' "$profile"
done

# A public return type contributes even if the caller never names it.
cp "$assets/modules/Accumulator.pipe" "$modules/src/"
printf 'public Class Detail { public int Read() => 1; }\n' >> "$modules/src/Accumulator.pipe"
sed -i '/private int total;/a\    private Detail Create() => new Detail();' "$modules/src/Accumulator.pipe"
printf '{"declarations":3}\n' > "$proof/interface-limit.json"
bounded+=("--resource-budget" "$proof/interface-limit.json")
"$compiler" "${common[@]}" "${bounded[@]}" --output "$proof/private-detail"
sed -i 's/private Detail Create/public Detail Create/' "$modules/src/Accumulator.pipe"
refuse interface-declarations "$declaration_error" "${bounded[@]}"
cp "$assets/modules/Accumulator.pipe" "$modules/src/"
sed -i 's/first.Advance(5)/first.Twice(5)/' "$modules/src/Entry.pipe"
refuse bounded-private 'unknown or private object method' "${bounded[@]}"
cp "$assets/modules/Entry.pipe" "$modules/src/"
sed -i 's/return total;/return missingValue;/' "$modules/src/Accumulator.pipe"
refuse bounded-body 'missingValue' "${bounded[@]}"

# Source closures fit separately. Specialization inserts a concrete record
# into the combined program alongside the three classes and the entry.
verify_generic_budget() {
    local project="$proof/generic-budget"
    local budget="$proof/generic-limit.json"
    local common=(--project-root "$project" --project-entry Entry.pipe --entry Client.Entry.Run
        --target linux-x64 --llc "$llc" --executable --linker /usr/bin/ld
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest"
        --bounded-module-unit Totals --resource-budget "$budget")
    mkdir -p "$project/src"
    cat > "$project/src/Totals.pipe" <<'PIPE'
module Totals;
public Class First { public static int One() => 1; }
public Class Second { public static int Two() => 2; }
public Class Third { public static int Three() => 3; }
PIPE
    cat > "$project/src/Values.pipe" <<'PIPE'
module Values;
public Record Box<T> { public T Value; }
PIPE
    cat > "$project/src/Entry.pipe" <<'PIPE'
module Client;
import Totals;
import Values;

public Class Entry {
    public static int Run() {
        var item = new Box<int> { Value = 42 };
        return item.Value - 42;
    }
}
PIPE
    printf '{"declarations":4}\n' > "$budget"
    refuse generic-limit 'closed generic type limit exceeded'
    printf '{"declarations":5}\n' > "$budget"
    "$compiler" "${common[@]}" --output "$proof/generic-entry"
    local observed
    observed=$(env -i "$proof/generic-entry")
    test "$observed" = 0
    printf 'Bounded module generic specialization respected the combined declaration limit.\n'
}
verify_generic_budget

# The two classes share a module identity and call across the implementation
# boundary. Both groups pay for the imported arithmetic policy and signatures.
cp "$assets/modules/Accumulator.pipe" "$modules/src/"
sed -i 's/ArithmeticPolicy.Add(value, value)/Doubling.Apply(value)/' "$modules/src/Accumulator.pipe"
cat > "$modules/src/Doubling.pipe" <<'PIPE'
module Totals;
import Arithmetic;

public Class Doubling {
    public static int Apply(int value) {
        return ArithmeticPolicy.Add(value, value);
    }
}
PIPE
for attempt in {1..20}; do
    sed -i '/return total;/i\        total = total + 0;' "$modules/src/Accumulator.pipe"
    sed -i '/return ArithmeticPolicy/i\        value = value + 0;' "$modules/src/Doubling.pipe"
done
printf '{"tokens":280}\n' > "$proof/part-limit.json"
unit=(--bounded-module-unit Totals)
part=("${unit[@]}" --module-part Doubling)
limit=(--resource-budget "$proof/part-limit.json")
refuse part-unsplit 'aggregate module token resource budget exceeded' "${unit[@]}" "${limit[@]}"
refuse part-orphan 'requires --bounded-module-unit' --module-part Doubling
refuse part-missing 'must name a class' "${unit[@]}" --module-part ArithmeticPolicy
refuse part-duplicate 'duplicate module part selector' "${part[@]}" --module-part Doubling
refuse part-empty 'must leave a primary implementation' "${part[@]}" --module-part Accumulator
for profile in debug release; do
    "$compiler" "${common[@]}" --profile "$profile" --output "$proof/joint-$profile"
    "$compiler" "${common[@]}" --profile "$profile" "${part[@]}" "${limit[@]}" --output "$proof/split-$profile"
    observed=$(env -i "$proof/split-$profile")
    test "$observed" = 0
    steps=$(minimum_steps "$proof/joint-$profile")
    actualSteps=$(minimum_steps "$proof/split-$profile")
    test "$actualSteps" = "$steps"
    printf 'Module implementation groups preserved %s steps (%s).\n' "$steps" "$profile"
done
for owner in Accumulator Doubling; do
    file="$modules/src/$owner.pipe"
    cp "$file" "$proof/$owner.original"
    sed -i 's/ + 0;/ + missingValue;/' "$file"
    refuse "part-invalid-$owner" "missingValue" "${part[@]}" "${limit[@]}"
    cp "$proof/$owner.original" "$file"
    for attempt in {1..14}; do
        sed -i '/return /i\        int extra'"$attempt"' = 0;' "$file"
    done
    refuse "part-limit-$owner" 'aggregate module token resource budget exceeded' "${part[@]}" "${limit[@]}"
    cp "$proof/$owner.original" "$file"
done
sed -i 's/public static int Apply/private static int Apply/' "$modules/src/Doubling.pipe"
refuse part-private 'private' "${part[@]}" "${limit[@]}"

# A returned aggregate owns its saved value across child scratch reuse.
copies="$proof/copies"
mkdir -p "$copies/src"
cp "$assets/copies/"*.pipe "$copies/src/"
for profile in debug release; do
    "$compiler" --project-root "$copies" --project-entry Entry.pipe --entry Snapshots.Entry.Run \
        --target linux-x64 --llc "$llc" --executable --linker /usr/bin/ld \
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" \
        --profile "$profile" --output "$proof/copies-$profile"
    observed=$(env -i "$proof/copies-$profile")
    test "$observed" = 0
    printf 'Aggregate return and scratch reuse passed (%s).\n' "$profile"
done

# Generated snapshot sessions own input and output bytes independently of the
# C++ caller, temporary HostedValue transport and hosted receiver lifetime.
snapshot_bytes="$(dirname "$assets")/snapshot-bytes"
reject_borrow() {
    local name=$1 selection=$2 expected=$3
    local stem="$proof/refuse-borrow-$name"
    jq ".borrowedBytes = $selection" "$snapshot_bytes/TemporaryBufferSession.json" > "$stem.json"
    if "$compiler" --project-root "$snapshot_bytes" --project-entry TemporaryBufferSession.pipe \
            --entry SnapshotBytes.TemporaryBufferSession --cpp-owner "$stem.json" \
            --output "$stem.hpp" > "$stem.log" 2>&1; then
        printf 'Unexpected accepted snapshot borrow %s\n' "$name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.hpp"
}
reject_borrow duplicate '["Measure", "Measure"]' 'duplicate snapshot byte method'
reject_borrow signature '["Reject"]' 'borrowed byte method requires a synchronous record and token'
reject_borrow unknown '["Other"]' 'snapshot borrowedBytes requires a selected secondary method'
"$compiler" --project-root "$snapshot_bytes" --project-entry TemporaryBufferSession.pipe \
    --entry SnapshotBytes.TemporaryBufferSession \
    --cpp-owner "$snapshot_bytes/TemporaryBufferSession.json" \
    --output "$proof/TemporarySnapshotBytes.hpp"
for profile in debug release; do
    "$compiler" --project-root "$snapshot_bytes" --project-entry TemporaryBufferSession.pipe \
        --entry SnapshotBytes.TemporaryBufferSession.Read --host-symbol snapshot_bytes_receiver \
        --host-method Store --host-method Reject --host-method Measure --host-method MeasureWith --target linux-x64 --llc "$llc" \
        --profile "$profile" --output "$proof/snapshot-bytes-$profile.o"
    flags=(-O0 -g)
    if [[ $profile == release ]]; then
        flags=(-O2)
    fi
    "$2" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread "${flags[@]}" \
        -I"$sdk/include" -I"$proof" "$snapshot_bytes/TemporarySnapshotBytes.cpp" \
        "$proof/snapshot-bytes-$profile.o" "$runtime/libpipelang_native_app_runtime.a" \
        -ldl -o "$proof/snapshot-bytes-$profile"
    env -i /usr/bin/timeout 30 "$proof/snapshot-bytes-$profile"
    printf 'Owned snapshot byte parameters, results, outcomes and limits passed (%s).\n' "$profile"
done
