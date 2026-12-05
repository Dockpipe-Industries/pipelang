// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeTcp.hpp"
#include "NativeTcpDependency.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <poll.h>
#include <semaphore>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

using namespace pipelang::native_app_v19;
using pipelang::model::CancellationSource;
using pipelang::model::CancellationToken;
using namespace std::chrono_literals;

namespace {

constexpr std::int64_t loopback = 2130706433;

thread_local bool refuseClose = false;
thread_local std::binary_semaphore* pendingPoll = nullptr;

void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

std::ptrdiff_t descriptors()
{
    return std::ranges::distance(std::filesystem::directory_iterator("/proc/self/fd"),
                                 std::filesystem::directory_iterator{});
}

TcpResult call(NativeTcp& tcp, TcpOperation operation, std::int64_t subject = 0,
               std::int64_t amount = 0, std::int64_t deadline = 0)
{
    return tcp.invoke({operation, subject, amount, 0, deadline, {}}, {});
}

std::int64_t deadline(NativeTcp& tcp, int milliseconds)
{
    const auto result = call(tcp, TcpOperation::DeadlineAfter, milliseconds);
    require(result.outcome == TcpOutcome::Success, "could not create a TCP deadline");
    return result.deadline;
}

void close(NativeTcp& tcp, std::int64_t handle)
{
    const auto result = call(tcp, TcpOperation::Close, handle);
    require(result.outcome == TcpOutcome::Success && result.cleanupError == 0, "TCP handle failed to close");
}

void resetPeer(NativeTcp& tcp, const TcpResult& listener)
{
    const int raw = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    require(raw >= 0, "could not create reset peer");
    sockaddr_in endpoint{};
    endpoint.sin_family = AF_INET;
    endpoint.sin_addr.s_addr = htonl(loopback);
    endpoint.sin_port = htons(static_cast<std::uint16_t>(listener.port));
    require(::connect(raw, reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) == 0,
            "could not connect reset peer");

    const auto server = call(tcp, TcpOperation::Accept, listener.handle, 0, deadline(tcp, 1000));
    require(server.outcome == TcpOutcome::Success, "listener could not accept reset peer");
    const linger abortive{1, 0};
    require(::setsockopt(raw, SOL_SOCKET, SO_LINGER, &abortive, sizeof(abortive)) == 0 && ::close(raw) == 0,
            "could not reset live connection");
    const auto reset = call(tcp, TcpOperation::Read, server.handle, 1, deadline(tcp, 1000));
    require(reset.outcome == TcpOutcome::PeerReset && reset.systemError == ECONNRESET, "reset was confused with EOF");
    close(tcp, server.handle);
}

void backpressureAndCancellation(NativeTcp& tcp, const TcpResult& listener)
{
    const auto end = deadline(tcp, 1500);
    const auto client = call(tcp, TcpOperation::Connect, listener.address, listener.port, end);
    const auto server = call(tcp, TcpOperation::Accept, listener.handle, 0, end);
    require(client.outcome == TcpOutcome::Success && server.outcome == TcpOutcome::Success,
            "could not make a live pair");
    const std::vector<std::uint8_t> payload(1'048'576, 0xff);
    const auto writeEnd = deadline(tcp, 200);
    auto write = tcp.invoke({TcpOperation::Write, client.handle, 1'048'576, 0, writeEnd, payload}, {});
    require(write.outcome == TcpOutcome::Success && write.count > 0 && write.count < 1'048'576,
            "write did not expose partial progress");
    do {
        write = tcp.invoke({TcpOperation::Write, client.handle, 1'048'576, 0, writeEnd, payload}, {});
        if (write.outcome == TcpOutcome::Success)
            require(write.count > 0 && write.count <= 65'536, "invalid write count");
    } while (write.outcome == TcpOutcome::Success);
    require(write.outcome == TcpOutcome::TimedOut && write.count == 0, "backpressure did not consume the deadline");

    CancellationSource source;
    TcpResult read;
    std::binary_semaphore waiting{0};
    std::jthread reader([&] {
        const auto readEnd = deadline(tcp, 2500);
        pendingPoll = &waiting;
        read = tcp.invoke({TcpOperation::Read, client.handle, 1, 0, readEnd, {}}, source.token());
    });
    require(waiting.try_acquire_for(1s), "read did not reach the registered TCP wait");
    pipelang_dependency_request_v1 request{};
    request.cancelled = [](const void*) -> std::int32_t { return 0; };
    {
        NativeTcpDependency scope(tcp, request);
        std::int32_t descriptor = -1;
        std::int64_t originalDeadline = 0;
        require(pipelang_dependency_take_tcp_v1(&request, client.handle, &descriptor, &originalDeadline) ==
                PIPELANG_TCP_HANDOFF_BUSY_V1 && descriptor == -1,
                "transferred ownership while a TCP read was active");
    }

    const auto cancelledAt = std::chrono::steady_clock::now();
    source.cancel();
    reader.join();
    require(read.outcome == TcpOutcome::Cancelled && read.count == 0 &&
            std::chrono::steady_clock::now() - cancelledAt < 750ms, "token failed to cancel live I/O in time");

    close(tcp, client.handle);
    close(tcp, server.handle);
}

void consumingHandoff(NativeTcp& tcp, const TcpResult& listener)
{
    const auto end = deadline(tcp, 1500);
    const auto client = call(tcp, TcpOperation::Connect, listener.address, listener.port, end);
    const auto server = call(tcp, TcpOperation::Accept, listener.handle, 0, end);
    require(client.outcome == TcpOutcome::Success && server.outcome == TcpOutcome::Success,
            "could not establish the handoff transport");

    bool cancelled = false;
    pipelang_dependency_request_v1 request{};
    request.cancellation_context = &cancelled;
    request.cancelled = [](const void* flag) -> std::int32_t { return *static_cast<const bool*>(flag); };
    std::int32_t descriptor = -1;
    std::int64_t originalDeadline = 0;
    require(pipelang_dependency_take_tcp_v1(&request, client.handle, &descriptor, &originalDeadline) ==
            PIPELANG_TCP_HANDOFF_INVALID_CALL_V1, "accepted a request outside the active native call");
    {
        NativeTcpDependency scope(tcp, request);
        auto copiedRequest = request;
        require(pipelang_dependency_take_tcp_v1(&copiedRequest, client.handle, &descriptor, &originalDeadline) ==
                PIPELANG_TCP_HANDOFF_INVALID_CALL_V1, "accepted a copied native request");
        std::jthread foreign([&] {
            std::int32_t foreignDescriptor = -1;
            std::int64_t foreignDeadline = 0;
            require(pipelang_dependency_take_tcp_v1(&request, client.handle, &foreignDescriptor, &foreignDeadline) ==
                    PIPELANG_TCP_HANDOFF_INVALID_CALL_V1, "accepted a native call from another thread");
        });
        foreign.join();

        require(pipelang_dependency_take_tcp_v1(&request, listener.handle, &descriptor, &originalDeadline) ==
                PIPELANG_TCP_HANDOFF_INVALID_TICKET_V1, "accepted a listener ticket as a connected stream");
        cancelled = true;
        require(pipelang_dependency_take_tcp_v1(&request, client.handle, &descriptor, &originalDeadline) ==
                PIPELANG_TCP_HANDOFF_CANCELLED_V1, "accepted a cancelled handoff");
        cancelled = false;
        require(pipelang_dependency_take_tcp_v1(&request, client.handle, &descriptor, &originalDeadline) ==
                PIPELANG_TCP_HANDOFF_SUCCESS_V1 && descriptor >= 0 && originalDeadline == end,
                "handoff lost the connected stream or the original deadline");
        std::int32_t duplicate = -1;
        std::int64_t duplicateDeadline = 0;
        require(pipelang_dependency_take_tcp_v1(&request, client.handle, &duplicate, &duplicateDeadline) ==
                PIPELANG_TCP_HANDOFF_INVALID_TICKET_V1 && duplicate == -1, "consumed a TCP ticket twice");
    }

    require(call(tcp, TcpOperation::Close, client.handle).outcome == TcpOutcome::InvalidHandle,
            "the old TCP ticket still owns the descriptor");
    constexpr std::uint8_t payload = 0xFF;
    require(::send(descriptor, &payload, 1, MSG_NOSIGNAL) == 1, "the transferred descriptor was not usable");
    require(::close(descriptor) == 0, "the new owner could not release its descriptor");
    const auto data = call(tcp, TcpOperation::Read, server.handle, 1, end);
    const auto eof = call(tcp, TcpOperation::Read, server.handle, 1, end);
    require(data.outcome == TcpOutcome::Success && data.bytes == std::vector<std::uint8_t>{payload} &&
            eof.outcome == TcpOutcome::EndOfStream, "the peer did not observe the handed-off bytes and closure");
    close(tcp, server.handle);
}

void cleanupAfterPrimaryFailure(NativeTcp& tcp)
{
    const auto original = descriptors();
    const auto end = deadline(tcp, 2000);
    std::array<std::int64_t, 128> handles{};
    for (auto& handle : handles) {
        const auto listener = call(tcp, TcpOperation::Listen, loopback, 0, end);
        require(listener.outcome == TcpOutcome::Success, "listener capacity is below its contract");
        handle = listener.handle;
    }
    refuseClose = true;
    const auto excess = call(tcp, TcpOperation::Listen, loopback, 0, end);
    refuseClose = false;
    require(excess.outcome == TcpOutcome::Failed && excess.systemError == EMFILE && excess.cleanupError == EIO,
            "cleanup error replaced the primary capacity failure");
    require(descriptors() == original + static_cast<std::ptrdiff_t>(handles.size()), "failed admission leaked a descriptor");
    for (const auto handle : handles)
        close(tcp, handle);
    require(descriptors() == original, "capacity test leaked descriptors");
}

}

void signalPendingPoll()
{
    if (auto* waiting = std::exchange(pendingPoll, nullptr))
        waiting->release();
}

extern "C" int __real_poll(pollfd* descriptors, nfds_t count, int timeout);

extern "C" int __wrap_poll(pollfd* descriptors, nfds_t count, int timeout)
{
    signalPendingPoll();
    return __real_poll(descriptors, count, timeout);
}

#if defined(__GLIBC__)
extern "C" int __real___poll_chk(pollfd* descriptors, nfds_t count, int timeout, std::size_t bytes);

extern "C" int __wrap___poll_chk(pollfd* descriptors, nfds_t count, int timeout, std::size_t bytes)
{
    signalPendingPoll();
    return __real___poll_chk(descriptors, count, timeout, bytes);
}
#endif

extern "C" int __real_close(int fd);

extern "C" int __wrap_close(int fd)
{
    const int result = __real_close(fd);
    if (refuseClose && result == 0) {
        errno = EIO;
        return -1;
    }
    return result;
}

int main()
{
    const auto original = descriptors();
    {
        NativeTcp tcp;
        const auto ephemeral = call(tcp, TcpOperation::Listen, loopback, 0, deadline(tcp, 1200));
        require(ephemeral.outcome == TcpOutcome::Success, "could not bind ephemeral listener");
        close(tcp, ephemeral.handle);
        const auto refused = call(tcp, TcpOperation::Connect, loopback, ephemeral.port, deadline(tcp, 1000));
        require(refused.outcome == TcpOutcome::ConnectionRefused, "could not observe connection refusal");
        require(descriptors() == original, "failed connect leaked its descriptor");

        const auto listener = call(tcp, TcpOperation::Listen, loopback, 0, deadline(tcp, 1000));
        require(listener.outcome == TcpOutcome::Success, "could not bind loopback listener");
        const auto stalled = call(tcp, TcpOperation::Accept, listener.handle, 0, deadline(tcp, 30));
        require(stalled.outcome == TcpOutcome::TimedOut, "could not time out a live listener");
        require(descriptors() == original + 1, "stalled accept leaked a descriptor");

        resetPeer(tcp, listener);
        require(descriptors() == original + 1, "reset pair leaked descriptors");
        backpressureAndCancellation(tcp, listener);
        require(descriptors() == original + 1, "cancelled or backpressured pair leaked descriptors");
        consumingHandoff(tcp, listener);
        require(descriptors() == original + 1, "TCP handoff leaked a descriptor");
        close(tcp, listener.handle);
        require(descriptors() == original, "closed listener leaked its descriptor");

        cleanupAfterPrimaryFailure(tcp);
        const auto fallback = call(tcp, TcpOperation::Listen, loopback, 0, deadline(tcp, 1000));
        require(fallback.outcome == TcpOutcome::Success && descriptors() == original + 1,
                "could not verify invocation fallback cleanup");
    }
    require(descriptors() == original, "invocation fallback leaked its descriptor");
    std::puts("TCP descriptor, cancellation, reset, backpressure and cleanup contracts passed");
}
