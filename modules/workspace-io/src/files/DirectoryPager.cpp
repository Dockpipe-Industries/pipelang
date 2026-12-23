// SPDX-License-Identifier: Apache-2.0
#include "DirectoryPager.hpp"
#include "DirectoryScan.hpp"
#include "../primitives/Hashing.hpp"
#include <algorithm>

namespace pipelang::workspace {
DirectoryPage DirectoryPager::list(const std::string& relative, const std::string& after, std::int64_t limit) const {
    if (limit < 1 || limit > 150 || after.size() > 322)
        throw WorkspaceError("limit");
    auto directory = files_.openDirectory(relative);
    auto before = WorkspacePath::metadata(directory.get());
    auto revision = Hashing::text(WorkspacePath::identity(before) + ":" + WorkspacePath::revision(before));
    std::string previous;
    if (!after.empty()) {
        if (after.size() < 66 || after.substr(0, 65) != revision + "|")
            throw WorkspaceError("stale_cursor");
        previous = after.substr(65);
        if (WorkspacePath::components(previous).size() != 1)
            throw WorkspaceError("invalid_cursor");
    }

    std::vector<DirectoryEntry> entries;
    auto select = [&](const std::string& name, const Metadata& info) {
        if (name <= previous)
            return;
        DirectoryEntry selected;
        selected.name = name;
        selected.path = relative.empty() ? name : relative + "/" + name;
#ifdef _WIN32
        selected.directory = info.directory;
#else
        selected.directory = S_ISDIR(info.st_mode);
#endif
        selected.identity = WorkspacePath::identity(info);
        entries.push_back(std::move(selected));
        std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
            return left.name < right.name;
        });
        if (entries.size() > static_cast<std::size_t>(limit) + 1)
            entries.pop_back();
    };
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    scanDirectory(directory.get(), before, files_.cancellation(), select, deadline);
    auto current = files_.openDirectory(relative);
    if (!WorkspacePath::unchanged(before, WorkspacePath::metadata(current.get())))
        throw WorkspaceError("stale_cursor");

    std::size_t pathBytes = 0;
    DirectoryPage result;
    result.complete = entries.size() <= static_cast<std::size_t>(limit);
    if (!result.complete)
        entries.resize(static_cast<std::size_t>(limit));
    for (const auto& entry : entries) {
        pathBytes += entry.path.size() + entry.name.size() + entry.identity.size();
        if (pathBytes > 65536)
            throw WorkspaceError("limit");
    }
    if (!result.complete)
        result.nextAfter = revision + "|" + entries.back().name;
    result.entries = std::move(entries);
    return result;
}
}
