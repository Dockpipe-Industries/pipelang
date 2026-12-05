// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/uint32.hpp>

#include <algorithm>
#include <compare>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace pipelang::models::cleanup {

struct IntegerRange {
    std::int64_t minimum;
    std::int64_t maximum;
    bool excludesZero = false;

    static constexpr IntegerRange full(bool unsignedType)
    {
        if (unsignedType)
            return {0, std::numeric_limits<std::uint32_t>::max()};
        return {std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()};
    }

    static constexpr IntegerRange exact(std::int64_t value)
    {
        return {value, value};
    }

    constexpr bool contains(std::int64_t value) const
    {
        return minimum <= value && value <= maximum && (value != 0 || !excludesZero);
    }

    std::optional<std::int64_t> exactValue() const
    {
        if (minimum == maximum && contains(minimum))
            return minimum;
        return std::nullopt;
    }

    auto operator<=>(const IntegerRange&) const = default;
};

enum class Fault { Never, Possible, Certain };

inline std::optional<IntegerRange> restrictRange(IntegerRange range, std::string_view operation, std::int64_t limit)
{
    if (operation == "==")
        return range.contains(limit) ? std::optional(IntegerRange::exact(limit)) : std::nullopt;
    if (operation == "!=") {
        if (!range.contains(limit))
            return range;
        if (range.exactValue() == limit)
            return std::nullopt;
        if (range.minimum == limit)
            ++range.minimum;
        else if (range.maximum == limit)
            --range.maximum;
        else if (limit == 0)
            range.excludesZero = true;
    } else if (operation == "<") {
        if (range.minimum >= limit)
            return std::nullopt;
        range.maximum = std::min(range.maximum, limit - 1);
    } else if (operation == "<=") {
        range.maximum = std::min(range.maximum, limit);
    } else if (operation == ">") {
        if (range.maximum <= limit)
            return std::nullopt;
        range.minimum = std::max(range.minimum, limit + 1);
    } else if (operation == ">=") {
        range.minimum = std::max(range.minimum, limit);
    }
    if (range.excludesZero && range.minimum == 0)
        range.minimum = 1;
    if (range.excludesZero && range.maximum == 0)
        range.maximum = -1;
    if (range.minimum > range.maximum)
        return std::nullopt;
    if (range.minimum > 0 || range.maximum < 0)
        range.excludesZero = false;
    return range;
}

inline Fault outsideRange(IntegerRange input, std::int64_t minimum, std::int64_t maximum)
{
    if (input.maximum < minimum || input.minimum > maximum ||
        (minimum == 0 && maximum == 0 && !input.contains(0)))
        return Fault::Certain;
    if (input.minimum < minimum || input.maximum > maximum)
        return Fault::Possible;
    return Fault::Never;
}

template<class Integer>
Integer calculate(std::string_view operation, Integer left, Integer right)
{
    if (operation == "+")
        return model::add(left, right);
    if (operation == "-")
        return model::subtract(left, right);
    if (operation == "*")
        return model::multiply(left, right);
    if (operation == "/")
        return model::divide(left, right);
    if (operation == "%")
        return model::remainder(left, right);
    if constexpr (std::is_same_v<Integer, std::uint32_t>) {
        if (operation == "<<")
            return model::shiftLeft(left, right);
        if (operation == ">>")
            return model::shiftRight(left, right);
    }
    throw std::logic_error("unexpected checked integer operator");
}

inline std::int64_t constantBinary(std::string_view operation, bool unsignedType, std::int64_t left, std::int64_t right)
{
    if (unsignedType)
        return calculate(operation, static_cast<std::uint32_t>(left), static_cast<std::uint32_t>(right));
    return calculate(operation, left, right);
}

template<class Integer>
Fault overflow(std::string_view operation, IntegerRange left, IntegerRange right)
{
    bool sawSuccess = false;
    bool sawFailure = false;
    for (const auto lhs : {left.minimum, left.maximum}) {
        for (const auto rhs : {right.minimum, right.maximum}) {
            try {
                calculate(operation, static_cast<Integer>(lhs), static_cast<Integer>(rhs));
                sawSuccess = true;
            } catch (const model::ExecutionFailure&) {
                sawFailure = true;
            }
        }
    }

    // Endpoint results bound the whole interval. With no successful endpoint,
    // keep a possible normal edge unless both operands have known values.
    if (!sawFailure)
        return Fault::Never;
    if (!sawSuccess && left.exactValue() && right.exactValue())
        return Fault::Certain;
    return Fault::Possible;
}

inline Fault binaryFault(std::string_view operation, bool unsignedType, IntegerRange left, IntegerRange right)
{
    if (operation == "/" || operation == "%") {
        const auto minimum = std::numeric_limits<std::int64_t>::min();
        const bool checksDivisionOverflow = operation == "/" && !unsignedType;
        if (right.exactValue() == 0 ||
            (checksDivisionOverflow && left.exactValue() == minimum && right.exactValue() == -1))
            return Fault::Certain;
        if (right.contains(0) || (checksDivisionOverflow && left.contains(minimum) && right.contains(-1)))
            return Fault::Possible;
        return Fault::Never;
    }
    if (operation == "<<" || operation == ">>")
        return outsideRange(right, 0, std::numeric_limits<std::uint32_t>::digits - 1);
    if (unsignedType)
        return overflow<std::uint32_t>(operation, left, right);
    return overflow<std::int64_t>(operation, left, right);
}

}
