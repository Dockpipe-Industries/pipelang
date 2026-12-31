# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Linux RV64 LP64D scalar calling convention and process exit.
.text
.globl _start
.macro check input, expected
    li a0, \input
    call Select.Selection.Select
    li t0, \expected
    bne a0, t0, failure
.endm
_start:
    check 38, 7
    check 39, 42
    check -9223372036854775808, 7
    check 9223372036854775807, 42
    # Truncating either value to its low 32 bits reverses the result.
    check 4294967296, 42
    check -4294967257, 7
    check -1, 7
    check 0, 7
    li a0, 0
    j exit
failure:
    li a0, 1
exit:
    li a7, 93
    ecall
.section .note.GNU-stack,"",@progbits
