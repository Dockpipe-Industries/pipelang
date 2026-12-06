// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "RustlsConfig.hpp"

namespace pipelang::tls {
namespace {

template<typename T, auto Release>
struct RustlsDeleter {
    void operator()(T* pointer) const noexcept { Release(pointer); }
};

template<typename T, auto Release>
using RustlsPtr = std::unique_ptr<T, RustlsDeleter<T, Release>>;

using Roots = RustlsPtr<const rustls_root_cert_store, rustls_root_cert_store_free>;
using Identity = RustlsPtr<const rustls_certified_key, rustls_certified_key_free>;

Roots loadRoots(std::string_view pem)
{
    RustlsPtr<rustls_root_cert_store_builder, rustls_root_cert_store_builder_free> builder(
        rustls_root_cert_store_builder_new());
    if (!builder || pem.empty() || pem.size() > TlsStream::MaxCredentialBytes ||
        rustls_root_cert_store_builder_add_pem(builder.get(),
            reinterpret_cast<const std::uint8_t*>(pem.data()), pem.size(), true) != RUSTLS_RESULT_OK)
        return {};

    const rustls_root_cert_store* roots = nullptr;
    if (rustls_root_cert_store_builder_build(builder.get(), &roots) != RUSTLS_RESULT_OK)
        return {};
    return Roots(roots);
}

Identity loadIdentity(const Credentials& credentials)
{
    const auto chain = credentials.certificateChainPem;
    const auto key = credentials.privateKeyPem;
    if (chain.empty() || key.empty() || chain.size() > TlsStream::MaxCredentialBytes ||
        key.size() > TlsStream::MaxCredentialBytes)
        return {};

    const rustls_certified_key* raw = nullptr;
    if (rustls_certified_key_build(reinterpret_cast<const std::uint8_t*>(chain.data()), chain.size(),
            reinterpret_cast<const std::uint8_t*>(key.data()), key.size(), &raw) != RUSTLS_RESULT_OK)
        return {};
    Identity identity(raw);
    if (rustls_certified_key_keys_match(identity.get()) != RUSTLS_RESULT_OK)
        return {};
    return identity;
}

Status configureClient(const rustls_crypto_provider* provider, std::span<const std::uint16_t> versions,
                       const Roots& roots, const Identity& identity, const char* serverIp,
                       rustls_connection** connection)
{
    RustlsPtr<rustls_web_pki_server_cert_verifier_builder, rustls_web_pki_server_cert_verifier_builder_free>
        verifierBuilder(rustls_web_pki_server_cert_verifier_builder_new_with_provider(provider, roots.get()));
    rustls_server_cert_verifier* rawVerifier = nullptr;
    if (!verifierBuilder || rustls_web_pki_server_cert_verifier_builder_build(verifierBuilder.get(),
            &rawVerifier) != RUSTLS_RESULT_OK)
        return Status::InvalidCredentials;
    RustlsPtr<rustls_server_cert_verifier, rustls_server_cert_verifier_free> verifier(rawVerifier);

    rustls_client_config_builder* rawBuilder = nullptr;
    if (rustls_client_config_builder_new_custom(provider, versions.data(), versions.size(),
            &rawBuilder) != RUSTLS_RESULT_OK)
        return Status::ProviderUnsupported;
    RustlsPtr<rustls_client_config_builder, rustls_client_config_builder_free> builder(rawBuilder);
    rustls_client_config_builder_set_server_verifier(builder.get(), verifier.get());
    const auto* key = identity.get();
    if (key && rustls_client_config_builder_set_certified_key(builder.get(), &key, 1) != RUSTLS_RESULT_OK)
        return Status::InvalidCredentials;

    const rustls_client_config* rawConfig = nullptr;
    if (rustls_client_config_builder_build(builder.release(), &rawConfig) != RUSTLS_RESULT_OK)
        return Status::HandshakeFailed;
    RustlsPtr<const rustls_client_config, rustls_client_config_free> config(rawConfig);
    if (rustls_client_connection_new(config.get(), serverIp, connection) != RUSTLS_RESULT_OK)
        return Status::HandshakeFailed;
    return Status::Success;
}

Status configureServer(const rustls_crypto_provider* provider, std::span<const std::uint16_t> versions,
                       const Roots& roots, const Identity& identity, rustls_connection** connection)
{
    rustls_server_config_builder* rawBuilder = nullptr;
    if (rustls_server_config_builder_new_custom(provider, versions.data(), versions.size(),
            &rawBuilder) != RUSTLS_RESULT_OK)
        return Status::ProviderUnsupported;
    RustlsPtr<rustls_server_config_builder, rustls_server_config_builder_free> builder(rawBuilder);
    if (rustls_server_config_builder_set_send_tls13_tickets(builder.get(), 0) != RUSTLS_RESULT_OK)
        return Status::ProviderUnsupported;

    if (roots) {
        RustlsPtr<rustls_web_pki_client_cert_verifier_builder, rustls_web_pki_client_cert_verifier_builder_free>
            verifierBuilder(rustls_web_pki_client_cert_verifier_builder_new_with_provider(provider, roots.get()));
        rustls_client_cert_verifier* rawVerifier = nullptr;
        if (!verifierBuilder || rustls_web_pki_client_cert_verifier_builder_build(verifierBuilder.get(),
                &rawVerifier) != RUSTLS_RESULT_OK)
            return Status::InvalidCredentials;
        RustlsPtr<rustls_client_cert_verifier, rustls_client_cert_verifier_free> verifier(rawVerifier);
        rustls_server_config_builder_set_client_verifier(builder.get(), verifier.get());
    }

    const auto* key = identity.get();
    if (rustls_server_config_builder_set_certified_keys(builder.get(), &key, 1) != RUSTLS_RESULT_OK)
        return Status::InvalidCredentials;

    const rustls_server_config* rawConfig = nullptr;
    if (rustls_server_config_builder_build(builder.release(), &rawConfig) != RUSTLS_RESULT_OK)
        return Status::HandshakeFailed;
    RustlsPtr<const rustls_server_config, rustls_server_config_free> config(rawConfig);
    if (rustls_server_connection_new(config.get(), connection) != RUSTLS_RESULT_OK)
        return Status::HandshakeFailed;
    return Status::Success;
}

}

Status configureRustls(const Credentials& credentials, const char* serverIp, RustlsRole role,
                       KeyExchange policy, rustls_connection** connection)
{
    RustlsPtr<const rustls_crypto_provider, rustls_crypto_provider_free> provider(
        rustls_aws_lc_rs_crypto_provider());
    if (!provider)
        return Status::ProviderUnsupported;

    constexpr std::uint16_t versions[] = {RUSTLS_TLS_VERSION_TLSV1_3, RUSTLS_TLS_VERSION_TLSV1_2};
    auto enabledVersions = std::span<const std::uint16_t>(versions);
    if (policy == KeyExchange::RequireX25519MLKEM768)
        enabledVersions = enabledVersions.first(1);

    Roots roots;
    if (role != RustlsRole::ServerOnly) {
        roots = loadRoots(credentials.trustRootsPem);
        if (!roots)
            return Status::InvalidCredentials;
    }

    Identity identity;
    if (role != RustlsRole::Client || !credentials.certificateChainPem.empty() || !credentials.privateKeyPem.empty()) {
        identity = loadIdentity(credentials);
        if (!identity)
            return Status::InvalidCredentials;
    }

    if (role == RustlsRole::Client)
        return configureClient(provider.get(), enabledVersions, roots, identity, serverIp, connection);
    return configureServer(provider.get(), enabledVersions, roots, identity, connection);
}

}
