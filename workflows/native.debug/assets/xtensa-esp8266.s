# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Synthetic link-only CALL0 entry. No peripheral assumptions.
.section .text.start,"ax"
.align 4
.globl _start
_start:
    movi a1, __stack_top
    call0 checkApplication
idle:
    j idle
.include "telemetry-samples.s"
