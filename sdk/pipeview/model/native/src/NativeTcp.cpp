// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeTcp.hpp"

#include <pipelang/model/byte_buffer.hpp>

#include <cerrno>

#if defined(__linux__)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
#endif

namespace pipelang::native_app_v19 {

#if defined(__linux__)
namespace {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;
constexpr std::int64_t maximumTimeout = 86'400'000;
constexpr std::size_t maximumSockets = 128;
constexpr std::int64_t maximumBuffer = model::maximumByteBufferBytes;
constexpr std::int64_t maximumChunk = 65'536;

// Identity must outlive the invocation. A copied ticket retained in an older
// source result must never address a socket opened by a later invocation.
std::atomic<std::int64_t> nextHandle{1};

std::int64_t allocateHandle()
{
    auto candidate = nextHandle.load(std::memory_order_relaxed);
    while (candidate < std::numeric_limits<std::int64_t>::max()) {
        if (nextHandle.compare_exchange_weak(candidate, candidate + 1, std::memory_order_relaxed))
            return candidate;
    }
    return 0;
}

enum class Activity { Idle, Running, Waiting, Cancelled };

TcpResult resultFor(TcpOutcome outcome, int error = 0)
{
    TcpResult result;
    result.outcome = outcome;
    result.systemError = error;
    return result;
}

TcpResult socketError(int error)
{
    switch (error) {
    case ECONNRESET:
    case ECONNABORTED:
    case EPIPE:
        return resultFor(TcpOutcome::PeerReset, error);
    case ECONNREFUSED:
        return resultFor(TcpOutcome::ConnectionRefused, error);
    case ETIMEDOUT:
        return resultFor(TcpOutcome::TimedOut, error);
    default:
        return resultFor(TcpOutcome::Failed, error);
    }
}

std::int64_t monotonicMilliseconds()
{
    return std::chrono::duration_cast<Milliseconds>(Clock::now().time_since_epoch()).count();
}

TcpOutcome interrupted(std::int64_t deadline, const model::CancellationToken& cancellation)
{
    if (cancellation.is_cancelled())
        return TcpOutcome::Cancelled;
    if (monotonicMilliseconds() >= deadline)
        return TcpOutcome::TimedOut;
    return TcpOutcome::Success;
}

TcpResult waitReady(int fd, short events, std::int64_t deadline,
                    const model::CancellationToken& cancellation, std::atomic<Activity>* activity = nullptr)
{
    if (activity)
        activity->store(Activity::Waiting);
    TcpResult result;
    for (;;) {
        if (activity && activity->load() == Activity::Cancelled) {
            result.outcome = TcpOutcome::Cancelled;
            break;
        }

        result.outcome = interrupted(deadline, cancellation);
        if (result.outcome != TcpOutcome::Success)
            break;

        pollfd descriptor{fd, events, 0};
        const auto remaining = std::clamp<std::int64_t>(deadline - monotonicMilliseconds(), 0, 20);
        const int ready = ::poll(&descriptor, 1, static_cast<int>(remaining));
        if (ready > 0)
            break;
        if (ready < 0 && errno != EINTR) {
            result = socketError(errno);
            break;
        }
    }

    if (activity) {
        auto waiting = Activity::Waiting;
        if (!activity->compare_exchange_strong(waiting, Activity::Running))
            return resultFor(TcpOutcome::Cancelled);
    }
    if (result.outcome == TcpOutcome::Success)
        result.outcome = interrupted(deadline, cancellation);
    return result;
}

sockaddr_in endpoint(std::int64_t address, std::int64_t port)
{
    sockaddr_in value{};
    value.sin_family = AF_INET;
    value.sin_addr.s_addr = htonl(static_cast<std::uint32_t>(address));
    value.sin_port = htons(static_cast<std::uint16_t>(port));
    return value;
}

}

class NativeTcp::Socket {
public:
    Socket(int fd, bool listener) : fd(fd), listener(listener) {}
    ~Socket() { close(); }

    int close() noexcept
    {
        const auto owned = std::exchange(fd, -1);
        if (owned >= 0 && ::close(owned) < 0)
            return errno;
        return 0;
    }

