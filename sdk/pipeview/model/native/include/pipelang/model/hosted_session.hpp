// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "collection.hpp"
#include "hosted_stop_token.hpp"
#include "native_host.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <ranges>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace pipelang::native_app_v19 {

// A checked synchronous facade owns its scheduling scope and source binding.
// Typed source Results are returned as owned HostedValue objects; only failures
// of binding or invocation transport become ExecutionFailure exceptions.
class HostedSession final {
public:
    HostedSession(const HostedModel& descriptor, std::span<const HostedConstructorArgument> arguments)
        : HostedSession(descriptor, arguments, {})
    {
    }

    /// Bind with an explicitly reserved byte graph; ordinary sessions retain
    /// the existing default. The binding keeps the reservation through retirement.
    HostedSession(const HostedModel& descriptor,
        std::span<const HostedConstructorArgument> arguments,
        model::ByteGraphBudget byteGraphBudget)
        : HostedSession(descriptor, arguments, std::move(byteGraphBudget), model::defaultEvaluationSteps)
    {
    }

    /// Select a per-call execution allowance without changing initialization,
    /// graph ownership, or the defaults of other sessions.
    HostedSession(const HostedModel& descriptor,
        std::span<const HostedConstructorArgument> arguments,
        model::ByteGraphBudget byteGraphBudget, std::size_t evaluationSteps)
        : scope_(model::TaskOptions{.evaluationStepsPerSegment = evaluationSteps}),
          instance_(bind(descriptor, arguments, std::move(byteGraphBudget)))
    {
    }

    HostedSession(const HostedSession&) = delete;
    HostedSession& operator=(const HostedSession&) = delete;

    HostedValue callWithInput(std::string_view method, const std::string& record,
        std::span<const float> input, model::CancellationToken token)
    {
        return callWithSpan(method, record, input, token);
    }

    HostedValue callWithBytes(std::string_view method, const std::string& record,
        std::span<const std::uint8_t> input, model::CancellationToken token)
    {
        return callWithSpan(method, record, input, token);
    }

    /// Lend input for the synchronous call only. Pass the owned arguments
    /// between the loan record and the final cancellation token in source order.
    template<class... Arguments>
    HostedValue callWithByteArguments(std::string_view method, const std::string& record,
        std::span<const std::uint8_t> input, model::CancellationToken token, const Arguments&... arguments)
    {
        return callWithSpan(method, record, input, token, arguments...);
    }

private:
    template<class Element, class... Arguments>
    HostedValue callWithSpan(std::string_view method, const std::string& record,
        std::span<const Element> input, model::CancellationToken token, const Arguments&... arguments)
    {
        scope_.requireOwner();
        if (suspended_ || input.size() > std::numeric_limits<std::int64_t>::max() / sizeof(Element))
            throw model::ExecutionFailure("invalid synchronous hosted input");
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(input.data());
        const auto ticket = instance_.lendInput({bytes, input.size_bytes()});
        // Only a float loan can be read by the typed float callback.
        if constexpr (std::is_same_v<Element, float>) {
            inputTicket_ = ticket;
            input_ = input;
        }
        struct Release {
            HostedSession& session;
            ~Release() { session.endInput(); }
        } release{*this};
        return call(method, {HostedValue::fromRecord(record, {
            {"ticket", HostedValue::fromInteger(ticket)},
            {"length", HostedValue::fromInteger(static_cast<std::int64_t>(input.size()))}
        }), arguments..., token});
    }

public:
    std::span<const float> input(const HostedValue& value) const
    {
        // Reading the caller's span is part of the current host callback.
        // Entering the model scheduler from that callback is forbidden.
        if (owner_ != std::this_thread::get_id())
            throw model::ExecutionFailure("hosted input accessed from another thread");
        if (!inputTicket_ || value.field("ticket").integer() != inputTicket_ ||
            value.field("length").integer() != static_cast<std::int64_t>(input_.size()))
            throw model::ExecutionFailure("stale or altered synchronous hosted input");
        return input_;
    }

    HostedValue call(std::string_view method, std::initializer_list<HostedCallArgument> arguments)
    {
        scope_.requireOwner();
        if (suspended_)
            throw model::ExecutionFailure("hosted synchronous session has a pending invocation");
        auto task = start(method, {arguments.begin(), arguments.size()});
        if (!task.completed()) {
            // Never poll an unexpectedly asynchronous method into apparent
            // synchronous success. Keep its scope alive for cancellation cleanup.
            suspended_ = true;
            task.cancel();
            throw model::ExecutionFailure("hosted synchronous invocation did not complete inline");
        }
        const auto& result = task.result();
        if (!result.is_success())
            throw model::ExecutionFailure(result.error());
        return result.value();
    }

private:
    static HostedInstance bind(const HostedModel& descriptor,
        std::span<const HostedConstructorArgument> arguments,
        model::ByteGraphBudget byteGraphBudget)
    {
        auto result = HostedInstance::bind(descriptor, arguments, model::defaultEvaluationSteps, {},
            std::move(byteGraphBudget));
        if (!result.is_success())
            throw model::ExecutionFailure(result.error());
        return std::move(result).value();
    }

