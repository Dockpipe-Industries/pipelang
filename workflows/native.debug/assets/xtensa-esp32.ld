/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
ENTRY(_start)
MEMORY {
    code (rx) : ORIGIN = 0x40080000, LENGTH = 32K
    data (rw) : ORIGIN = 0x3ffb0000, LENGTH = 32K
}
SECTIONS {
    .text : {
        *(.literal .literal.*)
        KEEP(*(.text.start))
        *(.text .text.*)
    } > code
    .rodata : { *(.rodata .rodata.*) } > data
    .data : { *(.data .data.*) } > data
    .bss (NOLOAD) : {
        *(.bss .bss.*)
        __bss_end = .;
    } > data
    __stack_top = ORIGIN(data) + LENGTH(data);
    ASSERT(__bss_end <= __stack_top - 4096, "ESP32 stack reservation exceeded")
}
