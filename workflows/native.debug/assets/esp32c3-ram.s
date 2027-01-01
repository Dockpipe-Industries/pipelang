# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# QEMU esp32c3 only. Direct ELF entry, no flash boot or ESP-IDF.
.option norelax
.include "telemetry-samples.s"
.section .text.start,"ax"
.globl _start
_start:
    csrci mstatus, 8
    la sp, __stack_top
    la t0, __bss_start
    la t1, __bss_end
clear:
    bgeu t0, t1, run
    sw zero, 0(t0)
    addi t0, t0, 4
    j clear
run:
    li s0, 0
    li s1, 0
    la s2, telemetry_samples
    li s3, sample_count
    li s4, 0x60000000
sample:
    mv a0, s0
    mv a1, s1
    lbu a2, 0(s2)
    li a3, 0
    call NativeProof.TelemetryAlarm.Alarm.Next
    mv s0, a0
    mv s1, a1
    addi t0, a0, 48
    sw t0, 0(s4)
    addi s2, s2, 1
    addi s3, s3, -1
    bnez s3, sample
    li t0, 32
    sw t0, 0(s4)
    call checkApplication
    li t1, 0x60000000
    addi t0, a0, 48
    sw t0, 0(t1)
    li t0, 10
    sw t0, 0(t1)
idle:
    wfi
    j idle
