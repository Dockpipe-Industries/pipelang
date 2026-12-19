// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Only the injected provider is implemented here; Session policy is PipeLang-owned.
#include "TemporarySession.h"

#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {
using meter::FaultCode;
using meter::Limit;
using meter::Port;
using meter::Reading;
using meter::Reply;
using meter::Session;
using meter::Status;

void require(bool condition, std::string_view message)
{
    if (!condition)
        throw std::runtime_error(std::string(message));
}

template<class T>
void failure(const Reply<T> &result, FaultCode code, std::string_view message)
{
    require(!result.succeeded() && !result.cancelled() && result.error() == code && result.message() == message,
        "Session changed a failure outcome, typed cause or diagnostic");
}

template<class T>
void cancelled(const Reply<T> &result, std::string_view message)
{
    require(result.cancelled() && !result.succeeded() && !result.error() && result.message() == message,
        "Session changed a cancellation outcome or diagnostic");
}

struct Fixture {
    enum class Mode { Success, Failure, Cancelled };
    Mode initialization = Mode::Success;
    Mode reading = Mode::Success;
    Mode shutdown = Mode::Success;
    int initializations = 0;
    int reads = 0;
    int shutdowns = 0;
    bool destroyed = false;
    std::thread::id destroyedOn;
    std::function<void()> duringDestruction;
    std::string label = "first snapshot";
    meter::Calibration calibration{1.25f, -0.125f};
    std::vector<std::int32_t> samples{-7, 0, 2147483647};
    std::vector<meter::Calibration> history{{0.5f, -2.0f}, {4.0f, 1.75f}};
    std::function<void(std::stop_token)> duringInitialize;
    std::function<void(std::stop_token)> duringRead;
};

class CustomPort final : public Port {
public:
    explicit CustomPort(std::shared_ptr<Fixture> fixture) : m_fixture(std::move(fixture)) {}
    ~CustomPort() override
    {
        m_fixture->destroyedOn = std::this_thread::get_id();
        m_fixture->destroyed = true;
        if (m_fixture->duringDestruction)
            m_fixture->duringDestruction();
    }

    Status initialize(std::stop_token token) override
    {
        ++m_fixture->initializations;
        if (m_fixture->duringInitialize)
            m_fixture->duringInitialize(token);
        if (m_fixture->initialization == Fixture::Mode::Failure)
            return Status::Failure(FaultCode::BackendProtocol, "initialize refused exactly");
        if (m_fixture->initialization == Fixture::Mode::Cancelled)
            return Status::Cancelled("initialize cancelled exactly");
        return Status::Success({});
    }

    Reply<Reading> read(std::int32_t id, std::stop_token token) override
    {
        ++m_fixture->reads;
        if (m_fixture->duringRead)
            m_fixture->duringRead(token);
        if (m_fixture->reading == Fixture::Mode::Failure)
            return Reply<Reading>::Failure(FaultCode::BackendProtocol, "read refused exactly");
        if (m_fixture->reading == Fixture::Mode::Cancelled)
            return Reply<Reading>::Cancelled("read cancelled exactly");
        return Reply<Reading>::Success(Reading(id, m_fixture->label, m_fixture->calibration,
            m_fixture->samples, m_fixture->history));
    }

    Status shutdown() override
    {
        ++m_fixture->shutdowns;
        if (m_fixture->shutdown == Fixture::Mode::Failure)
            return Status::Failure(FaultCode::BackendProtocol, "shutdown refused exactly");
        if (m_fixture->shutdown == Fixture::Mode::Cancelled)
            return Status::Cancelled("shutdown cancelled exactly");
        return Status::Success({});
    }

private:
    std::shared_ptr<Fixture> m_fixture;
};

std::unique_ptr<Port> backend(const std::shared_ptr<Fixture> &fixture)
{
    return std::make_unique<CustomPort>(fixture);
}

