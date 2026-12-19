// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryWindow.h"
#include <cassert>
#include <stdexcept>

int main()
{
    using namespace measurements;
    const auto full = Window::Create(19, 4096);
    assert(full.value && !full.error && !full.cancelled);
    assert(full.value->start() == 19 && full.value->count() == 4096);

    const auto invalid = Window::Create(INT32_MIN, 1);
    assert(!invalid.value && invalid.error == WindowFault::Invalid);
    assert(invalid.message == "invalid window");
    const auto large = Window::Create(0, UINT32_MAX);
    assert(!large.value && large.error == WindowFault::TooLarge);
    assert(large.message == "window exceeds capacity");
    const auto cancelled = Window::Create(-2, 0);
    assert(!cancelled.value && !cancelled.error && cancelled.cancelled);
    assert(cancelled.message == "cancelled");

    try {
        Window::Create(-3, 1);
        return 1;
    } catch (const std::logic_error& error) {
        assert(std::string(error.what()) == "factory result violates the selected native range");
    }
}
