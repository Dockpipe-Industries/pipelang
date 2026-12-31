#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
compiler=$1
llc=$2
target=$3
proof=$4
assets=$(cd "$(dirname "$0")/.." && pwd -P)
source="$assets/InterruptProbe.pipe"
entry=NativeProof.Interrupt.InterruptProbe.Run
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llc" "$source" > inputs.sha256
"$compiler" --target "$target" --describe-target > target.json
pin=$(sha256sum < target.json | cut -d' ' -f1)
compile=("$compiler" --target "$target" --target-description "$PWD/target.json"
    --target-description-sha256 "$pin" --entry "$entry" --llc "$llc")
for profile in debug release; do
    "${compile[@]}" --profile "$profile" --source "$source" --interrupt-max-depth 4 --output "$PWD/$profile.o"
    test -s "$profile.o"
    sha256sum "$profile.o" >> objects.sha256
done

reject() {
    local name=$1 reason=$2
    shift 2
    if "$@" --output "$PWD/release.o" > "$name.log" 2>&1; then
        echo "Unexpected interrupt contract acceptance on $target for $name" >&2
        exit 1
    fi
    grep -F -- "$reason" "$name.log"
    sha256sum --check --status objects.sha256
}
probe=("${compile[@]}" --source "$source")
reject shallow "target $target interrupt exceeds call depth 3" "${probe[@]}" --interrupt-max-depth 3
grep -Fq 'InterruptProbe.Run -> NativeProof.Interrupt.InterruptProbe.Longer -> NativeProof.Interrupt.InterruptProbe.Bridge' shallow.log
grep -Fq 'InterruptProbe.pipe:12:' shallow.log
reject duplicate 'duplicate --interrupt-max-depth' "${probe[@]}" --interrupt-max-depth 1 --interrupt-max-depth 4
for value in 0 65 -1 4x 18446744073709551616; do
    reject "invalid-$value" 'requires 1 through 64' "${probe[@]}" --interrupt-max-depth "$value"
done
reject runtime 'requires a freestanding scalar object' "${probe[@]}" --interrupt-max-depth 4 --runtime
reject hosted 'requires a freestanding scalar object' "$compiler" --target linux-x64 --source "$source" \
    --entry "$entry" --llc "$llc" --interrupt-max-depth 4

sed 's/return 1;/return InterruptProbe.Leaf(input);/' "$source" > recursive.pipe
sed 's/pure int Leaf/int Leaf/' "$source" > effect.pipe
sed '0,/if (input > 0)/s//while (input > 0)/' "$source" > loop.pipe
sed '0,/if (input > 0)/s//if (SemaphoreSlim.Create(1, 1).Wait(1))/' "$source" > wait.pipe
sed '/public static pure int Leaf(int input) {/a\        var allocated = List<int>.Empty();' "$source" > collection.pipe
restricted=("${compile[@]}" --interrupt-max-depth 4 --source)
reject recursive 'cannot be recursive' "${restricted[@]}" "$PWD/recursive.pipe"
reject effect 'pure methods cannot call static effects' "${restricted[@]}" "$PWD/effect.pipe"
reject loop 'unsupported native scalar statement: while' "${restricted[@]}" "$PWD/loop.pipe"
reject wait 'pure methods cannot construct synchronization state' "${restricted[@]}" "$PWD/wait.pipe"
reject collection 'native scalar backend requires int or bool values' "${restricted[@]}" "$PWD/collection.pipe"
sha256sum --check --status inputs.sha256 objects.sha256

if [[ "$target" == xtensa-* ]]; then
    # Espressif LLVM emits ELF32 little-endian RELA entries of twelve bytes.
    readelf -SW release.o > sections.txt
    section_offset() {
        local offset
        offset=$(awk -v section="$1" '$3 == section {print $6}' sections.txt)
        [[ "$offset" =~ ^[a-f0-9]+$ ]]
        printf '%d' "$((16#$offset))"
    }
    literals=$(section_offset .literal)
    addresses=$(section_offset .rela.literal)
    loads=$(section_offset .rela.text)
    table=$(od -An --endian=little -tu4 -j32 -N4 release.o)
    index=$(awk '$3 == ".literal" {sub(/]/, "", $2); print $2}' sections.txt)
    [[ "$index" =~ ^[0-9]+$ ]]
    cat > substitute <<'SH'
#!/bin/sh
cat "$SUBSTITUTE"
SH
    chmod +x substitute
    corrupt() {
        local name=$1 position=$2 byte=$3 reason=$4
        export SUBSTITUTE="$PWD/$name.o"
        cp release.o "$SUBSTITUTE"
        printf '%b' "$byte" | dd of="$SUBSTITUTE" bs=1 seek="$position" conv=notrunc status=none
        reject "$name" "$reason" "$compiler" --target "$target" --source "$source" \
            --entry "$entry" --interrupt-max-depth 4 --llc "$PWD/substitute" --profile release
    }
    corrupt writable "$((table + index * 40 + 8))" '\x07' 'invalid Xtensa literal storage'
    corrupt nonzero "$literals" '\x01' 'invalid Xtensa literal storage'
    corrupt interior "$((addresses + 8))" '\x01' 'invalid Xtensa local function literal'
    corrupt wrong-kind "$((addresses + 4))" '\x14' 'invalid Xtensa local function literal'
    corrupt unaligned "$((loads + 8))" '\x01' 'invalid Xtensa literal load'
    corrupt bad-symbol "$((addresses + 7))" '\xff' 'invalid Xtensa relocation symbol'
fi
