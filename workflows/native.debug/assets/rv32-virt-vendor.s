# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# QEMU virt test entry only. No Espressif peripheral or ROM addresses.
.option norelax
.include "telemetry-samples.s"
.section .text.start,"ax"
.globl _start
_start:
    csrci mstatus, 8
    la sp, __stack_top
    la t0, trap
    csrw mtvec, t0
    la t0, __bss_start
    la t1, __bss_end
clear:
    bgeu t0, t1, run
    sw zero, 0(t0)
    addi t0, t0, 4
    j clear
run:
    call checkApplication
    li t0, 0x5555
    beqz a0, finish
    j failed

.balign 4
trap:
    # Report an illegal atomic instruction separately from other faults.
    csrr t0, mcause
    li t1, 2
    bne t0, t1, failed
    csrr t0, mepc
    lhu t1, 0(t0)
    andi t1, t1, 127
    li t2, 47
    bne t1, t2, failed
    li t0, 0x23333
    j finish
failed:
    li t0, 0x13333
finish:
    li t1, 0x100000
    sw t0, 0(t1)
    j finish
