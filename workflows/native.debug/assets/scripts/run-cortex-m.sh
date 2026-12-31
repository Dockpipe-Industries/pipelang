#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Execute only freshly built, trusted test harnesses in offline containment.
set -euo pipefail
export LC_ALL=C
build=$1
emulator=$2
proof=$3
mkdir "$proof"
sha256sum "$emulator" > "$proof/emulator.sha256"
"$emulator" --version > "$proof/version"

boot() {
    local image=$1 name=$2
    timeout 8 "$emulator" -machine "$machine" -nodefaults -display none -monitor none -serial none \
        -chardev "file,id=test,path=$name.trace" -semihosting-config enable=on,target=native,chardev=test \
        -d int -D "$name.interrupts" -icount shift=0,sleep=off -kernel "$image" > "$name.log" 2>&1
}

for target in thumbv6m-none thumbv7em-none-eabihf; do
    if [[ "$target" == thumbv6m-none ]]; then
        # Only ARMv6-M common instructions are exercised on this M0 model.
        machine=microbit
    else
        machine=mps2-an386
    fi
    mkdir "$proof/$target"
    cd "$proof/$target"
    printf '%s\n' "$machine" > machine
    images="$build/$target"
    (cd "$images" && sha256sum --check --status images.sha256)
    for profile in debug release; do
        # Two 32-byte exception frames plus 8 and 16 bytes of handler
        # saves and 16 bytes of scalar locals. M0+ debug saves r4 and lr.
        watermark=104
        if [[ "$target" == thumbv6m-none && "$profile" == debug ]]; then
            watermark=112
        fi
        for format in elf bin; do
            name="$profile-$format"
            boot "$images/$profile.$format" "$name"
            printf '001012220120\n%03x\n' "$watermark" | cmp - "$name.trace"
            grep -Fxq 'Loaded reset SP 0x20004000 PC 0x41 from vector table' "$name.interrupts"
            awk '
                /taking pending nonsecure exception/ {
                    if ($NF == 14 && !service && !ticks)
                        service = 1
                    else if ($NF == 15 && service == 1 && !active)
                        active = 1
                    else
                        exit 1
                }
                /^Exception return:/ {
                    if ($5 == "fffffff1" && $NF == 15 && active) {
                        ticks++
                        active = 0
                    } else if ($5 == "fffffff9" && $NF == 14 && service == 1 && !active && ticks == 12) {
                        service = 2
                    } else {
                        exit 1
                    }
                }
                END { if (service != 2 || ticks != 12 || active) exit 1 }
            ' "$name.interrupts"
            echo "$target $name verified 12 nested interrupts and $watermark stack bytes"
        done
    done
    status=0
    boot "$images/broken.elf" broken || status=$?
    test "$status" -eq 1
    test ! -s broken.trace
    grep -Fq 'previous exception 15' broken.interrupts
    grep -Fq 'handling as semihosting call 0x18' broken.interrupts
    printf '%s\n' "$status" > broken.status
    boot "$images/release.elf" restart
    cmp release-elf.trace restart.trace
    (cd "$images" && sha256sum --check --status images.sha256)
done
sha256sum --check --status "$proof/emulator.sha256"
