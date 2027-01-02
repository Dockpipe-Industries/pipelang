// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeLinkedSignatures.hpp"
#include "../NativeDependencySignature.hpp"

#include <charconv>
#include <limits>
#include <sstream>

namespace pipelang::models::native_ir {
namespace {

constexpr std::size_t sectionHeaderSize = 64;

// ELF32 places st_info and st_shndx after st_value and st_size.
// ELF64 places them before those fields.
struct ElfLayout {
    explicit ElfLayout(bool wide)
        : word(wide ? 8 : 4), sectionSize(wide ? 64 : 40), symbolSize(wide ? 24 : 16),
          sectionTable(wide ? 40 : 32), sectionStride(wide ? 58 : 46),
          symbolInfo(wide ? 4 : 12), symbolValue(wide ? 8 : 4) {}

    std::size_t word;
    std::size_t sectionSize;
    std::size_t symbolSize;
    std::size_t sectionTable;
    std::size_t sectionStride;
    std::size_t symbolInfo;
    std::size_t symbolValue;
};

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

std::string_view sectionData(std::string_view image, std::string_view section, std::size_t word = 8)
{
    return range(image, littleEndian(section, 8 + 2 * word, word), littleEndian(section, 8 + 3 * word, word));
}

bool inExecutableSection(const ElfLayout& layout, std::string_view image, std::string_view sections,
                         std::string_view symbol, std::uint64_t index)
{
    const auto section = sections.substr(index * layout.sectionSize, layout.sectionSize);
    const auto flags = littleEndian(section, 8, layout.word);
    const auto start = littleEndian(section, 8 + layout.word, layout.word);
    const auto address = littleEndian(symbol, layout.symbolValue, layout.word);
    const auto bytes = sectionData(image, section, layout.word);
    constexpr unsigned allocatedExecutable = 0x6;
    return littleEndian(section, 4, 4) == 1 && (flags & allocatedExecutable) == allocatedExecutable &&
           address >= start && address - start < bytes.size();
}

void verifySignature(const ElfLayout& layout, std::string_view image,
    std::string_view sections,
    std::string_view symbol,
    std::string_view name)
{
    const auto message = "invalid linked native dependency ABI marker: " + std::string(name);
    constexpr unsigned objectSymbol = 1;
    const auto sectionIndex = littleEndian(symbol, layout.symbolInfo + 2, 2);
    require((static_cast<unsigned char>(symbol[layout.symbolInfo]) & 0x0f) == objectSymbol &&
            littleEndian(symbol, layout.symbolValue + layout.word, layout.word) == 1 && sectionIndex != 0 &&
            sectionIndex < sections.size() / layout.sectionSize, message);

    const auto section = sections.substr(sectionIndex * layout.sectionSize, layout.sectionSize);
    constexpr unsigned programBits = 1;
    constexpr unsigned allocatedSection = 2;
    constexpr unsigned executableSection = 4;
    const auto address = littleEndian(symbol, layout.symbolValue, layout.word);
    const auto sectionAddress = littleEndian(section, 8 + layout.word, layout.word);
    require(littleEndian(section, 4, 4) == programBits &&
            (littleEndian(section, 8, layout.word) & (allocatedSection | executableSection)) == allocatedSection &&
            address >= sectionAddress, message);
    const auto bytes = sectionData(image, section, layout.word);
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

enum class MappedSymbol { Function, AbiMarker };

bool matchesPeSymbol(std::string_view image, std::uint64_t address, MappedSymbol kind)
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
        if (kind == MappedSymbol::Function) {
            constexpr unsigned code = 0x20;
            const auto bytes = range(image, littleEndian(section, 20, 4), littleEndian(section, 16, 4));
            return (flags & (code | executable)) == (code | executable) && relative - start < bytes.size();
        }
        if ((flags & (initializedData | readable | executable)) != (initializedData | readable))
            return false;
        const auto data = range(image, littleEndian(section, 20, 4), littleEndian(section, 16, 4));
        return relative - start < data.size() && data[relative - start] == 1;
    }
    return false;
}

bool matchesMachSymbol(std::string_view image, std::uint64_t address, MappedSymbol kind)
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
            if (kind == MappedSymbol::Function) {
                constexpr unsigned execute = 4;
                constexpr unsigned pureInstructions = 0x80000000;
                const auto flags = littleEndian(section, 64, 4);
                const auto protection = littleEndian(command, 60, 4);
                if ((protection & execute) == 0 || (flags & pureInstructions) == 0 || (flags & 0xff) != 0)
                    return false;
                return address - start < range(image, littleEndian(section, 48, 4), length).size();
            }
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
    bool windows, const std::set<std::string>& runtimeImports)
{
    const auto image = tools::readFile(executable, 64U << 20);
    std::istringstream map(tools::readFile(mapPath, 64U << 20));
    std::set<std::string> pending = runtimeImports;
    for (const auto& operation : operations) {
        pending.insert(nativeOperationSymbol(operation));
        pending.insert(nativeOperationSignatureSymbol(operation));
    }

    std::string line;
    while (std::getline(map, line)) {
        if (line.starts_with("# Dead Stripped Symbols:"))
            break;
        if (line.find(nativeOperationPrefix) == std::string::npos &&
            line.find(nativeOperationSignaturePrefix) == std::string::npos &&
            line.find("pipelang_native_v19_") == std::string::npos)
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
        const bool runtime = runtimeImports.contains(name);
        const bool operation = name.starts_with(nativeOperationPrefix);
        const auto kind = (runtime || operation) ? MappedSymbol::Function : MappedSymbol::AbiMarker;
        const bool valid = windows ? matchesPeSymbol(image, location, kind) : matchesMachSymbol(image, location, kind);
        if (runtime)
            require(valid, "invalid package runtime function: " + name);
        else if (operation)
            require(valid, "invalid linked native dependency operation: " + name);
        else
            require(valid, "invalid linked native dependency ABI marker: " + name);
        pending.erase(name);
    }
    if (!pending.empty()) {
        if (runtimeImports.contains(*pending.begin()))
            throw std::runtime_error("missing linked package runtime function: " + *pending.begin());
        if (pending.begin()->starts_with(nativeOperationPrefix))
            throw std::runtime_error("missing linked native dependency operation: " + *pending.begin());
        throw std::runtime_error("missing linked native dependency ABI marker: " + *pending.begin());
    }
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

namespace {

struct MachBinding {
    bool marker;
    bool host = false;
    bool referenced = false;
    bool defined = false;
};

using MachBindings = std::map<std::string, MachBinding, std::less<>>;

// Mach-O nlist_64 has no symbol size. Resolve each definition through its
// one-based section ordinal, never through a matching virtual address alone.
void checkMachDefinition(std::string_view image, const std::vector<std::string_view>& sections,
                         std::string_view symbol, std::string_view name, const MachBinding& binding,
                         std::size_t symbolOffset)
{
    const auto message = std::string(binding.marker ? "invalid linked native dependency ABI marker: " :
                                                     "unbound hosted symbol: ") + std::string(name);
    constexpr unsigned externalSection = 0x0f;
    constexpr unsigned weakDefinition = 0x80;
    const auto ordinal = littleEndian(symbol, 5, 1);
    require(littleEndian(symbol, 4, 1) == externalSection && ordinal > 0 && ordinal <= sections.size() &&
            (littleEndian(symbol, 6, 2) & weakDefinition) == 0, message);
    const auto section = sections[ordinal - 1];
    const auto start = littleEndian(section, 32, 8);
    const auto size = littleEndian(section, 40, 8);
    const auto address = littleEndian(symbol, 8, 8);
    const auto flags = littleEndian(section, 64, 4);
    constexpr unsigned instructions = 0x80000400;
    constexpr unsigned debug = 0x02000000;
    require(address >= start && address - start < size && (flags & debug) == 0, message);
    const auto offset = littleEndian(section, 48, 4);
    require(offset >= 32 + littleEndian(image, 20, 4) && offset <= symbolOffset &&
            size <= symbolOffset - offset, message);
    const auto bytes = range(image, offset, size);
    if (binding.host)
        require((flags & (instructions | 0xff)) == 0, message);
    else if (binding.marker)
        require((flags & (instructions | 0xff)) == 0 && bytes[address - start] == 1, message);
    else
        require((flags & instructions) != 0 && (flags & 0xff) == 0, message);
}

template<class Visitor>
void visitMachSymbols(std::string_view image, Visitor visit)
{
    constexpr unsigned segment64 = 0x19;
    constexpr unsigned symbolTable = 2;
    constexpr unsigned symbolBytes = 16;
    std::vector<std::string_view> sections;
    std::string_view symbols;
    std::string_view names;
    bool found = false;
    const auto count = littleEndian(image, 16, 4);
    auto commands = range(image, 32, littleEndian(image, 20, 4));
    const auto headerEnd = 32 + commands.size();
    for (std::size_t index = 0; index < count; ++index) {
        const auto size = littleEndian(commands, 4, 4);
        require(size >= 8 && size % 8 == 0, "invalid Mach-O load command");
        const auto command = range(commands, 0, size);
        commands.remove_prefix(size);
        const auto kind = littleEndian(command, 0, 4);
        if (kind == segment64) {
            const auto number = littleEndian(command, 64, 4);
            require(number <= 255 - sections.size() && size == 72 + 80 * number,
                    "invalid Mach-O section table");
            for (std::size_t section = 0; section < number; ++section) {
                const auto entry = range(command, 72 + 80 * section, 80);
                sections.push_back(entry);
            }
        } else if (kind == symbolTable) {
            require(!found && size == 24, "invalid Mach-O symbol table");
            found = true;
            const auto offset = littleEndian(command, 8, 4);
            const auto strings = littleEndian(command, 16, 4);
            symbols = range(image, offset, littleEndian(command, 12, 4) * symbolBytes);
            names = range(image, strings, littleEndian(command, 20, 4));
            require(offset >= headerEnd && strings >= offset + symbols.size(),
                    "overlapping Mach-O symbol tables");
        }
    }
    require(commands.empty() && found && !symbols.empty() && !names.empty(),
            "hosted native dependencies require Mach-O symbols");

    for (std::size_t offset = 0; offset < symbols.size(); offset += symbolBytes) {
        const auto symbol = symbols.substr(offset, symbolBytes);
        const auto type = littleEndian(symbol, 4, 1);
        constexpr unsigned debugSymbol = 0xe0;
        if ((type & debugSymbol) != 0)
            continue;
        const auto nameOffset = littleEndian(symbol, 0, 4);
        require(nameOffset < names.size(), "invalid Mach-O symbol name");
        const auto remaining = names.substr(nameOffset);
        const auto end = remaining.find('\0');
        require(end != std::string_view::npos, "unterminated Mach-O symbol name");
        visit(remaining.substr(0, end), type, symbol, sections, symbols.data() - image.data());
    }
}

void inspectMachBindings(std::string_view image, MachBindings& bindings, bool receiver)
{
    visitMachSymbols(image, [&](std::string_view name, unsigned type, std::string_view symbol,
                                const std::vector<std::string_view>& sections, std::size_t symbolOffset) {
        const auto item = bindings.find(name);
        if (item == bindings.end())
            return;
        auto& binding = item->second;
        if (receiver && !binding.host) {
            require(type == 1 && !binding.referenced, "invalid Mach-O native dependency import: " + std::string(name));
            binding.referenced = true;
        } else {
            require(!binding.defined, "duplicate Mach-O native dependency: " + std::string(name));
            checkMachDefinition(image, sections, symbol, name, binding, symbolOffset);
            binding.defined = true;
        }
    });
}

}

void verifyMachHostedDependencies(std::string_view receiver, std::string_view linked,
                                  std::string_view hostSymbol,
                                  const std::set<std::string>& operations)
{
    require(littleEndian(receiver, 8, 4) == littleEndian(linked, 8, 4),
            "hosted Mach-O dependency link changed CPU subtype");
    MachBindings bindings;
    for (const auto& operation : operations) {
        bindings.emplace("_" + nativeOperationSymbol(operation), MachBinding{false});
        bindings.emplace("_" + nativeOperationSignatureSymbol(operation), MachBinding{true});
    }
    auto [host, inserted] = bindings.emplace("_" + std::string(hostSymbol), MachBinding{false, true});
    require(inserted, "host symbol conflicts with a native dependency");
    inspectMachBindings(receiver, bindings, true);
    require(host->second.defined, "missing hosted receiver export before Mach-O link");
    host->second.defined = false;
    inspectMachBindings(linked, bindings, false);
    require(host->second.defined, "missing hosted receiver export after Mach-O link");
    // LLVM can drop a call. Only a pair absent from both objects may be skipped.
    for (const auto& operation : operations) {
        const auto& entry = bindings.at("_" + nativeOperationSymbol(operation));
        const auto& marker = bindings.at("_" + nativeOperationSignatureSymbol(operation));
        if (!entry.referenced && !marker.referenced && !entry.defined && !marker.defined)
            continue;
        require(entry.defined, "missing linked native dependency operation: " + operation);
        require(marker.defined, "missing linked native dependency ABI marker: " + operation);
    }
}

namespace {

enum class ElfSymbols : unsigned {
    Regular = 2,
    Dynamic = 11
};

template<class Visitor>
void visitElfSymbols(std::string_view image, Visitor visit, ElfSymbols table = ElfSymbols::Regular)
{
    require(image.size() >= 6 && image.starts_with("\x7f" "ELF") &&
            (image[4] == 1 || image[4] == 2) && image[5] == 1,
        "native dependency signature verification requires little-endian ELF");
    const ElfLayout layout(image[4] == 2);
    const auto sectionOffset = littleEndian(image, layout.sectionTable, layout.word);
    const auto sectionCount = littleEndian(image, layout.sectionStride + 2, 2);
    require(littleEndian(image, layout.sectionStride, 2) == layout.sectionSize && sectionCount != 0,
        "native dependency signature verification requires ELF section headers");
    const auto sections = range(image, sectionOffset, sectionCount * layout.sectionSize);

    bool hasSymbolTable = false;

    const auto symbolTable = static_cast<unsigned>(table);
    constexpr unsigned stringTable = 3;
    for (std::size_t offset = 0; offset < sections.size(); offset += layout.sectionSize) {
        const auto section = sections.substr(offset, layout.sectionSize);
        if (littleEndian(section, 4, 4) != symbolTable)
            continue;

        hasSymbolTable = true;
        const auto stringIndex = littleEndian(section, 8 + 4 * layout.word, 4);
        const auto symbols = sectionData(image, section, layout.word);
        require(stringIndex < sectionCount && littleEndian(section, layout.sectionSize - layout.word, layout.word) == layout.symbolSize &&
                symbols.size() % layout.symbolSize == 0, "invalid ELF symbol table for native dependency verification");

        const auto stringsSection = sections.substr(stringIndex * layout.sectionSize, layout.sectionSize);
        require(littleEndian(stringsSection, 4, 4) == stringTable,
            "invalid ELF symbol names for native dependency verification");
        const auto names = sectionData(image, stringsSection, layout.word);

        for (std::size_t position = 0; position < symbols.size(); position += layout.symbolSize) {
            const auto symbol = symbols.substr(position, layout.symbolSize);
            constexpr unsigned localBinding = 0;
            const auto binding = static_cast<unsigned char>(symbol[layout.symbolInfo]) >> 4;
            if (binding == localBinding)
                continue;

            const auto nameOffset = littleEndian(symbol, 0, 4);
            require(nameOffset < names.size(), "invalid ELF symbol name for native dependency verification");
            const auto remaining = names.substr(nameOffset);
            const auto end = remaining.find('\0');
            require(end != std::string_view::npos, "unterminated ELF symbol name for native dependency verification");
            const auto name = remaining.substr(0, end);
            visit(layout, sections, symbol, name);
        }
    }
    require(hasSymbolTable, "native dependency signature verification requires linked ELF symbols");
}

// The runtime declares its entire ABI. Admit references only from instructions
// emitted for this program, including the allocator passed to constructors.
std::set<std::string_view> emittedRuntimeReferences(std::string_view llvmIr)
{
    constexpr std::string_view allocator = "pipelang_native_v19_allocate_receiver";
    constexpr std::string_view construction = "\"(ptr %runtime, ptr @";
    std::set<std::string_view> references;
    while (!llvmIr.empty()) {
        const auto end = llvmIr.find('\n');
        const auto line = llvmIr.substr(0, end);
        llvmIr.remove_prefix(end == std::string_view::npos ? llvmIr.size() : end + 1);
        if (!line.starts_with("  "))
            continue;
        const auto at = line.find('@');
        if (at == std::string_view::npos)
            continue;
        const auto prefix = line.substr(0, at);
        if (prefix.find_first_of(";\"") != std::string_view::npos || prefix.find("call ") == std::string_view::npos)
            continue;

        const auto callee = line.substr(at + 1);
        if (callee.starts_with("pipelang_native_v19_")) {
            const auto arguments = callee.find('(');
            if (arguments != std::string_view::npos)
                references.insert(callee.substr(0, arguments));
        } else if (prefix.ends_with(" = call i32 ") && callee.starts_with('"')) {
            // Construction calls use a quoted destination. Inspect only the
            // first two arguments, never arbitrary constants or debug text.
            const auto quote = callee.find('"', 1);
            if (quote == std::string_view::npos || !callee.substr(quote).starts_with(construction))
                continue;
            const auto callback = callee.substr(quote + construction.size());
            const auto delimiter = callback.find_first_of(",)");
            if (delimiter != std::string_view::npos && callback.substr(0, delimiter) == allocator)
                references.insert(allocator);
        }
    }
    return references;
}

template<class Visitor>
void visitCoffExternals(std::string_view object, Visitor visit)
{
    constexpr unsigned symbolBytes = 18;
    const auto offset = littleEndian(object, 8, 4);
    const auto count = littleEndian(object, 12, 4);
    const auto sectionCount = littleEndian(object, 2, 2);
    require(offset >= 20 + 40 * sectionCount && count != 0, "invalid COFF symbol table");
    const auto symbols = range(object, offset, count * symbolBytes);
    const auto stringsOffset = offset + symbols.size();
    const auto strings = range(object, stringsOffset, littleEndian(object, stringsOffset, 4));
    require(strings.size() >= 4, "invalid COFF string table");
    for (std::size_t index = 0; index < count;) {
        const auto symbol = symbols.substr(index * symbolBytes, symbolBytes);
        const auto auxiliary = littleEndian(symbol, 17, 1);
        require(auxiliary < count - index, "invalid COFF auxiliary records");
        index += auxiliary + 1;
        constexpr unsigned external = 2;
        constexpr unsigned weakExternal = 105;
        const auto storage = littleEndian(symbol, 16, 1);
        if (storage != external && storage != weakExternal)
            continue;

        auto name = symbol.substr(0, 8);
        if (littleEndian(symbol, 0, 4) == 0) {
            const auto start = littleEndian(symbol, 4, 4);
            require(start >= 4 && start < strings.size(), "invalid COFF symbol name");
            name = strings.substr(start);
            require(name.find('\0') != std::string_view::npos, "unterminated COFF symbol name");
        }
        name = name.substr(0, name.find('\0'));
        const auto section = littleEndian(symbol, 12, 2);
        require(!name.empty() && section <= sectionCount, "invalid COFF external symbol");
        visit(name, section != 0);
    }
}

template<class Visitor>
void visitPackageExternals(ObjectFormat format, std::string_view object, Visitor inspect)
{
    switch (format) {
    case ObjectFormat::Elf:
        visitElfSymbols(object, [&](const ElfLayout& layout, std::string_view, std::string_view symbol,
                                    std::string_view name) {
            inspect(name, littleEndian(symbol, layout.symbolInfo + 2, 2) != 0);
        });
        break;
    case ObjectFormat::Coff:
        visitCoffExternals(object, inspect);
        break;
    case ObjectFormat::MachO:
        visitMachSymbols(object, [&](std::string_view name, unsigned type, std::string_view,
                                     const std::vector<std::string_view>&, std::size_t) {
            constexpr unsigned external = 1;
            constexpr unsigned sectionDefinition = 0x0e;
            if ((type & external) == 0)
                return;
            const auto kind = type & 0x0e;
            require((kind == 0 || kind == sectionDefinition) && name.starts_with('_'),
                    "invalid Mach-O package external symbol");
            inspect(name.substr(1), kind == sectionDefinition);
        });
        break;
    case ObjectFormat::Wasm:
        throw std::runtime_error("package imports require a native object");
    }
}

constexpr bool isCodegenHelper(ObjectFormat format, std::string_view target, std::string_view name)
{
    // Large stack frames require the probe selected by the Windows backend.
    if (format == ObjectFormat::Coff) {
        if (target == "windows-x64" && name == "___chkstk_ms")
            return true;
        if (target == "windows-arm64" && name == "__chkstk")
            return true;
    }
    // On Intel Darwin, LLVM also emits ___bzero. Mach-O import decoding
    // has already removed the single ABI prefix underscore.
    if (format == ObjectFormat::MachO && target == "macos-x64" && name == "__bzero")
        return true;

    // LLVM lowers zero fills and repeated 16-byte patterns to libSystem calls on Darwin.
    if (format == ObjectFormat::MachO && (name == "bzero" || name == "memset_pattern16"))
        return true;

    // LLVM may introduce memory intrinsics and integer division helpers.
    return name == "_GLOBAL_OFFSET_TABLE_" || name == "memcpy" || name == "memmove" ||
           name == "memset" || name == "__divdi3" || name == "__udivdi3" ||
           name == "__moddi3" || name == "__umoddi3";
}

static_assert(isCodegenHelper(ObjectFormat::MachO, "macos-x64", "__bzero"));
static_assert(!isCodegenHelper(ObjectFormat::MachO, "macos-arm64", "__bzero"));
static_assert(!isCodegenHelper(ObjectFormat::Elf, "linux-x64", "__bzero"));
static_assert(!isCodegenHelper(ObjectFormat::MachO, "macos-x64", "__bzero_extra"));

}

void verifyProviderSymbols(ObjectFormat format, std::string_view member, std::string_view archive)
{
    // The provider ABI uses pipelang_dependency_* entry points. Only compiler
    // output may call the private runtime or supply its application descriptor.
    const auto inspect = [&](std::string_view name) {
        if (format == ObjectFormat::Coff && name.starts_with("__imp_"))
            name.remove_prefix(6);
        if (name.starts_with("pipelang_native_"))
            throw std::runtime_error("private runtime symbol in native dependency " +
                                     std::string(archive) + ": " + std::string(name));
    };
    switch (format) {
    case ObjectFormat::Elf:
        visitElfSymbols(member, [&](const ElfLayout&, std::string_view, std::string_view, std::string_view name) {
            inspect(name);
        });
        break;
    case ObjectFormat::Coff:
        visitCoffExternals(member, [&](std::string_view name, bool) {
            inspect(name);
        });
        break;
    case ObjectFormat::MachO:
        visitMachSymbols(member, [&](std::string_view name, unsigned type, std::string_view,
                                     const std::vector<std::string_view>&, std::size_t) {
            constexpr unsigned external = 1;
            if ((type & external) != 0 && name.starts_with('_'))
                inspect(name.substr(1));
        });
        break;
    case ObjectFormat::Wasm:
        throw std::runtime_error("native dependencies require a native object");
    }
}

void verifyNumericPackageImports(const Target& target, std::string_view object, std::string_view entry)
{
    bool hasEntry = false;
    visitPackageExternals(target.format, object, [&](std::string_view name, bool defined) {
        if (defined) {
            if (name == entry)
                hasEntry = true;
            return;
        }
        // Position-independent i686 ELF objects reference the linker-provided GOT base.
        if (target.format == ObjectFormat::Elf && target.architecture == Architecture::X86 &&
            name == "_GLOBAL_OFFSET_TABLE_")
            return;
        throw std::runtime_error("numeric package object has undeclared external symbol: " + std::string(name));
    });
    require(hasEntry, "package object has no numeric entry: " + std::string(entry));
}

std::set<std::string> verifyPackageImports(ObjectFormat format, std::string_view object, std::string_view llvmIr,
                                           const std::set<std::string>& operations, std::string_view target,
                                           std::string_view hostSymbol)
{
    const auto references = emittedRuntimeReferences(llvmIr);
    std::set<std::string, std::less<>> providers;
    for (const auto& operation : operations) {
        providers.insert(nativeOperationSymbol(operation));
        providers.insert(nativeOperationSignatureSymbol(operation));
    }

    std::set<std::string> imports;
    const std::string_view entry = hostSymbol.empty() ? "pipelang_native_v19_entry" : hostSymbol;
    bool hasEntry = false;
    const auto inspect = [&](std::string_view name, bool defined) {
        if (defined) {
            if (name == entry)
                hasEntry = true;
            require(!references.contains(name) && !providers.contains(name),
                    "package object defines an imported service: " + std::string(name));
            return;
        }
        if (providers.contains(name) || isCodegenHelper(format, target, name))
            return;
        if (!references.contains(name))
            throw std::runtime_error("target " + std::string(target) +
                                     " package object has undeclared external symbol: " + std::string(name));
        imports.emplace(name);
    };
    visitPackageExternals(format, object, inspect);
    if (hostSymbol.empty())
        require(hasEntry, "package runtime object has no application entry");
    else
        require(hasEntry, "package object has no hosted entry: " + std::string(hostSymbol));
    return imports;
}

void verifyLinkedRuntimeImports(const tools::fs::path& executable, const std::set<std::string>& imports,
                                const tools::fs::path& sharedRuntime)
{
    const bool shared = !sharedRuntime.empty();
    std::set<std::string_view> pending(imports.begin(), imports.end());
    if (shared) {
        // DT_NEEDED alone can survive a local definition replacing an imported service.
        const auto application = tools::readFile(executable, 64U << 20);
        visitElfSymbols(application, [&](const ElfLayout& layout, std::string_view, std::string_view symbol,
                                        std::string_view name) {
            if (!pending.contains(name))
                return;
            const auto index = littleEndian(symbol, layout.symbolInfo + 2, 2);
            const auto info = static_cast<unsigned char>(symbol[layout.symbolInfo]);
            const auto visibility = symbol[layout.symbolInfo + 1] & 3;
            require(index == 0 && info == 0x12 && visibility == 0,
                    "invalid shared package runtime import: " + std::string(name));
            pending.erase(name);
        }, ElfSymbols::Dynamic);
        if (!pending.empty())
            throw std::runtime_error("missing shared package runtime import: " + std::string(*pending.begin()));
        pending.insert(imports.begin(), imports.end());
    }

    const auto image = tools::readFile(shared ? sharedRuntime : executable, 64U << 20);
    visitElfSymbols(image, [&](const ElfLayout& layout, std::string_view sections, std::string_view symbol,
                               std::string_view name) {
        if (!pending.contains(name))
            return;
        const auto index = littleEndian(symbol, layout.symbolInfo + 2, 2);
        const auto info = static_cast<unsigned char>(symbol[layout.symbolInfo]);
        constexpr unsigned globalFunction = 0x12;
        require(info == globalFunction && index > 0 && index < sections.size() / layout.sectionSize,
                "unbound package runtime function: " + std::string(name));
        if (shared)
            require((symbol[layout.symbolInfo + 1] & 3) == 0,
                    "hidden shared package runtime function: " + std::string(name));
        require(inExecutableSection(layout, image, sections, symbol, index),
                "invalid package runtime function: " + std::string(name));
        pending.erase(name);
    }, shared ? ElfSymbols::Dynamic : ElfSymbols::Regular);
    if (!pending.empty())
        throw std::runtime_error("missing linked package runtime function: " + std::string(*pending.begin()));
}

void verifyNativeLinkedSignatures(std::string_view receiver, const tools::fs::path& executable,
                                  const std::set<std::string>& operations)
{
    struct Binding {
        bool referenced = false;
        bool defined = false;
        bool marker = false;
    };
    std::map<std::string, Binding, std::less<>> bindings;
    for (const auto& operation : operations)
        bindings.try_emplace(operation);

    // A call dropped by LLVM may have no symbols at all. A linker may not
    // drop either half of a binding still referenced by the receiver.
    visitElfSymbols(receiver, [&](const ElfLayout&, std::string_view, std::string_view, std::string_view name) {
        if (name.starts_with(nativeOperationPrefix))
            name.remove_prefix(nativeOperationPrefix.size());
        else if (name.starts_with(nativeOperationSignaturePrefix))
            name.remove_prefix(nativeOperationSignaturePrefix.size());
        else
            return;
        if (auto found = bindings.find(name); found != bindings.end())
            found->second.referenced = true;
    });

    const auto image = tools::readFile(executable, 64U << 20);
    visitElfSymbols(image, [&](const ElfLayout& layout, std::string_view sections, std::string_view symbol,
                               std::string_view name) {
        if (name.starts_with(nativeOperationSignaturePrefix)) {
            const auto found = bindings.find(name.substr(nativeOperationSignaturePrefix.size()));
            if (found == bindings.end())
                return;
            verifySignature(layout, image, sections, symbol, name);
            found->second.marker = true;
            return;
        }
        if (!name.starts_with(nativeOperationPrefix))
            return;
        const auto found = bindings.find(name.substr(nativeOperationPrefix.size()));
        if (found == bindings.end())
            return;
        const auto index = littleEndian(symbol, layout.symbolInfo + 2, 2);
        require(index != 0 && index < sections.size() / layout.sectionSize,
                "unbound native dependency operation: " + std::string(name));
        constexpr unsigned globalFunction = 0x12;
        require(static_cast<unsigned char>(symbol[layout.symbolInfo]) == globalFunction &&
                inExecutableSection(layout, image, sections, symbol, index),
                "invalid linked native dependency operation: " + std::string(name));
        found->second.defined = true;
    });
    for (const auto& [operation, binding] : bindings) {
        if (!binding.referenced && !binding.defined && !binding.marker)
            continue;
        require(binding.defined, "missing linked native dependency operation: " + nativeOperationSymbol(operation));
        require(binding.marker, "missing linked native dependency ABI marker: " + nativeOperationSignatureSymbol(operation));
    }
}

}
