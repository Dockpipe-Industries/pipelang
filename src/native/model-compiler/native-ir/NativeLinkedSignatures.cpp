// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeLinkedSignatures.hpp"
#include "../NativeDependencySignature.hpp"

#include <charconv>
#include <limits>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {

constexpr std::size_t sectionHeaderSize = 64;
constexpr std::size_t symbolSize = 24;

using tools::require;

std::string_view range(std::string_view input, std::uint64_t offset, std::uint64_t size)
{
    require(offset <= input.size() && size <= input.size() - offset,
        "native dependency signature verification found an invalid image range");
    return input.substr(static_cast<std::size_t>(offset), static_cast<std::size_t>(size));
}

std::uint64_t littleEndian(std::string_view input, std::size_t offset, std::size_t size)
{
    std::uint64_t value = 0;
    const auto field = range(input, offset, size);
    for (auto byte = field.rbegin(); byte != field.rend(); ++byte)
        value = (value << 8) | static_cast<unsigned char>(*byte);
    return value;
}

std::string_view sectionData(std::string_view image, std::string_view section)
{
    return range(image, littleEndian(section, 24, 8), littleEndian(section, 32, 8));
}

void verifySignature(std::string_view image,
    std::string_view sections,
    std::string_view symbol,
    std::string_view name)
{
    const auto message = "invalid linked native dependency ABI marker: " + std::string(name);
    constexpr unsigned objectSymbol = 1;
    const auto sectionIndex = littleEndian(symbol, 6, 2);
    require((static_cast<unsigned char>(symbol[4]) & 0x0f) == objectSymbol &&
            littleEndian(symbol, 16, 8) == 1 && sectionIndex != 0 &&
            sectionIndex < sections.size() / sectionHeaderSize, message);

    const auto section = sections.substr(sectionIndex * sectionHeaderSize, sectionHeaderSize);
    constexpr unsigned programBits = 1;
    constexpr unsigned allocatedSection = 2;
    const auto address = littleEndian(symbol, 8, 8);
    const auto sectionAddress = littleEndian(section, 16, 8);
    require(littleEndian(section, 4, 4) == programBits &&
            (littleEndian(section, 8, 8) & allocatedSection) != 0 && address >= sectionAddress, message);
    const auto bytes = sectionData(image, section);
    const auto position = address - sectionAddress;
    require(position < bytes.size() && bytes[position] == '\x01', message);
}

}

// The Windows PDB build strips COFF symbols. Use the private link map
// for addresses only and read each marker value from the executable.
std::uint64_t hexField(std::string_view field)
{
    if (field.starts_with("0x"))
        field.remove_prefix(2);
    std::uint64_t value = 0;
    const auto end = field.data() + field.size();
    const auto parsed = std::from_chars(field.data(), end, value, 16);
    require(parsed.ec == std::errc{} && parsed.ptr == end, "invalid native link map address");
    return value;
}

bool peMarker(std::string_view image, std::uint64_t address)
{
    const auto header = littleEndian(image, 60, 4);
    const auto count = littleEndian(image, header + 6, 2);
    const auto optionalSize = littleEndian(image, header + 20, 2);
    const auto base = littleEndian(image, header + 24 + 24, 8);
    if (address < base)
        return false;
    const auto relative = address - base;
    for (std::size_t index = 0; index < count; ++index) {
        const auto section = range(image, header + 24 + optionalSize + index * 40, 40);
        const auto start = littleEndian(section, 12, 4);
        if (relative < start || relative - start >= littleEndian(section, 8, 4))
            continue;
        const auto flags = littleEndian(section, 36, 4);
        constexpr unsigned initializedData = 0x40;
        constexpr unsigned readable = 0x40000000;
        constexpr unsigned executable = 0x20000000;
        if ((flags & (initializedData | readable | executable)) != (initializedData | readable))
            return false;
        const auto data = range(image, littleEndian(section, 20, 4), littleEndian(section, 16, 4));
        return relative - start < data.size() && data[relative - start] == 1;
    }
    return false;
}

