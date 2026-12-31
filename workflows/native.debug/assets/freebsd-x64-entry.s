# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# FreeBSD amd64 process entry and exit. No host Linux fallback.
.text
.globl _start
.type _start, @function
_start:
    andq $-16, %rsp
    call run_checks
    movl %eax, %edi
    movl $1, %eax
    syscall
    ud2
.size _start, .-_start
.section .note.GNU-stack,"",@progbits
