// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/tls/TlsStream.hpp>

#include "Credentials.hpp"
#include "../../native-binding/DnsIdentity.hpp"

#include <openssl/err.h>
#include <openssl/sslerr.h>
#include <openssl/x509v3.h>

#include <utility>

namespace pipelang::tls {
namespace {

constexpr std::string_view HybridGroup = "X25519MLKEM768";

struct ErrorQueueScope {
    ErrorQueueScope() { ERR_clear_error(); }
    ~ErrorQueueScope() { ERR_clear_error(); }
};

Status handshakeFailure(const SSL& connection, unsigned long error) {
    if (SSL_get_verify_result(&connection) != X509_V_OK)
        return Status::PeerVerificationFailed;
    if (ERR_GET_LIB(error) != ERR_LIB_SSL)
        return Status::HandshakeFailed;

    switch (ERR_GET_REASON(error)) {
    case SSL_R_NO_SHARED_GROUPS:
    case SSL_R_NO_SUITABLE_KEY_SHARE:
        return Status::NoSharedGroup;
    case SSL_R_UNSUPPORTED_PROTOCOL:
    case SSL_R_TLSV1_ALERT_PROTOCOL_VERSION:
        return Status::ProtocolMismatch;
    case SSL_R_PEER_DID_NOT_RETURN_A_CERTIFICATE:
    case SSL_R_TLSV13_ALERT_CERTIFICATE_REQUIRED:
    case SSL_R_SSLV3_ALERT_BAD_CERTIFICATE:
    case SSL_R_TLSV1_ALERT_UNKNOWN_CA:
        return Status::PeerVerificationFailed;
    default:
        return Status::HandshakeFailed;
    }
}

std::string negotiatedGroup(SSL& connection) {
    const auto identity = SSL_get_negotiated_group(&connection);
    if (identity != NID_undef) {
        if (const char* name = OBJ_nid2sn(identity))
            return name;
    }
#if OPENSSL_VERSION_NUMBER >= 0x30200000L
    if (const char* name = SSL_get0_group_name(&connection))
        return name;
#endif
    return {};
}

}

class TlsStream::Session {
public:
    explicit Session(std::unique_ptr<OwnedDuplex> stream) : transport(std::move(stream)) {}

    bool bind(SSL_CTX& context) {
        connection.reset(SSL_new(&context));
        const auto* method = transportMethod();
        if (!connection || !method)
            return false;

        auto* bio = BIO_new(method);
        if (!bio)
            return false;
        BIO_set_data(bio, this);
        BIO_set_init(bio, 1);
        SSL_set_bio(connection.get(), bio, bio);
        return true;
    }

    void begin(const Operation& request) {
        operation_ = &request;
        transportStatus_ = Status::Success;
        ERR_clear_error();
    }

    Status end(int providerResult, bool handshake = false) {
        const int errorKind = providerResult > 0 ? SSL_ERROR_NONE
                                                 : SSL_get_error(connection.get(), providerResult);
        const auto providerError = ERR_peek_last_error();
        ERR_clear_error();
        operation_ = nullptr;

        if (transportStatus_ == Status::EndOfStream)
            return Status::Truncated;
        if (transportStatus_ != Status::Success)
            return transportStatus_;
        if (errorKind == SSL_ERROR_NONE)
            return Status::Success;
        if (errorKind == SSL_ERROR_ZERO_RETURN)
            return handshake ? Status::HandshakeFailed : Status::EndOfStream;
        if (ERR_GET_LIB(providerError) == ERR_LIB_SSL &&
            ERR_GET_REASON(providerError) == SSL_R_UNEXPECTED_EOF_WHILE_READING) {
            return Status::Truncated;
        }
        if (handshake || SSL_get_verify_result(connection.get()) != X509_V_OK)
            return handshakeFailure(*connection, providerError);
        const auto failure = handshakeFailure(*connection, providerError);
        return failure == Status::PeerVerificationFailed ? failure : Status::TransportFailed;
    }

    std::unique_ptr<OwnedDuplex> transport;
    std::unique_ptr<SSL, decltype(&SSL_free)> connection{nullptr, SSL_free};

private:
    static const BIO_METHOD* transportMethod() {
        static const auto method = [] {
            const int index = BIO_get_new_index();
            std::unique_ptr<BIO_METHOD, decltype(&BIO_meth_free)> result(
                index < 0 ? nullptr : BIO_meth_new(BIO_TYPE_SOURCE_SINK | index, "PipeLang TLS stream"),
                BIO_meth_free);
            if (result &&
                (BIO_meth_set_read_ex(result.get(), readTransport) != 1 ||
                 BIO_meth_set_write_ex(result.get(), writeTransport) != 1 ||
                 BIO_meth_set_ctrl(result.get(), control) != 1)) {
                result.reset();
            }
            return result;
        }();
        return method.get();
    }

