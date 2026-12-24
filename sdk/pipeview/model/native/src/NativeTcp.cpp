// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeTcp.hpp"

#include <pipelang/model/byte_buffer.hpp>

#include <algorithm>
#include <cerrno>
#include <utility>

#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
#include <atomic>
#include <chrono>
#include <limits>
#include <pipelang/native/SocketPlatform.hpp>
#include <optional>
#include <vector>
#endif

namespace pipelang::native_app_v19 {

bool TcpRequest::validTransferRange() const
{
    if (amount < 1 || std::cmp_greater(amount, model::maximumByteBufferBytes) || offset < 0)
        return false;

    if (operation != TcpOperation::Write)
        return true;

    return std::cmp_less_equal(offset, bytes.size()) &&
           std::cmp_less_equal(amount, bytes.size() - static_cast<std::size_t>(offset));
}

void TcpRequest::stageWrite(std::vector<std::uint8_t>& storage)
{
    if (!validTransferRange()) {
        // The worker must reject the original range without retaining the caller's memory.
        bytes = {};
        return;
    }

    const auto count = std::min(amount, maximumTcpChunk);
    const auto chunk = bytes.subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(count));
    storage.assign(chunk.begin(), chunk.end());
    bytes = storage;
    offset = 0;
    amount = count;
}

#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
namespace {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;
constexpr std::int64_t maximumTimeout = 86'400'000;
constexpr std::size_t maximumSockets = 128;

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

        const auto remaining = std::clamp<std::int64_t>(deadline - monotonicMilliseconds(), 0, 20);
        const int ready = sockets::wait(fd, events, static_cast<int>(remaining));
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
        if (owned >= 0 && sockets::closeStream(owned) < 0)
            return errno;
        return 0;
    }

    int fd;
    bool listener;
    std::int64_t deadline = 0;
    std::atomic<Activity> activity = Activity::Idle;
};

// A reserved table entry stays invisible until publication. Keep the slot
// reserved until its descriptor has closed on every failure path.
class NativeTcp::PendingSocket {
public:
    PendingSocket(NativeTcp& owner, bool listener) : owner_(owner)
    {
        std::lock_guard lock(owner_.mutex_);
        if (owner_.sockets_.size() >= maximumSockets)
            return;
        const auto handle = allocateHandle();
        if (handle == 0)
            return;

        auto socket = std::make_unique<Socket>(-1, listener);
        slot_ = &owner_.sockets_.emplace(handle, nullptr).first->second;
        socket_ = std::move(socket);
        handle_ = handle;
    }

    PendingSocket(const PendingSocket&) = delete;
    PendingSocket& operator=(const PendingSocket&) = delete;

    ~PendingSocket()
    {
        if (!socket_)
            return;
        socket_.reset();
        std::lock_guard lock(owner_.mutex_);
        owner_.sockets_.erase(handle_);
    }

    explicit operator bool() const { return socket_ != nullptr; }
    Socket& socket() { return *socket_; }

    TcpResult publish(TcpResult result, std::int64_t deadline)
    {
        std::lock_guard lock(owner_.mutex_);
        socket_->deadline = deadline;
        *slot_ = std::move(socket_);
        result.handle = handle_;
        return result;
    }

private:
    NativeTcp& owner_;
    std::int64_t handle_ = 0;
    std::unique_ptr<Socket>* slot_ = nullptr;
    std::unique_ptr<Socket> socket_;
};
#else
class NativeTcp::Socket {};
#endif

NativeTcp::NativeTcp() = default;
NativeTcp::~NativeTcp() = default;