    model::Task<HostedValueResult> start(std::string_view method, std::span<const HostedCallArgument> arguments)
    {
        if (method.empty())
            return instance_.startWithValues(scope_, arguments);
        return instance_.startMethod(scope_, method, arguments);
    }

    // The scope outlives both the receiver handle and any rejected pending task.
    model::TaskScope scope_;
    HostedInstance instance_;
    bool suspended_ = false;
    const std::thread::id owner_ = std::this_thread::get_id();
    std::int64_t inputTicket_ = 0;
    std::span<const float> input_;

    void endInput() noexcept
    {
        instance_.endInput();
        inputTicket_ = 0;
        input_ = {};
    }
};

template<std::integral T>
T hostedInteger(const HostedValue& value)
{
    std::int64_t integer;
    if (value.kind() == HostedValue::Kind::Integer) {
        integer = value.integer();
    } else if (value.kind() == HostedValue::Kind::UInt32) {
        integer = value.uint32();
    } else {
        throw model::ExecutionFailure("expected a hosted integer");
    }

    if constexpr (std::is_signed_v<T>) {
        if constexpr (std::numeric_limits<T>::digits < std::numeric_limits<std::int64_t>::digits) {
            if (integer < static_cast<std::int64_t>(std::numeric_limits<T>::min()) ||
                integer > static_cast<std::int64_t>(std::numeric_limits<T>::max()))
                throw model::ExecutionFailure("hosted integer is outside the target range");
        }
    } else {
        if (integer < 0)
            throw model::ExecutionFailure("hosted integer is outside the target range");
        if constexpr (std::numeric_limits<T>::digits < std::numeric_limits<std::int64_t>::digits) {
            if (static_cast<std::uint64_t>(integer) > static_cast<std::uint64_t>(std::numeric_limits<T>::max()))
                throw model::ExecutionFailure("hosted integer is outside the target range");
        }
    }
    return static_cast<T>(integer);
}

namespace hosted_session_detail {

inline std::size_t listSize(const HostedValue& value)
{
    if (value.kind() != HostedValue::Kind::List)
        throw model::ExecutionFailure("expected a hosted list or array");
    const auto size = value.size();
    if (size > model::maximumListElements)
        throw model::ExecutionFailure("hosted collection exceeds the element limit");
    return size;
}

template<class T, std::size_t N, class Decoder, std::size_t... Index>
std::array<T, N> array(const HostedValue& value, Decoder& decoder, std::index_sequence<Index...>)
{
    return {std::invoke(decoder, value.at(Index))...};
}

}

// Decoders own element type/field validation. The helper admits the collection
// kind and exact extent before invoking any decoder, including for empty arrays.
template<class T, std::size_t N, class Decoder>
std::array<T, N> hostedArray(const HostedValue& value, Decoder&& decoder)
{
    static_assert(N <= model::maximumListElements);
    static_assert(N <= model::maximumListBytes / sizeof(T));
    if (hosted_session_detail::listSize(value) != N)
        throw model::ExecutionFailure("hosted array has the wrong extent");
    return hosted_session_detail::array<T, N>(value, decoder, std::make_index_sequence<N>{});
}

template<class Range, class Encoder>
    requires std::ranges::input_range<const Range>
HostedValue hostedList(const std::string& type, const Range& values, Encoder&& encoder)
{
    if (type.empty() || type.find('\0') != std::string::npos)
        throw model::ExecutionFailure("hosted collection requires a nonempty type name");
    model::validate(type);
    std::vector<HostedValue> items;
    if constexpr (std::ranges::sized_range<const Range>) {
        const auto size = std::ranges::size(values);
        if (size > model::maximumListElements)
            throw model::ExecutionFailure("hosted collection exceeds the element limit");
        items.reserve(static_cast<std::size_t>(size));
    }
    for (const auto& value : values) {
        if (items.size() == model::maximumListElements)
            throw model::ExecutionFailure("hosted collection exceeds the element limit");
        HostedValue item = std::invoke(encoder, value);
        if (item.kind() == HostedValue::Kind::Void)
            throw model::ExecutionFailure("hosted collection encoder returned a void value");
        items.push_back(std::move(item));
    }
    // The SDK's checked typed-input boundary validates nested aggregate ownership
    // and the exact declared source type when this value is supplied to source.
    return HostedValue::fromList(type, std::move(items));
}

template<class T, class Decoder>
std::vector<T> hostedVector(const HostedValue& value, Decoder&& decoder)
{
    const auto size = hosted_session_detail::listSize(value);
    if (size > model::maximumListBytes / sizeof(T))
        throw model::ExecutionFailure("hosted collection exceeds the target storage limit");
    std::vector<T> result;
    result.reserve(size);
    for (std::size_t index = 0; index < size; ++index)
        result.push_back(std::invoke(decoder, value.at(index)));
    return result;
}

}
