// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "SocketTransport.hpp"
#ifdef __APPLE__
#include <fcntl.h>
#endif

#include <pipelang/tls/TlsStream.hpp>
#ifdef PIPELANG_TLS_TEST_BYTE_STREAMS
#include <pipelang/tls/TlsByteStream.hpp>
#endif
#include <openssl/ssl.h>

#include <array>
#include <charconv>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <source_location>
#include <thread>

using namespace std::chrono_literals;
using namespace pipelang::tls;
using pipelang::model::CancellationSource;
using fixture::SocketTransport;

namespace {

constexpr std::size_t MiB = 1024 * 1024;
constexpr auto Hybrid = KeyExchange::RequireX25519MLKEM768;
constexpr auto Compatible = KeyExchange::Compatible;

void require(bool condition, std::string_view message,
             std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::cerr << location.line() << ": " << message << '\n';
        std::abort();
    }
}

void requireStatus(Status actual, Status expected, std::string_view message,
                   std::source_location location = std::source_location::current()) {
    if (actual != expected) {
        std::cerr << location.line() << ": " << message << " returned " << static_cast<int>(actual)
                  << " instead of " << static_cast<int>(expected) << '\n';
        std::abort();
    }
}

Operation deadline(std::chrono::milliseconds duration = 5s) {
    return {std::chrono::steady_clock::now() + duration, {}};
}

std::array<int, 2> makeSockets() {
    std::array<int, 2> sockets{};
#ifdef __APPLE__
    require(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) == 0, "socketpair");
    for (const int socket : sockets)
        require(fcntl(socket, F_SETFD, FD_CLOEXEC) == 0, "socketpair close-on-exec");
#else
    require(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets.data()) == 0, "socketpair");
#endif
    return sockets;
}

std::string file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(input.good(), "fixture file");
    return {std::istreambuf_iterator<char>(input), {}};
}

struct Fixture {
    explicit Fixture(const std::filesystem::path& path)
        : root(path), ca(file(root / "trusted.pem")), rogueCa(file(root / "untrusted.pem")),
          serverCert(file(root / "server.pem")), serverKey(file(root / "server.key")),
          clientCert(file(root / "client.pem")), clientKey(file(root / "client.key")),
          strangerCert(file(root / "stranger.pem")), strangerKey(file(root / "stranger.key")) {}

    Credentials client() const { return {ca, clientCert, clientKey}; }
    Credentials server() const { return {ca, serverCert, serverKey}; }

    const std::filesystem::path root;
    const std::string ca;
    const std::string rogueCa;
    const std::string serverCert;
    const std::string serverKey;
    const std::string clientCert;
    const std::string clientKey;
    const std::string strangerCert;
    const std::string strangerKey;
};

struct Peers {
    OpenResult client;
    OpenResult server;
};

Peers openPeers(const Credentials& clientCredentials, const Credentials& serverCredentials,
                std::string_view address, KeyExchange mode, const Operation& operation) {
    const auto sockets = makeSockets();
    auto accepting = std::async(std::launch::async, [&] {
        return TlsStream::accept(std::make_unique<SocketTransport>(sockets[0]), serverCredentials, mode, operation);
    });
    auto client = TlsStream::connect(std::make_unique<SocketTransport>(sockets[1]), clientCredentials,
                                     address, mode, operation);
    return {std::move(client), accepting.get()};
}

void checkFingerprint(const NegotiatedPeer& peer, const std::filesystem::path& path) {
    require(peer.hasVerifiedPeer, "verified leaf identity is present");
    const auto hex = file(path);
    require(hex.size() == peer.certificateSha256.size() * 2 + 1, "certificate fingerprint size");
    for (std::size_t index = 0; index < peer.certificateSha256.size(); ++index) {
        unsigned int value = 0;
        const auto* start = hex.data() + 2 * index;
        const auto parsed = std::from_chars(start, start + 2, value, 16);
        require(parsed.ptr == start + 2 && parsed.ec == std::errc{} &&
                peer.certificateSha256[index] == static_cast<std::byte>(value), "verified leaf fingerprint");
    }
}

