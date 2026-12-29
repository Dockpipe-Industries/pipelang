; Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
; Two i64 operands in r18:r25 and r10:r17, destination in r8:r9.
; Check all eight bytes even on failures, including nested failures.
.section .startup,"ax",@progbits
.global reset
reset:
    cli
    clr r1
    ldi r16, STACK_HIGH
    out 0x3e, r16
    ldi r16, 0xff
    out 0x3d, r16
    ldi r16, 8
    sts 0xc1, r16
    .ifdef PACKAGE_CONSUMER
        ldi r16, 8
    .else
        ldi r16, 48
    .endif
    mov r2, r16
    clr r4
    ldi r16, 0x60
    mov r5, r16
    ldi r16, 0xa5
    sts STACK_HIGH * 256 - 257, r16

.macro transmit
1:
    lds r17, 0xc0
    sbrs r17, 5
    rjmp 1b
    sts 0xc6, r16
.endm

.macro check method
    ldi r26, 0x00
    ldi r27, 0x02
    movw r8, r26
    ldi r16, 0xa5
    .rept 8
        st X+, r16
    .endr
    movw r30, r4
    .irp reg, r18,r19,r20,r21,r22,r23,r24,r25,r10,r11,r12,r13,r14,r15,r16,r17
        lpm \reg, Z+
    .endr
    .ifdef PACKAGE_CONSUMER
        call CheckedConsumer.Decoder.\method\().checked.v1
    .else
        call NativeProof.Checked.Math.\method\().checked.v1
    .endif
    tst r1
    breq 2f
    rjmp failed
2:
    movw r30, r6
    lpm r16, Z+
    cp r24, r16
    breq 3f
    rjmp failed
3:
    ldi r26, 0x00
    ldi r27, 0x02
    ldi r18, 8
4:
    lpm r16, Z+
    ld r17, X+
    cp r16, r17
    breq 5f
    rjmp failed
5:
    dec r18
    brne 4b
    movw r6, r30
.endm

next_case:
    movw r30, r4
    adiw r30, 16
    movw r6, r30
    .ifdef PACKAGE_CONSUMER
        check Adjust
    .else
        check Add
        check Subtract
        check Multiply
        check Divide
        check Remainder
        check Negate
        check Nested
    .endif
    movw r4, r6
    in r16, 0x3d
    cpi r16, 0xff
    brne failed
    in r16, 0x3e
    cpi r16, STACK_HIGH
    brne failed
    lds r16, STACK_HIGH * 256 - 257
    cpi r16, 0xa5
    brne failed
    ldi r16, 46
    transmit
    dec r2
    breq passed
    rjmp next_case
passed:
    ldi r16, 80
    rjmp emit
failed:
    ldi r16, 70
emit:
    transmit
    ldi r16, 10
    transmit
halt:
    rjmp halt
