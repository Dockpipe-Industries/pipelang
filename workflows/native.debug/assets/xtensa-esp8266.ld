/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
/* Synthetic link-only windows. No board memory map is qualified. */
ENTRY(_start)
MEMORY {
    code (rx) : ORIGIN = 0x40100000, LENGTH = 32K
    data (rw) : ORIGIN = 0x3ffe8000, LENGTH = 32K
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
    ASSERT(__bss_end <= __stack_top - 4096, "ESP8266 stack reservation exceeded")
}