void admissionAndSnapshots()
{
    auto fixture = std::make_shared<Fixture>();
    Limit options(3);
    Session session(options, backend(fixture));
    options = Limit(1);
    std::stop_source stop;
    stop.request_stop();
    failure(session.read(-1), FaultCode::NotInitialized, "Session is not initialized");
    cancelled(session.read(-1, stop.get_token()), "Session operation cancelled before admission");
    cancelled(session.initialize(stop.get_token()), "Session operation cancelled before admission");
    require(fixture->initializations == 0 && fixture->reads == 0, "Rejected admission entered the custom port");
    fixture->initialization = Fixture::Mode::Failure;
    failure(session.initialize(), FaultCode::BackendProtocol, "initialize refused exactly");
    fixture->initialization = Fixture::Mode::Cancelled;
    cancelled(session.initialize(), "initialize cancelled exactly");
    fixture->initialization = Fixture::Mode::Success;
    require(session.initialize().succeeded() && session.initialize().succeeded()
            && fixture->initializations == 3 && fixture->shutdowns == 0,
        "Initialization failed to retry or acquired the provider twice");
    for (const auto id : {-1, 3, std::numeric_limits<std::int32_t>::max()})
        failure(session.read(id), FaultCode::InvalidConfiguration, "Reading is outside the configured session limit");
    require(fixture->reads == 0, "Invalid reading reached the custom callback");
    const auto first = session.read(2);
    require(first.succeeded() && first.value().id() == 2 && first.value().label() == "first snapshot",
        "Session did not retain its copied configuration or typed reading");
    fixture->label = "second snapshot";
    fixture->calibration = {3.5f, -7.0f};
    fixture->samples.clear();
    fixture->history.clear();
    const auto second = session.read(0);
    require(second.succeeded() && second.value().id() == 0 && second.value().label() == "second snapshot"
            && first.value().id() == 2 && first.value().label() == "first snapshot",
        "Later callback mutated a retained reading snapshot");
    require(first.value().calibration == meter::Calibration{1.25f, -0.125f}
            && first.value().samples == std::vector<std::int32_t>{-7, 0, 2147483647}
            && first.value().history == std::vector<meter::Calibration>{{0.5f, -2.0f}, {4.0f, 1.75f}}
            && second.value().calibration == fixture->calibration
            && second.value().samples.empty() && second.value().history.empty(),
        "Nested service fields lost order, precision or independent ownership");
    fixture->reading = Fixture::Mode::Failure;
    failure(session.read(1), FaultCode::BackendProtocol, "read refused exactly");
    fixture->reading = Fixture::Mode::Cancelled;
    cancelled(session.read(1), "read cancelled exactly");
    fixture->reading = Fixture::Mode::Success;
    require(session.read(1).succeeded(), "Read failure retained an active operation gate");
    cancelled(session.shutdown(stop.get_token()), "Session operation cancelled before admission");
    require(fixture->shutdowns == 0, "Pre-cancelled shutdown entered the provider");
    fixture->shutdown = Fixture::Mode::Failure;
    failure(session.shutdown(), FaultCode::BackendProtocol, "shutdown refused exactly");
    require(session.read(1).succeeded(), "Failed shutdown retired session ownership");
    fixture->shutdown = Fixture::Mode::Cancelled;
    cancelled(session.shutdown(), "shutdown cancelled exactly");
    require(session.read(1).succeeded(), "Cancelled shutdown retired session ownership");
    fixture->shutdown = Fixture::Mode::Success;
    require(session.shutdown().succeeded() && session.shutdown().succeeded() && fixture->shutdowns == 3,
        "Successful shutdown was not exactly once after retries");
    failure(session.read(0), FaultCode::NotInitialized, "Session is not initialized");
}

void invalidLimitIsReadOnly()
{
    for (const auto value : {0, -1}) {
        auto fixture = std::make_shared<Fixture>();
        Session session(Limit(value), backend(fixture));
        require(session.initialize().succeeded() && fixture->initializations == 1,
            "Initialization incorrectly validated the read limit");
        failure(session.read(0), FaultCode::InvalidConfiguration, "Reading is outside the configured session limit");
        require(fixture->reads == 0 && session.shutdown().succeeded(), "Invalid limit corrupted cleanup ownership");
    }
}

void cancellationDuringCallbacks()
{
    for (const bool refuseRollback : {false, true}) {
        auto fixture = std::make_shared<Fixture>();
        std::stop_source stop;
        fixture->duringInitialize = [&](std::stop_token token) {
            require(token == stop.get_token(), "Initialization did not receive the caller's cancellation token");
            stop.request_stop();
            require(token.stop_requested(), "Custom initialization did not observe cancellation during its callback");
        };
        if (refuseRollback)
            fixture->shutdown = Fixture::Mode::Failure;
        Session session(Limit(2), backend(fixture));
        const auto result = session.initialize(stop.get_token());
        require(fixture->initializations == 1 && fixture->shutdowns == 1,
            "Late initialization cancellation did not attempt one rollback");
        if (refuseRollback) {
            failure(result, FaultCode::BackendProtocol, "shutdown refused exactly");
            fixture->shutdown = Fixture::Mode::Success;
            require(session.shutdown().succeeded() && fixture->shutdowns == 2,
                "Failed initialization rollback did not retain ownership for retry");
        } else {
            cancelled(result, "Session initialization cancelled before publication");
            require(session.shutdown().succeeded() && fixture->shutdowns == 1,
                "Successful rollback was released a second time");
            failure(session.read(0), FaultCode::NotInitialized, "Session is not initialized");
        }
    }
    auto fixture = std::make_shared<Fixture>();
    Session session(Limit(2), backend(fixture));
    require(session.initialize().succeeded(), "Read cancellation fixture could not initialize");
    std::stop_source stop;
    fixture->duringRead = [&](std::stop_token token) {
        require(token == stop.get_token(), "Read callback did not receive its cancellation token");
        stop.request_stop();
        fixture->reading = Fixture::Mode::Cancelled;
    };
    cancelled(session.read(0, stop.get_token()), "read cancelled exactly");
    fixture->duringRead = {};
    fixture->reading = Fixture::Mode::Success;
    require(session.read(0).succeeded() && session.shutdown().succeeded(),
        "Cancellation during read retained the gate or retired the session");
}

