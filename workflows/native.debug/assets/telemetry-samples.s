# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
.section .rodata
.globl telemetry_samples
telemetry_samples:
    .byte 0, 79, 80, 79, 81, 80, 70, 60, 59, 80, 80, 0
.equ sample_count, 12
.if (. - telemetry_samples) != sample_count
    .error "unexpected sample count"
.endif
