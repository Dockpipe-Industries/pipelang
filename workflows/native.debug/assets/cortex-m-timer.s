@ Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
@ QEMU-only startup. SysTick interrupts a lower-priority PendSV handler.
@ Semihosting is limited to the test trace and process exit.
.syntax unified
.thumb
.include "telemetry-samples.s"

.section .vectors,"a",%progbits
.word __stack_top
.word reset
.rept 12
.word failed
.endr
.word service
.word tick

.text
.global reset
.thumb_func
reset:
    cpsid i
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    movs r2, #0
clear_bss:
    str r2, [r0]
    adds r0, #4
    cmp r0, r1
    blo clear_bss

    ldr r0, =__stack_bottom
    ldr r1, =__stack_top
    ldr r2, =0xa5a5a5a5
paint:
    str r2, [r0]
    adds r0, #4
    cmp r0, r1
    blo paint

    @ Give PendSV lower priority than SysTick, then pend it.
    ldr r0, =0xe000ed20
    ldr r1, =0x00c00000
    str r1, [r0]
    ldr r0, =0xe000ed04
    ldr r1, =0x10000000
    str r1, [r0]
    movs r4, #93
    cpsie i
    dsb
    isb
    ldr r0, =complete
    ldr r1, [r0]
    cmp r1, #1
    bne failed
    cmp r4, #93
    bne failed
    ldr r1, =__stack_top
    cmp sp, r1
    bne failed
    ldr r0, =__stack_bottom
    ldr r2, =0xa5a5a5a5
    ldr r3, [r0]
    cmp r2, r3
    bne failed
scan:
    ldr r3, [r0]
    cmp r2, r3
    bne watermark
    adds r0, #4
    cmp r0, r1
    blo scan
    b failed
watermark:
    subs r1, r1, r0
    ldr r0, =trace
    movs r2, #10
    strb r2, [r0, #sample_count]
    ldr r3, =digits
    movs r4, #15
encode:
    movs r2, #15
    ands r2, r1
    ldrb r2, [r3, r2]
    strb r2, [r0, r4]
    lsrs r1, r1, #4
    subs r4, #1
    cmp r4, #sample_count
    bhi encode
    movs r2, #10
    strb r2, [r0, #16]

.ifdef HARD_FLOAT
    @ Check that this simulated core can execute single-precision VFP.
    ldr r0, =0xe000ed88
    ldr r1, =0x00f00000
    str r1, [r0]
    dsb
    isb
    vmov.f32 s0, #1.5
    vadd.f32 s0, s0, s0
    vmov r0, s0
    ldr r1, =0x40400000
    cmp r0, r1
    bne failed
.endif
    movs r0, #4
    ldr r1, =trace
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
service:
    push {r4, lr}
    movs r4, #119
    ldr r0, =0xe000e010
    ldr r1, =4095
    str r1, [r0, #4]
    movs r1, #0
    str r1, [r0, #8]
    movs r1, #7
    str r1, [r0]
    ldr r0, =cursor
wait_tick:
    ldr r1, [r0]
    cmp r1, #sample_count
    blo wait_tick
    cmp r4, #119
    bne failed
    ldr r0, =complete
    movs r1, #1
    str r1, [r0]
    pop {r4, pc}

.thumb_func
tick:
    @ EXC_RETURN must select Handler mode with a basic MSP frame.
    ldr r0, =0xfffffff1
    cmp lr, r0
    bne failed
    push {r4, r5, r6, lr}
    ldr r4, =cursor
    ldr r5, [r4]
    cmp r5, #sample_count
    bhs failed
    ldr r6, =state
    ldr r0, [r6]
    movs r1, #0
    ldr r2, =telemetry_samples
    ldrb r2, [r2, r5]
    movs r3, #0
    bl NativeProof.TelemetryAlarm.Alarm.Next
    cmp r1, #0
    bne failed
    cmp r0, #2
    bhi failed
    str r0, [r6]
    adds r0, #48
    ldr r1, =trace
    strb r0, [r1, r5]
    adds r5, #1
    cmp r5, #sample_count
    bne publish
    ldr r0, =0xe000e010
    movs r1, #0
    str r1, [r0]
publish:
    str r5, [r4]
.ifdef BROKEN_RESTORE
    movs r0, #0
    str r0, [sp]
.endif
    pop {r4, r5, r6, pc}
.ltorg

.section .rodata
digits:
    .ascii "0123456789abcdef"
.bss
.balign 4
cursor:
    .space 4
state:
    .space 4
complete:
    .space 4
trace:
    .space 18
.section .note.GNU-stack,"",%progbits
