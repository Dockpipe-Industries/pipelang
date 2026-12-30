/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
/* Shared simulated window. No board flash offsets or peripheral addresses. */
ENTRY(reset)
PROVIDE(flash_bytes = 64K);
PROVIDE(ram_bytes = 16K);
PROVIDE(stack_bytes = 1024);
MEMORY {
    FLASH (rx) : ORIGIN = 0, LENGTH = flash_bytes
    RAM (rw) : ORIGIN = 0x20000000, LENGTH = ram_bytes
}
SECTIONS {
    .vectors : { KEEP(*(.vectors)) } > FLASH
    .text : { *(.text .text.*) } > FLASH
    .rodata : { *(.rodata .rodata.*) } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) } > FLASH
    .data : { *(.data .data.*) } > RAM AT> FLASH
    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss .bss.*)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM
    __stack_top = ORIGIN(RAM) + LENGTH(RAM);
    __stack_bottom = __stack_top - stack_bytes;
    ASSERT(stack_bytes >= 128 && (stack_bytes % 8) == 0, "invalid Cortex-M stack reservation")
    ASSERT((__stack_top % 8) == 0, "unaligned Cortex-M stack")
    ASSERT(SIZEOF(.vectors) == 64, "unexpected vector table")
    ASSERT(SIZEOF(.data) == 0, "test startup has no data copier")
    ASSERT(__bss_end <= __stack_bottom, "Cortex-M image overlaps reserved stack")
}
