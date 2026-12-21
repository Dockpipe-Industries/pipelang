// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ConnectedTcpTransport.hpp"
#include <DigestSink.hpp>

#include <pipelang/native/dependency_resource_v1.h>
#include <pipelang/native/tcp_handoff_v1.h>
#include <pipelang/tls/TlsByteStream.hpp>

#include <algorithm>
#include <charconv>
#include <cstring>
#include <utility>

namespace {

using namespace pipelang::tls;

char sessionType;

struct Session {
    std::unique_ptr<TlsByteStream> stream;
    std::chrono::steady_clock::time_point deadline;

    std::chrono::steady_clock::time_point hardDeadline;

    Operation operation(const pipelang_dependency_request_v1& request) const
    {
        return {deadline, {}, request.cancellation_context, request.cancelled};
    }
};

void fail(pipelang_dependency_reply_v1& reply, Status status)
{
    reply.outcome = status == Status::Cancelled ? PIPELANG_DEPENDENCY_CANCELLED_V1 : PIPELANG_DEPENDENCY_FAILURE_V1;
    reply.scalar = 100 + static_cast<std::int64_t>(status);
}

bool sizeFromHeader(std::string_view& header,
    std::size_t& size,
    std::size_t maximum = TlsStream::MaxCredentialBytes)
{
    const auto newline = header.find('\n');
    if (newline == std::string_view::npos || newline == 0 || newline > 8)
        return false;
    const char* end = header.data() + newline;
    const auto number = std::from_chars(header.data(), end, size);
    if (number.ec != std::errc{} || number.ptr != end || size > maximum)
        return false;
    header.remove_prefix(newline + 1);
    return true;
}

std::string packPeer(const NegotiatedPeer& peer, std::int64_t milliseconds)
{
    constexpr std::string_view digits = "0123456789abcdef";
    auto fields = std::to_string(milliseconds) + "\n" + peer.protocol + "\n" + peer.group + "\n";
    if (!peer.hasVerifiedPeer)
        return fields;
    for (const auto byte : peer.certificateSha256) {
        const auto value = std::to_integer<unsigned int>(byte);
        fields.push_back(digits[value >> 4]);
        fields.push_back(digits[value & 15]);
    }
    return fields;
}

void open(const pipelang_dependency_request_v1& request, pipelang_dependency_reply_v1& reply,
          bool server, bool& ticketConsumed, bool prepareOnly = false)
{
    if (request.size < 2) {
        fail(reply, Status::InvalidArgument);
        return;
    }
    std::string_view input(reinterpret_cast<const char*>(request.bytes), request.size);
    std::size_t handshakeMs = 0;
    std::size_t requestMs = 0;
    if (server && !prepareOnly && input.front() == 'P') {
        input.remove_prefix(1);
        constexpr std::size_t maximumPhaseMs = 86'400'000;
        if (!sizeFromHeader(input, handshakeMs, maximumPhaseMs) ||
            !sizeFromHeader(input, requestMs, maximumPhaseMs) ||
            handshakeMs == 0 || requestMs == 0 || input.empty()) {
            fail(reply, Status::InvalidArgument);
            return;
        }
    }

    // The optional S prefix is valid only for a server-only accept.
    const bool serverOnly = server && input.front() == 'S';
    if (serverOnly)
        input.remove_prefix(1);
    if (input.size() < 2) {
        fail(reply, Status::InvalidArgument);
        return;
    }
    const bool hybrid = input.front() == 'H';
    if ((!hybrid && input.front() != 'C') || input[1] != '\n') {
        fail(reply, Status::InvalidArgument);
        return;
    }
    input.remove_prefix(2);

    std::size_t ip = 0;
    std::size_t trust = 0;
    std::size_t chain = 0;
    std::size_t key = 0;
    if (!sizeFromHeader(input, ip) || !sizeFromHeader(input, trust) ||
        !sizeFromHeader(input, chain) || !sizeFromHeader(input, key) ||
        ip > 253 || (server ? ip != 0 : ip == 0) || (serverOnly && trust != 0) ||
        ip + trust + chain + key != input.size()) {
        fail(reply, Status::InvalidArgument);
        return;
    }
    const auto address = input.substr(0, ip);
    const Credentials credentials{
        input.substr(ip, trust), input.substr(ip + trust, chain), input.substr(ip + trust + chain, key),
    };

    const auto policy = hybrid ? KeyExchange::RequireX25519MLKEM768 : KeyExchange::Compatible;
    if (prepareOnly) {
        const Operation validation{std::chrono::steady_clock::time_point::max(), {},
            request.cancellation_context, request.cancelled};
        const auto status = TlsStream::prepareServer(credentials, policy, serverOnly, validation);
        if (status == Status::Success)
            reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
        else
            fail(reply, status);
        return;
    }

    auto transport = std::make_unique<ConnectedTcpTransport>();
    std::int64_t milliseconds = 0;
    const auto taken = pipelang_dependency_take_tcp_v1(&request, request.scalar, &transport->descriptor, &milliseconds);
    if (taken != PIPELANG_TCP_HANDOFF_SUCCESS_V1) {
        reply.outcome = taken == PIPELANG_TCP_HANDOFF_CANCELLED_V1 ? PIPELANG_DEPENDENCY_CANCELLED_V1
                                                                  : PIPELANG_DEPENDENCY_FAILURE_V1;
        reply.scalar = 200 + taken;
        return;
    }

    ticketConsumed = true;
    auto session = std::make_unique<Session>();
    session->deadline = std::chrono::steady_clock::time_point(std::chrono::milliseconds(milliseconds));
    session->hardDeadline = session->deadline;
    if (handshakeMs != 0)
        session->deadline = std::min(session->hardDeadline,
            std::chrono::steady_clock::now() + std::chrono::milliseconds(handshakeMs));
    const auto operation = session->operation(request);
    OpenResult result;
    if (serverOnly) {
        result = TlsStream::acceptServerOnly(std::move(transport), credentials.certificateChainPem,
                                             credentials.privateKeyPem, policy, operation);
    } else if (server) {
        result = TlsStream::accept(std::move(transport), credentials, policy, operation);
    } else {
        result = TlsStream::connect(std::move(transport), credentials, address, policy, operation);
    }
    if (result.status != Status::Success) {
        fail(reply, result.status);
        return;
    }
    if (requestMs != 0)
        session->deadline = std::min(session->hardDeadline,
            std::chrono::steady_clock::now() + std::chrono::milliseconds(requestMs));
    const auto peer = packPeer(result.stream->peer(), milliseconds);
    if (peer.size() > request.output_capacity) {
        fail(reply, Status::InvalidArgument);
        return;
    }
    session->stream = std::make_unique<TlsByteStream>(std::move(result.stream));

    std::int64_t ticket = 0;
    if (!pipelang_dependency_publish_v1(&request, &sessionType, session.get(),
            [](void* value) { delete static_cast<Session*>(value); }, &ticket)) {
        fail(reply, Status::TransportFailed);
        return;
    }
    session.release();
    std::memcpy(request.output, peer.data(), peer.size());
    reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, ticket, peer.size()};
}

