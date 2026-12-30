/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
/* Restricted emulator windows. DRAM aliases IRAM starting at 0x40380000. */
ENTRY(_start)
MEMORY {
    code (rx) : ORIGIN = 0x40380000, LENGTH = 32K
    data (rw) : ORIGIN = 0x3fc88000, LENGTH = 32K
}
SECTIONS {
    .text : { KEEP(*(.text.start)) *(.text .text.*) } > code
    .rodata : { *(.rodata .rodata.*) } > data
    .data : { *(.data .data.* .sdata .sdata.*) } > data
    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss .bss.* .sbss .sbss.*)
        . = ALIGN(4);
        __bss_end = .;
    } > data
    __stack_top = ORIGIN(data) + LENGTH(data);
    ASSERT(__bss_end <= __stack_top - 4096, "C3 stack reservation exceeded")
}
