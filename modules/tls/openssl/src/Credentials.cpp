// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Credentials.hpp"

#include <openssl/pem.h>

namespace pipelang::tls {
namespace {

using Certificate = std::unique_ptr<X509, decltype(&X509_free)>;
constexpr std::size_t MaxIdentityCertificates = 64;
constexpr std::size_t MaxTrustAnchors = 256;

std::string_view trimStart(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string_view::npos ? std::string_view{} : text.substr(first);
}

template<class Consume>
bool loadCertificates(std::string_view pem, std::size_t maximumCount, Consume consume) {
    constexpr std::string_view begin = "-----BEGIN CERTIFICATE-----";
    constexpr std::string_view end = "-----END CERTIFICATE-----";
    std::size_t count = 0;
    while (!(pem = trimStart(pem)).empty()) {
        if (++count > maximumCount || !pem.starts_with(begin))
            return false;
        const auto boundary = pem.find(end, begin.size());
        if (boundary == std::string_view::npos)
            return false;
        const auto length = boundary + end.size();
        std::unique_ptr<BIO, decltype(&BIO_free)> input(
            BIO_new_mem_buf(pem.data(), static_cast<int>(length)), BIO_free);
        if (!input)
            return false;
        Certificate certificate(PEM_read_bio_X509(input.get(), nullptr, nullptr, nullptr), X509_free);
        if (!certificate || !consume(*certificate, count == 1))
            return false;
        pem.remove_prefix(length);
    }
    return count != 0;
}

bool loadPrivateKey(SSL_CTX& context, std::string_view pem) {
    pem = trimStart(pem);
    if (!pem.starts_with("-----BEGIN PRIVATE KEY-----") &&
        !pem.starts_with("-----BEGIN RSA PRIVATE KEY-----") &&
        !pem.starts_with("-----BEGIN EC PRIVATE KEY-----")) {
        return false;
    }
    std::unique_ptr<BIO, decltype(&BIO_free)> input(
        BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free);
    if (!input)
        return false;
    const auto rejectPassword = [](char*, int, int, void*) { return -1; };
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        PEM_read_bio_PrivateKey(input.get(), nullptr, rejectPassword, nullptr), EVP_PKEY_free);
    const auto remaining = BIO_ctrl_pending(input.get());
    return key && remaining <= pem.size() && trimStart(pem.substr(pem.size() - remaining)).empty() &&
           SSL_CTX_use_PrivateKey(&context, key.get()) == 1 &&
           SSL_CTX_check_private_key(&context) == 1;
}

}

bool loadCredentials(SSL_CTX& context, const Credentials& credentials, bool requireIdentity, bool verifyPeer) {
    if (credentials.trustRootsPem.size() > TlsStream::MaxCredentialBytes ||
        credentials.certificateChainPem.size() > TlsStream::MaxCredentialBytes ||
        credentials.privateKeyPem.size() > TlsStream::MaxCredentialBytes) {
        return false;
    }

    auto* store = SSL_CTX_get_cert_store(&context);
    if (verifyPeer && !loadCertificates(credentials.trustRootsPem, MaxTrustAnchors, [store](X509& certificate, bool) {
            return X509_STORE_add_cert(store, &certificate) == 1;
        })) {
        return false;
    }
    if (!requireIdentity && credentials.certificateChainPem.empty() && credentials.privateKeyPem.empty())
        return true;

    return loadCertificates(credentials.certificateChainPem, MaxIdentityCertificates, [&context](X509& certificate, bool leaf) {
               if (leaf)
                   return SSL_CTX_use_certificate(&context, &certificate) == 1;
               return SSL_CTX_add1_chain_cert(&context, &certificate) == 1;
           }) && loadPrivateKey(context, credentials.privateKeyPem);
}

}
