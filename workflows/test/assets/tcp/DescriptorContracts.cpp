// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeTcp.hpp"
#include "NativeBytes.hpp"
#include "NativeTcpDependency.hpp"

#include <pipelang/model/byte_buffer.hpp>
#include <pipelang/model/collection.hpp>

#include <algorithm>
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
thread_local unsigned socketCalls = 0;
thread_local unsigned acceptCalls = 0;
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
    std::vector<std::uint8_t> buffer;
    return tcp.invoke({operation, subject, amount, 0, deadline, {},
                       [&](std::size_t size) {
                           buffer.resize(size);
                           return std::span(buffer);
                       }}, {});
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
        std::array<std::uint8_t, 1> buffer{};
        read = tcp.invoke({TcpOperation::Read, client.handle, 1, 0, readEnd, {},
                          [&](std::size_t size) { return std::span(buffer).first(size); }}, source.token());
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
    std::array<std::uint8_t, 1> received{};
    const auto data = tcp.invoke({TcpOperation::Read, server.handle, 1, 0, end, {},
                                 [&](std::size_t size) { return std::span(received).first(size); }}, {});
    const auto eof = call(tcp, TcpOperation::Read, server.handle, 1, end);
    require(data.outcome == TcpOutcome::Success && data.count == 1 && received[0] == payload &&
            eof.outcome == TcpOutcome::EndOfStream, "the peer did not observe the handed-off bytes and closure");
    close(tcp, server.handle);
}

void reserveBeforeSocketEffects(NativeTcp& tcp)
{
    const auto original = descriptors();
    const auto end = deadline(tcp, 2000);
    std::array<TcpResult, 128> listeners{};
    for (auto& listener : listeners) {
        listener = call(tcp, TcpOperation::Listen, loopback, 0, end);
        require(listener.outcome == TcpOutcome::Success, "listener capacity is below its contract");
    }
    const auto first = listeners.front();
    const auto socketsBefore = socketCalls;
    const auto acceptsBefore = acceptCalls;
    const auto listen = call(tcp, TcpOperation::Listen, loopback, 0, end);
    const auto connect = call(tcp, TcpOperation::Connect, loopback, first.port, end);
    const auto accept = call(tcp, TcpOperation::Accept, first.handle, 0, end);
    for (const auto& rejected : {listen, connect, accept}) {
        require(rejected.outcome == TcpOutcome::Failed && rejected.systemError == EMFILE &&
                rejected.cleanupError == 0, "capacity refusal did not report a zero-effect failure");
    }
    require(socketCalls == socketsBefore && acceptCalls == acceptsBefore,
            "TCP capacity refusal made a socket or accept syscall");
    require(descriptors() == original + static_cast<std::ptrdiff_t>(listeners.size()),
            "capacity refusal leaked a descriptor");

    close(tcp, listeners.back().handle);
    refuseClose = true;
    const auto duplicate = call(tcp, TcpOperation::Listen, loopback, first.port, end);
    refuseClose = false;
    require(duplicate.outcome == TcpOutcome::Failed && duplicate.systemError == EADDRINUSE &&
            duplicate.cleanupError == EIO, "cleanup error replaced the primary bind failure");
    const auto recovered = call(tcp, TcpOperation::Listen, loopback, 0, end);
    require(recovered.outcome == TcpOutcome::Success, "failed bind kept its reserved capacity");
    close(tcp, recovered.handle);

    for (std::size_t index = 0; index < listeners.size() - 1; ++index)
        close(tcp, listeners[index].handle);
    require(descriptors() == original, "capacity test leaked descriptors");
}

