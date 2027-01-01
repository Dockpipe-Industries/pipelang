#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
dependencies=$1
tools=$2
input=$3
proof=$4
assets=$(cd "$(dirname "$0")/.." && pwd -P)
board="$assets/stm32"
kernel="$dependencies/FreeRTOS-Kernel"
port="$kernel/portable/GCC/ARM_CM4F"
device="$dependencies/cmsis-device-f4"
templates="$device/Source/Templates"
prefix="$tools/gcc/bin/arm-none-eabi"
export PATH="$tools/gcc/bin:$PATH"
mkdir "$proof"
cd "$proof"
(
    cd "$dependencies"
    sha256sum --check <<'PINS'
31e570365bc3feb7fbbfa36b93cbc4e2da22f4d02801a1b1513b0f25594f1cea  FreeRTOS-Kernel.tar.gz
7b70f5e3613eac5472426b206765620aa4192d96df1f21a3a5d84ea999f70c41  cmsis-device-f4.tar.gz
9f7f0080795b1635b82d9f7b084d37011866cd78365749997391ba0f9602f9fe  CMSIS_5.tar.gz
PINS
)
printf '%s  %s\n' 96a029e2ae130a1210eaa69e309ea40463028eab18ba19c1086e4c2dafe69a6a "$tools/gcc.tar.bz2" | sha256sum -c -
verify_tree() {
    local directory=$1 expected=$2
    (
        cd "$dependencies/$directory"
        find . -type l -print > "$proof/$directory.links"
        test ! -s "$proof/$directory.links"
        find . -type f -print0 | sort -z | xargs -0 sha256sum > "$proof/$directory.sha256"
    )
    printf '%s  %s\n' "$expected" "$directory.sha256" | sha256sum -c -
}
verify_tree FreeRTOS-Kernel ef4f1a2db75bb4cd2beddf50d96c5cb784abfcd871aad44f871c987c4c9f5666
verify_tree cmsis-device-f4 9aeb5e146a9208fcd4e39a6e1bf7b480b1511ec5b7d0032a5b0e8f551086e6d7
verify_tree CMSIS_5 efe984860c2027708b4b1e851724fe4b03b782ac68236ac93340c58b3297bcf6
machine=(-mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16)
common=("${machine[@]}" -c -Os -g -ffreestanding -fno-common -ffunction-sections
    -fdata-sections -DSTM32F401xE -DUSER_VECT_TAB_ADDRESS
    -I"$dependencies/CMSIS_5/CMSIS/Core/Include" -I"$device/Include"
    -I"$board" -I"$kernel/include" -I"$port")
compile=("$prefix-gcc" "${common[@]}" -std=gnu11)
adapter=("$prefix-g++" "${common[@]}" -std=gnu++17 -fno-exceptions -fno-rtti -Wall -Wextra -Werror)
sha256sum "$board/"{f401.ld,FreeRTOSConfig.h,AlarmProbe.cpp,AlarmProbe.h,FramePool.h,FrameProbe.cpp} "$assets/telemetry-samples.s" \
    "$templates/gcc/startup_stm32f401xe.s" "$templates/system_stm32f4xx.c" \
    "$kernel/"{tasks,list,queue}.c "$port/port.c" "$prefix-"{gcc,g++,ld,nm,objcopy} \
    "$input/"{debug,release}.o > inputs.sha256
"$prefix-gcc" "${machine[@]}" -c "$templates/gcc/startup_stm32f401xe.s" -o startup.o
"$prefix-gcc" "${machine[@]}" -c "$assets/telemetry-samples.s" -o samples.o
"${compile[@]}" "$templates/system_stm32f4xx.c" -o system.o
for source in "$kernel"/{tasks,list,queue}.c "$port/port.c"; do
    "${compile[@]}" "$source" -o "$(basename "$source" .c).o"