    static long control(BIO* bio, int command, long, void*) {
        if (command == BIO_CTRL_FLUSH)
            return 1;
        if (command == BIO_CTRL_EOF)
            return owner(bio).transportStatus_ == Status::EndOfStream;
        return 0;
    }

    static Session& owner(BIO* bio) {
        return *static_cast<Session*>(BIO_get_data(bio));
    }

    static int readTransport(BIO* bio, char* bytes, std::size_t length, std::size_t* transferred) {
        auto& session = owner(bio);
        *transferred = 0;
        if (!session.canTransfer())
            return 0;
        const auto buffer = std::as_writable_bytes(std::span(bytes, length));
        return session.complete(session.transport->read(buffer, *session.operation_), length, transferred);
    }

    static int writeTransport(BIO* bio, const char* bytes, std::size_t length, std::size_t* transferred) {
        auto& session = owner(bio);
        *transferred = 0;
        if (!session.canTransfer())
            return 0;
        const auto buffer = std::as_bytes(std::span(bytes, length));
        auto result = session.transport->write(buffer, *session.operation_);
        if (result.status == Status::EndOfStream)
            result.status = Status::TransportFailed;
        return session.complete(result, length, transferred);
    }

    bool canTransfer() {
        if (transportStatus_ == Status::Success)
            transportStatus_ = operation_ ? operation_->check() : Status::TransportFailed;
        return transportStatus_ == Status::Success;
    }

    int complete(IoResult result, std::size_t length, std::size_t* transferred) {
        if (result.status == Status::Success && result.bytes != 0 && result.bytes <= length) {
            *transferred = result.bytes;
            return 1;
        }
        switch (result.status) {
        case Status::Cancelled:
        case Status::TimedOut:
        case Status::EndOfStream:
            transportStatus_ = result.bytes == 0 ? result.status : Status::TransportFailed;
            break;
        default:
            transportStatus_ = Status::TransportFailed;
            break;
        }
        return 0;
    }

