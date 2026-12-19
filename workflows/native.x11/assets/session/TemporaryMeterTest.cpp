// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryMeter.h"

#include <cassert>
#include <stdexcept>
#include <thread>

int main()
{
    using namespace instrument;
    Meter meter(Calibration{2.0f});
    Meter other(Calibration{4.0f});
    assert(meter.measure({}).message() == "missing reader");
    assert(meter.first({}).message() == "no readings");

    std::weak_ptr<int> retained;
    {
        auto marker = std::make_shared<int>(7);
        retained = marker;
        Reader reader = [marker, &meter, &other](float offset) {
            assert(marker.use_count() == 1);
            assert(offset == 2.0f);
            assert(meter.measure({}).message() == "already reading");
            assert(meter.first({}).message() == "already reading");
            std::thread foreign([&] {
                assert(meter.measure({}).message() == "foreign owner");
                assert(meter.first({}).message() == "foreign owner");
            });
            foreign.join();
            const auto nested = other.measure([](float value) { return Reading<float>::Success(value); });
            return Reading<float>::Success(offset + nested.value().value());
        };
        marker.reset();
        assert(meter.measure(reader).value().value() == 6.0f);
    }
    assert(retained.expired());
    const auto missing = meter.measure([](float) { return Reading<float>::Success(-1.0f); });
    assert(missing.succeeded() && !missing.value());
    const auto stopped = meter.measure([](float) { return Reading<float>::Cancelled("stop"); });
    assert(stopped.cancelled() && stopped.message() == "stop");
    const auto failed = meter.measure([](float) { return Reading<float>::Failure("read failed"); });
    assert(!failed.succeeded() && !failed.cancelled() && failed.message() == "read failed");
    const auto fault = meter.measure([](float) -> Reading<float> { throw std::runtime_error("fault"); });
    assert(!fault.succeeded() && fault.message() == "fault");
    assert(meter.first({{5.0f}}).value() == 5.0f);
    const auto recovered = meter.measure([](float value) { return Reading<float>::Success(value); });
    assert(recovered.value().value() == 2.0f);
}