bool machMarker(std::string_view image, std::uint64_t address)
{
    constexpr unsigned segment64 = 0x19;
    const auto count = littleEndian(image, 16, 4);
    auto commands = range(image, 32, littleEndian(image, 20, 4));
    for (std::size_t index = 0; index < count; ++index) {
        const auto size = littleEndian(commands, 4, 4);
        require(size >= 8, "invalid Mach-O load command");
        const auto command = range(commands, 0, size);
        commands.remove_prefix(size);
        if (littleEndian(command, 0, 4) != segment64)
            continue;
        const auto sectionCount = littleEndian(command, 64, 4);
        for (std::size_t sectionIndex = 0; sectionIndex < sectionCount; ++sectionIndex) {
            const auto section = range(command, 72 + sectionIndex * 80, 80);
            const auto start = littleEndian(section, 32, 8);
            const auto length = littleEndian(section, 40, 8);
            if (address < start || address - start >= length)
                continue;
            constexpr unsigned sectionTypeAndCode = 0x800004ff;
            if ((littleEndian(section, 64, 4) & sectionTypeAndCode) != 0)
                return false;
            return range(image, littleEndian(section, 48, 4), length)[address - start] == 1;
        }
    }
    return false;
}

/// Match the linked signatures to the expected native imports before publishing.
void verifyMappedSignatures(const tools::fs::path& executable,
    const tools::fs::path& mapPath,
    const std::set<std::string>& operations,
    bool windows)
{
    const auto image = tools::readFile(executable, 64U << 20);
    std::istringstream map(tools::readFile(mapPath, 64U << 20));
    std::set<std::string> pending;
    for (const auto& operation : operations)
        pending.insert(nativeOperationSignatureSymbol(operation));

    std::string line;
    while (std::getline(map, line)) {
        if (line.starts_with("# Dead Stripped Symbols:"))
            break;
        if (line.find(nativeOperationSignaturePrefix) == std::string::npos)
            continue;
        std::istringstream fields(line);
        std::string name;
        std::string address;
        std::string size;
        if (windows) {
            std::string position;
            if (!(fields >> position >> name >> address) || position.find(':') == std::string::npos)
                continue;
        } else {
            if (!line.starts_with("0x") || !(fields >> address >> size))
                continue;
            fields.ignore(std::numeric_limits<std::streamsize>::max(), ']');
            if (!(fields >> name) || !name.starts_with('_'))
                continue;
            name.erase(0, 1);
        }
        if (!pending.contains(name))
            continue;
        const auto location = hexField(address);
        const bool valid = windows ? peMarker(image, location) : machMarker(image, location);
        require(valid, "invalid linked native dependency ABI marker: " + name);
        pending.erase(name);
    }
    if (!pending.empty())
        throw std::runtime_error("missing linked native dependency ABI marker: " + *pending.begin());
}

void verifySharedRuntimeReference(const tools::fs::path& executable, std::string_view runtimeName)
{
    const auto image = tools::readFile(executable, 64U << 20);
    constexpr unsigned dynamicSection = 6;
    constexpr unsigned stringTable = 3;
    constexpr unsigned needed = 1;
    constexpr unsigned runpath = 29;
    constexpr std::size_t entrySize = 16;
    const auto sectionCount = littleEndian(image, 60, 2);
    require(littleEndian(image, 58, 2) == sectionHeaderSize && sectionCount != 0,
        "Linux shared executable requires ELF section headers");
    const auto sections = range(image, littleEndian(image, 40, 8), sectionCount * sectionHeaderSize);
    for (std::size_t index = 0; index < sectionCount; ++index) {
        const auto section = sections.substr(index * sectionHeaderSize, sectionHeaderSize);
        if (littleEndian(section, 4, 4) != dynamicSection)
            continue;

        const auto stringsIndex = littleEndian(section, 40, 4);
        const auto entries = sectionData(image, section);
        require(stringsIndex < sectionCount && entries.size() % entrySize == 0,
            "invalid Linux executable dynamic table");
        const auto stringsSection = sections.substr(stringsIndex * sectionHeaderSize, sectionHeaderSize);
        require(littleEndian(stringsSection, 4, 4) == stringTable, "invalid Linux executable dynamic names");
        const auto names = sectionData(image, stringsSection);
        bool matchedRuntime = false;
        bool matchedRunpath = false;
        for (std::size_t offset = 0; offset < entries.size(); offset += entrySize) {
            const auto tag = littleEndian(entries, offset, 8);
            if (tag == 0)
                break;
            if (tag != needed && tag != runpath)
                continue;
            const auto start = littleEndian(entries, offset + 8, 8);
            require(start < names.size(), "invalid Linux executable dynamic name");
            const auto text = names.substr(start);
            const auto end = text.find('\0');
            require(end != std::string_view::npos, "unterminated Linux executable dynamic name");
            const auto name = text.substr(0, end);
            matchedRuntime = matchedRuntime || (tag == needed && name == runtimeName);
            matchedRunpath = matchedRunpath || (tag == runpath && name == "$ORIGIN");
        }
        require(matchedRuntime && matchedRunpath, "Linux executable does not reference its pinned runtime beside the app");
        return;
    }
    require(false, "Linux shared executable has no dynamic table");
}