    const Operation* operation_ = nullptr;
    Status transportStatus_ = Status::Success;
};

TlsStream::TlsStream(std::unique_ptr<Session> session, NegotiatedPeer peer)
    : session_(std::move(session)), peer_(std::move(peer)) {}

TlsStream::~TlsStream() = default;

OpenResult TlsStream::connect(std::unique_ptr<OwnedDuplex> transport, const Credentials& credentials,
                              std::string_view serverIp, KeyExchange mode, const Operation& operation) {
    return open(std::move(transport), credentials, serverIp, Role::Client, mode, operation);
}

OpenResult TlsStream::accept(std::unique_ptr<OwnedDuplex> transport, const Credentials& credentials,
                             KeyExchange mode, const Operation& operation) {
    return open(std::move(transport), credentials, {}, Role::MutualServer, mode, operation);
}

OpenResult TlsStream::acceptServerOnly(std::unique_ptr<OwnedDuplex> transport, std::string_view certificateChainPem,
                                       std::string_view privateKeyPem, KeyExchange mode, const Operation& operation) {
    return open(std::move(transport), {{}, certificateChainPem, privateKeyPem}, {}, Role::ServerOnly, mode, operation);
}

OpenResult TlsStream::open(std::unique_ptr<OwnedDuplex> transport, const Credentials& credentials,
                           std::string_view serverIp, Role role, KeyExchange mode,
                           const Operation& operation, bool prepareOnly) {
    const bool server = role != Role::Client;
    const bool verifyPeer = role != Role::ServerOnly;
    if ((!transport && !prepareOnly) || (mode != KeyExchange::Compatible && mode != KeyExchange::RequireX25519MLKEM768))
        return {Status::InvalidArgument, nullptr};
    if (!server && (serverIp.empty() || serverIp.size() > 253 ||
                    serverIp.find('\0') != std::string_view::npos)) {
        return {Status::InvalidArgument, nullptr};
    }
    if (const auto status = operation.check(); status != Status::Success)
        return {status, nullptr};

    const ErrorQueueScope errorScope;
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context(
        SSL_CTX_new(server ? TLS_server_method() : TLS_client_method()), SSL_CTX_free);
    const bool hybrid = mode == KeyExchange::RequireX25519MLKEM768;
    if (!context || SSL_CTX_set_min_proto_version(context.get(), hybrid ? TLS1_3_VERSION : TLS1_2_VERSION) != 1)
        return {Status::HandshakeFailed, nullptr};
    if (hybrid && (SSL_CTX_set_max_proto_version(context.get(), TLS1_3_VERSION) != 1 ||
                   SSL_CTX_set1_groups_list(context.get(), HybridGroup.data()) != 1)) {
        return {Status::ProviderUnsupported, nullptr};
    }
    SSL_CTX_set_options(context.get(), SSL_OP_NO_TICKET | SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_clear_options(context.get(), SSL_OP_IGNORE_UNEXPECTED_EOF | SSL_OP_ALLOW_NO_DHE_KEX);
    SSL_CTX_set_session_cache_mode(context.get(), SSL_SESS_CACHE_OFF);
    if (SSL_CTX_set_num_tickets(context.get(), 0) != 1)
        return {Status::HandshakeFailed, nullptr};
    SSL_CTX_set_max_cert_list(context.get(), MaxCredentialBytes);
    SSL_CTX_set_mode(context.get(), SSL_MODE_ENABLE_PARTIAL_WRITE);
    int verification = SSL_VERIFY_NONE;
    if (verifyPeer)
        verification = SSL_VERIFY_PEER | (server ? SSL_VERIFY_FAIL_IF_NO_PEER_CERT : 0);
    SSL_CTX_set_verify(context.get(), verification, nullptr);
    if (!loadCredentials(*context, credentials, server, verifyPeer))
        return {Status::InvalidCredentials, nullptr};

    if (prepareOnly)
        return {operation.check(), nullptr};

    auto session = std::make_unique<Session>(std::move(transport));
    if (!session->bind(*context))
        return {Status::HandshakeFailed, nullptr};
    if (!server) {
        auto* parameters = SSL_get0_param(session->connection.get());
        const std::string identity(serverIp);
        if (validDnsIdentity(identity)) {
            X509_VERIFY_PARAM_set_hostflags(parameters, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS |
                                                        X509_CHECK_FLAG_NEVER_CHECK_SUBJECT);
            if (SSL_set_tlsext_host_name(session->connection.get(), identity.c_str()) != 1 ||
                SSL_set1_host(session->connection.get(), identity.c_str()) != 1) {
                return {Status::InvalidArgument, nullptr};
            }
        } else if (X509_VERIFY_PARAM_set1_ip_asc(parameters, identity.c_str()) != 1) {
            return {Status::InvalidArgument, nullptr};
        }
        SSL_set_connect_state(session->connection.get());
    } else {
        SSL_set_accept_state(session->connection.get());
    }
    session->begin(operation);
    const int result = SSL_do_handshake(session->connection.get());
    if (const auto status = session->end(result, true); status != Status::Success)
        return {status, nullptr};
    if (const auto status = operation.check(); status != Status::Success)
        return {status, nullptr};

    NegotiatedPeer peer{};
    peer.protocol = SSL_get_version(session->connection.get());
    peer.group = negotiatedGroup(*session->connection);
    if (hybrid && SSL_version(session->connection.get()) != TLS1_3_VERSION)
        return {Status::ProtocolMismatch, nullptr};
    if (hybrid && peer.group != HybridGroup)
        return {Status::NoSharedGroup, nullptr};

    if (verifyPeer) {
        auto* certificate = SSL_get0_peer_certificate(session->connection.get());
        unsigned int length = 0;
        if (SSL_get_verify_result(session->connection.get()) != X509_V_OK || !certificate ||
            X509_digest(certificate, EVP_sha256(), reinterpret_cast<unsigned char*>(peer.certificateSha256.data()),
                        &length) != 1 || length != peer.certificateSha256.size()) {
            return {Status::PeerVerificationFailed, nullptr};
        }
        peer.hasVerifiedPeer = true;
    }
    return {Status::Success, std::unique_ptr<TlsStream>(new TlsStream(std::move(session), std::move(peer)))};
}

IoResult TlsStream::read(std::span<std::byte> buffer, const Operation& operation) {
    return transfer(buffer, {}, operation);
}

IoResult TlsStream::write(std::span<const std::byte> buffer, const Operation& operation) {
    return transfer({}, buffer, operation);
}

IoResult TlsStream::transfer(std::span<std::byte> destination, std::span<const std::byte> source,
                             const Operation& operation) {
    if (!session_)
        return {Status::Closed};
    const bool reading = !destination.empty();
    const std::size_t length = reading ? destination.size() : source.size();
    if (length == 0 || length > MaxChunkBytes)
        return {Status::InvalidArgument};
    if (const auto status = operation.check(); status != Status::Success) {
        session_.reset();
        return {status};
    }

    std::size_t bytes = 0;
    session_->begin(operation);
    const int result = reading ? SSL_read_ex(session_->connection.get(), destination.data(), length, &bytes)
                               : SSL_write_ex(session_->connection.get(), source.data(), length, &bytes);
    const auto status = session_->end(result);
    if (status != Status::Success && status != Status::EndOfStream)
        session_.reset();
    return {status, status == Status::Success ? bytes : 0};
}

Status TlsStream::close(const Operation& operation) {
    if (!session_)
        return Status::Closed;
    auto status = operation.check();
    if (status == Status::Success) {
        session_->begin(operation);
        const int result = SSL_shutdown(session_->connection.get());
        // Zero reports that close_notify was sent. Ownership ends without
        // waiting for the other peer to send its close_notify.
        status = session_->end(result == 0 ? 1 : result);
    }
    session_.reset();
    return status;
}

}
