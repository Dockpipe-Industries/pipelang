// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Model Xlib's public macros before any native retained-slot SDK headers.
#include "TemporaryXlibMacroControl.h"
#include <pipelang/native_lease.hpp>
#include <type_traits>

struct MacroHandle;
using Slots = pipelang::native::NativeRetainedSlots<MacroHandle*, 2>;
static_assert(sizeof(Slots) > 0);
static_assert(Success == 0);
static_assert(std::is_same_v<Status, int>);

int main()
{
    Slots slots;
    return slots.isPublished() ? 1 : 0;
}