void readAdmissionPreservesBytes(NativeTcp& tcp, const TcpResult& listener)
{
    const auto end = deadline(tcp, 2000);
    const auto client = call(tcp, TcpOperation::Connect, loopback, listener.port, end);
    const auto server = call(tcp, TcpOperation::Accept, listener.handle, 0, end);
    require(client.outcome == TcpOutcome::Success && server.outcome == TcpOutcome::Success,
            "could not connect read admission fixture");

    const std::array<std::uint8_t, 3> payload{0, 128, 255};
    const auto sent = tcp.invoke({TcpOperation::Write, client.handle, payload.size(), 0, end, payload}, {});
    require(sent.outcome == TcpOutcome::Success && sent.count == static_cast<std::int64_t>(payload.size()),
            "could not send read admission payload");

    NativeBytes storage;
    const auto read = [&](NativeBytes::Input& input) {
        return tcp.invoke({TcpOperation::Read, server.handle, 65'536, 0, end, {},
                           [&](std::size_t size) { return input.prepare(size); }}, {});
    };
    const auto expectExhausted = [&](std::size_t blocks, std::size_t size, std::string_view error) {
        for (std::size_t index = 0; index < blocks; ++index) {
            NativeBytes::Input fill(storage);
            fill.prepare(size);
            fill.commit(size);
        }
        const auto checkpoint = storage.checkpoint();
        bool refused = false;
        try {
            NativeBytes::Input input(storage);
            static_cast<void>(read(input));
        } catch (const pipelang::model::EvaluationLimitFailure& failure) {
            refused = std::string_view(failure.what()).find(error) != std::string_view::npos;
        }
        require(refused && storage.checkpoint() == checkpoint, "read admission did not preserve byte storage");
        storage.restore(0);
    };
    expectExhausted(32, pipelang::model::maximumByteBufferBytes, "storage limit");
    expectExhausted(pipelang::model::maximumListElements, 1, "block limit");

    NativeBytes::Input input(storage);
    const auto recovered = read(input);
    require(recovered.outcome == TcpOutcome::Success && recovered.count == static_cast<std::int64_t>(payload.size()),
            "admission failure consumed pending bytes");
    const auto bytes = storage.view(input.commit(static_cast<std::size_t>(recovered.count)));
    require(std::ranges::equal(payload, bytes), "admission retry changed the queued bytes");

    close(tcp, client.handle);
    close(tcp, server.handle);
}

void writeStagingOwnsOnlyTheSendableRange()
{
    std::vector<std::uint8_t> source(pipelang::model::maximumByteBufferBytes, 0);
    source.back() = 42;
    const auto last = static_cast<std::int64_t>(source.size() - 1);

    std::vector<std::uint8_t> storage;
    TcpRequest single{TcpOperation::Write, 0, 1, last, 0, source};
    single.stageWrite(storage);
    source.back() = 0;
    require(storage.size() == 1 && storage.front() == 42 && single.bytes.data() == storage.data(),
            "single-byte write retained the source or copied unrelated bytes");
    require(single.offset == 0 && single.amount == 1, "single-byte write was not rebased");

    source[1] = 7;
    source[maximumTcpChunk] = 9;
    TcpRequest partial{TcpOperation::Write, 0, maximumTcpChunk + 1, 1, 0, source};
    partial.stageWrite(storage);
    require(storage.size() == maximumTcpChunk && partial.bytes.size() == maximumTcpChunk &&
            partial.offset == 0 && partial.amount == maximumTcpChunk &&
            storage.front() == 7 && storage.back() == 9, "partial write staged the wrong chunk");

    NativeTcp tcp;
    const auto expires = deadline(tcp, 1000);
    auto reject = [&](std::int64_t offset, std::int64_t amount) {
        std::vector<std::uint8_t> rejected;
        TcpRequest request{TcpOperation::Write, 0, amount, offset, expires, source};
        request.stageWrite(rejected);
        require(rejected.empty() && request.bytes.empty(), "invalid write retained source bytes");
        require(tcp.invoke(request, {}).outcome == TcpOutcome::InvalidRequest,
                "invalid write range was accepted after staging");
    };

    reject(-1, 1);
    reject(0, 0);
    reject(last + 1, 1);
    reject(last + 2, 1);
    reject(1, last + 1);
}

void pendingReadRetainsOnlyItsReservation()
{
    NativeBytes storage;
    NativeBytes::Input incoming(storage);
    auto destination = incoming.prepare(64);
    storage.reclaim();
    storage.restore(0);
    destination.front() = 42;
    const auto received = incoming.commit(1);
    require(storage.at(received, 0) == 42 && received.size == 1,
            "suspension reclaimed a pending receive buffer");

    auto later = received;
    {
        NativeBytes::Input abandoned(storage);
        abandoned.prepare(128);
        later = storage.add({}, 73, storage.checkpoint());
    }

    require(storage.at(later, 0) == 73 && storage.at(received, 0) == 42,
            "abandoning an async read discarded unrelated allocations");
    storage.reclaim();
    require(storage.checkpoint() == 0, "finished input reservations survived collection");
}

