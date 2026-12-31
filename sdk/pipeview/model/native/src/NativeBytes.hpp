// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "native_app_abi.hpp"
#include <pipelang/model/byte_graph.hpp>

#include <map>
#include <span>
#include <string_view>
#include <vector>

namespace pipelang::native_app_v19 {

class NativeBytes {
public:
    explicit NativeBytes(model::ByteGraphBudget budget = {}) : budget_(std::move(budget)) {}
    const model::ByteGraphBudget& byteGraphBudget() const noexcept { return budget_; }
    class Input {
    public:
        explicit Input(NativeBytes& owner) : owner_(owner) {}
        Input(const Input&) = delete;
        Input& operator=(const Input&) = delete;
        ~Input();

        std::span<std::uint8_t> prepare(std::size_t size);
        ByteView commit(std::size_t size) noexcept;

    private:
        NativeBytes& owner_;
        ByteView view_{};
        bool committed_ = false;
    };

    static ByteView borrowed(std::string_view bytes);
    static std::string_view asText(std::span<const std::uint8_t> bytes);

    std::span<const std::uint8_t> view(ByteView value) const;
    std::uint8_t at(ByteView receiver, std::int64_t index) const;
    std::int64_t indexOf(ByteView receiver, ByteView value, std::int64_t start) const;
    bool equal(ByteView left, ByteView right) const;
    ByteView slice(ByteView source, std::int64_t start, std::int64_t count) const;

    // Checkpoints are block identities starting at 2^62, even on 32-bit targets.
    std::uint64_t checkpoint() const noexcept { return blocks_.empty() ? 0 : blocks_.rbegin()->first; }
    void restore(std::uint64_t checkpoint) noexcept;

    bool needsCollection(std::uint64_t protectedThrough = 0) const noexcept;
    void invalidateRoots() noexcept { collectionRequested_ = true; }
    void invalidateRoots(std::span<const std::uint64_t> words) noexcept;
    // ByteView block identities occupy whole words in the packed native ABI.
    void mark(std::span<const std::uint64_t> words) noexcept;
    void mark(std::span<const std::byte> words) noexcept;
    void reclaim(std::uint64_t protectedThrough = 0) noexcept;

    ByteView append(ByteView receiver, ByteView value, std::uint64_t protectedBlocks);
    ByteView add(ByteView receiver, std::uint32_t value, std::uint64_t protectedBlocks);

private:
    using Block = std::vector<std::uint8_t>;
    struct Allocation {
        Block bytes;
        bool marked = false;
        bool pendingInput = false;
        std::vector<std::shared_ptr<const void>> charges;
    };

    Block& allocateBlock(std::size_t size);
    void mark(std::uint64_t word) noexcept;
    void admit(std::size_t bytes) const;
    void reserve(Allocation& allocation, std::size_t size);
    bool underCollectionPressure() const noexcept;
    ByteView extend(ByteView receiver, std::span<const std::uint8_t> suffix, ByteView alias,
                    std::uint64_t protectedBlocks);

    // Use a separate range from ordinary integer counters and native pointers.
    // A recycled view can never refer to a different allocation.
    static constexpr std::uint64_t firstBlock = std::uint64_t{1} << 62;
    model::ByteGraphBudget budget_;
    std::map<std::uint64_t, Allocation> blocks_;
    std::uint64_t lastBlock_ = 0;
    std::size_t bytes_ = 0;
    std::uint64_t lastCollectionProtection_ = 0;
    bool collectionRequested_ = false;
};

}
