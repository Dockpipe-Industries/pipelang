# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Single-hart QEMU virt fixture. All addresses and machine CSRs stay here.
.option norelax
.equ MTIME,    0x0200bff8
.equ MTIMECMP, 0x02004000
.equ UART,     0x10000000
.equ FINISH,   0x00100000

.include "telemetry-samples.s"

.section .bss
.balign 4
cursor: .space 4
state:  .space 4

.section .text.start,"ax"
.globl _start
_start:
    csrci mstatus, 8
    la sp, __stack_top
    la t0, __bss_start
    la t1, __bss_end
clear_bss:
    bgeu t0, t1, paint_stack
    sw zero, 0(t0)
    addi t0, t0, 4
    j clear_bss

paint_stack:
    la t0, __stack_bottom
    li t1, 0xa5a5a5a5
paint_word:
    sw t1, 0(t0)
    addi t0, t0, 4
    bltu t0, sp, paint_word

    la t0, timer_interrupt
    csrw mtvec, t0
    # The first deadline crosses the low-word boundary.
    li t0, MTIME
    sw zero, 4(t0)
    li t1, -4096
    sw t1, 0(t0)
    call schedule
    li t0, 0x80
    csrw mie, t0

    # Every writable integer register except sp carries its register number.
    .irp n,1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        li x\n, \n
    .endr
    csrsi mstatus, 8
idle:
    j idle

# Read high-low-high to avoid a torn timestamp on RV32. Write the low
# compare word as all ones first so the intermediate value cannot fire.
schedule:
    li t0, MTIME
read_clock:
    lw t1, 4(t0)
    lw t2, 0(t0)
    lw t3, 4(t0)
    bne t1, t3, read_clock
    li t3, 8192
    add t4, t2, t3
    sltu t3, t4, t2
    add t1, t1, t3
    li t0, MTIMECMP
    li t2, -1
    sw t2, 0(t0)
    sw t1, 4(t0)
    sw t4, 0(t0)
    ret

.balign 4
timer_interrupt:
    addi sp, sp, -128
    .irp n,1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        sw x\n, (4 * \n)(sp)
    .endr
    csrr t0, mcause
    li t1, 0x80000007
    bne t0, t1, failure
    csrr t0, mepc
    la t1, idle
    bne t0, t1, failure
    li t0, MTIME
    lw t1, 4(t0)
    li t2, 1
    bne t1, t2, failure

    # The alarm consumes two signed 64-bit arguments and returns a pair.
    la s0, cursor
    lw s1, 0(s0)
    la s2, state
    lw a0, 0(s2)
    li a1, 0
    la t0, telemetry_samples
    add t0, t0, s1
    lbu a2, 0(t0)
    li a3, 0
    call NativeProof.TelemetryAlarm.Alarm.Next
    bnez a1, failure
    li t0, 2
    bgtu a0, t0, failure
    sw a0, 0(s2)
    addi a0, a0, 48
    call write_byte
    addi s1, s1, 1
    sw s1, 0(s0)
    li t0, sample_count
    beq s1, t0, last_sample
    call schedule
    j restore
last_sample:
    csrw mie, zero
    la t0, verify
    csrw mepc, t0
restore:
    # Clobber even the callee-saved registers so a skipped load is observable.
    .irp n,1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        li x\n, 0
        lw x\n, (4 * \n)(sp)
    .endr
    .ifdef BROKEN_RESTORE
        li s11, 0
    .endif
    addi sp, sp, 128
    mret

verify:
    .irp n,1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
        addi x\n, x\n, -\n
        bnez x\n, failure
    .endr
    la t0, __stack_top
    bne t0, sp, failure
    li a0, 10
    call write_byte

    # Report the deepest changed word as four hexadecimal digits on UART.
    la t0, __stack_bottom
    lw t1, 0(t0)
    li t2, 0xa5a5a5a5
    bne t1, t2, failure
scan:
    addi t0, t0, 4
    bgeu t0, sp, failure
    lw t1, 0(t0)
    beq t1, t2, scan
    sub s0, sp, t0
    li s1, 12
digit:
    srl a0, s0, s1
    andi a0, a0, 15
    li t0, 10
    bltu a0, t0, decimal
    addi a0, a0, 7
decimal:
    addi a0, a0, 48
    call write_byte
    addi s1, s1, -4
    bgez s1, digit
    li a0, 10
    call write_byte
    li t0, 0x5555
    j finish

write_byte:
    li t0, UART
ready:
    lbu t1, 5(t0)
    andi t1, t1, 32
    beqz t1, ready
    sb a0, 0(t0)
    ret
failure:
    li t0, 0x13333
finish:
    li t1, FINISH
    sw t0, 0(t1)
    j finish
