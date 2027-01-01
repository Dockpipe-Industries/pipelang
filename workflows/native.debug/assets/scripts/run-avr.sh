#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Only run the trusted harnesses from build-avr.sh in offline containment.
set -euo pipefail
export LC_ALL=C
scripts=$(cd "$(dirname "$0")" && pwd -P)
build=$1
qemu=$2
simavr=$3
objcopy=$4
proof=$5
mkdir "$proof"
sha256sum "$qemu" "$simavr" "$objcopy" > "$proof/tools.sha256"
"$qemu" --version > "$proof/version"

run_simavr() {
    local input=$1 name=$2 expected=$3 status=0
    "$objcopy" -I binary -O ihex "$input" "$name.hex"
    timeout -k 1 1 "$simavr" -m "$cpu" -f 16000000 "$name.hex" > "$name.simavr" 2>&1 || status=$?
    # A completed sample sequence or the timer timeout flushes a newline.
    test "$status" = 124
    grep -F $'\033[32m' "$name.simavr" > "$name.output"
    printf '\033[32m%s.\n' "$expected" | cmp - "$name.output"
}

check_qemu() {
    local name=$1 status=0 observed echo_pc
    observed=$(awk '$3=="observed" {print $1}' "$images/$name.symbols")
    echo_pc=$(awk '$3=="Legacy.Legacy.Echo" {print $1}' "$images/$name.symbols")
    timeout -k 1 1 "$qemu" -M "$machine" -display none -monitor none -serial "file:$name.uart" \
        -nic none -bios "$images/$name.bin" -d cpu -dfilter "0x$call+2,0x$echo_pc+2,0x$observed+2" \
        -D "$name.trace" 2> "$name.log" || status=$?
    test "$status" = 124
    bash "$scripts/verify-avr-trace.sh" "$name.trace" "$images/$name.symbols" "$cpu"
    bash "$scripts/test-avr-trace.sh" "$PWD/$name.trace" "$images/$name.symbols" "$cpu" \
        "$PWD/$name-controls" > "$name.controls"
    if cmp -s expected "$name.uart"; then
        echo pass > "$name.result"
    elif [[ "$name" == *-far ]] && cmp -s empty_bank "$name.uart"; then
        echo 'FAILED extended program-memory read' | tee "$name.result" >&2
        far_failed=1
    else
        echo "Unexpected UART output from $cpu $name" >&2
        exit 1
    fi
}

far_failed=0
for cpu in atmega328p atmega2560; do
    images="$build/avr-$cpu"
    (cd "$images" && sha256sum --check --status images.sha256)
    mkdir "$proof/avr-$cpu"
    cd "$proof/avr-$cpu"
    printf '001012220120\n' > expected
    printf '000000000000\n' > empty_bank
    profiles=(debug release)
    if [[ "$cpu" == atmega328p ]]; then
        machine=uno
        call=001020
    else
        machine=mega2560
        call=021020
        profiles+=(debug-far release-far)
    fi
    for profile in "${profiles[@]}"; do
        run_simavr "$images/$profile.bin" "$profile" 001012220120
        check_qemu "$profile"
    done
    for profile in debug release; do
        run_simavr "$images/$profile-timed.bin" "$profile-timed" 001012220120
    done
    run_simavr "$images/stopped.bin" stopped T
    # Change only the third sample. The pending state must disappear.
    input=release
    address=4096
    if [[ "$cpu" == atmega2560 ]]; then
        input=release-far
        address=135168
    fi
    cp "$images/$input.bin" changed.bin
    printf '\117' | dd of=changed.bin bs=1 seek=$((address + 2)) conv=notrunc status=none
    run_simavr changed.bin changed 000012220120
done
exit "$far_failed"