    int fd;
    bool listener;
    std::int64_t deadline = 0;
    std::atomic<Activity> activity = Activity::Idle;
};
#else
class NativeTcp::Socket {};
#endif

NativeTcp::NativeTcp() = default;
NativeTcp::~NativeTcp() = default;

#if defined(__linux__)
TcpResult NativeTcp::publish(std::unique_ptr<Socket> socket, TcpResult result, std::int64_t deadline)
{
    std::lock_guard lock(mutex_);
    if (sockets_.size() < maximumSockets)
        result.handle = allocateHandle();
    if (result.handle == 0) {
        result = resultFor(TcpOutcome::Failed, EMFILE);
        result.cleanupError = socket->close();
        return result;
    }
    socket->deadline = deadline;
    sockets_.emplace(result.handle, std::move(socket));
    return result;
}
#endif

TcpOutcome NativeTcp::takeConnectedStream(std::int64_t handle, int& descriptor, std::int64_t& deadline)
{
    descriptor = -1;
    deadline = 0;
#if defined(__linux__)
    std::lock_guard lock(mutex_);
    const auto found = sockets_.find(handle);
    if (found == sockets_.end() || found->second->listener)
        return TcpOutcome::InvalidHandle;
    if (found->second->activity.load() != Activity::Idle)
        return TcpOutcome::Busy;

    auto& socket = *found->second;
    deadline = socket.deadline;
    descriptor = std::exchange(socket.fd, -1);
    sockets_.erase(found);
    return TcpOutcome::Success;
#else
    static_cast<void>(handle);
    return TcpOutcome::Unsupported;
#endif
}

TcpResult NativeTcp::invoke(const TcpRequest& request, const model::CancellationToken& cancellation)
{
#if !defined(__linux__)
    static_cast<void>(request);
    static_cast<void>(cancellation);
    TcpResult result;
    result.outcome = TcpOutcome::Unsupported;
    return result;
#else
    const auto operation = request.operation;
    if (operation == TcpOperation::DeadlineAfter) {
        if (request.subject < 1 || request.subject > maximumTimeout)
            return resultFor(TcpOutcome::InvalidRequest);
        TcpResult result;
        result.deadline = monotonicMilliseconds() + request.subject;
        return result;
    }
    if (operation == TcpOperation::OpenCount) {
        std::lock_guard lock(mutex_);
        TcpResult result;
        result.count = static_cast<std::int64_t>(sockets_.size());
        return result;
    }

    if (operation == TcpOperation::Close || operation == TcpOperation::CancelPending)
        return closeOrCancel(request);

    const auto deadline = request.deadline;
    const auto now = monotonicMilliseconds();
    if (deadline <= 0 || (deadline > now && deadline - now > maximumTimeout))
        return resultFor(TcpOutcome::InvalidRequest);

    const auto outcome = interrupted(deadline, cancellation);
    if (outcome != TcpOutcome::Success)
        return resultFor(outcome);

    if (operation == TcpOperation::Listen || operation == TcpOperation::Connect)
        return open(request, cancellation);
    return transfer(request, cancellation);
#endif
}

#if defined(__linux__)
TcpResult NativeTcp::closeOrCancel(const TcpRequest& request)
{
    std::unique_ptr<Socket> closing;
    {
        std::lock_guard lock(mutex_);
        const auto found = sockets_.find(request.subject);
        if (found == sockets_.end())
            return resultFor(TcpOutcome::InvalidHandle);
        auto& activity = found->second->activity;
        if (request.operation == TcpOperation::CancelPending) {
            auto waiting = Activity::Waiting;
            if (activity.compare_exchange_strong(waiting, Activity::Cancelled) || waiting == Activity::Cancelled)
                return {};
            return resultFor(TcpOutcome::Idle);
        }
        if (activity.load() != Activity::Idle)
            return resultFor(TcpOutcome::Busy);
        closing = std::move(found->second);
        sockets_.erase(found);
    }
    TcpResult result;
    result.cleanupError = closing->close();
    return result;
}

TcpResult NativeTcp::open(const TcpRequest& request, const model::CancellationToken& cancellation)
{
    const auto deadline = request.deadline;
    const bool listener = request.operation == TcpOperation::Listen;
    if (request.subject < 0 || request.subject > std::numeric_limits<std::uint32_t>::max() ||
        request.amount < (listener ? 0 : 1) || request.amount > std::numeric_limits<std::uint16_t>::max())
        return resultFor(TcpOutcome::InvalidRequest);
    auto socket = std::make_unique<Socket>(-1, listener);
    socket->fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP);
    if (socket->fd < 0)
        return socketError(errno);

