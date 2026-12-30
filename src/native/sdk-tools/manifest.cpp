// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../support/profiling/CompilerProfile.hpp"
#include "manifest.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <future>
#include <stdexcept>

namespace pipelang::tools {
void exactHash(const std::string& value) {
    require(value.size() == 64 && std::all_of(value.begin(), value.end(), [](char character) {
        return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
    }), "expected an exact lowercase SHA256");
}
namespace {
std::string within(const fs::path& prefix, const fs::path& path) {
    require(prefix.is_absolute() && path.is_absolute(), "SDK paths must be absolute");
    const auto relative = path.lexically_relative(prefix).generic_string();
    portablePath(relative);
    require(fs::weakly_canonical(prefix / relative) == (prefix / relative).lexically_normal(), "SDK entry has symbolic ancestors");
    return relative;
}
Json fileRecord(const fs::path& path, const std::string& relative) {
    return {{"path", relative}, {"sha256", fileHash(path)}, {"bytes", fs::file_size(path)}};
}

class InventoryRecords {
public:
    explicit InventoryRecords(ManifestHashing hashing) : hashing_(hashing) {}

    void add(const fs::path& path, const std::string& relative) {
        require(records_.size() < 4096 || records_.contains(relative), "SDK file inventory exceeds capacity");
        if (hashing_ == ManifestHashing::Serial) {
            records_[relative] = fileRecord(path, relative);
            return;
        }

        records_.try_emplace(relative);
        std::error_code error;
        const auto bytes = fs::file_size(path, error);
        pending_.push_back({path, relative, error ? 0 : bytes, {}, {}});
        if (pending_.size() == batchSize)
            finishPending();
    }

    void finishPending() {
        if (pending_.empty())
            return;
        // Keep discovery order for diagnostics and overlapping inventory roots.
        std::vector<PendingFile> files;
        files.swap(pending_);
        std::vector<PendingFile*> schedule;
        for (auto& file : files)
            schedule.push_back(&file);
        std::sort(schedule.begin(), schedule.end(), [](const auto* left, const auto* right) {
            return left->bytes > right->bytes;
        });

        std::atomic_size_t next{0};
        const auto readFiles = [&] {
            for (;;) {
                const auto index = next.fetch_add(1, std::memory_order_relaxed);
                if (index >= schedule.size())
                    return;
                auto& file = *schedule[index];
                try {
                    file.record = fileRecord(file.path, file.relative);
                } catch (...) {
                    file.error = std::current_exception();
                }
            }
        };

        std::array<std::future<void>, maxReaders - 1> helpers;
        const auto count = std::min(helpers.size(), files.size() - 1);
        for (std::size_t index = 0; index < count; ++index)
            helpers[index] = std::async(readFiles);
        readFiles();
        for (std::size_t index = 0; index < count; ++index)
            helpers[index].get();

        for (auto& file : files) {
            if (file.error)
                std::rethrow_exception(file.error);
            records_.at(file.relative) = std::move(file.record);
        }
    }

