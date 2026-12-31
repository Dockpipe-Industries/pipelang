; Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
.section .vectors_data,"a",@progbits
.macro sample previous, reading, status, expected
    .quad \previous, \reading
    .byte \status
    .quad \expected
.endm

sample 0, 79, 0, 79
sample 0, 80, 0, 81
sample 1, 80, 0, 82
sample 2, 60, 0, 62
sample 2, 59, 0, 59
sample 2, 0x7ffffffffffffffd, 0, 0x7fffffffffffffff
sample 2, 0x7ffffffffffffffe, 1, 0xa5a5a5a5a5a5a5a5
sample 0, 0x7fffffffffffffff, 1, 0xa5a5a5a5a5a5a5a5
