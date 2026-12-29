// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Target.hpp"
#include "../NativeDependencySignature.hpp"

namespace pipelang::models::native_ir {

// Rust static libraries can bundle named imports from windows-targets.
// Only an archive member may use this form. It is neither a standalone
// object nor an implementation of a PipeLang dependency operation.
constexpr bool matchesNamedCoffImport(std::string_view member, const Target& target)
{
    constexpr std::size_t headerSize = 20;
    constexpr std::string_view signatureAndVersion{"\0\0\xff\xff\0\0", 6};
    if (target.format != ObjectFormat::Coff || member.size() < headerSize ||
        !member.starts_with(signatureAndVersion))
        return false;

    const auto machine = target.architecture == Architecture::Arm64 ? "\x64\xaa" : "\x64\x86";
    if (member.substr(6, 2) != machine)
        return false;

    // IMPORT_CODE with IMPORT_NAME. Reject ordinal imports, aliases and
    // reserved bits. The payload is exactly two NUL-terminated names.
    if (member[18] != 4 || member[19] != 0)
        return false;
    std::size_t length = 0;
    for (std::size_t index = 16; index > 12; --index)
        length = (length << 8) | static_cast<unsigned char>(member[index - 1]);

    const auto payload = member.substr(headerSize);
    if (payload.size() != length || payload.size() < 4 || payload.back() != '\0')
        return false;
    const auto separator = payload.find('\0');
    if (separator == 0 || separator >= payload.size() - 2)
        return false;

    const auto symbol = payload.substr(0, separator);
    const auto library = payload.substr(separator + 1, payload.size() - separator - 2);
    constexpr std::string_view filenameCharacters =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";
    const auto imported = symbol.starts_with("__imp_") ? symbol.substr(6) : symbol;
    return !symbol.starts_with(nativeOperationPrefix) &&
        !imported.starts_with("pipelang_native_") &&
        !symbol.starts_with(nativeOperationSignaturePrefix) &&
        library.front() != '.' && library.find_first_not_of(filenameCharacters) == std::string_view::npos;
}

// The Windows Rust standard library includes empty split-DWARF companions.
// Require the exact COFF shape, including a zero-symbol table at offset 20
// followed by a four-byte empty string table. No code or sections are allowed.
constexpr bool matchesEmptyCoffDebugMember(std::string_view name, std::string_view member,
    const Target& target)
{
    if (target.format != ObjectFormat::Coff || !name.ends_with(".dwo") || member.size() != 24)
        return false;

    const auto machine = target.architecture == Architecture::Arm64 ? "\x64\xaa" : "\x64\x86";
    constexpr std::string_view emptyTables{
        "\0\0\0\0\0\0"
        "\x14\0\0\0\0\0\0\0"
        "\0\0\0\0\4\0\0\0", 22};
    return member.starts_with(machine) && member.substr(2) == emptyTables;
}

}
