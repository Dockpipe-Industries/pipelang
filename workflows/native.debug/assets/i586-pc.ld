/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
/* Multiboot PC memory window only. No Quark address assumptions. */
ENTRY(_start)
SECTIONS {
    . = 0x100000;
    .multiboot : { KEEP(*(.multiboot)) }
    .text : { *(.text) }
    .rodata : { *(.rodata) }
    . = ALIGN(4096);
    .bss (NOLOAD) : { *(.bss) }
    .stack (NOLOAD) : ALIGN(16) {
        stack_start = .;
        . += 4096;
        stack_end = .;
    }
    ASSERT(SIZEOF(.multiboot) == 12, "missing Multiboot header")
    ASSERT(SIZEOF(.bss) == 272, "unexpected static storage")
    ASSERT(stack_end <= 0x104000, "i586 PC fixture exceeds 16 KiB")
}