std::byte payload(std::size_t offset) {
    return static_cast<std::byte>((offset * 17 + (offset >> 8)) & 255);
}

enum class Completion { ExactLimit, OverLimit, Cancelled };

#ifdef PIPELANG_TLS_TEST_BYTE_STREAMS
class VerifyingSink final : public pipelang::model::ByteSink {
public:
    explicit VerifyingSink(CancellationSource* cancellation) : cancellation_(cancellation) {}

    pipelang::model::ByteStreamIo writeSome(std::span<const std::uint8_t> bytes,
                                             const pipelang::model::ByteStreamContext&) override {
        const auto count = std::min<std::size_t>(113, bytes.size());
        for (std::size_t index = 0; index < count; ++index)
            require(static_cast<std::byte>(bytes[index]) == payload(written + index), "shared stream binary pattern");
        written += count;
        if (cancellation_ && written >= 256 * 1024)
            cancellation_->cancel();
        return pipelang::model::ByteStreamIo::Success({pipelang::model::ByteStreamStep::Progress, count});
    }

    pipelang::model::ByteStreamStatus close() noexcept override {
        return pipelang::model::ByteStreamStatus::Success();
    }

    std::size_t written = 0;

private:
    CancellationSource* cancellation_;
};

void verifySharedTransfer(std::unique_ptr<TlsStream> stream, std::future<Status>& writer,
                          const Operation& operation, Completion completion, std::size_t limit) {
    using namespace pipelang::model;
    CancellationSource cancellation;
    ByteStreamContext context{operation.deadline, cancellation.token()};
    TlsByteStream source(std::move(stream));
    VerifyingSink sink(completion == Completion::Cancelled ? &cancellation : nullptr);
    const auto transfer = transferBytes(source, sink, {7907, limit}, context);
    require(transfer.bytesWritten == sink.written, "shared stream reports downstream progress");

    if (completion == Completion::Cancelled) {
        require(transfer.status.is_cancelled() && transfer.status.error() == ByteStreamError::Cancelled &&
                sink.written >= 256 * 1024 && sink.written < limit, "shared stream partial cancellation");
        require(source.close().is_success(), "close after shared cancellation");
        requireStatus(writer.get(), Status::TransportFailed, "writer observed shared cancellation release");
    } else {
        require(sink.written == limit, "shared stream exact downstream count");
        requireStatus(writer.get(), Status::Success, "shared stream writer close");
        if (completion == Completion::OverLimit) {
            require(transfer.status.is_failure() && transfer.status.error() == ByteStreamError::InputLimit,
                    "shared stream over-limit refusal");
        } else {
            require(transfer.status.is_success(), "shared stream exact limit with authenticated EOF");
        }
        require(source.close().is_success(), "shared source cleanup");
    }
}
#endif

