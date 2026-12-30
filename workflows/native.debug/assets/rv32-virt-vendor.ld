/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
/* A deliberately small test window in QEMU virt DRAM, independent of any board. */
ENTRY(_start)
MEMORY {
    RAM (rwx) : ORIGIN = 0x80000000, LENGTH = 64K
}
PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    .text : { KEEP(*(.text.start)) *(.text .text.*) } > RAM :code
    .rodata : { *(.rodata .rodata.*) . = ALIGN(4); } > RAM
    .data : { *(.data .data.* .sdata .sdata.*) } > RAM :data
    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss .bss.* .sbss .sbss.*)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM :data
    __stack_top = ORIGIN(RAM) + LENGTH(RAM);
    __stack_bottom = __stack_top - 4096;
    ASSERT(__bss_end <= __stack_bottom, "RV32 test image overlaps reserved stack")
}
