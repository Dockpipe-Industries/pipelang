#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

compiler=$1
llc=$2
source=$3
proof=$4
linker=$5
emulator=$6
assets=$(cd "$(dirname "$0")/.." && pwd -P)
llvm=$(dirname "$llc")
mkdir "$proof"
cd "$proof"
arguments=(--source "$source" --entry Select.Selection.Select --target linux-rv64gc)
for profile in debug release; do
    "$compiler" "${arguments[@]}" --llc "$llc" --profile "$profile" --output "$proof/$profile.o"
    "$llvm/llvm-readobj" --file-headers --symbols "$profile.o" > "$profile.headers"
    grep -Fx 'Format: elf64-littleriscv' "$profile.headers"
    grep -F 'EF_RISCV_FLOAT_ABI_DOUBLE' "$profile.headers"
    grep -F 'EF_RISCV_RVC' "$profile.headers"
    grep -F 'Select.Selection.Select' "$profile.headers"
    "$llvm/llvm-readobj" --arch-specific "$profile.o" > "$profile.attributes"
    grep -E 'Value: rv64i[0-9p]+_m[0-9p]+_a[0-9p]+_f[0-9p]+_d[0-9p]+_c[0-9p]+' "$profile.attributes"
    "$llvm/llvm-nm" --undefined-only "$profile.o" > "$profile.undefined"
    test ! -s "$profile.undefined"
done
"$llvm/llvm-dwarfdump" --debug-info debug.o > debug.dwarf
grep -F 'Select.pipe' debug.dwarf
grep -w 'accepted' debug.dwarf

# Replace the backend output with the same machine and a different float
# calling convention. The ordinary target matcher must reject the object.
cat >soft-float <<'SH'
#!/bin/bash
set -euo pipefail
exec "$RV_TEST_LLC" -filetype=obj -mattr=+m,+a,+c -target-abi=lp64 -o -
SH
chmod +x soft-float
export RV_TEST_LLC="$llc"
if "$compiler" "${arguments[@]}" --llc "$proof/soft-float" --output "$proof/invalid.o" 2>abi.log; then
    exit 1
fi
grep -F 'LLVM did not produce a relocatable object for linux-rv64gc' abi.log
test ! -e invalid.o
if "$compiler" "${arguments[@]}" --llc "$llc" --runtime --output "$proof/runtime.o" 2>runtime.log; then
    exit 1
fi
grep -F 'native application runtime is unavailable for linux-rv64gc' runtime.log
test ! -e runtime.o
if "$compiler" "${arguments[@]}" --llc "$llc" --executable --output "$proof/app" 2>executable.log; then
    exit 1
fi
grep -F -- '--executable is unavailable for linux-rv64gc' executable.log
test ! -e app

if [[ -z "$emulator" ]]; then
    echo 'RV64 execution skipped. No emulator selected.'
    exit 0
fi
"$llvm/llvm-mc" -filetype=obj -triple=riscv64-unknown-linux-gnu \
    -mattr=+m,+a,+f,+d,+c,+zicsr,+zifencei -target-abi=lp64d "$assets/linux-rv64-entry.s" -o entry.o
for profile in debug release; do
    "$linker" -static -m elf64lriscv entry.o "$profile.o" -o "$profile-app"
    "$emulator" "./$profile-app"
done
