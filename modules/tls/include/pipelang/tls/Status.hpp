// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

namespace pipelang::tls {

enum class Status {
    Success,
    EndOfStream,
    Cancelled,
    TimedOut,
    InvalidArgument,
    InvalidCredentials,
    ProviderUnsupported,
    NoSharedGroup,
    ProtocolMismatch,
    PeerVerificationFailed,
    HandshakeFailed,
    TransportFailed,
    Truncated,
    Closed,
    InputLimit,
    DigestUnavailable
};

}
