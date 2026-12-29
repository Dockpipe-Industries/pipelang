# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# QEMU ESP32 core zero. Start with one active window and interrupts masked.
.section .text.start,"ax"
.align 4
.globl _start
_start:
    movi a2, 0
    wsr a2, windowbase
    movi a2, 1
    wsr a2, windowstart
    rsync
    movi a2, 0x4000f
    wsr a2, ps
    rsync
    movi a1, __stack_top
    call8 checkApplication
    movi a3, 0x3ff40000
    addi a10, a10, 48
    s32i a10, a3, 0
    movi a10, 10
    s32i a10, a3, 0
    memw
idle:
    j idle
.include "telemetry-samples.s"
