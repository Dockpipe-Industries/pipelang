// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string_view>

namespace pipelang::tls {

// Match an ASCII DNS reference identity. Callers supply IDNA A-labels.
inline bool validDnsIdentity(std::string_view host)
{
    if (host.empty() || host.size() > 253)
        return false;

    bool hasLetter = false;
    bool numericLabel = true;
    std::size_t length = 0;
    char previous = 0;
    for (const char character : host) {
        if (character == '.') {
            if (length == 0 || previous == '-')
                return false;
            length = 0;
            numericLabel = true;
        } else {
            const bool letter = (character >= 'a' && character <= 'z') ||
                                (character >= 'A' && character <= 'Z');
            const bool digit = character >= '0' && character <= '9';
            if (!letter && !digit && !(character == '-' && length > 0))
                return false;
            if (++length > 63)
                return false;
            hasLetter = hasLetter || letter;
            numericLabel = numericLabel && digit;
        }
        previous = character;
    }
    return hasLetter && !numericLabel && length > 0 && previous != '-';
}

}
