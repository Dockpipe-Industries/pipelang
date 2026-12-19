// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Snapshot.hpp"
#include "Limited.hpp"
#include <string_view>
#include <pipelang/model/hosted_session.hpp>

#include <cassert>
#include <iostream>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel station;

int main()
{
    limited::Session limitedSession(station);
    bool exhausted = false;
    try {
        (void)limitedSession.call_Read();
    } catch (const pipelang::model::ExecutionFailure& error) {
        exhausted = std::string_view(error.what()) == "source evaluation budget exceeded";
    }
    assert(exhausted);

    weather::Session session(station);
    const auto absentChannel = session.call_IsChannel(std::nullopt, {});
    assert(absentChannel.outcome == weather::Outcome::Success);
    assert(!std::get<0>(absentChannel.payload));
    const auto channel = session.call_IsChannel(17, {});
    assert(channel.outcome == weather::Outcome::Success);
    assert(std::get<0>(channel.payload));
    const auto accepted = session.call_Calibrate(17, "station", true, std::nullopt, {});
    assert(accepted.outcome == weather::Outcome::Success);
    assert(std::holds_alternative<std::monostate>(accepted.payload));
    const auto rejected = session.call_Calibrate(17, "station", true, weather::Type_ReadingError{"offline"}, {});
    assert(rejected.outcome == weather::Outcome::Failure);
    assert(std::get<1>(rejected.payload).field_detail == "offline");
    pipelang::model::CancellationSource stop;
    stop.cancel();
    const auto cancelled = session.call_Calibrate(17, "station", true, std::nullopt, stop.token());
    assert(cancelled.outcome == weather::Outcome::Cancelled);
    assert(std::get<1>(cancelled.payload).field_detail == "before calibration");

    const auto first = session.call_Read();
    assert(first.outcome == weather::Outcome::Success);

    const auto empty = session.call_Clear();
    const auto& cleared = std::get<0>(empty.payload);
    assert(cleared.field_readings.empty() && !cleared.field_latest);

    const auto& retained = std::get<0>(first.payload);
    std::vector<Sample> samples;
    assert(weather::Publication::collect_Read(retained, samples).is_success());
    assert(samples.size() == 1024);
    assert(samples.back().data.position.index == 1023);
    assert(samples.front().data.quality == Sample::Quality::Measured);
    assert(samples.front().label == "sample");

    auto invalidRows = retained;
    invalidRows.field_readings.front().field_label = "must not commit";
    invalidRows.field_readings.back().field_index = -1;
    assert(weather::Publication::collect_Read(invalidRows, samples).is_failure());
    invalidRows.field_readings.back().field_index = 65536;
    assert(weather::Publication::collect_Read(invalidRows, samples).is_failure());
    invalidRows.field_readings.back().field_index = 1;
    invalidRows.field_readings.back().field_quality = static_cast<weather::Type_Quality>(12);
    assert(weather::Publication::collect_Read(invalidRows, samples).is_failure());
    invalidRows.field_readings.back().field_quality = weather::Type_Quality::member_Missing;
    invalidRows.field_readings.push_back(retained.field_readings.front());
    assert(weather::Publication::collect_Read(invalidRows, samples).is_failure());
    assert(samples.size() == 1024 && samples.front().label == "sample");
    assert(weather::Publication::collect_Read(cleared, samples).is_success());
    assert(samples.empty());

    assert(retained.field_readings.size() == 1024);
    assert(retained.field_readings.front().field_label == "sample");
    assert(retained.field_latest->field_index == 1023);
    assert(retained.field_latest->field_quality == weather::Type_Quality::member_Measured);

    Sensor sensor;
    using Publisher = weather::Publication;
    assert(Publisher::publish_Read(retained, sensor).is_success());
    assert(sensor.mask() == 0x8000000000000001ULL && sensor.revision() == UINT64_MAX);
    assert(sensor.sample(1023) == 1023 && sensor.ready());
    auto malformed = retained;
    malformed.field_measurement.field_ready = false;
    malformed.field_readings.back().field_index = 1024;
    assert(Publisher::publish_Read(malformed, sensor).is_failure());
    assert(sensor.sample(1023) == 1023 && sensor.ready());
    malformed.field_readings.back().field_index = -1;
    assert(Publisher::publish_Read(malformed, sensor).is_failure());
    malformed.field_readings.clear();
    malformed.field_measurement.field_channel = 256;
    assert(Publisher::publish_Read(malformed, sensor).is_failure());

    std::thread foreign([&] {
        assert(Publisher::publish_Read(cleared, sensor).is_failure());
    });
    foreign.join();
    assert(sensor.sample(1023) == 1023 && sensor.ready());
    assert(Publisher::publish_Read(cleared, sensor).is_success());
    assert(sensor.sample(1023) == 0 && !sensor.ready());

    std::thread rejectedOwner([&] {
        const auto delivery = Publisher::call_Delta(session, sensor, {});
        assert(!delivery.response && delivery.publication.is_failure());
    });
    rejectedOwner.join();
    const auto before = Publisher::call_Delta(session, sensor, stop.token());
    assert(before.response->outcome == weather::Outcome::Cancelled && before.publication.is_success());
    assert(!sensor.ready());
    const auto prefix = Publisher::call_Delta(session, sensor, {});
    assert(prefix.response->outcome == weather::Outcome::Failure && prefix.publication.is_success());
    assert(std::get<1>(prefix.response->payload).field_detail == "read failed");
    assert(sensor.revision() == 1 && sensor.sample(4) == 4);
    const auto late = Publisher::call_Delta(session, sensor, {});
    assert(late.response->outcome == weather::Outcome::Cancelled && late.publication.is_success());
    assert(sensor.revision() == 2);
    const auto recovered = Publisher::call_Delta(session, sensor, {});
    assert(recovered.response->outcome == weather::Outcome::Success && recovered.publication.is_success());
    assert(sensor.revision() == 3);
    assert(std::get<1>(prefix.response->payload).field_progress.field_applied->field_measurement.field_revision == 1);

    weather::Session nativeSession(station);
    Sensor nativeSensor;
    std::stop_source requested;
    requested.request_stop();
    std::thread wrongOwner([&] {
        const auto refused = Publisher::invoke_Delta(nativeSession, nativeSensor, requested.get_token());
        assert(refused.issue == ReadingIssue::WrongThread && !refused.cancelled);
        assert(refused.message == "Reading requires the owning thread");
    });
    wrongOwner.join();
    const auto skipped = Publisher::invoke_Connect(nativeSession, nativeSensor, requested.get_token());
    assert(skipped.cancelled && !skipped.issue && skipped.message == "before connect");
    const auto unavailable = Publisher::invoke_Connect(nativeSession, nativeSensor, {});
    assert(unavailable.issue == ReadingIssue::Offline && unavailable.message == "offline");
    assert(!nativeSensor.ready());

    const auto early = Publisher::invoke_Delta(nativeSession, nativeSensor, requested.get_token());
    assert(early.cancelled && !early.issue && early.message == "before admission");
    assert(!nativeSensor.ready());
    const auto offline = Publisher::invoke_Delta(nativeSession, nativeSensor, {});
    assert(offline.issue == ReadingIssue::Offline && offline.message == "read failed");
    assert(!offline.cancelled && offline.samples.empty() && nativeSensor.revision() == 1);
    const auto interrupted = Publisher::invoke_Delta(nativeSession, nativeSensor, {});
    assert(interrupted.cancelled && !interrupted.issue && interrupted.message == "after read");
    assert(nativeSensor.revision() == 2);
    const auto reading = Publisher::invoke_Delta(nativeSession, nativeSensor, {});
    assert(!reading.cancelled && !reading.issue && nativeSensor.revision() == 3);
    assert(reading.samples.size() == 1 && reading.samples.front().label == "retained");
    assert(reading.samples.front().data.position.index == 4);

    const auto connected = Publisher::invoke_Connect(nativeSession, nativeSensor, {});
    assert(!connected.cancelled && !connected.issue && connected.message.empty());
    assert(nativeSensor.revision() == 3);

    const auto failed = session.call_Fault();
    const auto stopped = session.call_Cancel();
    assert(failed.outcome == weather::Outcome::Failure && std::get<1>(failed.payload).field_detail == "disconnected");
    assert(stopped.outcome == weather::Outcome::Cancelled && std::get<1>(stopped.payload).field_detail == "stopped");
    std::cout << "Typed nested report, retained list, empty optional and independent outcomes passed\n";
}
