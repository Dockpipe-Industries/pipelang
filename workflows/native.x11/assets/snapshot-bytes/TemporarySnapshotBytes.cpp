// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporarySnapshotBytes.hpp"

#include <pipelang/model/byte_buffer.hpp>

#include <cassert>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>
#include <vector>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel snapshot_bytes_receiver;

int main()
{
    using Bytes = std::vector<std::uint8_t>;
    using Result = snapshot_bytes::Snapshot;
    static_assert(std::is_same_v<std::variant_alternative_t<0, decltype(Result::payload)>, Bytes>);

    std::optional<Result> retainedResult;
    {
        snapshot_bytes::Session session(snapshot_bytes_receiver);
        assert(std::get<0>(session.call_Read().payload).empty());
        Bytes input{0, 128, 255, 0, 17};
        const auto expected = input;
        const auto stored = session.call_Store(input, {});
        assert(stored.outcome == snapshot_bytes::Outcome::Success);
        assert(std::get<0>(stored.payload) == expected);
        input.assign(3, 7);
        retainedResult = session.call_Read();
        assert(std::get<0>(retainedResult->payload) == expected);

        pipelang::model::CancellationSource cancellation;
        cancellation.cancel();
        const auto cancelled = session.call_Store(input, cancellation.token());
        assert(cancelled.outcome == snapshot_bytes::Outcome::Cancelled);
        assert(std::get<1>(cancelled.payload).field_Message == "before store");
        assert(std::get<0>(session.call_Read().payload) == expected);
        const auto rejected = session.call_Reject(input);
        assert(rejected.outcome == snapshot_bytes::Outcome::Failure);
        assert(std::get<1>(rejected.payload).field_Message == "rejected");
        assert(std::get<0>(session.call_Read().payload) == expected);

        Bytes maximum(pipelang::model::maximumByteBufferBytes, 255);
        maximum.front() = 0;
        assert(std::get<0>(session.call_Store(maximum, {}).payload) == maximum);
        maximum.push_back(0);
        bool refused = false;
        try {
            (void)session.call_Store(maximum, {});
        } catch (const pipelang::model::ExecutionFailure& error) {
            refused = std::string_view(error.what()) == "byte buffer limit exceeded";
        }
        assert(refused);
        Bytes large(4 * 1024 * 1024, 53);
        assert(session.call_Measure(large, cancellation.token()).outcome == snapshot_bytes::Outcome::Cancelled);
        assert(session.call_Measure({}, {}).outcome == snapshot_bytes::Outcome::Failure);
        const auto measured = session.call_Measure(large, {});
        assert(measured.outcome == snapshot_bytes::Outcome::Success);
        assert(std::get<0>(measured.payload) == 4 * 1024 * 1024);
        const auto denied = session.call_MeasureWith(large, input, 1, cancellation.token());
        assert(denied.outcome == snapshot_bytes::Outcome::Cancelled);
        assert(std::get<1>(denied.payload).field_Message == "before measure");
        const auto outside = session.call_MeasureWith(large, input, -1, {});
        assert(outside.outcome == snapshot_bytes::Outcome::Failure);
        assert(std::get<1>(outside.payload).field_Message == "outside input");
        refused = false;
        try {
            (void)session.call_MeasureWith(large, maximum, 0, {});
        } catch (const pipelang::model::ExecutionFailure& error) {
            refused = std::string_view(error.what()) == "byte buffer limit exceeded";
        }
        assert(refused);
        maximum.pop_back();
        assert(std::get<0>(session.call_Read().payload) == maximum);
        const auto mixed = session.call_MeasureWith(large, input, 17, {});
        assert(mixed.outcome == snapshot_bytes::Outcome::Success);
        assert(std::get<0>(mixed.payload) == 4 * 1024 * 1024 - 17);
        input.clear();
        assert(std::get<0>(session.call_Read().payload) == Bytes(3, 7));
        assert(std::get<0>(session.call_Store({}, {}).payload).empty());
    }
    assert(std::get<0>(retainedResult->payload) == Bytes({0, 128, 255, 0, 17}));
}
