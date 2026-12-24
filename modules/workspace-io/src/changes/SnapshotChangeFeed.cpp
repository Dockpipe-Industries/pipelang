// SPDX-License-Identifier: Apache-2.0
#include "ChangeFeed.hpp"
#include "../files/DirectoryScan.hpp"
#include <thread>
#include <utility>

namespace pipelang::workspace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

ChangeFeed::ChangeFeed(const FileIo& files) : files_(files) {}

ChangeFeed::Snapshot ChangeFeed::snapshot(const std::string& directory, Clock::time_point deadline) const
{
    auto held = files_.openDirectory(directory);
    const auto before = WorkspacePath::metadata(held.get());
    Snapshot result;
    result.directory = WorkspacePath::identity(before);
    auto remember = [&](const std::string& name, const Metadata& entry) {
        if (result.entries.size() >= 512)
            throw WorkspaceError("watch_limit");
        auto path = directory.empty() ? name : directory + "/" + name;
        WorkspacePath::components(path);
        result.entries.emplace(name, WorkspacePath::identity(entry) + ":" + WorkspacePath::revision(entry));
    };
    scanDirectory(held.get(), before, files_.cancellation(), remember, deadline);
    auto current = files_.openDirectory(directory);
    if (!WorkspacePath::unchanged(before, WorkspacePath::metadata(current.get())))
        throw WorkspaceError("changed");
    return result;
}

void ChangeFeed::watch(const std::string& directory) const
{
    std::lock_guard guard(mutex_);
    auto initial = snapshot(directory, Clock::now() + 250ms);
    if (watches_.contains(directory))
        return;
    if (watches_.size() >= 64)
        throw WorkspaceError("watch_limit");
    watches_.emplace(directory, std::move(initial));
}

void ChangeFeed::refresh() const
{
    const auto deadline = Clock::now() + 250ms;
    for (auto watch = watches_.begin(); watch != watches_.end();) {
        const auto& directory = watch->first;
        auto& previous = watch->second;
        auto emit = [&](const std::string& name, const char* kind) {
            if (pending_.size() >= 512)
                throw WorkspaceError("watch_queue_full");
            auto path = directory.empty() ? name : directory + "/" + name;
            pending_.push_back({std::move(path), kind});
        };
        try {
            auto current = snapshot(directory, deadline);
            if (current.directory != previous.directory)
                throw WorkspaceError("changed");
            for (const auto& [name, revision] : previous.entries) {
                auto found = current.entries.find(name);
                if (found == current.entries.end())
                    emit(name, "deleted");
                else if (found->second != revision)
                    emit(name, "modified");
            }
            for (const auto& entry : current.entries) {
                if (!previous.entries.contains(entry.first))
                    emit(entry.first, "created");
            }
            previous = std::move(current);
            ++watch;
        } catch (const WorkspaceError& error) {
            if (std::string_view(error.what()) == "workspace.cancelled")
                throw;
            // Never return a partial delta after losing a directory or its baseline.
            pending_.clear();
            overflow_ = true;
            // An oversized directory must continue reporting overflow until
            // it fits. A lost delta instead needs a new baseline on watch().
            if (std::string_view(error.what()) != "workspace.watch_limit")
                watches_.erase(watch);
            return;
        }
    }
}

ChangeBatch ChangeFeed::changes(std::int64_t maximumEvents, std::int64_t waitMilliseconds) const
{
    if (maximumEvents < 1 || maximumEvents > 256 || waitMilliseconds < 0 || waitMilliseconds > 1000)
        throw WorkspaceError("limit");
    std::lock_guard guard(mutex_);
    (void)files_.openDirectory("");
    const auto deadline = Clock::now() + std::chrono::milliseconds(waitMilliseconds);
    while (pending_.empty() && !overflow_) {
        checkCancellation(files_.cancellation());
        refresh();
        if (!pending_.empty() || overflow_ || Clock::now() >= deadline)
            break;
        std::this_thread::sleep_until(std::min(deadline, Clock::now() + 20ms));
    }
    (void)files_.openDirectory("");
    ChangeBatch result;
    result.overflow = std::exchange(overflow_, false);
    std::size_t bytes = 0;
    while (!pending_.empty() && result.events.size() < static_cast<std::size_t>(maximumEvents)) {
        auto& event = pending_.front();
        if (bytes + event.path.size() + event.kind.size() > 65536) {
            result.overflow = true;
            pending_.clear();
            break;
        }
        bytes += event.path.size() + event.kind.size();
        result.events.push_back(std::move(event));
        pending_.pop_front();
    }
    return result;
}
}