void byteReclamationPreservesLiveAllocations()
{
    NativeBytes storage;
    auto root = storage.add({}, 0, 0);
    root = storage.add(root, 255, 0);
    const auto slice = storage.slice(root, 1, 1);
    const auto stale = storage.add({}, 12, 0);
    for (std::size_t index = 2; index < pipelang::model::maximumListElements / 2; ++index)
        storage.add({}, 31, 0);

    require(storage.needsCollection(), "byte storage never reached the collection threshold");
    const std::array roots{slice.block, slice.offset, slice.size};
    storage.mark(roots);
    storage.reclaim();
    require(!storage.needsCollection() && storage.at(slice, 0) == 255,
            "collection retained garbage or released a live slice");

    const auto checkpoint = storage.checkpoint();
    const auto next = storage.add({}, 42, checkpoint);
    storage.restore(checkpoint);
    const auto replacement = storage.add({}, 73, checkpoint);
    require(stale.block < next.block && next.block < replacement.block && storage.at(replacement, 0) == 73 &&
            storage.at(slice, 0) == 255,
            "byte identities were reused or rollback changed retained bytes");
}

void byteCollectionRearmsUnderPressure()
{
    NativeBytes storage;
    const auto first = storage.add({}, 0, 0);
    std::vector<std::uint64_t> roots{first.block};
    while (roots.size() < pipelang::model::maximumListElements / 2)
        roots.push_back(storage.add({}, 0, 0).block);

    const auto protection = storage.checkpoint();
    require(storage.needsCollection(protection), "block growth did not request collection");
    storage.reclaim(protection);
    require(!storage.needsCollection(protection), "unchanged protected storage requested another collection");
    require(storage.needsCollection(), "leaving the protected frame did not rearm collection");

    storage.mark(roots);
    storage.reclaim();
    require(!storage.needsCollection(), "retained blocks requested another collection without growth");
    const auto extended = storage.add(first, 255, 0);
    require(extended.block == first.block && storage.needsCollection(), "in-place growth did not rearm collection");

    storage.mark(roots);
    storage.reclaim();
    roots.push_back(storage.add({}, 0, 0).block);
    require(storage.needsCollection(), "new block did not rearm collection");

    while (roots.size() < pipelang::model::maximumListElements)
        roots.push_back(storage.add({}, 0, 0).block);
    storage.mark(roots);
    storage.reclaim();
    require(storage.needsCollection(), "the hard block limit suppressed a collection");
    storage.reclaim();
    require(!storage.needsCollection(), "unrooted blocks remained after collection at the hard limit");
}

void retainedByteCapacityDoesNotRepeatCollection()
{
    NativeBytes storage;
    std::array<std::uint64_t, 16> roots{};
    for (auto& root : roots) {
        NativeBytes::Input input(storage);
        input.prepare(pipelang::model::maximumByteBufferBytes);
        root = input.commit(pipelang::model::maximumByteBufferBytes).block;
    }

    require(storage.needsCollection(), "byte capacity did not reach the collection threshold");
    storage.mark(roots);
    storage.reclaim();
    require(!storage.needsCollection(), "retained byte capacity requested another collection without growth");

    const std::array scalarWords{std::uint64_t{24}};
    storage.invalidateRoots(scalarWords);
    require(!storage.needsCollection(), "discarding a scalar word requested byte collection");
    storage.invalidateRoots(std::span(roots).first(1));
    require(storage.needsCollection(), "discarding a live root did not rearm collection without growth");
}

}

extern "C" int __real_socket(int domain, int type, int protocol);
extern "C" int __real_accept4(int fd, sockaddr* address, socklen_t* length, int flags);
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

extern "C" int __wrap_socket(int domain, int type, int protocol)
{
    ++socketCalls;
    return __real_socket(domain, type, protocol);
}

extern "C" int __wrap_accept4(int fd, sockaddr* address, socklen_t* length, int flags)
{
    ++acceptCalls;
    return __real_accept4(fd, address, length, flags);
}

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
    writeStagingOwnsOnlyTheSendableRange();
    pendingReadRetainsOnlyItsReservation();
    byteReclamationPreservesLiveAllocations();
    byteCollectionRearmsUnderPressure();
    retainedByteCapacityDoesNotRepeatCollection();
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
        readAdmissionPreservesBytes(tcp, listener);
        consumingHandoff(tcp, listener);
        require(descriptors() == original + 1, "TCP handoff leaked a descriptor");
        close(tcp, listener.handle);
        require(descriptors() == original, "closed listener leaked its descriptor");

        reserveBeforeSocketEffects(tcp);
        const auto fallback = call(tcp, TcpOperation::Listen, loopback, 0, deadline(tcp, 1000));
        require(fallback.outcome == TcpOutcome::Success && descriptors() == original + 1,
                "could not verify invocation fallback cleanup");
    }
    require(descriptors() == original, "invocation fallback leaked its descriptor");
    std::puts("TCP descriptor, cancellation, reset, backpressure and cleanup contracts passed");
}
