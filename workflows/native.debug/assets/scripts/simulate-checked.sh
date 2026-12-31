#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
build=${1:?Supply the checked arithmetic builds}
qemu=${2:?Supply qemu-system-avr}
simavr=${3:?Supply simavr}
proof=${4:?Supply a new absolute directory}
case ${5:-arithmetic} in
    arithmetic) count=48 size=28368 ;;
    consumer) count=8 size=24776 ;;
    *) echo 'Expected arithmetic or consumer' >&2; exit 2 ;;
esac
dots=$(printf '%*s' "$count" '' | tr ' ' '.')
mkdir "$proof"
cd "$proof"
"$qemu" --version > version
sha256sum "$qemu" "$simavr" > engines.sha256

run() {
    local name=$1 expected=$2 status=0
    timeout -k 1 2 "$qemu" -M "$machine" -display none -monitor none -nic none \
        -serial "file:$name.uart" -bios "$name.bin" 2> "$name.log" || status=$?
    test "$status" = 124
    printf '%s\n' "$expected" | cmp - "$name.uart"
    status=0
    timeout -k 1 2 "$simavr" -m "$cpu" -f 16000000 "$name.hex" > "$name.simavr" 2>&1 || status=$?
    test "$status" = 124
    grep -F $'\033[32m' "$name.simavr" > "$name.output"
    printf '\033[32m%s.\n' "$expected" | cmp - "$name.output"
    echo "$cpu $name $expected"
}

for cpu in atmega328p atmega2560; do
    machine=uno
    if [[ $cpu = atmega2560 ]]; then
        machine=mega2560
    fi
    input="$build/avr-$cpu"
    (cd "$input" && sha256sum --check --status programs.sha256)
    mkdir "$proof/$cpu"
    cd "$proof/$cpu"
    for profile in debug release; do
        cp "$input/$profile.bin" "$input/$profile.hex" .
        test "$(wc -c < "$profile.bin")" = "$size"
        run "$profile" "${dots}P"
    done
    # Flip a byte of the last expected result.
    cp release.bin wrong.bin
    printf '\177' | dd of=wrong.bin bs=1 seek=$((size - 1)) conv=notrunc status=none
    llvm-objcopy -I binary -O ihex wrong.bin wrong.hex
    run wrong "${dots%.}F"
done
cd "$proof"
sha256sum --check --status engines.sha256
