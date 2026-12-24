// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../../native-binding/DnsIdentity.hpp"
#include "RustlsConfig.hpp"

#include <pipelang_crypto.h>

#include <algorithm>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif
#include <cerrno>
#include <utility>

namespace pipelang::tls {
namespace {

// IANA TLS Supported Groups registry.
constexpr std::uint16_t HybridGroup = 0x11ec;

Status packetFailure(rustls_result result, bool handshake)
{
    if (rustls_result_is_cert_error(result) || result == RUSTLS_RESULT_NO_CERTIFICATES_PRESENTED ||
        result == RUSTLS_RESULT_ALERT_CERTIFICATE_REQUIRED || result == RUSTLS_RESULT_ALERT_UNKNOWN_CA ||
        result == RUSTLS_RESULT_ALERT_BAD_CERTIFICATE)
        return Status::PeerVerificationFailed;
    if (result == RUSTLS_RESULT_ALERT_PROTOCOL_VERSION)
        return Status::ProtocolMismatch;
    return handshake ? Status::HandshakeFailed : Status::TransportFailed;
}

struct TransportCall {
    OwnedDuplex& transport;
    const Operation& operation;
    Status status = Status::Success;

    static int read(void* userdata, std::uint8_t* data, std::size_t size, std::size_t* count) noexcept
    {
        auto& call = *static_cast<TransportCall*>(userdata);
        const auto result = call.transport.read(std::as_writable_bytes(std::span(data, size)), call.operation);
        if (result.status == Status::EndOfStream && result.bytes == 0) {
            *count = 0;
            return 0;
        }
        return call.complete(result, size, count);
    }

    static int write(void* userdata, const std::uint8_t* data, std::size_t size, std::size_t* count) noexcept
    {
        auto& call = *static_cast<TransportCall*>(userdata);
        const auto result = call.transport.write(std::as_bytes(std::span(data, size)), call.operation);
        return call.complete(result, size, count);
    }

    int complete(IoResult result, std::size_t size, std::size_t* count) noexcept
    {
        if (result.status == Status::Success && result.bytes > 0 && result.bytes <= size) {
            *count = result.bytes;
            return 0;
        }

        status = Status::TransportFailed;
        if (result.bytes == 0 && (result.status == Status::Cancelled || result.status == Status::TimedOut))
            status = result.status;
        return EIO;
    }
};

Status verifiedFingerprint(const rustls_connection* connection, NegotiatedPeer& peer)
{
    const auto* certificate = rustls_connection_get_peer_certificate(connection, 0);
    const std::uint8_t* der = nullptr;
    std::size_t length = 0;
    if (!certificate || rustls_certificate_get_der(certificate, &der, &length) != RUSTLS_RESULT_OK)
        return Status::PeerVerificationFailed;
    if (pipelang_crypto_v1_sha256(der, length, reinterpret_cast<unsigned char*>(peer.certificateSha256.data()),
                                peer.certificateSha256.size()) != 0)
        return Status::PeerVerificationFailed;

    peer.hasVerifiedPeer = true;
    return Status::Success;
}

}

class TlsStream::Session {
public:
    Session(std::unique_ptr<OwnedDuplex> transport, rustls_connection* connection) noexcept
        : transport_(std::move(transport)), connection_(connection, rustls_connection_free) {}

    Status handshake(KeyExchange policy, const Operation& operation)
    {
        const bool requireHybrid = policy == KeyExchange::RequireX25519MLKEM768;
        for (;;) {
            const auto group = rustls_connection_get_negotiated_key_exchange_group(connection_.get());
            const bool handshaking = rustls_connection_is_handshaking(connection_.get());
            if (requireHybrid && group != HybridGroup) {
                if (group != 0)
                    return Status::NoSharedGroup;
                if (!handshaking)
                    return Status::ProviderUnsupported;
            }

            if (const auto status = flush(operation); status != Status::Success)
                return status;
            if (!handshaking)
                return operation.check();
            if (const auto status = receive(operation, true); status != Status::Success)
                return status;
        }
    }

