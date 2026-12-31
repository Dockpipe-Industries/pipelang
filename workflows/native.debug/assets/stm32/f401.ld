/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
ENTRY(Reset_Handler)
MEMORY {
    FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 512K
    RAM (rw) : ORIGIN = 0x20000000, LENGTH = 96K
}
_estack = ORIGIN(RAM) + LENGTH(RAM);
PROVIDE(interrupt_stack_bytes = 2048);
_stack_limit = _estack - interrupt_stack_bytes;
SECTIONS {
    .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
    .text : { *(.text .text.*) *(.rodata .rodata.*) } > FLASH
    .init : { KEEP(*(.init)) } > FLASH
    .fini : { KEEP(*(.fini)) } > FLASH
    .ARM.exidx : {
        __exidx_start = .;
        *(.ARM.exidx*)
        __exidx_end = .;
    } > FLASH
    .preinit_array : {
        __preinit_array_start = .;
        KEEP(*(.preinit_array*))
        __preinit_array_end = .;
    } > FLASH
    .init_array : {
        __init_array_start = .;
        KEEP(*(.init_array*))
        __init_array_end = .;
    } > FLASH
    .data : {
        . = ALIGN(4);
        _sdata = .;
        *(.data .data.*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT> FLASH
    _sidata = LOADADDR(.data);
    .bss (NOLOAD) : {
        . = ALIGN(8);
        _sbss = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(8);
        _ebss = .;
    } > RAM
    ASSERT(ADDR(.isr_vector) == ORIGIN(FLASH), "unexpected vector location")
    ASSERT(interrupt_stack_bytes >= 512 && interrupt_stack_bytes % 8 == 0, "invalid handler stack")
    ASSERT(_ebss + interrupt_stack_bytes <= _estack, "static RAM and handler stack overlap")
}
