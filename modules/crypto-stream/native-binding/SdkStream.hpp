// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// The direct SDK binding owns the provider context inside the runtime ticket.
// Retiring a ticket releases both the context and its capacity reservation.
struct Stream {
    static constexpr unsigned maximumOwners = 16;
    static inline std::atomic<unsigned> owners = 0;

    mbedtls_sha256_context context{};
    std::uint64_t remaining = 0;
    bool reserved = false;

    Stream() = default;
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    ~Stream()
    {
        if (reserved) {
            mbedtls_sha256_free(&context);
            --owners;
        }
    }

    // Unlike the independently provisioned Rust ABI, this provider is built
    // directly into the verified dependency archive with its pinned headers.
    static constexpr bool hashAvailable() { return true; }
    static constexpr bool streamAvailable() { return true; }

    static int hash(const pipelang_dependency_request_v1& request)
    {
        if (mbedtls_sha256(request.bytes, request.size, request.output, 0) != 0)
            return providerUnavailable;
        return 0;
    }

    int begin(std::uint64_t maximum)
    {
        auto active = owners.load();
        do {
            if (active >= maximumOwners)
                return resourceLimit;
        } while (!owners.compare_exchange_weak(active, active + 1));

        reserved = true;
        remaining = maximum;
        mbedtls_sha256_init(&context);
        if (mbedtls_sha256_starts(&context, 0) != 0)
            return providerUnavailable;
        return 0;
    }

    int update(const pipelang_dependency_request_v1& request)
    {
        constexpr int messageLimit = 9;
        if (request.size > remaining)
            return messageLimit;
        if (mbedtls_sha256_update(&context, request.bytes, request.size) != 0)
            return providerUnavailable;
        remaining -= request.size;
        return 0;
    }

    int finish(unsigned char* output)
    {
        if (mbedtls_sha256_finish(&context, output) != 0)
            return providerUnavailable;
        return 0;
    }
};
