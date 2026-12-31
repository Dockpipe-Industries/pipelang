// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeDependencySet.hpp"
#include "NativeLinkedSignatures.hpp"
#include "TargetCapabilities.hpp"
#include "CoffImport.hpp"
#include "../NativeDependencySignature.hpp"

#include <algorithm>
#include <charconv>

namespace pipelang::models::native_ir {
namespace {

using namespace tools;

constexpr std::size_t maximumManifestBytes = 64U << 10;
constexpr std::size_t maximumArchiveBytes = 64U << 20;
constexpr std::size_t maximumDependencyBytes = 128U << 20;

std::uint64_t readIndexWord(std::string_view bytes)
{
    std::uint64_t value = 0;
    for (const unsigned char byte : bytes)
        value = (value << 8) | byte;
    return value;
}

// Darwin ranlib entries are little-endian pairs of string and archive offsets.
// LLVM-MinGW and ELF use the big-endian GNU index. Both must prove the same
// operation/signature pairing and refer to actual target object members.
std::size_t littleWord(std::string_view bytes, std::size_t width = 4)
{
    std::size_t result = 0;
    for (std::size_t index = width; index > 0; --index)
        result = (result << 8) | static_cast<unsigned char>(bytes[index - 1]);
    return result;
}

std::map<std::string, std::size_t, std::less<>> requireArchiveExports(
    std::string_view index, std::size_t wordSize, bool darwin,
    const std::vector<std::string>& operations, const std::string& name)
{
    std::map<std::string, std::size_t, std::less<>> exports;
    for (const auto& operation : operations) {
        exports.emplace(nativeOperationSymbol(operation), 0);
        exports.emplace(nativeOperationSignatureSymbol(operation), 0);
    }

    const auto invalidIndex = "invalid native dependency archive index: " + name;
    require(index.size() >= wordSize, invalidIndex);
    const auto size = darwin ? littleWord(index) : readIndexWord(index.substr(0, wordSize));
    index.remove_prefix(wordSize);
    const auto stride = darwin ? 8 : wordSize;
    if (darwin)
        require(size % stride == 0, invalidIndex);
    const auto count = darwin ? size / stride : size;
    require(count <= index.size() / stride, invalidIndex);
    auto names = index.substr(count * stride);
    if (darwin) {
        require(names.size() >= 4, invalidIndex);
        const auto length = littleWord(names);
        names.remove_prefix(4);
        require(length <= names.size(), invalidIndex);
        names = names.substr(0, length);
    }
    for (std::size_t position = 0; position < count; ++position) {
        const auto record = index.substr(position * stride, stride);
        const auto start = darwin ? littleWord(record) : 0;
        require(start < names.size(), invalidIndex);
        const auto end = names.find('\0', start);
        require(end != std::string_view::npos && end > start, invalidIndex);
        auto symbol = names.substr(start, end - start);
        if (!darwin)
            names.remove_prefix(end + 1);
        else if (symbol.starts_with('_'))
            symbol.remove_prefix(1);
        if (!symbol.starts_with(nativeOperationPrefix) && !symbol.starts_with(nativeOperationSignaturePrefix))
            continue;

        const auto found = exports.find(symbol);
        require(found != exports.end(),
            "undeclared native dependency export in " + name + ": " + std::string(symbol));
        require(found->second == 0,
            "duplicate native dependency export in " + name + ": " + std::string(symbol));

        const auto offset = darwin ? littleWord(record.substr(4)) : readIndexWord(record);
        require(offset >= 8 && offset <= maximumArchiveBytes, invalidIndex);
        found->second = static_cast<std::size_t>(offset);
    }

    for (const auto& operation : operations) {
        const auto symbol = nativeOperationSymbol(operation);
        const auto signature = nativeOperationSignatureSymbol(operation);
        const auto offset = exports.at(symbol);
        require(offset != 0, "missing native dependency export in " + name + ": " + symbol);
        require(exports.at(signature) == offset,
            "native dependency ABI signature mismatch in " + name + ": " + signature);
    }
    return exports;
}

// A COFF library may also carry a sorted linker member. Its one-based
// indices address a little-endian array of object offsets. Both indexes
// must agree on every operation and ABI marker.
void verifyCoffIndex(std::string_view index,
    const std::map<std::string, std::size_t, std::less<>>& exports,
    std::set<std::size_t>& members,
    const std::string& name)
{
    const auto invalid = "invalid COFF linker member: " + name;
    require(index.size() >= 8, invalid);
    const auto objectCount = littleWord(index);
    index.remove_prefix(4);
    require(objectCount <= 65535 && objectCount <= (index.size() - 4) / 4, invalid);
    const auto offsets = index.substr(0, objectCount * 4);
    index.remove_prefix(offsets.size());
    for (std::size_t position = 0; position < objectCount; ++position)
        members.insert(littleWord(offsets.substr(position * 4)));

    const auto count = littleWord(index);
    index.remove_prefix(4);
    require(count <= index.size() / 2, invalid);
    auto names = index.substr(count * 2);
    auto pending = exports;
    for (std::size_t position = 0; position < count; ++position) {
        const auto object = littleWord(index.substr(position * 2), 2);
        require(object > 0 && object <= objectCount, invalid);
        const auto end = names.find('\0');
        require(end != std::string_view::npos && end != 0, invalid);
        const auto symbol = names.substr(0, end);
        names.remove_prefix(end + 1);
        if (!symbol.starts_with(nativeOperationPrefix) && !symbol.starts_with(nativeOperationSignaturePrefix))
            continue;
        const auto found = pending.find(symbol);
        require(found != pending.end() && found->second == littleWord(offsets.substr((object - 1) * 4)), invalid);
        pending.erase(found);
    }
    require(pending.empty(), invalid);
}

// GNU archives end long names with "/\n". COFF libraries can use a NUL
// terminator. Only accept offsets at the start of a name.
std::string_view coffMemberName(std::string_view name, std::string_view table)
{
    if (!name.starts_with('/'))
        return name.ends_with('/') ? name.substr(0, name.size() - 1) : name;

    std::size_t offset = 0;
    const auto end = name.data() + name.size();
    const auto parsed = std::from_chars(name.data() + 1, end, offset);
    if (parsed.ec != std::errc{} || parsed.ptr != end || offset >= table.size())
        return {};
    if (offset != 0 && table[offset - 1] != '\n' && table[offset - 1] != '\0')
        return {};

    const auto tail = table.substr(offset);
    const auto length = tail.find_first_of("\n\0", 0, 2);
    if (length == std::string_view::npos)
        return {};
    const auto entry = tail.substr(0, length);
    return entry.ends_with('/') ? entry.substr(0, entry.size() - 1) : entry;
}

void requireArchiveAdmission(std::string_view archive, const Target& target, const std::string& name,
                             const std::vector<std::string>& operations)
{
    constexpr std::string_view magic = "!<arch>\n";
    constexpr std::size_t headerSize = 60;
    const auto invalidArchive = "invalid native dependency archive: " + name;
    require(archive.starts_with(magic), invalidArchive);

    archive.remove_prefix(magic.size());
    auto offset = magic.size();
    bool hasObject = false;
    bool hasIndex = false;
    bool hasCoffIndex = false;
    std::string_view coffNames;
    std::map<std::string, std::size_t, std::less<>> exports;
    std::set<std::size_t> exportMembers;
    std::set<std::size_t> coffMembers;
    while (!archive.empty()) {
        require(archive.size() >= headerSize && archive.substr(58, 2) == "`\n", invalidArchive);
        const auto paddedName = archive.substr(0, 16);
        auto memberName = paddedName.substr(0, paddedName.find(' '));
        const auto paddedSize = archive.substr(48, 10);
        const auto size = paddedSize.substr(0, paddedSize.find(' '));
        std::size_t memberSize = 0;
        const auto parsed = std::from_chars(size.data(), size.data() + size.size(), memberSize);
        require(parsed.ec == std::errc{} && parsed.ptr == size.data() + size.size() &&
                memberSize <= archive.size() - headerSize, invalidArchive);
        archive.remove_prefix(headerSize);

        auto member = archive.substr(0, memberSize);
        const bool darwin = target.format == ObjectFormat::MachO;
        if (darwin && memberName.starts_with("#1/")) {
            std::size_t length = 0;
            const auto end = memberName.data() + memberName.size();
            const auto parsedName = std::from_chars(memberName.data() + 3, end, length);
            require(parsedName.ec == std::errc{} && parsedName.ptr == end &&
                    length > 0 && length <= member.size(), invalidArchive);
            memberName = member.substr(0, length);
            memberName = memberName.substr(0, memberName.find('\0'));
            member.remove_prefix(length);
        }
        const bool symbolTable = darwin
            ? memberName == "__.SYMDEF" || memberName == "__.SYMDEF SORTED"
            : memberName == "/" || memberName == "/SYM64/";
        if (memberName == "/" && target.format == ObjectFormat::Coff && hasIndex) {
            require(!hasObject && !hasCoffIndex, invalidArchive);
            verifyCoffIndex(member, exports, coffMembers, name);
            hasCoffIndex = true;
        } else if (symbolTable) {
            require(!hasIndex && !hasObject, invalidArchive);
            exports = requireArchiveExports(member, memberName == "/SYM64/" ? 8 : 4, darwin, operations, name);
            for (const auto& entry : exports)
                exportMembers.insert(entry.second);
            hasIndex = true;
        } else if (memberName == "//" && target.format == ObjectFormat::Coff) {
            require(coffNames.empty(), invalidArchive);
            coffNames = member;
        } else if (matchesNamedCoffImport(member, target) ||
                   (target.format == ObjectFormat::Coff && member.size() == 24 &&
                    matchesEmptyCoffDebugMember(coffMemberName(memberName, coffNames), member, target))) {
            // The secondary index includes auxiliary members. Only objects
            // below can satisfy the operation and ABI marker offsets.
            require(hasIndex, invalidArchive);
            coffMembers.erase(offset);
        } else if (darwin || memberName != "//") {
            coffMembers.erase(offset);
            exportMembers.erase(offset);
            // Target archives may be built by GCC, which names Zmmul explicitly
            // even when implied by M. Keep LLVM output validation separate.
            const bool matches = target.name == "linux-rv64gc-hosted"
                ? matchesRv64LinuxLinkInput(member, target, ElfFileType::Relocatable)
                : matchesObjectTarget(member, target);
            if (!matches) {
                const auto label = target.format == ObjectFormat::Coff
                    ? coffMemberName(memberName, coffNames) : memberName;
                throw std::runtime_error("native dependency archive " + name +
                    " contains an object that does not match " + std::string(target.name) +
                    " at offset " + std::to_string(offset) + " (" + std::string(label.substr(0, 128)) +
                    ", " + std::to_string(member.size()) + " bytes)");
            }
            verifyProviderSymbols(target.format, member, name);
            hasObject = true;
        }

        const auto paddedMemberSize = memberSize + memberSize % 2;
        require(paddedMemberSize <= archive.size(), invalidArchive);
        archive.remove_prefix(paddedMemberSize);
        offset += headerSize + paddedMemberSize;
    }

    require(hasObject, "native dependency archive has no object members: " + name);
    require(hasIndex && exportMembers.empty() && coffMembers.empty(), "invalid native dependency archive index: " + name);
}

}

NativeDependencySet::NativeDependencySet(const Target& target, const tools::fs::path& manifest, std::string digest)
    : target_(target), digest_(std::move(digest))
{
    using namespace tools;
    require(manifest.is_absolute(), "--native-dependencies must be an absolute manifest path");
    regularFile(manifest);
    manifest_ = fs::canonical(manifest);

    const auto source = readFile(manifest_, maximumManifestBytes);
    require(sha256(source) == digest_, "native dependency manifest checksum mismatch");
    const auto descriptor = parseJson(source, maximumManifestBytes);
    exactObject(descriptor, {"abi", "target", "archives"},
                {"nonblocking_operations", "cleanup_operations", "operation_capabilities"},
                "native dependency manifest");
    require(text(descriptor.at("abi"), "native dependency ABI") == nativeDependencyAbi,
        "native dependency ABI signature mismatch");
    require(text(descriptor.at("target"), "native dependency target") == target.name,
        "native dependency manifest target mismatch");

    const auto& archives = descriptor.at("archives");
    require(archives.is_array() && !archives.empty() && archives.size() <= 16,
        "native dependency manifest requires 1 to 16 archives");

    std::set<std::string> names;
    for (const auto& archive : archives) {
        exactObject(archive, {"path", "sha256", "operations"}, {}, "native dependency archive");
        const auto name = text(archive.at("path"), "native dependency archive path", 128);
        portablePath(name);
        require(name.find('/') == std::string::npos && name.ends_with(".a") && names.insert(name).second,
            "native dependency archives require distinct sibling .a files");
        const auto hash = text(archive.at("sha256"), "native dependency archive checksum", 64);
        require(hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos,
            "native dependency archive requires a lowercase SHA-256");

        const auto& operations = archive.at("operations");
        require(operations.is_array() && operations.size() <= 128,
            "native dependency archive operations must be an array of up to 128 names");
        std::vector<std::string> archiveOperations;
        for (const auto& operation : operations) {
            const auto identifier = text(operation, "native dependency operation", 64);
            require(validNativeOperation(identifier) && operations_.insert(identifier).second,
                "invalid or duplicate native dependency operation: " + identifier);
            archiveOperations.push_back(identifier);
        }
        archives_.push_back({name, hash, std::move(archiveOperations)});
    }
    require(!operations_.empty(), "native dependency manifest must declare at least one operation");
    const auto readClassification = [&](const std::string& classification, std::set<std::string>& selected) {
        const auto key = classification + "_operations";
        if (!descriptor.contains(key))
            return;
        const auto& list = descriptor.at(key);
        require(list.is_array() && list.size() <= operations_.size(),
                "invalid " + classification + " native operations");
        for (const auto& operation : list) {
            const auto identifier = text(operation, classification + " native operation", 64);
            require(operations_.contains(identifier) && selected.insert(identifier).second,
                    "undeclared or duplicate " + classification + " native operation: " + identifier);
        }
    };
    readClassification("nonblocking", nonblocking_);
    readClassification("cleanup", cleanup_);
    for (const auto& operation : cleanup_)
        require(!nonblocking_.contains(operation), "conflicting native operation classifications: " + operation);

    // The archive ABI is unchanged. Legacy descriptors may be used by an
    // unrestricted build, but absence must never mean an empty service set.
    if (descriptor.contains("operation_capabilities")) {
        const auto& contracts = descriptor.at("operation_capabilities");
        require(contracts.is_array() && contracts.size() <= operations_.size(),
                "invalid native operation capability table");
        for (const auto& contract : contracts) {
            exactObject(contract, {"operation", "requires"}, {}, "native operation capability declaration");
            const auto name = text(contract.at("operation"), "native operation", 64);
            const auto [entry, inserted] = services_.try_emplace(name);
            require(operations_.contains(name) && inserted,
                    "undeclared or duplicate native capability operation: " + name);
            const auto& requirements = contract.at("requires");
            require(requirements.is_array(), "expected a capability array for native operation " + name);
            for (const auto& value : requirements) {
                const auto service = text(value, "native operation capability", 64);
                require(service != "native" && TargetCapabilities::known(service),
                        "invalid additional capability " + service + " for native operation " + name);
                require(entry->second.insert(service).second,
                        "duplicate capability " + service + " for native operation " + name);
            }
        }
        for (const auto& name : operations_)
            require(services_.contains(name), "missing native capability declaration for " + name);
    }
}

const NativeDependencySet::Services* NativeDependencySet::servicesFor(const std::string& operation) const
{
    const auto entry = services_.find(operation);
    return entry == services_.end() ? nullptr : &entry->second;
}

void NativeDependencySet::requireOperations(const std::set<std::string>& operations) const
{
    for (const auto& operation : operations)
        tools::require(operations_.contains(operation), "missing installed native operation: " + operation);
}

void NativeDependencySet::requireCleanup(const std::set<std::string>& operations) const
{
    for (const auto& operation : operations)
        tools::require(cleanup_.contains(operation), "native operation is not declared for cleanup: " + operation);
}

void NativeDependencySet::requireNonblocking(const std::set<std::string>& operations) const
{
    for (const auto& operation : operations)
        tools::require(nonblocking_.contains(operation), "native operation is not declared nonblocking: " + operation);
}

void NativeDependencySet::verifySources(const tools::fs::path& output) const
{
    using namespace tools;
    require(output != manifest_ && (!fs::exists(output) || !fs::equivalent(output, manifest_)),
        "native executable output cannot overwrite the dependency manifest");
    require(sha256(readFile(manifest_, maximumManifestBytes)) == digest_,
        "native dependency manifest checksum mismatch");

    std::uintmax_t total = 0;
    for (const auto& archive : archives_) {
        const auto source = manifest_.parent_path() / archive.name;
        require(source != output && (!fs::exists(output) || !fs::equivalent(source, output)),
            "native executable output cannot overwrite a dependency archive");
        regularFile(source);
        const auto bytes = fs::file_size(source);
        require(bytes <= maximumArchiveBytes && bytes <= maximumDependencyBytes - total,
            "installed native dependencies exceed link input size limits");
        total += bytes;
        require(fileHash(source) == archive.digest, "native dependency archive checksum mismatch: " + archive.name);
    }
}

std::vector<tools::fs::path> NativeDependencySet::stage(const tools::fs::path& directory) const
{
    using namespace tools;
    require(fs::create_directory(directory), "cannot create native dependency stage");
    std::vector<fs::path> inputs;
    std::size_t total = 0;
    for (const auto& archive : archives_) {
        const auto source = manifest_.parent_path() / archive.name;
        const auto bytes = readFile(source, std::min(maximumArchiveBytes, maximumDependencyBytes - total));
        total += bytes.size();
        require(sha256(bytes) == archive.digest, "native dependency archive checksum mismatch: " + archive.name);
        requireArchiveAdmission(bytes, target_, archive.name, archive.operations);

        const auto destination = directory / archive.name;
        atomicWrite(destination, bytes);
        inputs.push_back(destination);
    }
    return inputs;
}

}
