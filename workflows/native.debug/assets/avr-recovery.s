; Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
; Offline simavr probe only. The platform wrapper owns the watchdog,
; Timer1 and UART. The alarm itself is the installed SDK's scalar object.
.section .startup,"ax",@progbits
.global reset
reset:
    cli
    clr r1
    wdr
    in r2, 0x34
    out 0x34, r1
    ldi r16, 0x18
    sts 0x60, r16
    sts 0x60, r1
    ldi r16, STACK_HIGH
    out 0x3e, r16
    ldi r16, 0xff
    out 0x3d, r16
    clr r26
    ldi r27, STACK_HIGH
    ldi r16, 0xa5
paint:
    st X+, r16
    tst r26
    brne paint
    ldi r16, 8
    sts 0xc1, r16
    in r16, 0x05
    andi r16, 3
    breq cleared
    rjmp bad_reset
cleared:
    ldi r16, 3
    out 0x04, r16
    clr r18
    clr r3
    sbrc r2, 3
    rjmp recovered

    ; Force pending then active, publish the active latch and stop feeding.
    ldi r16, 67
    rcall emit
    ldi r16, 80
    rcall advance
    ldi r16, 80
    rcall advance
    in r16, 0x05
    cpi r16, 2
    breq active
    rjmp bad_reset
active:
    ldi r16, 10
    rcall emit
    ; A fed watchdog survives four full countdowns and prints H.
    ; The unserviced watchdog must reset before that fallback is reached.
    ldi r20, 4
    clr r26
    clr r27
    rcall arm
stall:
.ifdef FEED_STALL
    wdr
.endif
    sbiw r26, 1
    brne stall
    dec r20
    brne stall
    ldi r16, 72
    rjmp failed

recovered:
    ldi r16, 87
    rcall emit
    ; Timer1 runs at 16 MHz / 64. Start 256 ticks before the wrap.
    ldi r16, 3
    sts 0x81, r16
.ifdef NO_WRAP
    ldi r16, 0x10
.else
    ldi r16, 0xff
.endif
    sts 0x85, r16
    sts 0x84, r1
    ldi r16, 1
    out 0x16, r16
    rcall arm

sample:
    wdr
    lds r4, 0x84
    lds r5, 0x85
    ldi r26, 0xff
    ldi r27, 0xff
wait_sample:
    ; Subtraction modulo 65536 remains valid across a single wrap.
    lds r24, 0x84
    lds r25, 0x85
    sub r24, r4
    sbc r25, r5
    cpi r24, 244
    ldi r16, 1
    cpc r25, r16
    brsh ready
    sbiw r26, 1
    brne wait_sample
    rjmp bad_timer
ready:
    tst r3
    brne read_sample
    ; Require the hardware overflow flag and an actual decreasing count.
    sbis 0x16, 0
    rjmp bad_timer
    lds r24, 0x84
    lds r25, 0x85
    cp r24, r4
    cpc r25, r5
    brsh bad_timer
read_sample:
    mov r30, r3
    ldi r31, 0x10
    lpm r16, Z
    rcall advance
    inc r3
    ldi r16, 12
    cp r3, r16
    brsh finished
    rjmp sample
finished:
    tst r18
    brne bad_reset
    ; Confirm a restored stack and untouched guard below the top 64 bytes.
    in r16, 0x3d
    cpi r16, 0xff
    brne bad_reset
    in r16, 0x3e
    cpi r16, STACK_HIGH
    brne bad_reset
    clr r26
    ldi r27, STACK_HIGH
guard:
    ld r16, X+
    cpi r16, 0xa5
    brne bad_reset
    cpi r26, 192
    brlo guard
    ldi r16, 10
    rcall emit
idle:
    wdr
    rjmp idle

bad_timer:
    ldi r16, 84
    rjmp failed
bad_reset:
    ldi r16, 70
failed:
    rcall emit
    ldi r16, 10
    rcall emit
    rjmp idle

arm:
    wdr
    ldi r16, 0x18
    ldi r17, 8
    sts 0x60, r16
    sts 0x60, r17
    ret
advance:
    mov r10, r16
    clr r11
    clr r12
    clr r13
    clr r14
    clr r15
    clr r16
    clr r17
    clr r19
    clr r20
    clr r21
    clr r22
    clr r23
    clr r24
    clr r25
    call NativeProof.TelemetryAlarm.Alarm.Next
    cpi r18, 3
    brlo check_upper
    rjmp bad_reset
check_upper:
    mov r16, r19
    or r16, r20
    or r16, r21
    or r16, r22
    or r16, r23
    or r16, r24
    or r16, r25
    breq output
    rjmp bad_reset
output:
    out 0x05, r18
    mov r16, r18
    ori r16, 48
emit:
    sts 0xc6, r16
    ret

.include "telemetry-samples.s"
