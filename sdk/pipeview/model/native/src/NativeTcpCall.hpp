// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace pipelang::native_app_v19 {

enum class TcpOperation : std::int32_t {
    DeadlineAfter, Listen, Connect, Accept, Read, Write, CancelPending, Close, OpenCount
};

enum class TcpArgument { Subject, Amount, Offset, Deadline, Bytes, Cancellation };

struct TcpCallSpec {
    std::string_view name;
    TcpOperation operation;
    bool waits;
    std::initializer_list<TcpArgument> arguments;
};

inline constexpr TcpCallSpec tcpCalls[] = {
    {"DeadlineAfter", TcpOperation::DeadlineAfter, false, {TcpArgument::Subject}},
    {"Listen", TcpOperation::Listen, false,
     {TcpArgument::Subject, TcpArgument::Amount, TcpArgument::Deadline, TcpArgument::Cancellation}},
    {"Connect", TcpOperation::Connect, true,
     {TcpArgument::Subject, TcpArgument::Amount, TcpArgument::Deadline, TcpArgument::Cancellation}},
    {"Accept", TcpOperation::Accept, true, {TcpArgument::Subject, TcpArgument::Deadline, TcpArgument::Cancellation}},
    {"Read", TcpOperation::Read, true,
     {TcpArgument::Subject, TcpArgument::Amount, TcpArgument::Deadline, TcpArgument::Cancellation}},
    {"Write", TcpOperation::Write, true,
     {TcpArgument::Subject, TcpArgument::Bytes, TcpArgument::Offset, TcpArgument::Amount,
      TcpArgument::Deadline, TcpArgument::Cancellation}},
    {"CancelPending", TcpOperation::CancelPending, false, {TcpArgument::Subject}},
    {"Close", TcpOperation::Close, false, {TcpArgument::Subject}},
    {"OpenCount", TcpOperation::OpenCount, false, {}},
};

inline const TcpCallSpec* findTcpCall(std::string_view name)
{
    for (const auto& call : tcpCalls) {
        if (call.name == name)
            return &call;
    }
    return nullptr;
}

inline bool tcpWaits(TcpOperation operation)
{
    for (const auto& call : tcpCalls) {
        if (call.operation == operation)
            return call.waits;
    }
    return false;
}

}