    Status identify(NegotiatedPeer& peer, bool verifyPeer) const
    {
        const auto protocol = rustls_connection_get_protocol_version(connection_.get());
        if (protocol == RUSTLS_TLS_VERSION_TLSV1_3)
            peer.protocol = "TLSv1.3";
        else if (protocol == RUSTLS_TLS_VERSION_TLSV1_2)
            peer.protocol = "TLSv1.2";
        else
            return Status::ProtocolMismatch;

        const auto group = rustls_connection_get_negotiated_key_exchange_group_name(connection_.get());
        if (group.len != 0)
            peer.group.assign(group.data, group.len);
        if (verifyPeer)
            return verifiedFingerprint(connection_.get(), peer);
        return Status::Success;
    }

    IoResult read(std::span<std::byte> buffer, const Operation& operation)
    {
        // The FFI requires initialized writable memory even though it only writes to it.
        std::ranges::fill(buffer, std::byte{});
        for (;;) {
            if (const auto status = operation.check(); status != Status::Success)
                return {status};

            std::size_t count = 0;
            const auto result = rustls_connection_read(connection_.get(),
                reinterpret_cast<std::uint8_t*>(buffer.data()), buffer.size(), &count);
            if (result == RUSTLS_RESULT_OK)
                return {count == 0 ? Status::EndOfStream : Status::Success, count};
            if (result == RUSTLS_RESULT_UNEXPECTED_EOF)
                return {Status::Truncated};
            if (result != RUSTLS_RESULT_PLAINTEXT_EMPTY)
                return {Status::TransportFailed};
            if (const auto status = flush(operation); status != Status::Success)
                return {status};
            if (const auto status = receive(operation, false); status != Status::Success)
                return {status};
        }
    }

    IoResult write(std::span<const std::byte> buffer, const Operation& operation)
    {
        if (const auto status = operation.check(); status != Status::Success)
            return {status};
        std::size_t count = 0;
        const auto result = rustls_connection_write(connection_.get(),
            reinterpret_cast<const std::uint8_t*>(buffer.data()), buffer.size(), &count);
        if (result != RUSTLS_RESULT_OK || count == 0)
            return {Status::TransportFailed};

        const auto status = flush(operation);
        return {status, status == Status::Success ? count : 0};
    }

    Status close(const Operation& operation)
    {
        if (const auto status = operation.check(); status != Status::Success)
            return status;
        rustls_connection_send_close_notify(connection_.get());
        return flush(operation);
    }

private:
    Status flush(const Operation& operation)
    {
        while (rustls_connection_wants_write(connection_.get())) {
            if (const auto status = operation.check(); status != Status::Success)
                return status;

            TransportCall call{*transport_, operation};
            std::size_t count = 0;
            const auto result = rustls_connection_write_tls(connection_.get(), TransportCall::write, &call, &count);
            if (call.status != Status::Success)
                return call.status;
            if (result != 0 || count == 0)
                return Status::TransportFailed;
        }
        return Status::Success;
    }

    Status receive(const Operation& operation, bool handshake)
    {
        if (const auto status = operation.check(); status != Status::Success)
            return status;

        TransportCall call{*transport_, operation};
        std::size_t count = 0;
        const auto result = rustls_connection_read_tls(connection_.get(), TransportCall::read, &call, &count);
        if (call.status != Status::Success)
            return call.status;
        if (result != 0)
            return Status::TransportFailed;
        if (count == 0)
            return Status::Truncated;

        const auto processed = rustls_connection_process_new_packets(connection_.get());
        if (processed != RUSTLS_RESULT_OK)
            return packetFailure(processed, handshake);
        return Status::Success;
    }