done
init=$("$prefix-gcc" "${machine[@]}" -print-file-name=crti.o)
end=$("$prefix-gcc" "${machine[@]}" -print-file-name=crtn.o)
verify_vector() {
    local slot=$1 symbol=$2 address expected
    address=$(awk -v symbol="$symbol" '$3 == symbol { print $1 }' "$name.symbols")
    [[ "$address" =~ ^[0-9a-f]+$ ]]
    expected=$((16#$address))
    if ((slot != 0)); then
        expected=$((expected + 1))
    fi
    test "$(od -An --endian=little -tu4 -j "$((slot * 4))" -N4 "$name.bin")" -eq "$expected"
}
for variant in bare rtos broken pool leak guard; do
    flags=()
    objects=()
    if [[ $variant == rtos || $variant == broken ]]; then
        flags+=(-DUSE_RTOS)
        objects+=(tasks.o list.o queue.o port.o)
    elif [[ $variant == pool || $variant == leak || $variant == guard ]]; then
        flags+=(-DUSE_FRAME_POOL)
        if [[ $variant == leak ]]; then
            flags+=(-DLEAK_ON_FAILURE)
        elif [[ $variant == guard ]]; then
            flags+=(-DDAMAGE_GUARD)
        fi
        "${adapter[@]}" -fstack-usage "${flags[@]}" \
            "$board/FrameProbe.cpp" -o "$variant-frames.o"
        # These are per-function limits, excluding callees and exception entry.
        awk -F '\t' '
            $3 != "static" || $2 !~ /^[0-9]+$/ || $2 > 32 { exit 1 }
            $1 ~ /processBatch\(/ { recursive = 1 }
            $1 ~ /SysTick_Handler\(\)$/ { interrupt = 1 }
            END { if (!recursive || !interrupt) exit 1 }
        ' "$variant-frames.su"
        objects+=("$variant-frames.o")
    fi
    if [[ $variant == broken ]]; then
        flags+=(-DOMIT_CLEANUP)
    fi
    "${adapter[@]}" "${flags[@]}" "$board/AlarmProbe.cpp" -o "$variant.o"
    for profile in debug release; do
        name="$variant-$profile"
        link=("$prefix-gcc" "${machine[@]}" -nostartfiles --specs=nano.specs "-Wl,--gc-sections,-z,noexecstack"
            -T "$board/f401.ld" startup.o "$init" "$end" system.o samples.o "$variant.o"
            "${objects[@]}" "$input/$profile.o")
        "${link[@]}" "-Wl,-Map,$name.map" -o "$name.elf"
        if "${link[@]}" -Wl,--defsym,interrupt_stack_bytes=98304 -o oversized.elf 2> "$name.limit"; then
            exit 1
        fi
        grep -Fq 'static RAM and handler stack overlap' "$name.limit"
        "$prefix-size" "$name.elf"
        "$prefix-objcopy" -O binary "$name.elf" "$name.bin"
        "$prefix-nm" -C -n "$name.elf" > "$name.symbols"
        readelf -hlA "$name.elf" > "$name.headers"
        verify_vector 0 _estack
        verify_vector 1 Reset_Handler
        verify_vector 15 SysTick_Handler
        if [[ $variant == rtos || $variant == broken ]]; then
            verify_vector 11 SVC_Handler
            verify_vector 14 PendSV_Handler
            for symbol in xTaskCreateStatic xTaskGenericNotifyWait vTaskDelete vTaskSuspend uxTaskGetStackHighWaterMark; do
                grep -Fq " T $symbol" "$name.symbols"
            done
        elif grep -q 'xTask' "$name.symbols"; then
            exit 1
        fi
        if [[ $variant == pool || $variant == leak || $variant == guard ]]; then
            grep -Eq ' b pool$' "$name.symbols"
            grep -Fq ' T runFrameProbe' "$name.symbols"
        elif grep -Eq ' (pool|runFrameProbe)$' "$name.symbols"; then
            exit 1
        fi
        grep -Fq ' T NativeProof.TelemetryAlarm.Alarm.Next' "$name.symbols"
        grep -Fq 'hard-float ABI' "$name.headers"
        grep -Fq 'Tag_ABI_VFP_args: VFP registers' "$name.headers"
        "$prefix-nm" -u "$name.elf" > "$name.undefined"
        test ! -s "$name.undefined"
        if grep -Eq ' (malloc|calloc|realloc|free|_malloc_r|_sbrk|pvPortMalloc|vPortFree)$' "$name.symbols"; then
            exit 1
        fi
        bytes=$(wc -c < "$name.bin")
        end_ram=$(awk '$3 == "_ebss" {print $1}' "$name.symbols")
        static_bytes=$((16#$end_ram - 0x20000000))
        if [[ $variant == pool || $variant == leak || $variant == guard ]]; then
            ((static_bytes <= 80 && bytes <= 2048))
        fi
        ((bytes > 0 && bytes <= 524288 && static_bytes > 0 && static_bytes + 2048 <= 98304))
        printf '%s flash=%d ram_with_task_storage=%d handler_reservation=2048\n' \
            "$name" "$bytes" "$static_bytes" >> layout.log
        sha256sum "$name.elf" "$name.bin" >> images.sha256
    done
done
sha256sum --check --status inputs.sha256 images.sha256
