// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Included inside the standalone binding's private namespace.
struct Stream {
    std::uint64_t owner = 0;
    std::uint64_t context = 0;

    ~Stream()
    {
        if (owner != 0)
            pipelang_crypto_stream_v2_owner_close(owner);
    }

    static bool hashAvailable() { return pipelang_crypto_abi_version() == 1; }
    static bool streamAvailable() { return pipelang_crypto_stream_abi_version() == 2; }

    static int hash(const pipelang_dependency_request_v1& request)
    {
        return pipelang_crypto_v1_sha256(request.bytes, request.size, request.output, digestBytes);
    }

    int begin(std::uint64_t maximum)
    {
        const auto status = pipelang_crypto_stream_v2_owner_create(&owner);
        if (status != 0)
            return status;

        return pipelang_crypto_stream_v2_begin(owner, maximum, &context);
    }

    int update(const pipelang_dependency_request_v1& request)
    {
        return pipelang_crypto_stream_v2_update(owner, context, request.bytes, request.size);
    }

    int finish(unsigned char* output)
    {
        std::uint64_t count = 0;
        return pipelang_crypto_stream_v2_finish(owner, context, output, digestBytes, &count);
    }
};
