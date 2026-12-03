// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "sha256_digest.hpp"

#define MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS
#include "mbedtls/private/sha256.h"
#undef MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS

#include <array>
#include <cstdint>
#include <istream>
#include <stdexcept>

namespace pipelang::hash {
namespace {

void check(int status, const char* operation) {
    if (status != 0)
        throw std::runtime_error(std::string("SHA256 provider failed to ") + operation +
            " (status " + std::to_string(status) + ")");
}

class Sha256 {
public:
    Sha256() {
        mbedtls_sha256_init(&context_);
        const auto status = mbedtls_sha256_starts(&context_, 0);
        if (status != 0) {
            mbedtls_sha256_free(&context_);
            check(status, "start");
        }
    }

    ~Sha256() {
        mbedtls_sha256_free(&context_);
    }

    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    void update(std::string_view bytes) {
        if (bytes.size() > (UINT64_MAX / 8) - size_)
            throw std::runtime_error("SHA256 input exceeds its capacity");
        if (bytes.empty())
            return;

        check(mbedtls_sha256_update(&context_, reinterpret_cast<const unsigned char*>(bytes.data()),
            bytes.size()), "update");
        size_ += bytes.size();
    }

    std::string finish() {
        std::array<unsigned char, 32> bytes{};
        check(mbedtls_sha256_finish(&context_, bytes.data()), "finish");

        constexpr char hex[] = "0123456789abcdef";
        std::string digest;
        digest.reserve(bytes.size() * 2);
        for (const auto byte : bytes) {
            digest.push_back(hex[byte >> 4]);
            digest.push_back(hex[byte & 0x0f]);
        }
        return digest;
    }

private:
    mbedtls_sha256_context context_{};
    std::uint64_t size_ = 0;
};

}

std::string sha256(std::string_view bytes) {
    Sha256 digest;
    digest.update(bytes);
    return digest.finish();
}

std::string sha256(std::istream& input, const std::filesystem::path& path) {
    Sha256 digest;
    std::array<char, 65536> buffer{};
    while (input.read(buffer.data(), buffer.size()) || input.gcount() != 0)
        digest.update(std::string_view(buffer.data(), static_cast<std::size_t>(input.gcount())));
    if (input.bad() || !input.eof())
        throw std::runtime_error("failed to read hash input: " + path.string());
    return digest.finish();
}

}