void verifyStream(const Fixture& fixture, KeyExchange mode, Completion completion) {
    require(SocketTransport::active == 0, "clean stream setup");
    const auto operation = deadline(15s);
    auto peers = openPeers(fixture.client(), fixture.server(), "127.0.0.1", mode, operation);
    requireStatus(peers.client.status, Status::Success, "client handshake");
    requireStatus(peers.server.status, Status::Success, "server handshake");
    const auto& clientPeer = peers.client.stream->peer();
    const auto& serverPeer = peers.server.stream->peer();
    checkFingerprint(clientPeer, fixture.root / "server.sha256");
    checkFingerprint(serverPeer, fixture.root / "client.sha256");
    require(clientPeer.protocol == serverPeer.protocol && clientPeer.group == serverPeer.group, "negotiated agreement");
    if (mode == Hybrid)
        require(clientPeer.protocol == "TLSv1.3" && clientPeer.group == "X25519MLKEM768", "required hybrid negotiation");

    constexpr std::size_t limit = 10 * MiB;
    const std::size_t offered = completion == Completion::OverLimit ? limit + 1 : limit;
    auto writer = std::async(std::launch::async, [stream = std::move(peers.server.stream), operation, offered]() mutable {
#ifdef PIPELANG_TLS_TEST_BYTE_STREAMS
        TlsByteStream sink(std::move(stream));
        const pipelang::model::ByteStreamContext context{operation.deadline, operation.cancellation};
#endif
        std::array<std::uint8_t, TlsStream::MaxChunkBytes> chunk;
        std::size_t total = 0;
        while (total < offered) {
            const auto length = std::min(chunk.size(), offered - total);
            for (std::size_t index = 0; index < length; ++index)
                chunk[index] = std::to_integer<std::uint8_t>(payload(total + index));
#ifdef PIPELANG_TLS_TEST_BYTE_STREAMS
            const auto bytes = std::span<const std::uint8_t>(chunk).first(length);
            const auto output = sink.writeSome(bytes, context);
            if (!output.is_success()) {
                if (output.is_cancelled())
                    return Status::Cancelled;
                if (output.error() == pipelang::model::ByteStreamError::TimedOut)
                    return Status::TimedOut;
                return Status::TransportFailed;
            }
            const IoResult result{Status::Success, output.value().bytes};
#else
            const auto result = stream->write(std::as_bytes(std::span(chunk).first(length)), operation);
#endif
            if (result.status != Status::Success)
                return result.status;
            require(result.bytes <= length && result.bytes > 0, "partial write range");
            total += result.bytes;
        }
#ifdef PIPELANG_TLS_TEST_BYTE_STREAMS
        return sink.finish(context);
#else
        return stream->close(operation);
#endif
    });

#ifdef PIPELANG_TLS_TEST_BYTE_STREAMS
    verifySharedTransfer(std::move(peers.client.stream), writer, operation, completion, limit);
#else
    CancellationSource cancellation;
    const Operation reading{operation.deadline, cancellation.token()};
    std::array<std::byte, 7907> chunk;
    std::size_t total = 0;
    while (total < limit) {
        const auto result = peers.client.stream->read(std::span(chunk).first(std::min(chunk.size(), limit - total)), reading);
        requireStatus(result.status, Status::Success, "binary read");
        require(result.bytes <= chunk.size() && result.bytes > 0, "partial read range");
        for (std::size_t index = 0; index < result.bytes; ++index)
            require(chunk[index] == payload(total + index), "binary pattern");
        total += result.bytes;
        if (completion == Completion::Cancelled && total >= 256 * 1024) {
            cancellation.cancel();
            break;
        }
    }

    const auto terminal = peers.client.stream->read(std::span(chunk).first(1), reading);
    if (completion == Completion::Cancelled) {
        require(total < limit, "cancelled after partial consumption");
        requireStatus(terminal.status, Status::Cancelled, "cancelled downstream read");
        requireStatus(writer.get(), Status::TransportFailed, "writer observed cleanup");
    } else {
        require(total == limit, "exact downstream count");
        requireStatus(writer.get(), Status::Success, "writer closes with close_notify");
        if (completion == Completion::OverLimit) {
            requireStatus(terminal.status, Status::Success, "one-byte over-limit probe");
            require(terminal.bytes == 1 && chunk[0] == payload(limit), "excess byte rejected by sink");
        } else {
            requireStatus(terminal.status, Status::EndOfStream, "authenticated clean EOF");
        }
    }
    peers.client.stream.reset();
#endif
    require(SocketTransport::active == 0, "stream cleanup");
}

void verifyNumericDnsLabel(const Fixture& fixture) {
    const auto sockets = makeSockets();
    SocketTransport idlePeer(sockets[0]);
    const auto invalidName = TlsStream::connect(std::make_unique<SocketTransport>(sockets[1]),
                                                fixture.client(), "a.123", Compatible, deadline(1s));
    requireStatus(invalidName.status, Status::InvalidArgument, "numeric final DNS label");
    require(!invalidName.stream, "invalid DNS identity withheld");
}

