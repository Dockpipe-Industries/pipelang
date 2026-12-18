// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeDependencySet.hpp"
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

std::map<std::string, std::size_t, std::less<>> requireArchiveExports(
    std::string_view index, std::size_t wordSize, const std::vector<std::string>& operations, const std::string& name)
{
    std::map<std::string, std::size_t, std::less<>> exports;
    for (const auto& operation : operations) {
        exports.emplace(nativeOperationSymbol(operation), 0);
        exports.emplace(nativeOperationSignatureSymbol(operation), 0);
    }

    const auto invalidIndex = "invalid native dependency archive index: " + name;
    require(index.size() >= wordSize, invalidIndex);
    const auto count = readIndexWord(index.substr(0, wordSize));
    index.remove_prefix(wordSize);
    require(count <= index.size() / (wordSize + 1), invalidIndex);
    auto names = index.substr(static_cast<std::size_t>(count) * wordSize);
    for (std::size_t position = 0; position < count; ++position) {
        const auto end = names.find('\0');
        require(end != std::string_view::npos && end != 0, invalidIndex);
        const auto symbol = names.substr(0, end);
        names.remove_prefix(end + 1);
        if (!symbol.starts_with(nativeOperationPrefix) && !symbol.starts_with(nativeOperationSignaturePrefix))
            continue;

        const auto found = exports.find(symbol);
        require(found != exports.end(),
            "undeclared native dependency export in " + name + ": " + std::string(symbol));
        require(found->second == 0,
            "duplicate native dependency export in " + name + ": " + std::string(symbol));

        const auto offset = readIndexWord(index.substr(position * wordSize, wordSize));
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
    std::set<std::size_t> exportMembers;
    while (!archive.empty()) {
        require(archive.size() >= headerSize && archive.substr(58, 2) == "`\n", invalidArchive);
        const auto paddedName = archive.substr(0, 16);
        const auto memberName = paddedName.substr(0, paddedName.find(' '));
        const auto paddedSize = archive.substr(48, 10);
        const auto size = paddedSize.substr(0, paddedSize.find(' '));
        std::size_t memberSize = 0;
        const auto parsed = std::from_chars(size.data(), size.data() + size.size(), memberSize);
        require(parsed.ec == std::errc{} && parsed.ptr == size.data() + size.size() &&
                memberSize <= archive.size() - headerSize, invalidArchive);
        archive.remove_prefix(headerSize);

        const auto member = archive.substr(0, memberSize);
        if (memberName == "/" || memberName == "/SYM64/") {
            require(!hasIndex && !hasObject, invalidArchive);
            const auto exports = requireArchiveExports(member, memberName == "/" ? 4 : 8, operations, name);
            for (const auto& entry : exports)
                exportMembers.insert(entry.second);
            hasIndex = true;
        } else if (memberName != "//") {
            exportMembers.erase(offset);
            require(matchesObjectTarget(member, target), "native dependency archive " + name +
                    " contains an object that does not match " + std::string(target.name));
            hasObject = true;
        }

        const auto paddedMemberSize = memberSize + memberSize % 2;
        require(paddedMemberSize <= archive.size(), invalidArchive);
        archive.remove_prefix(paddedMemberSize);
        offset += headerSize + paddedMemberSize;
    }

    require(hasObject, "native dependency archive has no object members: " + name);
    require(hasIndex && exportMembers.empty(), "invalid native dependency archive index: " + name);
}

}

NativeDependencySet::NativeDependencySet(const Target& target, const tools::fs::path& manifest, std::string digest)
    : target_(target), digest_(std::move(digest))
{
    using namespace tools;
    require(target.name == "linux-x64" || target.name == "linux-arm64",
        "installed native dependencies require a Linux x64 or ARM64 executable target");
    require(manifest.is_absolute(), "--native-dependencies must be an absolute manifest path");
    regularFile(manifest);
    manifest_ = fs::canonical(manifest);

    const auto source = readFile(manifest_, maximumManifestBytes);
    require(sha256(source) == digest_, "native dependency manifest checksum mismatch");
    const auto descriptor = parseJson(source, maximumManifestBytes);
    exactObject(descriptor, {"abi", "target", "archives"}, {"nonblocking_operations", "cleanup_operations"}, "native dependency manifest");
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
