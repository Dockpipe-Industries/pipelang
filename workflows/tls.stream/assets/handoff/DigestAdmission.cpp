// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>

#ifdef PIPELANG_TLS_TEST_RUSTLS
#include <pipelang_crypto_stream.h>

#include <array>
#include <memory>
#include <new>

namespace {

struct DigestOwners {
    std::array<uint64_t, 16> owners{};

    ~DigestOwners()
    {
        for (const auto owner : owners) {
            if (owner != 0)
                pipelang_crypto_stream_v2_owner_close(owner);
        }
    }
};

char digestOwnersType;

}
#endif

PIPELANG_DEFINE_DEPENDENCY_V1(tls_witness_digest_owners)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
#ifdef PIPELANG_TLS_TEST_RUSTLS
    if (request->scalar != 0) {
        if (pipelang_dependency_borrow_v1(request, &digestOwnersType)) {
            pipelang_dependency_retire_v1(request);
            *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
        }
        return;
    }

    std::unique_ptr<DigestOwners> held(new (std::nothrow) DigestOwners);
    if (!held)
        return;
    for (auto& owner : held->owners) {
        if (pipelang_crypto_stream_v2_owner_create(&owner) != 0)
            return;
    }

    int64_t ticket = 0;
    if (!pipelang_dependency_publish_v1(request, &digestOwnersType, held.get(),
            [](void* state) { delete static_cast<DigestOwners*>(state); }, &ticket))
        return;
    held.release();
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, 0};
#else
    static_cast<void>(request);
#endif
}
