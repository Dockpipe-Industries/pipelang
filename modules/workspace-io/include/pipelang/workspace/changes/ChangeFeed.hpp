// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "ChangeBatch.hpp"
#include "../files/FileIo.hpp"
#include <chrono>
#include <deque>
#include <mutex>
#include <unordered_map>
namespace pipelang::workspace {
class ChangeFeed final {
    const FileIo& files_;
    mutable std::mutex mutex_;
    mutable std::deque<ChangeEvent> pending_;
    mutable bool overflow_ = false;
#if defined(__linux__) && !defined(PIPELANG_WORKSPACE_SNAPSHOT)
    OwnedFd descriptor_;
    mutable std::unordered_map<int, std::string> watches_;
    void consume(const unsigned char* bytes, std::size_t length) const;
#else
    struct Snapshot {
        std::string directory;
        std::unordered_map<std::string, std::string> entries;
    };
    mutable std::unordered_map<std::string, Snapshot> watches_;
    Snapshot snapshot(const std::string& directory, std::chrono::steady_clock::time_point deadline) const;
    void refresh() const;
#endif
public:
    explicit ChangeFeed(const FileIo& files);
    void watch(const std::string& directory) const;
    ChangeBatch changes(std::int64_t maximumEvents, std::int64_t waitMilliseconds) const;
};
}
