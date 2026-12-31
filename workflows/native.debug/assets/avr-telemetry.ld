/* Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0 */
/* QEMU harness. Keep linked DWARF addresses within the 16-bit debug
   address range while testing program memory separately above it. */
ENTRY(reset)
SECTIONS {
    .startup 0 : { *(.startup) }
    .text 0x200 : { *(.text) }
    .samples sample_address : { *(.rodata) }
    .far_call call_address : { *(.far_call) }
    .data : { *(.data .data.* .bss .bss.*) }
    ASSERT(SIZEOF(.startup) <= 0x200, "AVR startup exceeds reserved window")
    ASSERT(ADDR(.text) + SIZEOF(.text) <= sample_address, "AVR code overlaps samples")
    ASSERT(SIZEOF(.samples) == 12, "unexpected AVR sample table")
    ASSERT(SIZEOF(.data) == 0, "AVR harness forbids data storage")
    ASSERT(ADDR(.far_call) + SIZEOF(.far_call) <= flash_limit, "AVR application exceeds flash budget")
}
