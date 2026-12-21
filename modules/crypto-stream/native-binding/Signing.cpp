// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/pem.h>

#include <cstdlib>
#include <cstring>
#include <memory>

namespace {
char signingKeyType;

bool start(const pipelang_dependency_request_v1& request, pipelang_dependency_reply_v1& reply)
{
    reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (!request.cancelled(request.cancellation_context))
        return true;
    reply = {PIPELANG_DEPENDENCY_CANCELLED_V1, 0, 0};
    return false;
}

int noPassword(char*, int, int, void*)
{
    return 0;
}
}

// Import a non-interactive PEM from the process environment. The caller receives
// only a public PEM and a single-use capability scoped to this invocation.
PIPELANG_DEFINE_DEPENDENCY_V1(p256_open_env)
{
    if (!start(*request, *reply) || !request->size || request->size > 128)
        return;
    char name[129]{};
    for (size_t index = 0; index < request->size; ++index) {
        const auto c = request->bytes[index];
        if (c != '_' && !(c >= 'A' && c <= 'Z') && !(index && c >= '0' && c <= '9'))
            return;
        name[index] = static_cast<char>(c);
    }
    const char* pem = std::getenv(name);
    if (!pem || !*pem || std::strlen(pem) > 16384 ||
        !OPENSSL_init_crypto(OPENSSL_INIT_NO_LOAD_CONFIG, nullptr))
        return;
    using Bio = std::unique_ptr<BIO, decltype(&BIO_free)>;
    Bio input(BIO_new_mem_buf(pem, -1), BIO_free);
    if (!input)
        return;
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        PEM_read_bio_PrivateKey(input.get(), nullptr, noPassword, nullptr), EVP_PKEY_free);
    char group[80]{};
    if (!key || !EVP_PKEY_is_a(key.get(), "EC") ||
        !EVP_PKEY_get_group_name(key.get(), group, sizeof(group), nullptr) ||
        std::strcmp(group, "prime256v1") != 0)
        return;
    Bio output(BIO_new(BIO_s_mem()), BIO_free);
    if (!output || !PEM_write_bio_PUBKEY(output.get(), key.get()))
        return;
    char* bytes = nullptr;
    const long count = BIO_get_mem_data(output.get(), &bytes);
    if (count <= 0 || static_cast<size_t>(count) > request->output_capacity)
        return;
    int64_t ticket = 0;
    if (!pipelang_dependency_publish_v1(request, &signingKeyType, key.get(),
        [](void* data) { EVP_PKEY_free(static_cast<EVP_PKEY*>(data)); }, &ticket))
        return;
    key.release();
    std::memcpy(request->output, bytes, count);
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, static_cast<size_t>(count)};
}

/// Consume the signing ticket and verify the SHA-256 signature before returning it.
PIPELANG_DEFINE_DEPENDENCY_V1(p256_sign_sha256)
{
    if (!start(*request, *reply))
        return;
    auto* key = static_cast<EVP_PKEY*>(pipelang_dependency_borrow_v1(request, &signingKeyType));
    if (!key)
        return;
    pipelang_dependency_retire_v1(request);
    if (request->output_capacity < 72 || !request->size)
        return;
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    size_t length = request->output_capacity;
    if (!context ||
        EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, key) != 1 ||
        EVP_DigestSign(context.get(), request->output, &length, request->bytes, request->size) != 1 ||
        EVP_DigestVerifyInit(context.get(), nullptr, EVP_sha256(), nullptr, key) != 1 ||
        EVP_DigestVerify(context.get(), request->output, length, request->bytes, request->size) != 1)
        return;
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, length};
}
