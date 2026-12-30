# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
.text
.globl _start
.type _start, @function
_start:
    call run_checks
    mov %eax, %edi
    mov $60, %eax
    syscall
.size _start, .-_start
.section .note.GNU-stack,"",@progbits
