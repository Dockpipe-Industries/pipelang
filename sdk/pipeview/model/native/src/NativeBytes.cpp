// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeBytes.hpp"

#include <pipelang/model/byte_buffer.hpp>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <limits>

namespace pipelang::native_app_v19 {

NativeBytes::Input::~Input()
{
    if (committed_ || view_.block == 0)
        return;

    // An async read can outlive other allocations. Release only its own reservation.
    const auto block = owner_.blocks_.find(view_.block);
    owner_.bytes_ -= block->second.bytes.capacity();
    owner_.blocks_.erase(block);
}

std::span<std::uint8_t> NativeBytes::Input::prepare(std::size_t size)
{
    if (view_.block != 0)
        throw model::ExecutionFailure("native byte input buffer was already prepared");
    model::byte_buffer::admitAppend(0, size);
    auto& block = owner_.allocateBlock(size);
    block.resize(size);
    owner_.blocks_.find(owner_.lastBlock_)->second.pendingInput = true;
    view_ = {owner_.lastBlock_, 0, size};
    return block;
}

ByteView NativeBytes::Input::commit(std::size_t size) noexcept
{
    assert(view_.block != 0 && size <= view_.size);
    auto& allocation = owner_.blocks_.find(view_.block)->second;
    allocation.bytes.resize(size);
    allocation.pendingInput = false;
    view_.size = size;
    committed_ = true;
    return view_;
}

ByteView NativeBytes::borrowed(std::string_view bytes)
{
    return bytes.empty() ? ByteView{} : ByteView{0, reinterpret_cast<std::uint64_t>(bytes.data()), bytes.size()};
}

std::string_view NativeBytes::asText(std::span<const std::uint8_t> bytes)
{
    return bytes.empty() ? std::string_view{} :
        std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

std::span<const std::uint8_t> NativeBytes::view(ByteView value) const
{
    if (value.size > model::maximumByteBufferBytes)
        throw model::ExecutionFailure("invalid native byte buffer size");
    if (value.block == 0) {
        if (value.size != 0 && value.offset == 0)
            throw model::ExecutionFailure("invalid native byte buffer borrow");
        return {reinterpret_cast<const std::uint8_t*>(value.offset), static_cast<std::size_t>(value.size)};
    }
    const auto allocation = blocks_.find(value.block);
    if (allocation == blocks_.end())
        throw model::ExecutionFailure("invalid native byte buffer handle");
    const auto& block = allocation->second.bytes;
    if (value.offset > block.size() || value.size > block.size() - value.offset)
        throw model::ExecutionFailure("invalid native byte buffer range");
    return std::span(block).subspan(value.offset, value.size);
}

std::uint8_t NativeBytes::at(ByteView receiver, std::int64_t index) const
{
    return model::byte_buffer::at(view(receiver), index);
}

std::int64_t NativeBytes::indexOf(ByteView receiver, ByteView value, std::int64_t start) const
{
    return model::byte_buffer::indexOf(view(receiver), view(value), start);
}

bool NativeBytes::equal(ByteView left, ByteView right) const
{
    const auto first = view(left);
    const auto second = view(right);
    return std::equal(first.begin(), first.end(), second.begin(), second.end());
}

ByteView NativeBytes::slice(ByteView source, std::int64_t start, std::int64_t count) const
{
    const auto bytes = model::byte_buffer::slice(view(source), start, count);
    if (source.block == 0)
        return borrowed(asText(bytes));
    return {source.block, source.offset + static_cast<std::uint64_t>(start), bytes.size()};
}

void NativeBytes::restore(std::uint64_t checkpoint) noexcept
{
    auto first = blocks_.upper_bound(checkpoint);
    while (first != blocks_.end()) {
        if (first->second.pendingInput) {
            ++first;
            continue;
        }
        bytes_ -= first->second.bytes.capacity();
        first = blocks_.erase(first);
    }
}

bool NativeBytes::underCollectionPressure() const noexcept
{
    // A larger graph admission quota must not postpone collection of dead
    // mutable staging buffers while old and candidate immutable graphs coexist.
    const auto collectionBytes = std::min(model::ByteGraphBudget::defaultMaximumBytes, budget_.maximumBytes());
    return blocks_.size() >= model::maximumListElements / 2 || bytes_ >= collectionBytes / 2;
}

bool NativeBytes::needsCollection(std::uint64_t protectedThrough) const noexcept
{
    // Near a hard limit, roots can disappear without arena growth. Collect at
    // the next safe point so a pending allocation can still use that space.
    const auto collectionBytes = std::min(model::ByteGraphBudget::defaultMaximumBytes, budget_.maximumBytes());
    const bool nearLimit = blocks_.size() >= model::maximumListElements * 7 / 8 || bytes_ >= collectionBytes * 7 / 8;
    return nearLimit ||
        (underCollectionPressure() && (collectionRequested_ || protectedThrough < lastCollectionProtection_));
}

void NativeBytes::invalidateRoots(std::span<const std::uint64_t> words) noexcept
{
    if (collectionRequested_ || !underCollectionPressure())
        return;
    collectionRequested_ = std::ranges::any_of(words, [&](const auto word) {
        return word >= firstBlock && word <= lastBlock_ && blocks_.contains(word);
    });
}

void NativeBytes::mark(std::uint64_t word) noexcept
{
    if (word >= firstBlock && word <= lastBlock_) {
        const auto block = blocks_.find(word);
        if (block != blocks_.end())
            block->second.marked = true;
    }
}

void NativeBytes::mark(std::span<const std::uint64_t> words) noexcept
{
    for (const auto word : words)
        mark(word);
}

void NativeBytes::mark(std::span<const std::byte> words) noexcept
{
    while (words.size() >= sizeof(std::uint64_t)) {
        std::uint64_t word;
        std::memcpy(&word, words.data(), sizeof(word));
        mark(word);
        words = words.subspan(sizeof(word));
    }
}

void NativeBytes::reclaim(std::uint64_t protectedThrough) noexcept
{
    for (auto block = blocks_.begin(); block != blocks_.end();) {
        if (block->first <= protectedThrough || block->second.marked || block->second.pendingInput) {
            block->second.marked = false;
            ++block;
        } else {
            bytes_ -= block->second.bytes.capacity();
            block = blocks_.erase(block);
        }
    }
    collectionRequested_ = false;
    lastCollectionProtection_ = protectedThrough;
}

ByteView NativeBytes::append(ByteView receiver, ByteView value, std::uint64_t protectedBlocks)
{
    return extend(receiver, view(value), value, protectedBlocks);
}

ByteView NativeBytes::add(ByteView receiver, std::uint32_t value, std::uint64_t protectedBlocks)
{
    const auto byte = model::byte_buffer::byte(value);
    return extend(receiver, std::span(&byte, 1), {}, protectedBlocks);
}

void NativeBytes::admit(std::size_t bytes) const
{
    if (bytes > budget_.maximumBytes() - bytes_)
        throw model::EvaluationLimitFailure("native invocation byte buffer storage limit exceeded");
}

void NativeBytes::reserve(Allocation& allocation, std::size_t size)
{
    auto& block = allocation.bytes;
    if (budget_.selected())
        allocation.charges.reserve(allocation.charges.size() + 2);
    if (size <= block.capacity())
        return;
    const auto growth = std::min(model::maximumByteBufferBytes, block.capacity() * 2);
    const auto capacity = std::max(size, growth);
    admit(capacity - block.capacity());
    auto charge = budget_.retain(capacity - block.capacity());
    Block replacement;
    replacement.reserve(capacity);
    const auto added = replacement.capacity() - block.capacity();
    admit(added);
    replacement.insert(replacement.end(), block.begin(), block.end());
    if (added > capacity - block.capacity())
        allocation.charges.push_back(budget_.retain(added - (capacity - block.capacity())));
    if (charge)
        allocation.charges.push_back(std::move(charge));
    block.swap(replacement);
    bytes_ += added;
    collectionRequested_ = true;
}

ByteView NativeBytes::extend(ByteView receiver, std::span<const std::uint8_t> suffix, ByteView alias,
                             std::uint64_t protectedBlocks)
{
    const auto prefix = view(receiver);
    model::byte_buffer::admitAppend(prefix.size(), suffix.size());
    if (suffix.empty())
        return receiver;
    const auto size = prefix.size() + suffix.size();

    // A constructor may grow a previously allocated prefix only in a new block.
    // Its savepoint can then release the entire growth on failure.
    const auto allocation = receiver.block > protectedBlocks ? blocks_.find(receiver.block) : blocks_.end();
    if (allocation != blocks_.end() && receiver.offset == 0 && prefix.size() == allocation->second.bytes.size()) {
        // Older views keep their lengths. A self-append recomputes the
        // source address after growing storage, then copies from the prefix.
        auto& block = allocation->second.bytes;
        reserve(allocation->second, size);
        if (alias.block == receiver.block)
            suffix = std::span<const std::uint8_t>(block).subspan(alias.offset, alias.size);
        const auto start = block.size();
        block.resize(size);
        std::copy(suffix.begin(), suffix.end(), block.begin() + static_cast<std::ptrdiff_t>(start));
        return {receiver.block, 0, size};
    }

    auto& block = allocateBlock(size);
    block.insert(block.end(), prefix.begin(), prefix.end());
    block.insert(block.end(), suffix.begin(), suffix.end());
    return {lastBlock_, 0, size};
}

NativeBytes::Block& NativeBytes::allocateBlock(std::size_t size)
{
    if (blocks_.size() >= model::maximumListElements)
        throw model::EvaluationLimitFailure("native invocation byte buffer block limit exceeded");
    admit(size);
    auto charge = budget_.retain(size);
    Block block;
    block.reserve(size);
    const auto capacity = block.capacity();
    admit(capacity);
    if (lastBlock_ == std::numeric_limits<std::uint64_t>::max())
        throw model::EvaluationLimitFailure("native byte buffer identities exhausted");
    const auto identity = lastBlock_ == 0 ? firstBlock : lastBlock_ + 1;
    std::vector<std::shared_ptr<const void>> charges;
    if (charge)
        charges.push_back(std::move(charge));
    if (capacity > size)
        charges.push_back(budget_.retain(capacity - size));
    auto inserted = blocks_.emplace(identity, Allocation{std::move(block), false, false, std::move(charges)});
    lastBlock_ = identity;
    bytes_ += capacity;
    collectionRequested_ = true;
    return inserted.first->second.bytes;
}

}
