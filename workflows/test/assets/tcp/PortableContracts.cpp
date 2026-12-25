// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeTcp.hpp"
#include <pipelang/native/SocketPlatform.hpp>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <fstream>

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

int main(int argc, char** argv)
{
    NativeTcp tcp;
    constexpr std::int64_t localhost = 0x7f000001;
    const auto deadline = checked(tcp, {TcpOperation::DeadlineAfter, 5000, 0, 0, 0, {}}, "deadline").deadline;
    const auto listener = checked(tcp, {TcpOperation::Listen, localhost, 0, 0, deadline, {}}, "listen");
    const auto client = checked(tcp, {TcpOperation::Connect, localhost, listener.port, 0, deadline, {}}, "connect");
    const auto peer = checked(tcp, {TcpOperation::Accept, listener.handle, 0, 0, deadline, {}}, "accept");
    constexpr auto length = maximumTcpChunk + 17;
    std::vector<std::uint8_t> data(length);
    std::vector<std::uint8_t> received(length);
    for (std::size_t index = 0; index < data.size(); ++index)
        data[index] = static_cast<std::uint8_t>(index);

    // Drain each accepted prefix before sending more. This also works with
    // a socket buffer smaller than the SDK's maximum transfer.
    std::int64_t sent = 0;
    std::int64_t consumed = 0;
    while (sent < length) {
        const auto write = checked(tcp, {TcpOperation::Write, client.handle, length - sent,
            sent, deadline, data}, "write");
        check(write.count > 0 && write.count <= maximumTcpChunk, "bounded partial write");
        sent += write.count;
        while (consumed < sent) {
            const auto read = checked(tcp, {TcpOperation::Read, peer.handle, length - consumed, 0, deadline, {},
                [&](std::size_t size) { return std::span(received).subspan(consumed, size); }}, "read");
            check(read.count > 0 && read.count <= sent - consumed, "partial read progress");
            consumed += read.count;
        }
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
    std::uint8_t last{};
    const auto end = tcp.invoke({TcpOperation::Read, peer.handle, 1, 0, deadline, {},
        [&](std::size_t) { return std::span(&last, 1); }}, {});
    check(end.outcome == TcpOutcome::EndOfStream && end.count == 0, "handoff EOF");
    checked(tcp, {TcpOperation::Close, peer.handle, 0, 0, 0, {}}, "close peer");
    checked(tcp, {TcpOperation::Close, listener.handle, 0, 0, 0, {}}, "close listener");
    const auto rebound = checked(tcp, {TcpOperation::Listen, localhost, listener.port, 0, deadline, {}}, "reuse port");
    check(rebound.port == listener.port, "same endpoint");
    checked(tcp, {TcpOperation::Close, rebound.handle, 0, 0, 0, {}}, "close restarted listener");
    check(checked(tcp, {TcpOperation::OpenCount, 0, 0, 0, 0, {}}, "count").count == 0, "no leaked sockets");
    if (argc == 3) {
        for (int index = 1; index <= 2; ++index) {
            const int size = index == 1 ? 65536 : 1048576;
            std::ofstream input(argv[index], std::ios::binary);
            input.seekp(size - 1);
            input.put(0);
            input.close();
            check(input.good(), "prepare synchronous byte fixture");
        }
    } else {
        check(argc == 1, "expected two byte fixture paths");
    }
    std::puts("TCP loopback, cancellation, timeout and handoff passed");
}
