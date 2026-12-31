// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

// Force-include in every object of the qualification runtime archive.
// The ELF machine code alone also admits scalar and freestanding x86.
#if !defined(PIPELANG_I686_RUNTIME) || !defined(__linux__) || !defined(__i686__) || !defined(__SSE2__)
#error "The Linux i686 hosted runtime requires the ILP32 SSE2 profile"
#endif
static_assert(sizeof(void*) == 4 && alignof(unsigned long long) == 4);
asm(".pushsection .pipelang.platform,\"\",@progbits\n"
    ".ascii \"linux-i686-sse2-hosted\"\n"
    ".popsection");