void verifyIdentityFailures(const Fixture& fixture) {
    auto wrongIp = openPeers(fixture.client(), fixture.server(), "127.0.0.2", Compatible, deadline());
    requireStatus(wrongIp.client.status, Status::PeerVerificationFailed, "wrong IP");
    require(!wrongIp.client.stream, "wrong-IP peer identity withheld");

    auto untrustedServer = fixture.client();
    untrustedServer.trustRootsPem = fixture.rogueCa;
    const auto untrusted = openPeers(untrustedServer, fixture.server(), "127.0.0.1", Compatible, deadline());
    requireStatus(untrusted.client.status, Status::PeerVerificationFailed, "untrusted server");

    auto missingClient = openPeers({fixture.ca, {}, {}}, fixture.server(), "127.0.0.1", Compatible, deadline());
    requireStatus(missingClient.server.status, Status::PeerVerificationFailed, "missing client certificate");
    require(!missingClient.server.stream, "missing client identity withheld");
    missingClient.client.stream.reset();

    auto untrustedClient = openPeers({fixture.ca, fixture.strangerCert, fixture.strangerKey},
                                           fixture.server(), "127.0.0.1", Compatible, deadline());
    requireStatus(untrustedClient.server.status, Status::PeerVerificationFailed, "untrusted client certificate");
    require(!untrustedClient.server.stream, "untrusted client identity withheld");
    untrustedClient.client.stream.reset();

    const auto oversized = std::string(TlsStream::MaxCredentialBytes + 1, 'a');
    const auto sockets = makeSockets();
    SocketTransport idle(sockets[0]);
    const auto invalid = TlsStream::accept(std::make_unique<SocketTransport>(sockets[1]),
                                           {oversized, fixture.serverCert, fixture.serverKey}, Compatible, deadline());
    requireStatus(invalid.status, Status::InvalidCredentials, "credential bound");
    require(SocketTransport::active == 1, "credential failure releases transport");
}

void verifyStall(const Fixture& fixture, bool cancel) {
    const auto sockets = makeSockets();
    SocketTransport stalledPeer(sockets[0]);
    CancellationSource cancellation;
    const auto now = std::chrono::steady_clock::now();
    const Operation operation{now + (cancel ? 3s : 100ms), cancellation.token()};
    auto call = std::async(std::launch::async, [&] {
        return TlsStream::connect(std::make_unique<SocketTransport>(sockets[1]),
                                  fixture.client(), "127.0.0.1", Compatible, operation);
    });
    std::array<std::byte, 1024> chunk;
    requireStatus(stalledPeer.read(chunk, deadline(1s)).status, Status::Success, "observed in-flight client handshake");
    if (cancel)
        cancellation.cancel();
    require(call.wait_for(1s) == std::future_status::ready, "stalled handshake finishes promptly");
    requireStatus(call.get().status, cancel ? Status::Cancelled : Status::TimedOut, "stalled handshake");
    IoResult result;
    do {
        result = stalledPeer.read(chunk, deadline(1s));
    } while (result.status == Status::Success);
    requireStatus(result.status, Status::EndOfStream, "stalled peer observed transport closure");
    require(SocketTransport::active == 1, "stalled handshake releases owned transport");
}

void verifyInFlightReadCancellation(const Fixture& fixture) {
    const auto operation = deadline();
    auto peers = openPeers(fixture.client(), fixture.server(), "127.0.0.1", Compatible, operation);
    requireStatus(peers.client.status, Status::Success, "cancel read setup client");
    requireStatus(peers.server.status, Status::Success, "cancel read setup server");

    CancellationSource cancellation;
    std::promise<void> enteringRead;
    auto started = enteringRead.get_future();
    auto reading = std::async(std::launch::async, [&] {
        const Operation readOperation{operation.deadline, cancellation.token()};
        std::array<std::byte, 1> chunk;
        enteringRead.set_value();
        return peers.client.stream->read(chunk, readOperation);
    });
    require(started.wait_for(1s) == std::future_status::ready, "read starts");
    require(reading.wait_for(25ms) == std::future_status::timeout, "read is waiting for peer I/O");
    cancellation.cancel();
    require(reading.wait_for(1s) == std::future_status::ready, "in-flight read releases promptly");
    requireStatus(reading.get().status, Status::Cancelled, "in-flight data read cancellation");
    std::array<std::byte, 1> chunk;
    requireStatus(peers.server.stream->read(chunk, operation).status, Status::Truncated,
                  "peer observed cancellation release");
    require(SocketTransport::active == 0, "data cancellation releases both transports");
}

