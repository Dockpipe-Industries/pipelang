// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "OwnedDuplex.hpp"

#include <array>
#include <memory>
#include <string>
#include <string_view>

namespace pipelang::tls {

enum class KeyExchange { Compatible, RequireX25519MLKEM768 };

struct Credentials {
    std::string_view trustRootsPem;
    std::string_view certificateChainPem;
    std::string_view privateKeyPem;
};

struct NegotiatedPeer {
    std::string protocol;
    // TLS group name as reported by the selected provider.
    std::string group;
    // The fingerprint is meaningful only when the peer certificate was verified.
    std::array<std::byte, 32> certificateSha256{};
    bool hasVerifiedPeer = false;
};

struct OpenResult;

class TlsStream final {
public:
    static constexpr std::size_t MaxCredentialBytes = 256 * 1024;
    static constexpr std::size_t MaxChunkBytes = 64 * 1024;

    /// Check whether the provider can load the server certificate chain and
    /// private key under the requested key exchange policy without opening a transport.
    /// OpenSSL checks that the key matches the leaf certificate but does not check
    /// certificate expiry or verify the server's chain of trust during preparation.
    /// Success does not guarantee that clients will accept the server certificate.
    /// If serverOnly is true, skip trust root validation. Otherwise require
    /// trust roots for client authentication.
    /// Check operation before setup and after successful setup. Cancellation returns
    /// Cancelled and takes precedence over TimedOut at the steady-clock deadline.
    /// These checks do not interrupt provider calls.
    /// Return Success if preparation succeeds, InvalidArgument for an unknown policy,
    /// InvalidCredentials for rejected credentials, ProviderUnsupported for unavailable
    /// provider capabilities, or HandshakeFailed if provider setup fails.
    /// No credential views or provider handles survive the call.
    static Status prepareServer(const Credentials& credentials,
        KeyExchange policy,
        bool serverOnly,
        const Operation& operation);

    // The call consumes the transport on every outcome. The credential views
    // are borrowed for this call. accept requires a verified client certificate.
    static OpenResult connect(std::unique_ptr<OwnedDuplex>, const Credentials&,
                              std::string_view serverIp, KeyExchange, const Operation&);
    static OpenResult accept(std::unique_ptr<OwnedDuplex>, const Credentials&,
                             KeyExchange, const Operation&);

    // Presents the server identity without requesting a client certificate.
    static OpenResult acceptServerOnly(std::unique_ptr<OwnedDuplex>, std::string_view certificateChainPem,
                                       std::string_view privateKeyPem, KeyExchange, const Operation&);

    ~TlsStream();
    TlsStream(const TlsStream&) = delete;
    TlsStream& operator=(const TlsStream&) = delete;

    const NegotiatedPeer& peer() const noexcept { return peer_; }
    IoResult read(std::span<std::byte>, const Operation&);
    IoResult write(std::span<const std::byte>, const Operation&);

    // Sends the authenticated end-of-stream marker and releases the transport.
    // Destruction alone releases the transport without performing network I/O.
    Status close(const Operation&);

private:
    enum class Role { Client, MutualServer, ServerOnly };
    class Session;
    TlsStream(std::unique_ptr<Session>, NegotiatedPeer);
    static OpenResult open(std::unique_ptr<OwnedDuplex>, const Credentials&,
                           std::string_view serverIp, Role, KeyExchange,
                           const Operation&, bool prepareOnly = false);
    IoResult transfer(std::span<std::byte>, std::span<const std::byte>, const Operation&);

    std::unique_ptr<Session> session_;
    NegotiatedPeer peer_;
};

struct OpenResult {
    Status status;
    std::unique_ptr<TlsStream> stream;
};

inline Status TlsStream::prepareServer(const Credentials& credentials,
    KeyExchange policy,
    bool serverOnly,
    const Operation& operation)
{
    const auto role = serverOnly ? Role::ServerOnly : Role::MutualServer;
    return open(nullptr, credentials, {}, role, policy, operation, true).status;
}

}
