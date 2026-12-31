; Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
; Simulator-only AVR startup. SRAM and program-memory addresses are separate.
; The Mega always calls above 128 KiB. FAR_READ moves the samples there too.
.section .startup,"ax",@progbits
.global reset
.global observed
.global halt
reset:
    cli
    clr r1
    ldi r16, STACK_HIGH
    out 0x3e, r16
    ldi r16, 0xff
    out 0x3d, r16
    ldi r16, 8
    sts 0xc1, r16

    ; Fill the last 256 SRAM bytes before making the first call.
    clr r26
    ldi r27, STACK_HIGH
    ldi r16, 0xa5
paint:
    st X+, r16
    tst r26
    brne paint

    ; Signed 64-bit identity with distinct bytes in every register.
    ldi r18, 0x01
    ldi r19, 0x23
    ldi r20, 0x45
    ldi r21, 0x67
    ldi r22, 0x89
    ldi r23, 0xab
    ldi r24, 0xcd
    ldi r25, 0xef
    call far_echo
    cpi r18, 0x01
    brne bad_value
    cpi r19, 0x23
    brne bad_value
    cpi r20, 0x45
    brne bad_value
    cpi r21, 0x67
    brne bad_value
    cpi r22, 0x89
    brne bad_value
    cpi r23, 0xab
    brne bad_value
    cpi r24, 0xcd
    brne bad_value
    cpi r25, 0xef
    brne bad_value
    rjmp high_word
bad_value:
    rjmp failure

high_word:
    ; 2^32 must compare greater than 39, and 39 - 2^32 less.
    clr r18
    clr r19
    clr r20
    clr r21
    ldi r22, 1
    clr r23
    clr r24
    clr r25
    call Select.Selection.Select
    cpi r18, 42
    brne bad_value
    ldi r18, 39
    clr r19
    clr r20
    clr r21
    ldi r22, 255
    ldi r23, 255
    ldi r24, 255
    ldi r25, 255
    call Select.Selection.Select
    cpi r18, 7
    brne bad_value

    ; The first i64 argument and the return value share r18..r25.
    ; The second i64 argument occupies r10..r17.
    clr r18
    clr r3
.ifdef TIMED
    ; Two output latches encode the alarm state. Timer1 compare A
    ; sets the sampling period to 16,000 cycles in CTC mode.
    ldi r16, 3
    out 0x04, r16
    ldi r16, 0x3e
    sts 0x89, r16
    ldi r16, 0x7f
    sts 0x88, r16
.ifdef STOPPED
    ldi r16, 8
.else
    ldi r16, 9
.endif
    sts 0x81, r16
.endif
sample:
.ifdef TIMED
    ldi r16, 2
    out 0x16, r16
    clr r26
    clr r27
wait_compare:
    sbic 0x16, 1
    rjmp sample_ready
    sbiw r26, 1
    brne wait_compare
    ldi r16, 84
    sts 0xc6, r16
    ldi r16, 10
    sts 0xc6, r16
    rjmp failure
sample_ready:
.endif
    mov r30, r3
    ldi r31, 0x10
.ifdef FAR_READ
    ldi r16, 2
    out 0x3b, r16
    elpm r10, Z
.else
    lpm r10, Z
.endif
    clr r11
    clr r12
    clr r13
    clr r14
    clr r15
    clr r16
    clr r17
    call NativeProof.TelemetryAlarm.Alarm.Next
    cpi r18, 3
    brlo check_upper
    rjmp failure
check_upper:
    mov r16, r19
    or r16, r20
    or r16, r21
    or r16, r22
    or r16, r23
    or r16, r24
    or r16, r25
    breq emit_sample
    rjmp failure
emit_sample:
.ifdef TIMED
    out 0x05, r18
    in r16, 0x05
    cp r16, r18
    breq latch_ok
    rjmp failure
latch_ok:
.endif
    mov r16, r18
    ori r16, 48
    sts 0xc6, r16
    inc r3
    ldi r16, 12
    cp r3, r16
    breq check_stack
    rjmp sample
check_stack:

    in r16, 0x3d
    cpi r16, 0xff
    brne failure
    in r16, 0x3e
    cpi r16, STACK_HIGH
    brne failure
    tst r1
    brne failure
    clr r26
    ldi r27, STACK_HIGH
scan:
    ld r16, X
    cpi r16, 0xa5
    brne measured
    inc r26
    brne scan
    rjmp failure
measured:
    ; r26 holds the number of touched bytes at the top of SRAM.
    neg r26
    breq failure
    cpi r26, 65
    brsh failure
    ldi r16, 10
    sts 0xc6, r16
    ldi r20, 0x5a
    rjmp observed
failure:
    ldi r20, 0xa5
    rjmp observed
observed:
    rjmp halt
halt:
    rjmp halt

.section .far_call,"ax",@progbits
.global far_echo
far_echo:
    call Legacy.Legacy.Echo
    ret

.include "telemetry-samples.s"
