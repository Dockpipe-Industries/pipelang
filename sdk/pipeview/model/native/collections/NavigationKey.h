// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <SDL_keycode.h>

namespace pipeview::navigation {
// Signed Tab codes are shared with the embedded host at the input boundary.
inline constexpr int forwardTab = SDLK_TAB;
inline constexpr int reverseTab = -forwardTab;

constexpr int translate(SDL_Keycode key, Uint16 modifiers) {
    if (key == SDLK_TAB && (modifiers & KMOD_SHIFT) != 0)
        return reverseTab;

    return key;
}
}
