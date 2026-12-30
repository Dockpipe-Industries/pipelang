#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

if [[ $# != 6 ]]; then
    echo "usage: $0 SDK MANIFEST_SHA256 TOOLCHAIN PROCESSOR QEMU NEW_BUILD_DIR" >&2
    exit 2
fi
sdk=$(realpath -e "$1")
pin=$2
toolchain=$(realpath -e "$3")
processor=$4
emulator=$(realpath -e "$5")
build=$6
root=$(cd "$(dirname "$0")/../../../.." && pwd -P)

case "$processor" in
    riscv64|riscv64gc) machine=EM_RISCV ;;
    aarch64) machine=EM_AARCH64 ;;
    *) echo "Unexpected processor $processor" >&2; exit 2 ;;
esac
[[ $pin =~ ^[0-9a-f]{64}$ ]]
mkdir "$build"
verify_sdk() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" \
        --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
}
verify_sdk
cmake -S "$root/tests/sdk-nested-async" -B "$build" \
    -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DCMAKE_PREFIX_PATH="$sdk" \
    -DEXPECTED_SDK="$pin" -DEXPECTED_PROCESSOR="$processor" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build "$build" --parallel 1 --verbose

# A single extracted member can hide the RV64 exception table link failure.
awk -F '\t' '
    $2 ~ /^libscaling_model_implementation\.a\(Implementation_[0-9]+\.cpp\.o\)$/ {
        members[$2] = 1
    }
    END {
        if (length(members) < 2) {
            print "Expected multiple generated archive members" > "/dev/stderr"
            exit 1
        }
    }
' "$build/extraction.tsv"

llvm-readobj --file-headers --program-headers "$build/scaling" > "$build/headers"
grep -Fq "Machine: $machine " "$build/headers"
grep -Fq 'Class: 64-bit' "$build/headers"
grep -Fq 'DataEncoding: LittleEndian' "$build/headers"
if grep -Eq 'Type: PT_(INTERP|DYNAMIC)' "$build/headers"; then
    echo "Expected a static executable" >&2
    exit 1
fi
if [[ $machine == EM_RISCV ]]; then
    grep -Fq EF_RISCV_FLOAT_ABI_DOUBLE "$build/headers"
    grep -Fq EF_RISCV_RVC "$build/headers"
fi
timeout 15 env -i "$emulator" "$build/scaling" > "$build/output" 2> "$build/stderr"
test ! -s "$build/stderr"
printf 'false success 2\ntrue success 2\n' | cmp - "$build/output"
verify_sdk
cat "$build/output"
