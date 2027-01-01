# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# QEMU PC-only Multiboot harness. The loader enters protected mode.
.section .multiboot,"a",@progbits
.balign 4
.long 0x1badb002, 0, -0x1badb002

.section .rodata
.balign 8
gdt:
    .quad 0
    .quad 0x00cf9a000000ffff
    .quad 0x00cf92000000ffff
gdt_end:
gdt_pointer:
    .word gdt_end - gdt - 1
    .long gdt
idt_pointer:
    .word 33 * 8 - 1
    .long idt
expected:
    .ascii "001012220120"
.include "telemetry-samples.s"

.section .bss,"aw",@nobits
.balign 16
idt:
    .skip 33 * 8
ticks:
    .skip 4
state:
    .skip 4

.text
.globl _start
_start:
    cli
    cld
    cmpl $0x2badb002, %eax
    jne failed
    lgdt gdt_pointer
    ljmp $8, $ready
ready:
    movw $16, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movl $stack_end, %esp
    movl $stack_start, %edi
    movl $0xa5a5a5a5, %eax
    movl $(4096 / 4), %ecx
    rep stosl

    # Check signed 64-bit results and distinguish high-word truncation.
    subl $8, %esp
    pushl $0xfedcba98
    pushl $0x76543210
    call Legacy.Legacy.Echo
    addl $16, %esp
    cmpl $0x76543210, %eax
    jne failed
    cmpl $0xfedcba98, %edx
    jne failed
    subl $8, %esp
    pushl $1
    pushl $0
    call Select.Selection.Select
    addl $16, %esp
    cmpl $42, %eax
    jne failed
    testl %edx, %edx
    jne failed
    subl $8, %esp
    pushl $-1
    pushl $39
    call Select.Selection.Select
    addl $16, %esp
    cmpl $7, %eax
    jne failed
    testl %edx, %edx
    jne failed

    # Only IRQ0 is unmasked. Install its interrupt gate at vector 32.
    movl $tick, %eax
    movw %ax, idt+256
    movw $8, idt+258
    movw $0x8e00, idt+260
    shrl $16, %eax
    movw %ax, idt+262
    lidt idt_pointer
    movb $0x11, %al
    outb %al, $0x20
    outb %al, $0xa0
    movb $0x20, %al
    outb %al, $0x21
    movb $0x28, %al
    outb %al, $0xa1
    movb $4, %al
    outb %al, $0x21
    movb $2, %al
    outb %al, $0xa1
    movb $1, %al
    outb %al, $0x21
    outb %al, $0xa1
    movb $0xff, %al
    outb %al, $0xa1
    movb $0xfe, %al
    outb %al, $0x21

    # PIT channel zero in rate-generator mode, about 100 Hz.
    movb $0x34, %al
    outb %al, $0x43
    movw $11932, %ax
    outb %al, $0x40
    movb %ah, %al
    outb %al, $0x40
    movl $11, %eax
    movl $22, %ebx
    movl $33, %ecx
    movl $44, %edx
    movl $55, %esi
    movl $66, %edi
    movl $77, %ebp
wait_tick:
    stc
    sti
    hlt
resumed:
    cli
    jnc failed
    cmpl $11, %eax
    jne failed
    cmpl $22, %ebx
    jne failed
    cmpl $33, %ecx
    jne failed
    cmpl $44, %edx
    jne failed
    cmpl $55, %esi
    jne failed
    cmpl $66, %edi
    jne failed
    cmpl $77, %ebp
    jne failed
    cmpl $stack_end, %esp
    jne failed
    cmpl $12, ticks
    jb wait_tick
    jne failed
    movl $stack_start, %edi
    movl $0xa5a5a5a5, %eax
    movl $(4096 / 4), %ecx
    repe scasl
    je failed
    incl %ecx
    shll $2, %ecx
    cmpl $256, %ecx
    ja failed
    movb $10, %al
    outb %al, $0xe9
    movl %ecx, %eax
    outb %al, $0xe9
    movb %ah, %al
    outb %al, $0xe9
    movb $0x10, %al
    outb %al, $0xf4
failed:
    movb $0x11, %al
    outb %al, $0xf4
    cli
    hlt
tick:
    pushal
    # Three hardware words and eight saves leave four bytes to align.
    subl $4, %esp
    movl ticks, %ebx
    cmpl $12, %ebx
    jae failed
    movzbl telemetry_samples(%ebx), %eax
.ifdef BAD_SAMPLE
    cmpl $2, %ebx
    jne normal_sample
    decl %eax
normal_sample:
.endif
    pushl $0
    pushl %eax
    pushl $0
    pushl state
    call NativeProof.TelemetryAlarm.Alarm.Next
    addl $16, %esp
    testl %edx, %edx
    jne failed
    cmpl $2, %eax
    ja failed
    movl %eax, state
    addb $48, %al
    cmpb expected(%ebx), %al
    jne failed
    outb %al, $0xe9
    incl ticks
    movb $0x20, %al
    outb %al, $0x20
    addl $4, %esp
    popal
.ifdef BAD_RESTORE
    incl %esi
.endif
    iretl
.section .note.GNU-stack,"",@progbits
