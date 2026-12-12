// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

namespace pipelang::tests {

// The pinned LLVM-MinGW toolchain omits ASan on Windows ARM64.
#if defined(_WIN32) && (defined(__aarch64__) || defined(_M_ARM64))
inline constexpr const char* fixtureSanitizers = "-fsanitize=undefined";
#else
inline constexpr const char* fixtureSanitizers = "-fsanitize=address,undefined";
#endif

}
