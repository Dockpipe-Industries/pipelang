// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryStream.h"

#include <pipelang/model/result.hpp>

#include <array>
#include <bit>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
void require(bool condition, std::string_view message)
{
    if (!condition)
        throw std::runtime_error(std::string(message));
}

struct Fixture {
    int configured = 0;
    int toggles = 0;
    int writes = 0;
    int closes = 0;
    int borrowedWrites = 0;
    const float *expectedData = nullptr;
    std::size_t expectedLength = 0;
    bool cancelBorrowed = false;
    std::function<void(std::stop_token)> duringBorrowed;
    bool enabled = false;
    bool failWrite = false;
    bool cancelWrite = false;
    bool failClose = false;
    std::vector<float> copied;
    std::function<void(std::stop_token)> duringWrite;
};

class CustomPort final : public flow::Port {
public:
    explicit CustomPort(std::shared_ptr<Fixture> fixture) : m_fixture(std::move(fixture)) {}

    flow::Reply<flow::Observation> configure(const flow::Configuration &configuration, std::stop_token) override
    {
        ++m_fixture->configured;
        m_fixture->enabled = configuration.enabled();
        return flow::Reply<flow::Observation>::Success({configuration.enabled(), configuration.rate()});
    }

    flow::Status setEnabled(bool enabled, std::stop_token) override
    {
        ++m_fixture->toggles;
        m_fixture->enabled = enabled;
        return flow::Status::Success({});
    }

    flow::Reply<std::uint32_t> write(std::span<const float> samples, std::stop_token token) override
    {
        ++m_fixture->writes;
        m_fixture->copied.assign(samples.begin(), samples.end());
        if (m_fixture->duringWrite)
            m_fixture->duringWrite(token);
        if (m_fixture->failWrite)
            return flow::Reply<std::uint32_t>::Failure(flow::FaultCode::BackendProtocol, "write refused exactly");
        if (m_fixture->cancelWrite)
            return flow::Reply<std::uint32_t>::Cancelled("write cancelled exactly");
        return flow::Reply<std::uint32_t>::Success(std::numeric_limits<std::uint32_t>::max());
    }

    flow::Reply<std::uint32_t> writeBorrowed(std::span<const float> samples, std::stop_token token) override
    {
        ++m_fixture->borrowedWrites;
        require(samples.data() == m_fixture->expectedData && samples.size() == m_fixture->expectedLength,
            "Borrowed span copied the caller data or changed its length");
        require(samples.front() == 0.25f && samples.back() == -0.5f,
            "Borrowed span changed its boundary samples");
        if (m_fixture->duringBorrowed)
            m_fixture->duringBorrowed(token);
        if (m_fixture->cancelBorrowed)
            return flow::Reply<std::uint32_t>::Cancelled("borrowed write cancelled exactly");
        return flow::Reply<std::uint32_t>::Success(static_cast<std::uint32_t>(samples.size()));
    }

    flow::Status close() override
    {
        ++m_fixture->closes;
        if (m_fixture->failClose)
            return flow::Status::Failure(flow::FaultCode::BackendProtocol, "close refused exactly");
        return flow::Status::Success({});
    }

private:
    std::shared_ptr<Fixture> m_fixture;
};

void verifyRejectedInput(const flow::Configuration &configuration, std::span<const float> samples, bool stale)
{
    auto fixture = std::make_shared<Fixture>();
    fixture->expectedData = samples.data();
    fixture->expectedLength = samples.size();
    flow::Stream stream(std::make_unique<CustomPort>(fixture));
    require(stream.configure(configuration).succeeded(), "Negative fixture configuration failed");
    require(stream.submitBorrowed(samples).succeeded(), "Negative fixture failed to retain its earlier ticket");
    bool rejected = false;
    try {
        if (stale)
            (void)stream.submitStale(samples);
        else
            (void)stream.submitAltered(samples);
    } catch (const pipelang::model::ExecutionFailure &error) {
        require(std::string_view(error.what()).find("stale or altered synchronous hosted input") != std::string_view::npos,
            "Borrowed input rejection lost its transport diagnostic");
        rejected = true;
    }
    require(rejected && fixture->borrowedWrites == 1,
        "Stale ticket or altered length entered the injected host port");
}

}

