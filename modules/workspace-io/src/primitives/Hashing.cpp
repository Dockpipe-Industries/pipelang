// SPDX-License-Identifier: Apache-2.0
#include "Hashing.hpp"
#include "WorkspaceError.hpp"
#ifdef PIPELANG_WORKSPACE_SDK_CRYPTO
#include <pipelang/native/dependency_v1.h>
extern "C" pipelang_dependency_function_v1 pipelang_dependency_v1_sha256_hash;
#else
#include <pipelang_crypto.h>
#endif
#include <array>

namespace pipelang::workspace {
std::string Hashing::bytes(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() > 1024 * 1024)
        throw WorkspaceError("limit");
    std::array<unsigned char, 32> digest{};
#ifdef PIPELANG_WORKSPACE_SDK_CRYPTO
    pipelang_dependency_reply_v1 reply{};
    pipelang_dependency_request_v1 request{sizeof(request), sizeof(reply), 0, bytes.data(), bytes.size(),
        digest.data(), digest.size(), nullptr, [](const void*) -> std::int32_t { return 0; }};
    pipelang_dependency_v1_sha256_hash(&request, &reply);
    if (reply.outcome != PIPELANG_DEPENDENCY_SUCCESS_V1 || reply.size != digest.size())
#else
    if (pipelang_crypto_abi_version() != 1 ||
        pipelang_crypto_v1_sha256(bytes.data(), bytes.size(), digest.data(), digest.size()) != 0)
#endif
        throw WorkspaceError("hash_failed");
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (auto byte : digest) {
        result.push_back(digits[byte >> 4]);
        result.push_back(digits[byte & 15]);
    }
    return result;
}
std::string Hashing::text(const std::string& text) {
    return bytes(std::vector<std::uint8_t>(text.begin(), text.end()));
}
}
