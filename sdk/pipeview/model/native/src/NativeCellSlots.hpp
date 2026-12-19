// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/object.hpp>

#include <algorithm>
#include <map>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace pipelang::native_app_v19 {

// The application owns these cells until shutdown. Retain only
// synchronization values here. Invocation-local handles still belong to the
// ordinary bounded slot table and are never published to a different frame.
template<class Cell>
class ApplicationCells {
public:
    template<class Factory>
    static Cell acquire(const void* site, Factory create)
    {
        auto& registry = applicationRegistry();
        std::lock_guard guard(registry.mutex_);
        if (const auto found = registry.entries_.find(site); found != registry.entries_.end())
            return found->second;
        if (!site || registry.entries_.size() >= model::ObjectDomain::maximumCells)
            throw model::ExecutionFailure("native application synchronization storage limit exceeded");
        return registry.entries_.emplace(site, create()).first->second;
    }

private:
    // Hosted construction and ordinary execution supply different factory
    // types. Both must enter the same registry for a given cell type.
    static ApplicationCells& applicationRegistry()
    {
        static ApplicationCells instance;
        return instance;
    }

    std::mutex mutex_;
    std::map<const void*, Cell> entries_;
};

template<class Cell>
class NativeCellSlots {
public:
    std::size_t checkpoint() const noexcept { return cells_.size(); }

    void restore(std::size_t checkpoint) noexcept
    {
        while (cells_.size() > checkpoint) {
            if (!cells_.back())
                --available_;
            cells_.pop_back();
        }
    }

    std::size_t retain(Cell cell, const char* exhausted)
    {
        if (available_ != 0) {
            const auto entry = std::find(cells_.begin(), cells_.end(), std::nullopt);
            entry->emplace(std::move(cell));
            --available_;
            return static_cast<std::size_t>(entry - cells_.begin());
        }
        if (cells_.size() == model::ObjectDomain::maximumCells)
            throw model::ExecutionFailure(exhausted);
        cells_.emplace_back(std::move(cell));
        return cells_.size() - 1;
    }

    const Cell* find(std::size_t index) const noexcept
    {
        if (index >= cells_.size() || !cells_[index])
            return nullptr;
        return &*cells_[index];
    }

    void retire(std::size_t index) noexcept
    {
        if (index >= cells_.size() || !cells_[index])
            return;
        cells_[index].reset();
        ++available_;
    }

private:
    std::vector<std::optional<Cell>> cells_;
    std::size_t available_ = 0;
};

}
