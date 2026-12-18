// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeJsonServices.hpp"

#include <pipelang/json/HostedJsonAdapters.hpp>

#include <algorithm>
#include <atomic>
#include <utility>

namespace pipelang::native_app_v19 {
namespace {

using json::hosted::HostedDocumentValueOutput;
using json::hosted::HostedJsonReader;

// Bit 31 separates JSON handles from hosted ports. The remaining bits
// carry a five-bit slot and a 58-bit identity.
constexpr std::uint64_t jsonSlot = std::uint64_t{1} << 31;
constexpr unsigned slotBits = 5;
constexpr unsigned lowIdentityBits = 31 - slotBits;
constexpr unsigned generationBits = 20;
constexpr auto slotMask = (std::uint64_t{1} << slotBits) - 1;
constexpr auto lowIdentityMask = (std::uint64_t{1} << lowIdentityBits) - 1;
constexpr auto maximumGeneration = (std::uint32_t{1} << generationBits) - 1;
constexpr auto maximumInvocation = (std::uint64_t{1} << (32 + lowIdentityBits - generationBits)) - 1;
std::atomic<std::uint64_t> nextInvocation{1};

std::uint64_t allocateInvocation()
{
    auto invocation = nextInvocation.load(std::memory_order_relaxed);
    while (invocation <= maximumInvocation) {
        if (nextInvocation.compare_exchange_weak(invocation, invocation + 1, std::memory_order_relaxed))
            return invocation;
    }
    throw model::ExecutionFailure("json.service.invocation_limit");
}

}

bool NativeJsonServices::ownsHandle(std::uint64_t handle) noexcept
{
    return (handle & jsonSlot) != 0;
}

const HostServiceBinding* NativeJsonServices::find(std::uint64_t handle) const noexcept
{
    if (owner_)
        return *owner_ ? (*owner_)->find(handle) : nullptr;
    if (!ownsHandle(handle))
        return nullptr;

    const auto slot = handle & slotMask;
    const auto& entry = slots_[slot];
    if (!entry.binding.service || entry.handle != handle)
        return nullptr;
    return &entry.binding;
}

HostServiceBinding* NativeJsonServices::find(std::uint64_t handle) noexcept
{
    return const_cast<HostServiceBinding*>(std::as_const(*this).find(handle));
}

std::uint64_t NativeJsonServices::retain(std::shared_ptr<HostedService> service)
{
    if (owner_) {
        if (!*owner_)
            *owner_ = std::make_shared<NativeJsonServices>();
        return (*owner_)->retain(std::move(service));
    }
    const auto available = std::ranges::find_if(slots_, [](const Slot& slot) { return !slot.binding.service; });
    if (available == slots_.end())
        throw model::ExecutionFailure("json.service.limit");

    if (generation_ == maximumGeneration)
        throw model::ExecutionFailure("json.service.generation_limit");
    if (invocation_ == 0)
        invocation_ = allocateInvocation();

    ++generation_;
    const auto identity = (invocation_ << generationBits) | generation_;
    const auto high = identity >> lowIdentityBits;
    const auto low = (identity & lowIdentityMask) << slotBits;
    const auto slot = static_cast<std::uint64_t>(available - slots_.begin());
    const auto handle = (high << 32) | jsonSlot | low | slot;
    *available = {{std::move(service), static_cast<std::uint32_t>(high), {}}, handle, false};
    return handle;
}

std::uint64_t NativeJsonServices::createReader()
{
    return retain(std::make_shared<HostedJsonReader>());
}

std::uint64_t NativeJsonServices::createValueOutput(std::uint64_t handle, std::int64_t maximumBytes)
{
    if (maximumBytes <= 0 || static_cast<std::uint64_t>(maximumBytes) > model::maximumByteBufferBytes)
        throw model::ExecutionFailure("json.writer.options");

    const auto* binding = find(handle);
    if (!binding)
        throw model::ExecutionFailure("json.service.closed");
    const auto reader = std::dynamic_pointer_cast<HostedJsonReader>(binding->service);
    if (!reader)
        throw model::ExecutionFailure("json.service.kind");
    return retain(std::make_shared<HostedDocumentValueOutput>(reader, static_cast<std::size_t>(maximumBytes)));
}

void NativeJsonServices::release(std::uint64_t handle, bool reader)
{
    auto* binding = find(handle);
    if (!binding)
        throw model::ExecutionFailure("json.service.closed");

    const auto expected = reader ? "PipeLang.Json.JsonReader" : "PipeLang.Json.JsonValueOutput";
    if (binding->service->interfaceName() != expected)
        throw model::ExecutionFailure("json.service.kind");
    if (reader && binding->service.use_count() != 1)
        throw model::ExecutionFailure("json.service.reader_in_use");

    *binding = {};
}

void NativeJsonServices::beginCollection() noexcept
{
    for (auto& slot : slots_)
        slot.marked = false;
}

void NativeJsonServices::mark(std::span<const std::uint64_t> words) noexcept
{
    for (const auto handle : words) {
        if (!ownsHandle(handle))
            continue;
        auto& slot = slots_[handle & slotMask];
        if (slot.binding.service && slot.handle == handle)
            slot.marked = true;
    }
}

void NativeJsonServices::retireUnmarked() noexcept
{
    // JSON adapters have no external disposal callbacks. A live writer owns its
    // reader independently of the reader's optional table slot.
    for (auto& slot : slots_) {
        if (!slot.marked)
            slot.binding = {};
    }
}

}