    Json result() {
        finishPending();
        require(!records_.empty(), "SDK inventory cannot be empty");
        Json result = Json::array();
        for (auto& [name, record] : records_)
            result.push_back(std::move(record));
        return result;
    }

private:
    struct PendingFile {
        fs::path path;
        std::string relative;
        std::uintmax_t bytes;
        Json record;
        std::exception_ptr error;
    };
    static constexpr std::size_t maxReaders = 4;
    static constexpr std::size_t batchSize = 16;
    ManifestHashing hashing_;
    std::map<std::string, Json> records_;
    std::vector<PendingFile> pending_;
};
void collectInventory(const fs::path& prefix, const Json& roots, const fs::path& excluded,
                      InventoryRecords& records) {
    require(roots.is_array() && !roots.empty() && roots.size() <= 16, "invalid SDK root inventory");
    std::set<std::string> selectedRoots;
    for (const auto& entry : roots) {
        const auto name = text(entry, "SDK root");
        portablePath(name);
        require(selectedRoots.insert(name).second, "duplicate SDK root");
        const auto root = prefix / name;
        within(prefix, root);
        require(fs::exists(root) && !symbolicPath(root), "SDK root is missing or symbolic");
        const auto add = [&](const fs::path& path) {
            require(!symbolicPath(path), "SDK symbolic entry refused");
            if (fs::is_directory(path))
                return;
            regularFile(path);
            if (path == excluded)
                return;
            const auto relative = within(prefix, path);
            records.add(path, relative);
        };
        if (fs::is_directory(root)) {
            for (const auto& path : fs::recursive_directory_iterator(root))
                add(path.path());
        } else {
            add(root);
        }
    }
}


std::string inventoryDifference(const Json& expected, const Json& actual) {
    const auto difference = std::mismatch(expected.begin(), expected.end(), actual.begin(), actual.end());
    const auto expectedFile = difference.first;
    const auto actualFile = difference.second;
    const auto displayPath = [](const Json& file) {
        return file.at("path").dump(-1, ' ', true);
    };

    if (expectedFile == expected.end())
        return "unexpected file " + displayPath(*actualFile);
    if (actualFile == actual.end())
        return "missing file " + displayPath(*expectedFile);

    if (expectedFile->at("path") != actualFile->at("path")) {
        const auto hasPath = [](const Json& files, const Json& entry) {
            return std::any_of(files.begin(), files.end(), [&](const Json& file) {
                return file.at("path") == entry.at("path");
            });
        };
        if (!hasPath(actual, *expectedFile))
            return "missing file " + displayPath(*expectedFile);
        if (!hasPath(expected, *actualFile))
            return "unexpected file " + displayPath(*actualFile);
        return "file order differs at " + displayPath(*expectedFile);
    }

    if (expectedFile->at("bytes") != actualFile->at("bytes"))
        return "file size differs for " + displayPath(*expectedFile);
    return "file checksum differs for " + displayPath(*expectedFile);
}

Json collectRecords(const fs::path& prefix, const Json& roots, const fs::path& excluded,
                    ManifestHashing hashing) {
    InventoryRecords records(hashing);
    try {
        collectInventory(prefix, roots, excluded, records);
    } catch (...) {
        // Report an earlier file read failure before a later discovery or read failure.
        records.finishPending();
        throw;
    }
    return records.result();
}
}

Json inventory(const fs::path& prefix, const Json& roots, const fs::path& excluded) {
    return collectRecords(prefix, roots, excluded, ManifestHashing::Serial);
}

Json recordManifest(const fs::path& prefix, const fs::path& manifest, const Json& roots) {
    within(prefix, manifest);
    const Json value{{"protocol", "pipelang.native-model-sdk.v1"}, {"version", "0.1.0"},
                     {"roots", roots}, {"files", inventory(prefix, roots, manifest)}};
    const auto bytes = canonical(value, true);
    require(bytes.size() <= 16U << 20, "SDK manifest exceeds its capacity");
    atomicWrite(manifest, bytes);
    return value;
}
Json verifyManifest(const fs::path& prefix, const fs::path& manifest, const std::string& expected,
                    ManifestHashing hashing) {
    const profiling::Span phase(profiling::Phase::SdkVerification);
    exactHash(expected);
    within(prefix, manifest);
    const auto bytes = readFile(manifest, 16U << 20);
    require(sha256(bytes) == expected, "SDK manifest checksum mismatch");
    const auto value = parseJson(bytes);
    exactObject(value, {"protocol", "version", "roots", "files"}, {}, "SDK manifest");
    require(value.at("protocol") == "pipelang.native-model-sdk.v1" && value.at("version") == "0.1.0", "unexpected SDK protocol or exact version");
    const auto& files = value.at("files");
    require(files.is_array() && !files.empty() && files.size() <= 4096, "invalid SDK file inventory");
    std::set<std::string> names;
    for (const auto& file : files) {
        exactObject(file, {"path", "sha256", "bytes"}, {}, "SDK file");
        const auto name = text(file.at("path"), "SDK file path");
        portablePath(name);
        exactHash(text(file.at("sha256"), "SDK file checksum"));
        require(file.at("bytes").is_number_unsigned() || (file.at("bytes").is_number_integer() && file.at("bytes").get<std::int64_t>() >= 0), "invalid SDK file size");
        require(names.insert(name).second, "duplicate SDK file identity");
    }
    const auto actual = collectRecords(prefix, value.at("roots"), manifest, hashing);
    if (actual != files)
        throw std::runtime_error("installed SDK content differs from its pinned manifest: " + inventoryDifference(files, actual));
    return value;
}
}
