// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ConnectedTcpTransport.hpp"

#include <pipelang/native/tcp_handoff_v1.h>
#include <pipelang/tls/TlsStream.hpp>

#include <array>
#include <charconv>
#include <cstring>

namespace {

using namespace pipelang::tls;

bool parsePem(std::string_view& input, std::string_view& output)
{
    constexpr std::size_t digits = 8;
    if (input.size() < digits)
        return false;
    std::size_t count = 0;
    const char* end = input.data() + digits;
    const auto parsed = std::from_chars(input.data(), end, count);
    if (parsed.ec != std::errc{} || parsed.ptr != end || count > input.size() - digits)
        return false;
    input.remove_prefix(digits);
    output = input.substr(0, count);
    input.remove_prefix(count);
    return true;
}

void failure(pipelang_dependency_reply_v1& reply, Status status)
{
    reply.outcome = status == Status::Cancelled ? PIPELANG_DEPENDENCY_CANCELLED_V1 : PIPELANG_DEPENDENCY_FAILURE_V1;
    reply.scalar = 100 + static_cast<std::int64_t>(status);
}

void verify(const pipelang_dependency_request_v1& request, pipelang_dependency_reply_v1& reply)
{
    if (request.size < 1 || request.output_capacity < 128) {
        failure(reply, Status::InvalidArgument);
        return;
    }
    std::string_view input(reinterpret_cast<const char*>(request.bytes), request.size);
    const bool server = input.front() == 'S';
    if (!server && input.front() != 'C') {
        failure(reply, Status::InvalidArgument);
        return;
    }

    input.remove_prefix(1);
    Credentials credentials;
    if (!parsePem(input, credentials.trustRootsPem) || !parsePem(input, credentials.certificateChainPem) ||
        !parsePem(input, credentials.privateKeyPem) || !input.empty()) {
        failure(reply, Status::InvalidCredentials);
        return;
    }

    auto transport = std::make_unique<fixture::ConnectedTcpTransport>();
    std::int64_t milliseconds = 0;
    const auto taken = pipelang_dependency_take_tcp_v1(&request, request.scalar, &transport->descriptor, &milliseconds);
    if (taken != PIPELANG_TCP_HANDOFF_SUCCESS_V1) {
        reply.outcome = taken == PIPELANG_TCP_HANDOFF_CANCELLED_V1 ? PIPELANG_DEPENDENCY_CANCELLED_V1
                                                                  : PIPELANG_DEPENDENCY_FAILURE_V1;
        reply.scalar = 200 + taken;
        return;
    }

    const Operation operation{std::chrono::steady_clock::time_point(std::chrono::milliseconds(milliseconds)),
                              {}, request.cancellation_context, request.cancelled};
    constexpr auto hybrid = KeyExchange::RequireX25519MLKEM768;
    auto result = server ? TlsStream::accept(std::move(transport), credentials, hybrid, operation)
                         : TlsStream::connect(std::move(transport), credentials, "127.0.0.1", hybrid, operation);
    if (result.status != Status::Success) {
        failure(reply, result.status);
        return;
    }

    constexpr std::byte binary{0xFF};
    std::array<std::byte, 1> payload{binary};
    const auto exchange = server ? result.stream->read(payload, operation) : result.stream->write(payload, operation);
    if (exchange.status != Status::Success || exchange.bytes != 1 || payload[0] != binary) {
        failure(reply, exchange.status == Status::Success ? Status::TransportFailed : exchange.status);
        return;
    }

    if (!server) {
        const auto status = result.stream->close(operation);
        if (status != Status::Success) {
            failure(reply, status);
            return;
        }
    } else {
        const auto eof = result.stream->read(payload, operation);
        if (eof.status != Status::EndOfStream) {
            failure(reply, eof.status);
            return;
        }
    }

    const auto& peer = result.stream->peer();
    constexpr std::string_view digits = "0123456789abcdef";
    auto metadata = peer.protocol + " " + peer.group + " ";
    for (const auto byte : peer.certificateSha256) {
        const auto value = std::to_integer<unsigned int>(byte);
        metadata.push_back(digits[value >> 4]);
        metadata.push_back(digits[value & 15]);
    }
    metadata.push_back('\n');
    if (metadata.size() > request.output_capacity) {
        failure(reply, Status::InvalidArgument);
        return;
    }
    std::memcpy(request.output, metadata.data(), metadata.size());
    reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, milliseconds, metadata.size()};
}

}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_handshake_witness)
{
    try {
        verify(*request, *reply);
    } catch (...) {
        failure(*reply, Status::TransportFailed);
    }
}

PIPELANG_DEFINE_DEPENDENCY_V1(tls_witness_listening)
{
    const auto port = request->scalar;
    if (port < 1 || port > 65'535) {
        failure(*reply, Status::InvalidArgument);
        return;
    }
    std::array<char, 6> line{};
    const auto formatted = std::to_chars(line.data(), line.data() + line.size() - 1, port);
    if (formatted.ec != std::errc{}) {
        failure(*reply, Status::InvalidArgument);
        return;
    }
    *formatted.ptr = '\n';
    const auto length = formatted.ptr - line.data() + 1;
    if (::write(STDOUT_FILENO, line.data(), static_cast<std::size_t>(length)) != length) {
        failure(*reply, Status::TransportFailed);
        return;
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, port, 0};
}