void transfer(const pipelang_dependency_request_v1& request, pipelang_dependency_reply_v1& reply, bool reading)
{
    auto* session = static_cast<Session*>(pipelang_dependency_borrow_v1(&request, &sessionType));
    if (!session) {
        fail(reply, Status::Closed);
        return;
    }
    const auto operation = session->operation(request);
    const auto result = reading
        ? session->stream->readSome(std::span(request.output, request.output_capacity), operation)
        : session->stream->writeSome(std::span(request.bytes, request.size), operation);
    if (result.is_success()) {
        const auto count = result.value().bytes;
        reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, static_cast<std::int64_t>(count), reading ? count : 0};
    } else {
        const auto status = session->stream->lastStatus();
        if (status != Status::InvalidArgument)
            pipelang_dependency_retire_v1(&request);
        fail(reply, status);
    }
}

constexpr std::int64_t transferScale = 1024;
constexpr std::int64_t maximumDigestBytes = 1'099'511'627'776;

void digest(const pipelang_dependency_request_v1& request, pipelang_dependency_reply_v1& reply)
{
    std::int64_t limit = 0;
    if (request.size == 0 || request.size > 13 || request.output_capacity < 32) {
        fail(reply, Status::InvalidArgument);
        return;
    }
    const auto* input = reinterpret_cast<const char*>(request.bytes);
    const auto parsed = std::from_chars(input, input + request.size, limit);
    if (parsed.ec != std::errc{} || parsed.ptr != input + request.size || limit < 0 || limit > maximumDigestBytes) {
        fail(reply, Status::InvalidArgument);
        return;
    }
    auto* session = static_cast<Session*>(pipelang_dependency_borrow_v1(&request, &sessionType));
    if (!session) {
        fail(reply, Status::Closed);
        return;
    }

    DigestSink sink;
    if (const auto status = sink.initialize(static_cast<std::uint64_t>(limit)); status != Status::Success) {
        if (status != Status::DigestUnavailable)
            pipelang_dependency_retire_v1(&request);
        fail(reply, status);
        return;
    }

    const pipelang::model::ByteStreamContext context{
        session->deadline, {}, request.cancellation_context, request.cancelled,
    };
    constexpr std::size_t chunk = 16 * 1024;
    const auto transfer = pipelang::model::transferBytes(*session->stream, sink,
        {chunk, static_cast<std::uint64_t>(limit)}, context);
    if (!transfer.status.is_success()) {
        pipelang_dependency_retire_v1(&request);
        const auto error = transfer.status.error();
        if (error == pipelang::model::ByteStreamError::InputLimit) {
            fail(reply, Status::InputLimit);
        } else if (error == pipelang::model::ByteStreamError::Cancelled) {
            fail(reply, Status::Cancelled);
        } else if (error == pipelang::model::ByteStreamError::TimedOut) {
            fail(reply, Status::TimedOut);
        } else {
            auto status = session->stream->lastStatus();
            fail(reply, status == Status::Success ? Status::TransportFailed : status);
        }
        reply.scalar += static_cast<std::int64_t>(transfer.bytesWritten) * transferScale;
        return;
    }

    if (!sink.finish(std::span<std::uint8_t, 32>(request.output, 32))) {
        pipelang_dependency_retire_v1(&request);
        fail(reply, Status::TransportFailed);
        reply.scalar += static_cast<std::int64_t>(transfer.bytesWritten) * transferScale;
        return;
    }
    reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, static_cast<std::int64_t>(transfer.bytesWritten), 32};
}