TcpOutcome NativeTcp::takeConnectedStream(std::int64_t handle, int& descriptor, std::int64_t& deadline)
{
    descriptor = -1;
    deadline = 0;
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
    std::lock_guard lock(mutex_);
    const auto found = sockets_.find(handle);
    if (found == sockets_.end() || !found->second || found->second->listener)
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
#if !defined(__linux__) && !defined(__APPLE__) && !defined(_WIN32)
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
        result.count = std::ranges::count_if(sockets_, [](const auto& entry) { return entry.second != nullptr; });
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

#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
TcpResult NativeTcp::closeOrCancel(const TcpRequest& request)
{
    std::lock_guard lock(mutex_);
    const auto found = sockets_.find(request.subject);
    if (found == sockets_.end() || !found->second)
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

    TcpResult result;
    result.cleanupError = found->second->close();
    sockets_.erase(found);
    return result;
}

TcpResult NativeTcp::open(const TcpRequest& request, const model::CancellationToken& cancellation)
{
    const auto deadline = request.deadline;
    const bool listener = request.operation == TcpOperation::Listen;
    if (request.subject < 0 || request.subject > std::numeric_limits<std::uint32_t>::max() ||
        request.amount < (listener ? 0 : 1) || request.amount > std::numeric_limits<std::uint16_t>::max())
        return resultFor(TcpOutcome::InvalidRequest);
    PendingSocket pending(*this, listener);
    if (!pending)
        return socketError(EMFILE);
    auto* socket = &pending.socket();
    socket->fd = sockets::openStream();
    if (socket->fd < 0)
        return socketError(errno);

    const auto failure = [&](TcpResult result) {
        result.cleanupError = socket->close();
        return result;
    };
    auto address = endpoint(request.subject, request.amount);
    const auto* rawAddress = reinterpret_cast<const sockaddr*>(&address);
    if (listener) {
#ifdef _WIN32
        // Windows SO_REUSEADDR can steal an active listener's address.
        const int exclusive = 1;
        if (::setsockopt(socket->fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
            reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0)
            return failure(socketError(sockets::lastError()));
#else
        // A graceful close of a connected peer can leave TIME_WAIT behind.
        // Allow a restart on that endpoint while retaining a single live listener.
        const int reuse = 1;
        if (::setsockopt(socket->fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0)
            return failure(socketError(errno));
#endif
        if (::bind(socket->fd, rawAddress, sizeof(address)) != 0 || ::listen(socket->fd, 16) != 0)
            return failure(socketError(sockets::lastError()));
        socklen_t length = sizeof(address);
        if (::getsockname(socket->fd, reinterpret_cast<sockaddr*>(&address), &length) != 0)
            return failure(socketError(sockets::lastError()));
    } else if (::connect(socket->fd, rawAddress, sizeof(address)) != 0) {
        const int error = sockets::lastError();
        if (error != EINPROGRESS && error != EINTR && error != EWOULDBLOCK)
            return failure(socketError(error));
        auto ready = waitReady(socket->fd, POLLOUT, deadline, cancellation);
        if (ready.outcome != TcpOutcome::Success)
            return failure(std::move(ready));

        int socketStatus = 0;
        socklen_t length = sizeof(socketStatus);
        if (::getsockopt(socket->fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&socketStatus), &length) != 0)
            return failure(socketError(sockets::lastError()));
        if (socketStatus != 0)
            return failure(socketError(sockets::normalize(socketStatus)));
    }

    const auto outcome = interrupted(deadline, cancellation);
    if (outcome != TcpOutcome::Success)
        return failure(resultFor(outcome));
    TcpResult result;
    result.address = ntohl(address.sin_addr.s_addr);
    result.port = ntohs(address.sin_port);
    return pending.publish(result, deadline);
}

TcpResult NativeTcp::transfer(const TcpRequest& request, const model::CancellationToken& cancellation)
{
    const auto operation = request.operation;
    const auto deadline = request.deadline;
    if (operation != TcpOperation::Accept && operation != TcpOperation::Read && operation != TcpOperation::Write)
        return resultFor(TcpOutcome::InvalidRequest);
    if (operation != TcpOperation::Accept && !request.validTransferRange())
        return resultFor(TcpOutcome::InvalidRequest);

    if (operation == TcpOperation::Read && !request.prepareReadBuffer)
        return resultFor(TcpOutcome::InvalidRequest);

    Socket* socket;
    {
        std::lock_guard lock(mutex_);
        const auto found = sockets_.find(request.subject);
        if (found == sockets_.end() || !found->second || found->second->listener != (operation == TcpOperation::Accept))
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
    const auto chunk = static_cast<std::size_t>(std::min(request.amount, maximumTcpChunk));
    std::optional<PendingSocket> peer;
    std::vector<std::uint8_t> preview;
    std::span<std::uint8_t> readBuffer;
    if (operation == TcpOperation::Accept) {
        peer.emplace(*this, false);
        if (!*peer)
            return socketError(EMFILE);
    } else if (operation == TcpOperation::Read) {
        preview.resize(chunk);
    }

    for (;;) {
        const auto outcome = interrupted(deadline, cancellation);
        if (outcome != TcpOutcome::Success)
            return resultFor(outcome);

        if (operation == TcpOperation::Accept) {
            sockaddr_in address{};
            socklen_t length = sizeof(address);
            peer->socket().fd = sockets::acceptStream(socket->fd, reinterpret_cast<sockaddr*>(&address), &length);
            if (peer->socket().fd >= 0) {
                result.address = ntohl(address.sin_addr.s_addr);
                result.port = ntohs(address.sin_port);
                return peer->publish(result, deadline);
            }
        } else if (operation == TcpOperation::Read) {
            if (readBuffer.empty()) {
                // Size the admitted block to the available bytes. The sole
                // reader leaves them queued until the destination is ready.
                const auto available = sockets::receive(socket->fd, preview.data(), preview.size(), MSG_PEEK);
                if (available == 0)
                    return resultFor(TcpOutcome::EndOfStream);
                if (available > 0) {
                    const auto size = static_cast<std::size_t>(available);
                    readBuffer = request.prepareReadBuffer(size);
                    if (readBuffer.size() != size)
                        return socketError(ENOBUFS);
                    continue;
                }
            } else {
                const auto transferred = sockets::receive(socket->fd, readBuffer.data(), readBuffer.size(), 0);
                if (transferred == 0)
                    return resultFor(TcpOutcome::EndOfStream);
                if (transferred > 0) {
                    result.count = transferred;
                    return result;
                }
            }
        } else {
            const auto transferred = sockets::send(socket->fd, request.bytes.data() + request.offset, chunk);
            if (transferred == 0)
                return socketError(EIO);
            if (transferred > 0) {
                result.count = transferred;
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