void verifyNativeLinkedSignatures(const tools::fs::path& executable, const std::set<std::string>& operations)
{
    const auto image = tools::readFile(executable, 64U << 20);
    // The publication path has already checked the ELF64 little-endian header.
    const auto sectionOffset = littleEndian(image, 40, 8);
    const auto sectionCount = littleEndian(image, 60, 2);
    require(littleEndian(image, 58, 2) == sectionHeaderSize && sectionCount != 0,
        "native dependency signature verification requires ELF section headers");
    const auto sections = range(image, sectionOffset, sectionCount * sectionHeaderSize);

    std::map<std::string, std::string, std::less<>> entries;
    std::set<std::string, std::less<>> pendingMarkers;
    for (const auto& operation : operations) {
        auto marker = nativeOperationSignatureSymbol(operation);
        pendingMarkers.insert(marker);
        entries.emplace(nativeOperationSymbol(operation), std::move(marker));
    }

    std::set<std::string> requiredMarkers;
    bool hasSymbolTable = false;

    constexpr unsigned symbolTable = 2;
    constexpr unsigned stringTable = 3;
    for (std::size_t offset = 0; offset < sections.size(); offset += sectionHeaderSize) {
        const auto section = sections.substr(offset, sectionHeaderSize);
        if (littleEndian(section, 4, 4) != symbolTable)
            continue;

        hasSymbolTable = true;
        const auto stringIndex = littleEndian(section, 40, 4);
        const auto symbols = sectionData(image, section);
        require(stringIndex < sectionCount && littleEndian(section, 56, 8) == symbolSize &&
                symbols.size() % symbolSize == 0, "invalid ELF symbol table for native dependency verification");

        const auto stringsSection = sections.substr(stringIndex * sectionHeaderSize, sectionHeaderSize);
        require(littleEndian(stringsSection, 4, 4) == stringTable,
            "invalid ELF symbol names for native dependency verification");
        const auto names = sectionData(image, stringsSection);

        for (std::size_t position = 0; position < symbols.size(); position += symbolSize) {
            const auto symbol = symbols.substr(position, symbolSize);
            constexpr unsigned localBinding = 0;
            const auto binding = static_cast<unsigned char>(symbol[4]) >> 4;
            if (binding == localBinding)
                continue;

            const auto nameOffset = littleEndian(symbol, 0, 4);
            require(nameOffset < names.size(), "invalid ELF symbol name for native dependency verification");
            const auto remaining = names.substr(nameOffset);
            const auto end = remaining.find('\0');
            require(end != std::string_view::npos, "unterminated ELF symbol name for native dependency verification");
            const auto name = remaining.substr(0, end);
            if (const auto entry = entries.find(name); entry != entries.end()) {
                // A relocatable link may leave a referenced provider undefined.
                // The ABI marker alone does not establish that its code was bound.
                const auto sectionIndex = littleEndian(symbol, 6, 2);
                require(sectionIndex != 0 && sectionIndex < sectionCount,
                    "unbound native dependency operation: " + std::string(name));
                requiredMarkers.insert(entry->second);
            }

            const auto expected = pendingMarkers.find(name);
            if (expected != pendingMarkers.end()) {
                verifySignature(image, sections, symbol, name);
                pendingMarkers.erase(expected);
            }
        }
    }

    require(hasSymbolTable, "native dependency signature verification requires linked ELF symbols");
    // LLVM can discard a call before linking. In that case neither symbol
    // needs to appear in the executable.
    for (const auto& marker : requiredMarkers)
        require(!pendingMarkers.contains(marker), "missing linked native dependency ABI marker: " + marker);
}

}
