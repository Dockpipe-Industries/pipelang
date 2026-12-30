# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Machine-mode control on QEMU virt. Neither a K210 ROM nor a Linux process.
.option norelax
.include "telemetry-samples.s"
expected:
    .ascii "001012220120"
.section .text.start,"ax"
.globl _start
_start:
    csrci mstatus, 8
    la sp, __stack_top
    la t0, trap
    csrw mtvec, t0
    csrw mscratch, zero
    li t0, 0x6000
    csrs mstatus, t0
    li t0, 21
float_probe:
    fcvt.s.w fa0, t0
    fadd.s fa0, fa0, fa0
    fcvt.w.s t0, fa0
    li t1, 42
    bne t0, t1, fail

    li a0, 0x100000000
    call Select.Selection.Select
    li t0, 42
    bne a0, t0, fail
    li a0, -4294967257
    call Select.Selection.Select
    li t0, 7
    bne a0, t0, fail
    li a0, 0x8000000000000000
    call Legacy.Legacy.Echo
    li t0, 0x8000000000000000
    bne a0, t0, fail
    li a0, 1
    li a1, 0x100000000
    call NativeProof.TelemetryAlarm.Alarm.Next
    li t0, 2
    bne a0, t0, fail

    la s0, telemetry_samples
    la s1, expected
    li s2, sample_count
    li a0, 0
    li s3, 0x10000000
sample:
    lbu a1, 0(s0)
    call NativeProof.TelemetryAlarm.Alarm.Next
    ecall
    addi t0, a0, 48
    lbu t1, 0(s1)
    bne t0, t1, fail
    sb t0, 0(s3)
    addi s0, s0, 1
    addi s1, s1, 1
    addi s2, s2, -1
    bnez s2, sample
    csrr t0, mscratch
    li t1, sample_count
    bne t0, t1, fail
    la t0, __stack_top
    bne sp, t0, fail
    li t0, 0x5555
    j finish

.balign 4
trap:
    csrr t0, mcause
    csrr t1, mepc
    li t2, 2
    beq t0, t2, illegal
    li t2, 11
    bne t0, t2, fail
    csrr t2, mscratch
    addi t2, t2, 1
    csrw mscratch, t2
    addi t1, t1, 4
    csrw mepc, t1
    mret
illegal:
    la t0, float_probe
    bne t1, t0, fail
    li t0, 0x23333
    j finish
fail:
    li t0, 0x13333
finish:
    li t1, 0x100000
    sw t0, 0(t1)
    j finish