void verifyAbruptEof(const Fixture& fixture) {
    const auto operation = deadline();
    auto peers = openPeers(fixture.client(), fixture.server(), "127.0.0.1", Compatible, operation);
    requireStatus(peers.client.status, Status::Success, "truncation setup client");
    requireStatus(peers.server.status, Status::Success, "truncation setup server");
    peers.server.stream.reset();
    std::array<std::byte, 1> chunk;
    requireStatus(peers.client.stream->read(chunk, operation).status, Status::Truncated, "unauthenticated EOF");
    requireStatus(peers.client.stream->read(chunk, operation).status, Status::Closed, "truncation is terminal");
    require(SocketTransport::active == 0, "truncation releases transport");
}

class ClassicalPeer {
public:
    ClassicalPeer(const Fixture& fixture, int socket, int protocol, bool server)
        : socket_(socket), context_(SSL_CTX_new(server ? TLS_server_method() : TLS_client_method()), SSL_CTX_free),
          connection_(nullptr, SSL_free) {
        const timeval timeout{3, 0};
        require(setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
                setsockopt(socket_, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == 0, "raw peer timeout");
        require(context_ && SSL_CTX_set_min_proto_version(context_.get(), protocol) == 1 &&
                SSL_CTX_set_max_proto_version(context_.get(), protocol) == 1 &&
                SSL_CTX_set1_groups_list(context_.get(), "X25519:P-256") == 1, "raw classical TLS configuration");

        SSL_CTX_set_verify(context_.get(), SSL_VERIFY_PEER | (server ? SSL_VERIFY_FAIL_IF_NO_PEER_CERT : 0), nullptr);
        const auto certificate = fixture.root / (server ? "server.pem" : "client.pem");
        const auto key = fixture.root / (server ? "server.key" : "client.key");
        require(SSL_CTX_load_verify_locations(context_.get(), (fixture.root / "trusted.pem").c_str(), nullptr) == 1 &&
                SSL_CTX_use_certificate_file(context_.get(), certificate.c_str(), SSL_FILETYPE_PEM) == 1 &&
                SSL_CTX_use_PrivateKey_file(context_.get(), key.c_str(), SSL_FILETYPE_PEM) == 1,
                "raw peer mTLS credentials");
        connection_.reset(SSL_new(context_.get()));
        std::unique_ptr<BIO, decltype(&BIO_free)> transport(BIO_new_fd(socket_, BIO_NOCLOSE), BIO_free);
        require(connection_ && transport, "raw peer transport");
        auto* owned = transport.release();
        SSL_set_bio(connection_.get(), owned, owned);
        if (!server)
            require(X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(connection_.get()), "127.0.0.1") == 1, "raw client IP");
    }

    ~ClassicalPeer() { ::close(socket_); }

    bool accept() { return SSL_accept(connection_.get()) == 1; }
    bool connect() { return SSL_connect(connection_.get()) == 1; }
    std::string_view protocol() { return SSL_get_version(connection_.get()); }
    std::string_view group() {
        const auto identity = SSL_get_negotiated_group(connection_.get());
        const auto* name = OBJ_nid2sn(identity);
        require(identity != NID_undef && name, "classical group object name");
        return name;
    }

private:
    int socket_;
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context_;
    std::unique_ptr<SSL, decltype(&SSL_free)> connection_;
};

void verifyRawClient(const Fixture& fixture, int protocol, KeyExchange mode, Status expected,
                     bool serverOnly = false) {
    const auto sockets = makeSockets();
    const auto operation = deadline();
    auto accepting = std::async(std::launch::async, [&] {
        auto transport = std::make_unique<SocketTransport>(sockets[0]);
        if (serverOnly) {
            return TlsStream::acceptServerOnly(std::move(transport), fixture.serverCert, fixture.serverKey,
                                                mode, operation);
        }
        return TlsStream::accept(std::move(transport), fixture.server(), mode, operation);
    });
    ClassicalPeer client(fixture, sockets[1], protocol, false);
    const bool connected = client.connect();
    auto server = accepting.get();
    requireStatus(server.status, expected, "classical reference client");
    require(connected == (expected == Status::Success), "classical client expected handshake result");
    if (server.stream) {
        require(server.stream->peer().hasVerifiedPeer == !serverOnly, "server client identity policy");
        require(client.protocol() == server.stream->peer().protocol, "classical protocol witness");
        require(client.group() == server.stream->peer().group, "stable classical group object name");
    }
}

