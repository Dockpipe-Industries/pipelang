// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/tls/OwnedDuplex.hpp>

#include <algorithm>
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace pipelang::tls {

class ConnectedTcpTransport final : public pipelang::tls::OwnedDuplex {
public:
    ConnectedTcpTransport() = default;
    ~ConnectedTcpTransport() override
    {
        if (descriptor >= 0)
            ::close(descriptor);
    }

    pipelang::tls::IoResult read(std::span<std::byte> buffer,
                                  const pipelang::tls::Operation& operation) noexcept override
    {
        return transfer(POLLIN, operation, [&] { return ::recv(descriptor, buffer.data(), buffer.size(), 0); });
    }

    pipelang::tls::IoResult write(std::span<const std::byte> bytes,
                                   const pipelang::tls::Operation& operation) noexcept override
    {
        return transfer(POLLOUT, operation, [&] {
            return ::send(descriptor, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        });
    }

    std::int32_t descriptor = -1;

private:
    template<class Transfer>
    pipelang::tls::IoResult transfer(short event, const pipelang::tls::Operation& operation,
                                       Transfer transferBytes) noexcept
    {
        using pipelang::tls::Status;
        using namespace std::chrono_literals;
        for (;;) {
            if (const auto status = operation.check(); status != Status::Success)
                return {status};

            const auto count = transferBytes();
            if (count > 0)
                return {Status::Success, static_cast<std::size_t>(count)};
            if (count == 0)
                return {event == POLLIN ? Status::EndOfStream : Status::TransportFailed};
            if (errno == EINTR)
                continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK)
                return {Status::TransportFailed};

            pollfd pollDescriptor{descriptor, event, 0};
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
                operation.deadline - std::chrono::steady_clock::now());
            const auto delay = std::clamp(remaining, 0ms, 20ms);
            if (::poll(&pollDescriptor, 1, static_cast<int>(delay.count())) < 0 && errno != EINTR)
                return {Status::TransportFailed};
        }
    }
};

}