int main()
{
    try {
        const auto invalid = flow::Configuration::create(0, true);
        require(!invalid.succeeded() && invalid.error() == flow::FaultCode::InvalidConfiguration,
            "Checked record factory admitted an invalid rate");
        const auto configured = flow::Configuration::create(48000, true);
        require(configured.succeeded() && configured.value().rate() == 48000 && configured.value().enabled(),
            "Checked configuration factory/getters changed values");
        auto fixture = std::make_shared<Fixture>();
        flow::Stream stream(std::make_unique<CustomPort>(fixture));
        const auto premature = stream.setEnabled(true);
        require(!premature.succeeded() && premature.error() == flow::FaultCode::NotInitialized && fixture->toggles == 0,
            "Unconfigured bool input reached the callback");
        const auto state = stream.configure(configured.value());
        require(state.succeeded() && state.value().active && state.value().accepted == 48000
                && fixture->configured == 1 && fixture->enabled,
            "Configuration reference or public bool/integer record members were projected incorrectly");
        require(stream.setEnabled(false).succeeded() && !fixture->enabled && fixture->toggles == 1,
            "Bool input did not reach its renamed callback");
        std::array<float, 4> samples{0.25f, -0.5f, 1.0f, -0.0f};
        const auto result = stream.submit(samples);
        require(result.succeeded() && result.value() == std::numeric_limits<std::uint32_t>::max(),
            "Scalar Result<int> was narrowed instead of projected to uint32_t");
        require(fixture->copied.size() == 4 && fixture->copied[0] == 0.25f && fixture->copied[1] == -0.5f
                && fixture->copied[2] == 1.0f && std::bit_cast<std::uint32_t>(fixture->copied[3]) == 0x80000000U,
            "Array<float32> did not reach the synchronous const float span unchanged");
        samples[0] = 99.0f;
        require(fixture->copied[0] == 0.25f, "Provider's owned sample copy aliased the caller buffer");
        fixture->failWrite = true;
        const auto failure = stream.submit(samples);
        require(!failure.succeeded() && !failure.cancelled() && failure.error() == flow::FaultCode::BackendProtocol
                && failure.message() == "write refused exactly", "Renamed callback lost its typed failure");
        fixture->failWrite = false;
        std::stop_source stop;
        fixture->duringWrite = [&](std::stop_token token) {
            require(token == stop.get_token(), "Span callback lost the caller cancellation token");
            stop.request_stop();
            fixture->cancelWrite = true;
        };
        const auto cancelled = stream.submit(samples, stop.get_token());
        require(cancelled.cancelled() && !cancelled.error() && cancelled.message() == "write cancelled exactly",
            "Span callback cancellation was not preserved");
        fixture->duringWrite = {};
        fixture->cancelWrite = false;
        // The original address must survive a block larger than one MiB.
        std::vector<float> largeSamples(262145, 0.125f);
        largeSamples.front() = 0.25f;
        largeSamples.back() = -0.5f;
        fixture->expectedData = largeSamples.data();
        fixture->expectedLength = largeSamples.size();
        const auto borrowed = stream.submitBorrowed(largeSamples);
        require(borrowed.succeeded() && borrowed.value() == largeSamples.size() && fixture->borrowedWrites == 1,
            "Borrowed input did not exceed the owned collection ceiling without copying");
        std::stop_source beforeBorrow;
        beforeBorrow.request_stop();
        const auto cancelledBeforeBorrow = stream.submitBorrowed(largeSamples, beforeBorrow.get_token());
        require(cancelledBeforeBorrow.cancelled() && !cancelledBeforeBorrow.error()
                && cancelledBeforeBorrow.message() == "Stream operation cancelled before admission"
                && fixture->borrowedWrites == 1,
            "Pre-cancelled borrowed input entered the host port");
        std::stop_source duringBorrow;
        fixture->duringBorrowed = [&](std::stop_token token) {
            require(token == duringBorrow.get_token(), "Borrowed callback lost cancellation identity");
            duringBorrow.request_stop();
            fixture->cancelBorrowed = true;
        };
        const auto cancelledBorrow = stream.submitBorrowed(largeSamples, duringBorrow.get_token());
        require(cancelledBorrow.cancelled() && !cancelledBorrow.error()
                && cancelledBorrow.message() == "borrowed write cancelled exactly" && fixture->borrowedWrites == 2,
            "Borrowed callback cancellation was not preserved");
        fixture->duringBorrowed = {};
        fixture->cancelBorrowed = false;
        require(stream.submitBorrowed(largeSamples).succeeded() && fixture->borrowedWrites == 3,
            "Borrowed input lifetime was not released after cancellation");
        verifyRejectedInput(configured.value(), largeSamples, true);
        verifyRejectedInput(configured.value(), largeSamples, false);
        fixture->failClose = true;
        const auto refusedClose = stream.close();
        require(!refusedClose.succeeded() && refusedClose.message() == "close refused exactly"
                && stream.submit(samples).succeeded(), "Failed close retired source-owned configuration");
        fixture->failClose = false;
        require(stream.close().succeeded() && stream.close().succeeded() && fixture->closes == 2,
            "Port-only owner repeated successful close or failed to retry");
        const auto closed = stream.submit(samples);
        require(!closed.succeeded() && closed.error() == flow::FaultCode::NotInitialized,
            "Closed stream still entered the value callback");
        require(state.value().active && state.value().accepted == 48000,
            "Subsequent operations mutated the returned public-member record");
        std::cout << "Generic stream projection preserves factories, members, renamed callbacks and spans.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
