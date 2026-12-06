// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

// Rustls 0.15.7's pre-C23 branch gives the enum tag and a uint32_t typedef the
// same name. The fixed-width enum in its C23 branch also works in C++20.
#pragma push_macro("__STDC_VERSION__")
#undef __STDC_VERSION__
#define __STDC_VERSION__ 202311L
extern "C" {
#include <rustls.h>
}
#pragma pop_macro("__STDC_VERSION__")

static_assert(RUSTLS_VERSION_MAJOR == 0 && RUSTLS_VERSION_MINOR == 15 && RUSTLS_VERSION_PATCH == 7);
static_assert(sizeof(rustls_result) == sizeof(std::uint32_t));