void finish(const pipelang_dependency_request_v1& request, pipelang_dependency_reply_v1& reply, bool graceful, bool& retired)
{
    auto* session = static_cast<Session*>(pipelang_dependency_borrow_v1(&request, &sessionType));
    if (!session) {
        fail(reply, Status::Closed);
        return;
    }
    pipelang_dependency_retire_v1(&request);
    retired = true;
    if (graceful && request.size != 0) {
        const auto* begin = reinterpret_cast<const char*>(request.bytes);
        std::int64_t deadline = 0;
        const auto parsed = std::from_chars(begin, begin + request.size, deadline);
        if (parsed.ec != std::errc{} || parsed.ptr != begin + request.size || deadline <= 0) {
            fail(reply, Status::InvalidArgument);
            return;
        }
        const auto hardLimit = std::chrono::duration_cast<std::chrono::milliseconds>(
            session->hardDeadline.time_since_epoch()).count();
        session->deadline = std::chrono::steady_clock::time_point(
            std::chrono::milliseconds(std::min(deadline, hardLimit)));
    }
    const auto status = graceful ? session->stream->finish(session->operation(request)) : Status::Success;
    if (status == Status::Success)
        reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    else
        fail(reply, status);
}

template<class Action>
void protect(const pipelang_dependency_request_v1* request, pipelang_dependency_reply_v1* reply, Action action) noexcept
{
    try {
        action(*request, *reply);
    } catch (...) {
        pipelang_dependency_retire_v1(request);
        fail(*reply, Status::TransportFailed);
    }
}

void upgrade(const pipelang_dependency_request_v1* request, pipelang_dependency_reply_v1* reply, bool server) noexcept
{
    bool ticketConsumed = false;
    protect(request, reply, [&](const auto& input, auto& output) { open(input, output, server, ticketConsumed); });
    // Upgrade errors reserve the next 1024-wide range for consumed TCP tickets.
    if (ticketConsumed && reply->outcome != PIPELANG_DEPENDENCY_SUCCESS_V1)
        reply->scalar += 1024;
}

}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_connect)
{
    upgrade(request, reply, false);
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_prepare_server)
{
    protect(request, reply, [](const auto& input, auto& output) {
        bool consumed = false;
        open(input, output, true, consumed, true);
    });
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_accept)
{
    upgrade(request, reply, true);
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_read)
{
    protect(request, reply, [](const auto& input, auto& output) { transfer(input, output, true); });
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_write)
{
    protect(request, reply, [](const auto& input, auto& output) { transfer(input, output, false); });
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_close)
{
    bool retired = false;
    protect(request, reply, [&](const auto& input, auto& output) { finish(input, output, true, retired); });
    if (retired && reply->outcome != PIPELANG_DEPENDENCY_SUCCESS_V1)
        reply->scalar += 1024;
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_abort)
{
    bool retired = false;
    protect(request, reply, [&](const auto& input, auto& output) { finish(input, output, false, retired); });
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_digest)
{
    protect(request, reply, digest);
}
