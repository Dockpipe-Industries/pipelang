// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "NativeTcpCall.hpp"

#include <pipelang/model/cancellation.hpp>

#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

namespace pipelang::native_app_v19 {


enum class TcpOutcome : std::int64_t {
    Success, EndOfStream, TimedOut, Cancelled, PeerReset, ConnectionRefused,
    InvalidRequest, InvalidHandle, Busy, Idle, Failed, Unsupported
};

struct TcpResult {
    TcpOutcome outcome = TcpOutcome::Success;
    std::int64_t handle = 0;
    std::int64_t address = 0;
    std::int64_t port = 0;
    std::int64_t count = 0;
    std::int64_t deadline = 0;
    std::int64_t systemError = 0;
    std::int64_t cleanupError = 0;
    std::vector<std::uint8_t> bytes;
};

struct TcpRequest {
    TcpOperation operation;
    std::int64_t subject;
    std::int64_t amount;
    std::int64_t offset;
    std::int64_t deadline;
    std::span<const std::uint8_t> bytes;
};

class NativeTcp {
public:
    NativeTcp();
    ~NativeTcp();

    TcpResult invoke(const TcpRequest& request, const model::CancellationToken& cancellation);

    // On success ownership of the connected descriptor leaves this invocation's TCP table.
    TcpOutcome takeConnectedStream(std::int64_t handle, int& descriptor, std::int64_t& deadline);

private:
    class Socket;
    TcpResult publish(std::unique_ptr<Socket> socket, TcpResult result, std::int64_t deadline);
    TcpResult open(const TcpRequest& request, const model::CancellationToken& cancellation);
    TcpResult transfer(const TcpRequest& request, const model::CancellationToken& cancellation);
    TcpResult closeOrCancel(const TcpRequest& request);

    std::mutex mutex_;
    std::unordered_map<std::int64_t, std::unique_ptr<Socket>> sockets_;
};

}
