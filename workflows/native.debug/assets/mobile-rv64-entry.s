# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Common mobile logic on RV64 Linux. No mobile operating system ABI is assumed.
.text
.globl _start
.type _start, @function
_start:
    call run_checks
    li a7, 93
    ecall
.size _start, .-_start
.section .note.GNU-stack,"",@progbits
