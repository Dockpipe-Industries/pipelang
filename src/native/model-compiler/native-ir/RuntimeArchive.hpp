// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Target.hpp"

#include <charconv>
#include <stdexcept>
#include <string>

namespace pipelang::models::native_ir::runtime_archive {

inline std::size_t number(std::string_view field)
{
    const auto digits = field.substr(0, field.find(' '));
    const auto end = digits.data() + digits.size();
    std::size_t value = 0;
    const auto parsed = std::from_chars(digits.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end ||
        field.find_first_not_of(' ', digits.size()) != std::string_view::npos)
        throw std::runtime_error("invalid runtime archive number");
    return value;
}

inline std::string_view longName(std::string_view table, std::size_t offset)
{
    if (offset >= table.size() || (offset != 0 && table[offset - 1] != '\n' && table[offset - 1] != '\0'))
        throw std::runtime_error("invalid runtime archive name offset");
    const auto tail = table.substr(offset);
    const auto end = tail.find_first_of("\n\0", 0, 2);
    if (end == std::string_view::npos)
        throw std::runtime_error("unterminated runtime archive name");
    return tail.substr(0, end);
}

// The linker only extracts referenced objects. Check every object in the
// bundled static runtime, even if this particular program never calls it.
inline void check(std::string_view bytes, const Target& target)
{
    constexpr std::string_view magic = "!<arch>\n";
    constexpr std::size_t headerSize = 60;
    if (!bytes.starts_with(magic))
        throw std::runtime_error("invalid runtime archive");

    auto remaining = bytes.substr(magic.size());
    bool hasObject = false;
    unsigned indexes = 0;
    std::string_view names;
    while (!remaining.empty()) {
        const auto offset = bytes.size() - remaining.size();
        if (remaining.size() < headerSize || remaining.substr(58, 2) != "`\n")
            throw std::runtime_error("invalid runtime member header");
        auto name = remaining.substr(0, 16);
        name = name.substr(0, name.find_last_not_of(' ') + 1);
        const auto size = number(remaining.substr(48, 10));
        remaining.remove_prefix(headerSize);
        if (size > remaining.size())
            throw std::runtime_error("truncated runtime member");
        auto member = remaining.substr(0, size);
        remaining.remove_prefix(size);
        if (size % 2 != 0) {
            if (!remaining.starts_with('\n'))
                throw std::runtime_error("invalid runtime archive padding");
            remaining.remove_prefix(1);
        }

        if (target.format == ObjectFormat::MachO) {
            if (name.starts_with("#1/")) {
                const auto length = number(name.substr(3));
                if (length == 0 || length > member.size())
                    throw std::runtime_error("invalid macOS runtime member name");
                name = member.substr(0, length);
                name = name.substr(0, name.find('\0'));
                member.remove_prefix(length);
            }
            if (offset == magic.size() && (name == "__.SYMDEF" || name == "__.SYMDEF SORTED"))
                continue;
        } else {
            // COFF can have two linker indexes. Both COFF and GNU archives
            // can refer to a separate long-name table by decimal offset.
            if (name == "/" || name == "/SYM64/") {
                const auto limit = target.format == ObjectFormat::Coff ? 2u : 1u;
                if (hasObject || !names.empty() || indexes >= limit)
                    throw std::runtime_error("unexpected runtime archive index");
                ++indexes;
                continue;
            }
            if (name == "//") {
                if (hasObject || !names.empty() || member.empty())
                    throw std::runtime_error("unexpected runtime archive name table");
                names = member;
                continue;
            }
            if (name.starts_with('/'))
                name = longName(names, number(name.substr(1)));
            if (name.ends_with('/'))
                name.remove_suffix(1);
        }
        if (name.empty())
            throw std::runtime_error("missing runtime member name");
        const bool matches = target.architecture == Architecture::RiscV64
            ? matchesRv64LinuxLinkInput(member, target, ElfFileType::Relocatable)
            : matchesObjectTarget(member, target);
        if (!matches)
            throw std::runtime_error("runtime member " + std::string(name.substr(0, 128)) +
                " at offset " + std::to_string(offset) + " does not match " + std::string(target.name));
        hasObject = true;
    }
    if (!hasObject)
        throw std::runtime_error("runtime archive contains no objects");
}

}
