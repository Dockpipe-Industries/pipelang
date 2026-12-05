// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/tls/OwnedDuplex.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace fixture {

using namespace pipelang::tls;

class SocketTransport final : public OwnedDuplex {
public:
    explicit SocketTransport(int fd) : fd_(fd) { ++active; }
    ~SocketTransport() override {
        ::close(fd_);
        --active;
    }

    IoResult read(std::span<std::byte> buffer, const Operation& operation) noexcept override {
        return transfer(POLLIN, operation, [&] {
            return recv(fd_, buffer.data(), std::min(buffer.size(), FragmentBytes), MSG_DONTWAIT);
        });
    }

    IoResult write(std::span<const std::byte> buffer, const Operation& operation) noexcept override {
        return transfer(POLLOUT, operation, [&] {
            return send(fd_, buffer.data(), std::min(buffer.size(), FragmentBytes),
                        MSG_DONTWAIT | MSG_NOSIGNAL);
        });
    }

    static inline std::atomic<int> active{0};

private:
    template<class Transfer>
    IoResult transfer(short event, const Operation& operation, Transfer transferBytes) noexcept {
        using namespace std::chrono_literals;
        for (;;) {
            if (const auto status = operation.check(); status != Status::Success)
                return {status};
            pollfd descriptor{fd_, event, 0};
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
                operation.deadline - std::chrono::steady_clock::now());
            const int ready = poll(&descriptor, 1, std::clamp(remaining, 0ms, 5ms).count());
            if (ready < 0 && errno != EINTR)
                return {Status::TransportFailed};
            if (ready <= 0)
                continue;
            if (const auto status = operation.check(); status != Status::Success)
                return {status};

            const auto count = transferBytes();
            if (count > 0)
                return {Status::Success, static_cast<std::size_t>(count)};
            if (count == 0)
                return {event == POLLIN ? Status::EndOfStream : Status::TransportFailed};
            if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
                return {Status::TransportFailed};
        }
    }

    static constexpr std::size_t FragmentBytes = 733;
    int fd_;
};

}
