#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Offline ArduinoCore-renesas MINIMA build. No upload tool is invoked.
set -euo pipefail
export LC_ALL=C
tools=$1
proof=$2
profile=${3:-standard}
assets=$(cd "$(dirname "$0")/.." && pwd -P)
core="$tools/core/cores/arduino"
variant="$tools/core/variants/MINIMA"
prefix="$tools/gcc/bin/arm-none-eabi"
mkdir "$proof"
cd "$proof"
(
    cd "$tools"
    sha256sum -c <<'PINS'
71aa5d81f9455dbc2e8977b594963494e41466a8ed439a841b9d029b4aa31c8b  core.tar.bz2
96a029e2ae130a1210eaa69e309ea40463028eab18ba19c1086e4c2dafe69a6a  gcc.tar.bz2
0b0316053fde5a79f764695e8a2758fe051d0c7bbf5e19f82ad9af69328a62b0  core/boards.txt
214438bad88918258fd2b64c4253c26c9a8f59fb431ef01c3bab96f28452490a  core/platform.txt
3dab7568d5755e2f986d0978812a6747402c00bafdd57c25b850bef1586e4e46  core/variants/MINIMA/memory_regions.ld
f8ad11b0a477a889471fbd922be2d535f6df1e0162cb74d39b44adc16fcc9fd7  core/variants/MINIMA/fsp.ld
9c4c577e3fee212a3dab426457ff46e8b12f26b4196cc00aad24c6f206745f04  core/variants/MINIMA/libs/libfsp.a
49fe38876f00cd873a9e09889bda12d83b3b34fbb512c2f00d19dabd3b6bc28f  gcc/bin/arm-none-eabi-g++
PINS
)
sha256sum "$assets/UnoR4Alarm.cpp" "$assets/telemetry-samples.s" "$prefix-"{gcc,g++,ar} > inputs.sha256
export PATH="$tools/gcc/bin:$PATH"
"$prefix-g++" --version > version.txt
head -1 version.txt
machine=(-mcpu=cortex-m4 -mfloat-abi=hard -mfpu=fpv4-sp-d16)
includes=(-I"$core/api/deprecated" -I"$core/api/deprecated-avr-comp" -I"$core" -I"$variant"
    "-iprefix$tools/core" "@$variant/includes.txt")
common=(-c -Os -g3 -w -fsigned-char -ffunction-sections -fdata-sections "${machine[@]}"
    -DARDUINO=10819 -DARDUINO_MINIMA -DARDUINO_ARCH_RENESAS_UNO -DARDUINO_ARCH_RENESAS
    -DARDUINO_FSP -D_XOPEN_SOURCE=700)
flags=("${common[@]}" -mthumb -nostdlib -fno-builtin -DF_CPU=48000000 -DARDUINO_UNOR4_MINIMA
    "@$variant/defines.txt" -DCFG_TUSB_MCU=OPT_MCU_RAXXX -I"$core/tinyusb" "${includes[@]}")
case "$profile" in
    standard) ;;
    no-usb) flags+=(-DNO_USB) ;;
    *) echo "Unknown Uno R4 core profile" >&2; exit 1 ;;
esac
printf '%s\n' "$profile" > profile
cpp=("$prefix-g++" "${flags[@]}" -std=gnu++17 -fno-use-cxa-atexit -fno-rtti -fno-exceptions
    -DPROJECT_NAME=PipeLangAlarm)
"${cpp[@]}" "$assets/UnoR4Alarm.cpp" -o adapter.o
"$prefix-nm" -g adapter.o
"$prefix-gcc" "${common[@]}" -x assembler-with-cpp -mthumb "$assets/telemetry-samples.s" -o samples.o
find "$core" -type f \( -name '*.cpp' -o -name '*.c' -o -name '*.S' \) | sort > sources.txt
mkdir objects
while read -r source; do
    filename=${source#"$core/"}
    object="objects/${filename//\//_}.o"
    case "$source" in
        *.cpp) "${cpp[@]}" "$source" -o "$object" ;;
        *.c) "$prefix-gcc" "${flags[@]}" -std=gnu11 "$source" -o "$object" ;;
        *.S) "$prefix-gcc" "${common[@]}" -x assembler-with-cpp "${includes[@]}" "$source" -o "$object" ;;
    esac
done < sources.txt
"$prefix-ar" rcsD core.a objects/*.o
"${cpp[@]}" "$variant/variant.cpp" -o variant.o
for source in "$variant"/tmp_gen_c_files/*.c; do
    "$prefix-gcc" "${flags[@]}" -std=gnu11 "$source" -o "variant-$(basename "$source").o"
done
sha256sum adapter.o samples.o variant.o variant-*.o core.a > core.sha256
sha256sum --check --status inputs.sha256
