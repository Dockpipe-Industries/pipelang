/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
ENTRY(reset)
SECTIONS {
    .startup 0 : { *(.startup) }
    .text : { *(.text .text.*) }
    .vectors_data 0x6000 : { *(.vectors_data) }
    .data : { *(.data .data.* .bss .bss.* .tdata .tbss .init_array .ctors) }
    ASSERT(ADDR(.text) + SIZEOF(.text) <= 0x6000, "code overlaps the input table")
    ASSERT(SIZEOF(.vectors_data) == (DEFINED(PACKAGE_CONSUMER) ? 200 : 3792), "incomplete checked vector table")
    ASSERT(SIZEOF(.data) == 0, "unexpected static storage")
    ASSERT(ADDR(.vectors_data) + SIZEOF(.vectors_data) <= 32256, "input exceeds Uno flash budget")
}
