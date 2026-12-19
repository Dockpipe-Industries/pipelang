// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeTcp.hpp"
#include <pipelang/native/SocketPlatform.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace pipelang::native_app_v19;
using namespace pipelang::model;

void check(bool condition, const char* step)
{
    if (!condition) {
        std::fprintf(stderr, "TCP contract failed at %s\n", step);
        std::exit(1);
    }
}

TcpResult checked(NativeTcp& tcp, TcpRequest request, const char* step)
{
    const auto result = tcp.invoke(request, {});
    check(result.outcome == TcpOutcome::Success && result.cleanupError == 0, step);
    return result;
}
}

int main()
{
    NativeTcp tcp;
    constexpr std::int64_t localhost = 0x7f000001;
    const auto deadline = checked(tcp, {TcpOperation::DeadlineAfter, 5000, 0, 0, 0, {}}, "deadline").deadline;
    const auto listener = checked(tcp, {TcpOperation::Listen, localhost, 0, 0, deadline, {}}, "listen");
    const auto client = checked(tcp, {TcpOperation::Connect, localhost, listener.port, 0, deadline, {}}, "connect");
    const auto peer = checked(tcp, {TcpOperation::Accept, listener.handle, 0, 0, deadline, {}}, "accept");
    std::array<std::uint8_t, 4> data{0, 13, 128, 255};
    std::array<std::uint8_t, 4> received{};
    std::int64_t sent = 0;
    while (sent < 4) {
        sent += checked(tcp, {TcpOperation::Write, client.handle, 4 - sent, sent, deadline, data}, "write").count;
    }
    std::int64_t consumed = 0;
    while (consumed < 4) {
        const auto result = checked(tcp, {TcpOperation::Read, peer.handle, 4 - consumed, 0, deadline, {},
            [&](std::size_t size) { return std::span(received).subspan(consumed, size); }}, "read");
        consumed += result.count;
    }
    check(data == received, "bytes");
    CancellationSource cancelled;
    cancelled.cancel();
    check(tcp.invoke({TcpOperation::Accept, listener.handle, 0, 0, deadline, {}}, cancelled.token()).outcome
        == TcpOutcome::Cancelled, "cancel");
    const auto shortWait = checked(tcp, {TcpOperation::DeadlineAfter, 25, 0, 0, 0, {}}, "short deadline");
    check(tcp.invoke({TcpOperation::Accept, listener.handle, 0, 0, shortWait.deadline, {}}, {}).outcome
        == TcpOutcome::TimedOut, "timeout");

    int descriptor = -1;
    std::int64_t transferred = 0;
    check(tcp.takeConnectedStream(client.handle, descriptor, transferred) == TcpOutcome::Success &&
          transferred == deadline, "handoff");
    check(pipelang::sockets::closeStream(descriptor) == 0, "handoff close");
    check(tcp.takeConnectedStream(client.handle, descriptor, transferred) == TcpOutcome::InvalidHandle, "stale ticket");
    checked(tcp, {TcpOperation::Close, peer.handle, 0, 0, 0, {}}, "close peer");
    checked(tcp, {TcpOperation::Close, listener.handle, 0, 0, 0, {}}, "close listener");
    check(checked(tcp, {TcpOperation::OpenCount, 0, 0, 0, 0, {}}, "count").count == 0, "no leaked sockets");
    std::puts("TCP loopback, cancellation, timeout and handoff passed");
}
