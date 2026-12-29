# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# LP64D passes doubles in fa0 and fa1 independently of the integer in a0.
.text
.globl mixedArguments
.type mixedArguments, @function
mixedArguments:
    fadd.d fa0, fa0, fa1
    fcvt.d.l ft0, a0
    fadd.d fa0, fa0, ft0
    ret
.size mixedArguments, .-mixedArguments
.section .note.GNU-stack,"",@progbits
