// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../support/support.hpp"

namespace pipelang::models::native_ir::contract {

using tools::Json;
using tools::require;

inline std::string identifier(const Json& field)
{
    const auto value = tools::text(field, "C++ identifier", 128);
    constexpr std::string_view alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789";
    require(!value.empty() && alphabet.find(value.front()) < 53 &&
        value.find_first_not_of(alphabet) == std::string::npos, "invalid C++ owner identifier");
    return value;
}

inline std::string memberPath(const Json& path)
{
    const auto text = tools::text(path, "C++ member path", 256);
    std::size_t start = 0;
    for (;;) {
        const auto end = text.find('.', start);
        identifier(text.substr(start, end - start));
        if (end == std::string::npos)
            return text;
        start = end + 1;
    }
}

inline std::string qualified(const Json& field)
{
    const auto value = tools::text(field, "qualified identifier", 512);
    std::size_t begin = 0;
    for (;;) {
        const auto end = value.find("::", begin);
        identifier(value.substr(begin, end - begin));
        if (end == std::string::npos)
            return value;
        begin = end + 2;
    }
}

inline std::string quotedMessage(const Json& field)
{
    const auto value = tools::text(field, "diagnostic", 4096);
    require(value.find('\0') == std::string::npos, "embedded zero in owner diagnostic");
    return Json(value).dump();
}

inline std::string headerPath(const Json& field)
{
    const auto header = tools::text(field, "owner header", 256);
    tools::portablePath(header);
    require(header.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_/.-")
            == std::string::npos, "invalid owner header");
    return header;
}

}