    std::unique_ptr<OwnedDuplex> transport_;
    std::unique_ptr<rustls_connection, decltype(&rustls_connection_free)> connection_;
};

TlsStream::TlsStream(std::unique_ptr<Session> session, NegotiatedPeer peer)
    : session_(std::move(session)), peer_(std::move(peer)) {}

TlsStream::~TlsStream() = default;

OpenResult TlsStream::connect(std::unique_ptr<OwnedDuplex> transport, const Credentials& credentials,
                              std::string_view serverIp, KeyExchange policy, const Operation& operation)
{
    return open(std::move(transport), credentials, serverIp, Role::Client, policy, operation);
}

OpenResult TlsStream::accept(std::unique_ptr<OwnedDuplex> transport, const Credentials& credentials,
                             KeyExchange policy, const Operation& operation)
{
    return open(std::move(transport), credentials, {}, Role::MutualServer, policy, operation);
}

OpenResult TlsStream::acceptServerOnly(std::unique_ptr<OwnedDuplex> transport,
                                       std::string_view certificateChainPem, std::string_view privateKeyPem,
                                       KeyExchange policy, const Operation& operation)
{
    return open(std::move(transport), {{}, certificateChainPem, privateKeyPem}, {}, Role::ServerOnly,
                policy, operation);
}

OpenResult TlsStream::open(std::unique_ptr<OwnedDuplex> transport, const Credentials& credentials,
                           std::string_view serverIp, Role role, KeyExchange policy, const Operation& operation, bool prepareOnly)
{
    if ((!transport && !prepareOnly) || (policy != KeyExchange::Compatible && policy != KeyExchange::RequireX25519MLKEM768))
        return {Status::InvalidArgument, nullptr};
    if (const auto status = operation.check(); status != Status::Success)
        return {status, nullptr};

    RustlsRole rustlsRole = RustlsRole::MutualServer;
    std::string address;
    if (role == Role::Client) {
        rustlsRole = RustlsRole::Client;
        if (serverIp.empty() || serverIp.size() > 253 || serverIp.find('\0') != std::string_view::npos)
            return {Status::InvalidArgument, nullptr};
        address = serverIp;
        in_addr ipv4{};
        in6_addr ipv6{};
        if (inet_pton(AF_INET, address.c_str(), &ipv4) != 1 &&
            inet_pton(AF_INET6, address.c_str(), &ipv6) != 1 && !validDnsIdentity(address))
            return {Status::InvalidArgument, nullptr};
    } else if (role == Role::ServerOnly) {
        rustlsRole = RustlsRole::ServerOnly;
    }

    rustls_connection* rawConnection = nullptr;
    const auto configured = configureRustls(credentials, address.c_str(), rustlsRole, policy, &rawConnection);
    if (configured != Status::Success)
        return {configured, nullptr};

    std::unique_ptr<rustls_connection, decltype(&rustls_connection_free)> connection(
        rawConnection, rustls_connection_free);
    if (prepareOnly)
        return {operation.check(), nullptr};

    rustls_connection_set_buffer_limit(connection.get(), MaxChunkBytes);
    auto session = std::make_unique<Session>(std::move(transport), connection.get());
    connection.release();
    if (const auto status = session->handshake(policy, operation); status != Status::Success)
        return {status, nullptr};
    NegotiatedPeer peer{};
    if (const auto status = session->identify(peer, role != Role::ServerOnly); status != Status::Success)
        return {status, nullptr};
    if (const auto status = operation.check(); status != Status::Success)
        return {status, nullptr};
    return {Status::Success, std::unique_ptr<TlsStream>(new TlsStream(std::move(session), std::move(peer)))};
}

IoResult TlsStream::read(std::span<std::byte> buffer, const Operation& operation)
{
    return transfer(buffer, {}, operation);
}

IoResult TlsStream::write(std::span<const std::byte> buffer, const Operation& operation)
{
    return transfer({}, buffer, operation);
}

IoResult TlsStream::transfer(std::span<std::byte> destination, std::span<const std::byte> source,
                             const Operation& operation)
{
    if (!session_)
        return {Status::Closed};
    const auto length = destination.size() + source.size();
    if (length == 0 || length > MaxChunkBytes)
        return {Status::InvalidArgument};

    const auto result = destination.empty() ? session_->write(source, operation)
                                            : session_->read(destination, operation);
    if (result.status != Status::Success && result.status != Status::EndOfStream)
        session_.reset();
    return result;
}

Status TlsStream::close(const Operation& operation)
{
    if (!session_)
        return Status::Closed;
    auto session = std::move(session_);
    return session->close(operation);
}

}