void verifyRawServer(const Fixture& fixture, int protocol, Status expected) {
    const auto sockets = makeSockets();
    auto accepting = std::async(std::launch::async, [&] {
        ClassicalPeer server(fixture, sockets[0], protocol, true);
        return server.accept();
    });
    auto client = TlsStream::connect(std::make_unique<SocketTransport>(sockets[1]), fixture.client(),
                                     "127.0.0.1", Hybrid, deadline());
    requireStatus(client.status, expected, "classical reference server");
    require(!client.stream && !accepting.get(), "hybrid client rejects classical server");
}

}

int main(int argc, char** argv) {
    require(argc == 3, "credential directory and exact provider version required");
    std::signal(SIGPIPE, SIG_IGN);
    const auto runtimeVersion = std::string_view(OpenSSL_version(OPENSSL_VERSION));
    const auto expectedVersion = std::string("OpenSSL ") + argv[2] + " ";
    require(runtimeVersion.starts_with(expectedVersion), "exact linked OpenSSL version");
    const Fixture fixture(argv[1]);
    verifyNumericDnsLabel(fixture);
    verifyIdentityFailures(fixture);
    verifyStall(fixture, false);
    verifyStall(fixture, true);
    verifyAbruptEof(fixture);
    verifyInFlightReadCancellation(fixture);
    verifyRawClient(fixture, TLS1_2_VERSION, Compatible, Status::Success);
    verifyRawClient(fixture, TLS1_3_VERSION, Compatible, Status::Success);
    verifyRawClient(fixture, TLS1_2_VERSION, Compatible, Status::Success, true);
    verifyStream(fixture, Compatible, Completion::ExactLimit);
    if (std::string_view(argv[2]) == "3.0.2") {
        {
            const auto sockets = makeSockets();
            SocketTransport idle(sockets[0]);
            auto result = TlsStream::connect(std::make_unique<SocketTransport>(sockets[1]), fixture.client(),
                                             "127.0.0.1", Hybrid, deadline());
            requireStatus(result.status, Status::ProviderUnsupported, "hybrid capability missing");
            std::array<std::byte, 1> buffer;
            requireStatus(idle.read(buffer, deadline()).status, Status::EndOfStream, "no hybrid wire traffic");
        }
        verifyStream(fixture, Compatible, Completion::OverLimit);
        verifyStream(fixture, Compatible, Completion::Cancelled);
        verifyStream(fixture, Compatible, Completion::ExactLimit);
    } else {
        verifyRawClient(fixture, TLS1_3_VERSION, Hybrid, Status::NoSharedGroup);
        verifyRawClient(fixture, TLS1_2_VERSION, Hybrid, Status::ProtocolMismatch);
        verifyRawClient(fixture, TLS1_3_VERSION, Hybrid, Status::NoSharedGroup, true);
        verifyRawClient(fixture, TLS1_2_VERSION, Hybrid, Status::ProtocolMismatch, true);
        verifyRawServer(fixture, TLS1_3_VERSION, Status::HandshakeFailed);
        verifyRawServer(fixture, TLS1_2_VERSION, Status::ProtocolMismatch);
        verifyStream(fixture, Hybrid, Completion::ExactLimit);
        verifyStream(fixture, Hybrid, Completion::OverLimit);
        verifyStream(fixture, Hybrid, Completion::Cancelled);
        verifyStream(fixture, Hybrid, Completion::ExactLimit);
        std::cout << "TLSv1.3 X25519MLKEM768 verified mTLS and classical downgrade refusal passed\n";
    }
    require(SocketTransport::active == 0, "all transport ownership released");
#ifdef PIPELANG_TLS_TEST_BYTE_STREAMS
    std::cout << "PipeLang::ByteStreams exact-limit, over-limit and cancellation contracts passed\n";
#endif
    std::cout << runtimeVersion << " installed TLS boundary passed\n";
}