void ownerAndReentrancy()
{
    auto fixture = std::make_shared<Fixture>();
    Session session(Limit(2), backend(fixture));
    require(session.initialize().succeeded(), "Ownership fixture could not initialize");
    std::stop_source stopped;
    stopped.request_stop();
    std::exception_ptr foreignFailure;
    std::thread foreign([&] {
        try {
            const auto checkOwner = [](const auto &result) {
                require(!result.succeeded() && !result.cancelled() && result.error() == FaultCode::WrongThread
                        && !result.message().empty(), "Foreign Session owner reached source or lost its typed failure");
            };
            checkOwner(session.initialize(stopped.get_token()));
            checkOwner(session.read(-1, stopped.get_token()));
            checkOwner(session.shutdown(stopped.get_token()));
        } catch (...) {
            foreignFailure = std::current_exception();
        }
    });
    foreign.join();
    if (foreignFailure)
        std::rethrow_exception(foreignFailure);
    require(fixture->initializations == 1 && fixture->reads == 0 && fixture->shutdowns == 0,
        "Foreign owner attempt entered an injected callback");
    fixture->duringRead = [&](std::stop_token) {
        failure(session.initialize(stopped.get_token()), FaultCode::ReentrantCall, "Session operation is already active");
        failure(session.read(-1, stopped.get_token()), FaultCode::ReentrantCall, "Session operation is already active");
        failure(session.shutdown(stopped.get_token()), FaultCode::ReentrantCall, "Session operation is already active");
    };
    const auto read = session.read(0);
    require(read.succeeded() && fixture->reads == 1 && fixture->initializations == 1 && fixture->shutdowns == 0,
        "Synchronous callback reentry mutated provider state or broke the outer read");
    fixture->duringRead = {};
    require(session.read(1).succeeded() && session.shutdown().succeeded(),
        "Owner failed to recover after refused reentry");
}

void transferredDestruction()
{
    auto fixture = std::make_shared<Fixture>();
    auto session = std::make_unique<Session>(Limit(2), backend(fixture));
    require(session->initialize().succeeded(), "Transferred session failed to initialize");
    Session peer(Limit(2), backend(std::make_shared<Fixture>()));
    bool releasedNestedPort = false;
    fixture->duringDestruction = [&] {
        auto nested = std::make_shared<Fixture>();
        {
            Session temporary(Limit(2), backend(nested));
        }
        releasedNestedPort = nested->destroyed;
    };
    std::thread foreign([owned = std::move(session)]() mutable {
        owned.reset();
    });
    foreign.join();
    require(!fixture->destroyed, "Foreign destruction entered the callback owner");
    require(peer.initialize().succeeded(), "Owner failed to drain transferred session");
    require(fixture->destroyed && fixture->destroyedOn == std::this_thread::get_id(),
        "Next owner call did not release the transferred port");
    require(fixture->shutdowns == 0, "Transfer synthesized an implicit shutdown");
    require(releasedNestedPort, "Owner-local cleanup was delayed by an outer drain");

    auto survivor = std::make_shared<Fixture>();
    std::unique_ptr<Session> bound;
    std::thread worker([&] {
        bound = std::make_unique<Session>(Limit(2), backend(survivor));
    });
    const auto workerId = worker.get_id();
    worker.join();
    require(survivor->destroyed && survivor->destroyedOn == workerId,
        "Port outlived its owning thread");
    require(bound->initialize().error() == FaultCode::WrongThread,
        "Orphaned service admitted another thread");
    bound.reset();
}

void noImplicitShutdown()
{
    auto fixture = std::make_shared<Fixture>();
    {
        Session session(Limit(2), backend(fixture));
        require(session.initialize().succeeded(), "Destructor fixture could not initialize");
    }
    require(fixture->destroyed && fixture->shutdowns == 0,
        "Fixture facade added an implicit shutdown absent from the source contract");
}
}

int main()
{
    try {
        admissionAndSnapshots();
        invalidLimitIsReadOnly();
        cancellationDuringCallbacks();
        ownerAndReentrancy();
        noImplicitShutdown();
        transferredDestruction();
        std::cout << "Hosted injected session preserves typed callbacks, cancellation and source ownership rules.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
