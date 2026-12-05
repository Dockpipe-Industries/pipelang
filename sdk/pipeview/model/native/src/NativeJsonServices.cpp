// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeJsonServices.hpp"

#include <pipelang/json/HostedJsonAdapters.hpp>

#include <algorithm>
#include <atomic>
#include <limits>
#include <utility>

namespace pipelang::native_app_v19 {
namespace {

using json::hosted::HostedDocumentValueOutput;
using json::hosted::HostedJsonReader;

constexpr std::uint32_t jsonSlot = std::uint32_t{1} << 31;
std::atomic<std::uint32_t> nextGeneration{1};

std::uint32_t allocateGeneration()
{
    auto generation = nextGeneration.load(std::memory_order_relaxed);
    while (generation != std::numeric_limits<std::uint32_t>::max()) {
        if (nextGeneration.compare_exchange_weak(generation, generation + 1, std::memory_order_relaxed))
            return generation;
    }
    throw model::ExecutionFailure("json.service.generation_limit");
}

}

bool NativeJsonServices::ownsHandle(std::uint64_t handle) noexcept
{
    return (handle & jsonSlot) != 0;
}

const HostServiceBinding* NativeJsonServices::find(std::uint64_t handle) const noexcept
{
    if (!ownsHandle(handle))
        return nullptr;

    const auto slot = static_cast<std::uint32_t>(handle) & ~jsonSlot;
    if (slot == 0 || slot > slots_.size())
        return nullptr;

    const auto& binding = slots_[slot - 1];
    if (!binding.service || binding.generation != static_cast<std::uint32_t>(handle >> 32))
        return nullptr;
    return &binding;
}

HostServiceBinding* NativeJsonServices::find(std::uint64_t handle) noexcept
{
    return const_cast<HostServiceBinding*>(std::as_const(*this).find(handle));
}

std::uint64_t NativeJsonServices::retain(std::shared_ptr<HostedService> service)
{
    const auto available = std::ranges::find_if(slots_, [](const auto& slot) { return !slot.service; });
    if (available == slots_.end())
        throw model::ExecutionFailure("json.service.limit");

    const auto generation = allocateGeneration();
    const auto slot = static_cast<std::uint32_t>(available - slots_.begin()) + 1;
    *available = {std::move(service), generation, {}};
    return (std::uint64_t{generation} << 32) | jsonSlot | slot;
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

}
