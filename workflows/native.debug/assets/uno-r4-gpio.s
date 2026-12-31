@ Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
@ MPS2 test harness only. Exercise the real adapter against a GPIO recorder.
.syntax unified
.cpu cortex-m4
.thumb
.section .vectors,"a"
.word __stack_top, reset
.rept 14
.word failed
.endr

.text
.global reset
.thumb_func
reset:
    ldr r0, =trace
    ldr r1, =cursor
    str r0, [r1]
    movs r0, #0
    ldr r1, =configured
    str r0, [r1]
    bl setup
    movs r6, #30
    bl run_samples
    @ Reset the adapter while its alarm is active and its cursor is nonzero.
    bl setup
    movs r6, #12
    bl run_samples
    ldr r0, =trace
    ldr r4, =cursor
    ldr r4, [r4]
    subs r4, r4, r0
    cmp r4, #46
    bne failed
    ldr r1, =trace
    movs r0, #4
    bkpt #0xab
    movs r0, #0x18
    ldr r1, =0x20026
    bkpt #0xab
.thumb_func
failed:
    movs r0, #0x18
    ldr r1, =0x20023
    bkpt #0xab
    b failed

.thumb_func
run_samples:
    push {r7, lr}
again:
    bl loop
    subs r6, #1
    bne again
    pop {r7, pc}

.global pinMode
.thumb_func
pinMode:
    cmp r0, #13
    bne failed
    cmp r1, #1
    bne failed
    ldr r2, =configured
    str r1, [r2]
    movs r0, #83
    b record

.global digitalWrite
.thumb_func
digitalWrite:
    ldr r2, =configured
    ldr r2, [r2]
    cmp r2, #1
    bne failed
    cmp r0, #13
    bne failed
    cmp r1, #1
    bhi failed
    adds r0, r1, #48
record:
    ldr r2, =trace_end
    ldr r3, =cursor
    ldr r1, [r3]
    cmp r1, r2
    bhs failed
    strb r0, [r1], #1
    str r1, [r3]
    movs r0, #0
    strb r0, [r1]
    bx lr

.bss
.balign 4
cursor:
    .space 4
configured:
    .space 4
trace:
    .space 46
trace_end:
    .space 1