    const auto failure = [&](TcpResult result) {
        result.cleanupError = socket->close();
        return result;
    };
    auto address = endpoint(request.subject, request.amount);
    const auto* rawAddress = reinterpret_cast<const sockaddr*>(&address);
    if (listener) {
        if (::bind(socket->fd, rawAddress, sizeof(address)) != 0 || ::listen(socket->fd, 16) != 0)
            return failure(socketError(errno));
        socklen_t length = sizeof(address);
        if (::getsockname(socket->fd, reinterpret_cast<sockaddr*>(&address), &length) != 0)
            return failure(socketError(errno));
    } else if (::connect(socket->fd, rawAddress, sizeof(address)) != 0) {
        const int error = errno;
        if (error != EINPROGRESS && error != EINTR)
            return failure(socketError(error));
        auto ready = waitReady(socket->fd, POLLOUT, deadline, cancellation);
        if (ready.outcome != TcpOutcome::Success)
            return failure(std::move(ready));

        int socketStatus = 0;
        socklen_t length = sizeof(socketStatus);
        if (::getsockopt(socket->fd, SOL_SOCKET, SO_ERROR, &socketStatus, &length) != 0)
            return failure(socketError(errno));
        if (socketStatus != 0)
            return failure(socketError(socketStatus));
    }

    const auto outcome = interrupted(deadline, cancellation);
    if (outcome != TcpOutcome::Success)
        return failure(resultFor(outcome));
    TcpResult result;
    result.address = ntohl(address.sin_addr.s_addr);
    result.port = ntohs(address.sin_port);
    return publish(std::move(socket), std::move(result), deadline);
}

TcpResult NativeTcp::transfer(const TcpRequest& request, const model::CancellationToken& cancellation)
{
    const auto operation = request.operation;
    const auto deadline = request.deadline;
    if (operation != TcpOperation::Accept && operation != TcpOperation::Read && operation != TcpOperation::Write)
        return resultFor(TcpOutcome::InvalidRequest);
    if (operation != TcpOperation::Accept &&
        (request.amount < 1 || request.amount > maximumBuffer || request.offset < 0))
        return resultFor(TcpOutcome::InvalidRequest);
    if (operation == TcpOperation::Write &&
        (std::cmp_greater(request.offset, request.bytes.size()) ||
         std::cmp_greater(request.amount, request.bytes.size() - static_cast<std::size_t>(request.offset))))
        return resultFor(TcpOutcome::InvalidRequest);

    Socket* socket;
    {
        std::lock_guard lock(mutex_);
        const auto found = sockets_.find(request.subject);
        if (found == sockets_.end() || found->second->listener != (operation == TcpOperation::Accept))
            return resultFor(TcpOutcome::InvalidHandle);
        socket = found->second.get();
        auto idle = Activity::Idle;
        if (!socket->activity.compare_exchange_strong(idle, Activity::Running))
            return resultFor(TcpOutcome::Busy);
    }
    struct Release {
        Socket& socket;
        ~Release() { socket.activity.store(Activity::Idle); }
    } release{*socket};

    TcpResult result;
    const auto chunk = static_cast<std::size_t>(std::min(request.amount, maximumChunk));
    std::unique_ptr<Socket> peer;
    if (operation == TcpOperation::Accept)
        peer = std::make_unique<Socket>(-1, false);
    else if (operation == TcpOperation::Read)
        result.bytes.resize(chunk);

    for (;;) {
        const auto outcome = interrupted(deadline, cancellation);
        if (outcome != TcpOutcome::Success)
            return resultFor(outcome);

        if (operation == TcpOperation::Accept) {
            sockaddr_in address{};
            socklen_t length = sizeof(address);
            peer->fd = ::accept4(socket->fd, reinterpret_cast<sockaddr*>(&address), &length,
                                 SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (peer->fd >= 0) {
                result.address = ntohl(address.sin_addr.s_addr);
                result.port = ntohs(address.sin_port);
                return publish(std::move(peer), std::move(result), deadline);
            }
        } else {
            const auto transferred = operation == TcpOperation::Read
                ? ::recv(socket->fd, result.bytes.data(), chunk, 0)
                : ::send(socket->fd, request.bytes.data() + request.offset, chunk, MSG_NOSIGNAL);
            if (transferred >= 0) {
                if (operation == TcpOperation::Write && transferred == 0)
                    return socketError(EIO);

                result.count = transferred;
                if (operation == TcpOperation::Read) {
                    result.bytes.resize(static_cast<std::size_t>(transferred));
                    if (transferred == 0)
                        result.outcome = TcpOutcome::EndOfStream;
                }
                return result;
            }
        }

        const int error = errno;
        if (error == EINTR)
            continue;
        if (error != EAGAIN && error != EWOULDBLOCK)
            return socketError(error);
        auto ready = waitReady(socket->fd, operation == TcpOperation::Write ? POLLOUT : POLLIN,
                               deadline, cancellation, &socket->activity);
        if (ready.outcome != TcpOutcome::Success)
            return ready;
    }
}
#endif

}
