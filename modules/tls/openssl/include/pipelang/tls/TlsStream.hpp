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
    // OpenSSL object short name for identified groups, TLS name for provider-defined groups.
    std::string group;
    std::array<std::byte, 32> certificateSha256;
};

struct OpenResult;

class TlsStream final {
public:
    static constexpr std::size_t MaxCredentialBytes = 256 * 1024;
    static constexpr std::size_t MaxChunkBytes = 64 * 1024;

    // The call consumes the transport on every outcome. The credential views
    // are borrowed for this call. A successful server always verifies mTLS.
    static OpenResult connect(std::unique_ptr<OwnedDuplex>, const Credentials&,
                              std::string_view serverIp, KeyExchange, const Operation&);
    static OpenResult accept(std::unique_ptr<OwnedDuplex>, const Credentials&,
                             KeyExchange, const Operation&);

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
    class Session;
    TlsStream(std::unique_ptr<Session>, NegotiatedPeer);
    static OpenResult open(std::unique_ptr<OwnedDuplex>, const Credentials&,
                           std::string_view serverIp, bool server, KeyExchange,
                           const Operation&);
    IoResult transfer(std::span<std::byte>, std::span<const std::byte>, const Operation&);

    std::unique_ptr<Session> session_;
    NegotiatedPeer peer_;
};

struct OpenResult {
    Status status;
    std::unique_ptr<TlsStream> stream;
};

}
