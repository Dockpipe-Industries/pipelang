@ Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
@ Linux armhf process entry. The independent VFP call exercises the
@ toolchain ABI. PipeLang's three scalar exports use integer registers.
.syntax unified
.cpu cortex-a7
.fpu vfpv4
.arm
.eabi_attribute 28, 1

.macro check low, high, result
    ldr r0, =\low
    ldr r1, =\high
    bl Legacy.Legacy.Echo
    ldr r2, =\low
    ldr r3, =\high
    cmp r0, r2
    cmpeq r1, r3
    bne bad_echo
    bl Select.Selection.Select
    cmp r0, #\result
    cmpeq r1, #0
    bne bad_select
.endm

.include "telemetry-samples.s"
.text
.global _start
.type _start, %function
_start:
    tst sp, #7
    bne bad_stack
    mov r8, sp
    vmov.f64 d0, #1.5
    vmov.f64 d1, #2.5
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    bl check_vfp_arguments
    vmov.f64 d2, #4.0
    vcmp.f64 d0, d2
    vmrs APSR_nzcv, fpscr
    bne bad_vfp

    check 0, 0x80000000, 7
    check 39, -1, 7
    check -1, -1, 7
    check 0, 0, 7
    check 38, 0, 7
    check 39, 0, 42
    check 0, 1, 42
    check -1, 0x7fffffff, 42

    @ Distinguish truncation of either argument in a two-word pair.
    mov r0, #1
    mov r1, #1
    mov r2, #81
    mov r3, #0
    bl NativeProof.TelemetryAlarm.Alarm.Next
    cmp r0, #1
    cmpeq r1, #0
    bne bad_alarm
    mov r0, #1
    mov r1, #0
    mov r2, #0
    mov r3, #1
    bl NativeProof.TelemetryAlarm.Alarm.Next
    cmp r0, #2
    cmpeq r1, #0
    bne bad_alarm

    ldr r4, =telemetry_samples
    ldr r5, =trace
    mov r6, #0
    mov r0, #0
    mov r1, #0
sample:
    ldrb r2, [r4, r6]
    mov r3, #0
    bl NativeProof.TelemetryAlarm.Alarm.Next
    cmp r0, #2
    bhi bad_alarm
    cmp r1, #0
    bne bad_alarm
    add r2, r0, #'0'
    strb r2, [r5, r6]
    add r6, r6, #1
    cmp r6, #sample_count
    bne sample
    cmp sp, r8
    bne bad_stack
    mov r2, #10
    strb r2, [r5, r6]
    mov r0, #1
    mov r1, r5
    mov r2, #(sample_count + 1)
    mov r7, #4
    svc #0
    cmp r0, #(sample_count + 1)
    moveq r0, #0
    movne r0, #15
    b finish
bad_stack:
    mov r0, #10
    b finish
bad_vfp:
    mov r0, #11
    b finish
bad_echo:
    mov r0, #12
    b finish
bad_select:
    mov r0, #13
    b finish
bad_alarm:
    mov r0, #14
finish:
    mov r7, #1
    svc #0
.size _start, .-_start
.ltorg
.bss
trace:
    .space sample_count + 1
.section .note.GNU-stack,"",%progbits
