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

void requireArchiveTarget(std::string_view archive, const Target& target, const std::string& name)
{
    constexpr std::string_view magic = "!<arch>\n";
    constexpr std::size_t headerSize = 60;
    const auto invalidArchive = "invalid native dependency archive: " + name;
    require(archive.starts_with(magic), invalidArchive);

    archive.remove_prefix(magic.size());
    bool hasObject = false;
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

        if (memberName != "/" && memberName != "//" && memberName != "/SYM64/") {
            const auto member = archive.substr(0, memberSize);
            require(matchesObjectTarget(member, target), "native dependency archive " + name +
                    " contains an object that does not match " + std::string(target.name));
            hasObject = true;
        }

        const auto paddedMemberSize = memberSize + memberSize % 2;
        require(paddedMemberSize <= archive.size(), invalidArchive);
        archive.remove_prefix(paddedMemberSize);
    }

    require(hasObject, "native dependency archive has no object members: " + name);
}

}

NativeDependencySet::NativeDependencySet(const Target& target, const tools::fs::path& manifest, std::string digest)
    : target_(target), digest_(std::move(digest))
{
    using namespace tools;
    require(target.name == "linux-x64", "installed native dependencies require executable target linux-x64");
    require(manifest.is_absolute(), "--native-dependencies must be an absolute manifest path");
    regularFile(manifest);
    manifest_ = fs::canonical(manifest);

    const auto source = readFile(manifest_, maximumManifestBytes);
    require(sha256(source) == digest_, "native dependency manifest checksum mismatch");
    const auto descriptor = parseJson(source, maximumManifestBytes);
    exactObject(descriptor, {"abi", "target", "archives"}, {}, "native dependency manifest");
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
        for (const auto& operation : operations) {
            const auto identifier = text(operation, "native dependency operation", 64);
            require(validNativeOperation(identifier) && operations_.insert(identifier).second,
                "invalid or duplicate native dependency operation: " + identifier);
        }
        archives_.push_back({name, hash});
    }
    require(!operations_.empty(), "native dependency manifest must declare at least one operation");
}

void NativeDependencySet::requireOperations(const std::set<std::string>& operations) const
{
    for (const auto& operation : operations)
        tools::require(operations_.contains(operation), "missing installed native operation: " + operation);
}

void NativeDependencySet::verifySources(const tools::fs::path& output) const
{
    using namespace tools;
    require(output != manifest_, "native executable output cannot overwrite the dependency manifest");
    require(sha256(readFile(manifest_, maximumManifestBytes)) == digest_,
        "native dependency manifest checksum mismatch");

    std::uintmax_t total = 0;
    for (const auto& archive : archives_) {
        const auto source = manifest_.parent_path() / archive.name;
        require(source != output, "native executable output cannot overwrite a dependency archive");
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
        requireArchiveTarget(bytes, target_, archive.name);

        const auto destination = directory / archive.name;
        atomicWrite(destination, bytes);
        inputs.push_back(destination);
    }
    return inputs;
}

}
