// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>
#include <string_view>

namespace pipelang::models {

inline constexpr std::string_view nativeDependencyAbi = "pipelang.native-dependency.v1";
inline constexpr std::string_view nativeOperationPrefix = "pipelang_dependency_v1_";
inline constexpr std::string_view nativeOperationSignaturePrefix = "pipelang_dependency_signature_v1_";

inline bool validNativeOperation(std::string_view name)
{
    constexpr std::string_view first = "abcdefghijklmnopqrstuvwxyz";
    constexpr std::string_view remaining = "abcdefghijklmnopqrstuvwxyz0123456789_";
    return !name.empty() && name.size() <= 64 && first.find(name.front()) != std::string_view::npos &&
        name.find_first_not_of(remaining) == std::string_view::npos;
}

inline std::string nativeOperationSymbol(std::string_view name)
{
    return std::string(nativeOperationPrefix) + std::string(name);
}

inline std::string nativeOperationSignatureSymbol(std::string_view name)
{
    return std::string(nativeOperationSignaturePrefix) + std::string(name);
}

}
