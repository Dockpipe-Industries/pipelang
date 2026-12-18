// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_graph.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <tuple>

namespace pipelang::native_app_v19 {

/// Share an immutable exact byte range without extending its lifetime in a cache.
/// Unselected callers retain the existing copy and admission behavior.
class SharedByteStorage {
    struct Allocation {
        model::ByteGraphBudget budget;
        std::shared_ptr<const void> charge;
        std::shared_ptr<const std::string> storage;
    };

    using Key = std::tuple<std::uintptr_t, std::size_t, const void*>;

public:
    using Value = std::shared_ptr<const std::string>;

    static Value retain(std::string_view bytes, const model::ByteGraphBudget& budget,
        Value owner = {}) {
        if (bytes.empty())
            return {};
        if (!budget.selected())
            return std::make_shared<const std::string>(bytes);
        std::lock_guard lock(mutex());
        auto& registry = entries();
        const Key key{reinterpret_cast<std::uintptr_t>(bytes.data()), bytes.size(), budget.identity()};
        if (const auto found = registry.find(key); found != registry.end()) {
            if (auto existing = found->second.lock())
                return existing;
        }
        const bool immutableOwner = bool(owner);
        auto charge = budget.retain(bytes.size());
        if (!owner)
            owner = std::make_shared<const std::string>(bytes);
        auto allocation = std::make_shared<Allocation>(Allocation{budget, std::move(charge), std::move(owner)});
        Value retained(allocation, allocation->storage.get());
        // Unowned input may be mutable or reused after this call. Only its
        // immutable copied backing can safely become an alias-cache key.
        if (immutableOwner)
            registry[key] = retained;
        const auto& stored = *allocation->storage;
        const Key storedKey{reinterpret_cast<std::uintptr_t>(stored.data()), stored.size(), budget.identity()};
        registry[storedKey] = retained;
        if (++insertions() % 64 == 0) {
            for (auto item = registry.begin(); item != registry.end();) {
                if (item->second.expired())
                    item = registry.erase(item);
                else
                    ++item;
            }
        }
        return retained;
    }

private:
    static std::map<Key, std::weak_ptr<const std::string>>& entries() {
        static std::map<Key, std::weak_ptr<const std::string>> registry;
        return registry;
    }
    static std::mutex& mutex() {
        static std::mutex value;
        return value;
    }
    static std::size_t& insertions() {
        static std::size_t count = 0;
        return count;
    }
};

}
