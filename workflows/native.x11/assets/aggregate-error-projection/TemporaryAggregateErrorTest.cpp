// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryAggregateBackend.h"
#include "TemporaryAggregateOwner.h"
#include "TemporaryRetainedCause.h"

#include <pipelang/model/hosted_callback_token.hpp>
#include <pipelang/model/collection.hpp>
#include <array>
#include <atomic>
#include <bit>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace proof = aggregate_projection_proof;
namespace model = pipelang::model;
namespace native = pipelang::native_app_v19;

namespace {
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

bool empty(const proof::AggregateError& error)
{
    return error.taskFaults.empty() && !error.primary && error.ordinal == 0 && error.detail.empty() &&
        !error.retryable && error.sequence == 0u && std::bit_cast<std::uint32_t>(error.scale) == 0u &&
        error.positions.empty();
}

void failuresAndCancellation()
{
    std::vector<std::exception_ptr> originals;
    for (std::size_t index = 0; index < 65; ++index)
        originals.push_back(std::make_exception_ptr(std::runtime_error(std::to_string(index))));
    std::optional<proof::Status> published;
    {
        auto backend = std::make_unique<proof::TemporaryAggregateBackend>();
        auto* selected = backend.get();
        selected->diagnostic = {proof::FaultCode::UnexpectedTask, originals, originals[0], 19,
            "host fields", true, 87u, 2.25f, {4, 8}};
        proof::TemporaryAggregateOwner owner(std::move(backend));
        require(owner.ping({}).succeeded(), "Success changed under aggregate mapping");
        const auto source = owner.fail(originals, {});
        require(!source.succeeded() && source.message() == "source aggregate" && source.error() &&
            source.error()->code == proof::FaultCode::UnexpectedTask && source.error()->taskFaults == originals &&
            !source.error()->primary && source.error()->ordinal == 17 && source.error()->detail == "source fields" &&
            source.error()->retryable && source.error()->sequence == 42u && source.error()->scale == 1.5f &&
            source.error()->positions == std::vector<std::int32_t>({7, 9}),
            "Source aggregate failed to preserve all mapped data");
        published = source;
        selected->mode = proof::TemporaryAggregateBackend::Mode::Failure;
        const auto host = owner.ping({});
        require(host.error() && host.message() == "host aggregate" && host.error()->taskFaults == originals &&
            host.error()->primary == originals[0] && host.error()->ordinal == 19 &&
            host.error()->detail == "host fields" && host.error()->retryable && host.error()->sequence == 87u &&
            host.error()->scale == 2.25f && host.error()->positions == std::vector<std::int32_t>({4, 8}),
            "Host aggregate lost data through checked host return and projection");
        const auto returned = owner.faults({});
        require(returned.succeeded() && returned.value() == originals, "Host-owned fault values did not return");

        selected->mode = proof::TemporaryAggregateBackend::Mode::Cancelled;
        const auto hostCancelled = owner.ping({});
        require(hostCancelled.cancelled() && !hostCancelled.error() && hostCancelled.message() == "host cancelled",
            "Native cancellation did not preserve explicit Source defaults");
        const auto sourceCancelled = owner.cancel({});
        require(sourceCancelled.cancelled() && !sourceCancelled.error() && sourceCancelled.message() == "source cancelled",
            "Source cancellation changed outcome or diagnostic");
        for (bool signedZero : {false, true}) {
            bool refused = false;
            try {
                if (signedZero)
                    (void)owner.negativeZeroCancel({});
                else
                    (void)owner.badCancel(originals, {});
            } catch (const model::ExecutionFailure& error) {
                refused = std::string(error.what()) == "cancelled service error has a nondefault aggregate payload";
            }
            require(refused, "Cancellation silently discarded a nondefault aggregate payload");
        }

        auto wrong = std::async(std::launch::async, [&] { return owner.ping({}); });
        const auto wrongThread = wrong.get();
        require(wrongThread.error() && wrongThread.error()->code == proof::FaultCode::WrongThread &&
            empty(*wrongThread.error()) && wrongThread.message() == "aggregate requires its owner",
            "Wrong-thread aggregate rejection changed");
        bool reentrant = false;
        require(owner.accept([&](std::stop_token) {
            const auto nested = owner.ping({});
            reentrant = nested.error() && nested.error()->code == proof::FaultCode::ReentrantCall &&
                empty(*nested.error()) && nested.message() == "aggregate is active";
        }, {}).succeeded() && reentrant, "Reentrant aggregate rejection changed");

        std::vector<std::unique_ptr<native::HostedCallbackToken>> scopes;
        for (std::size_t index = 0; index < native::maximumHostedCallbackScopes; ++index)
            scopes.push_back(std::make_unique<native::HostedCallbackToken>(std::stop_token{}));
        const auto limited = owner.ping({});
        require(limited.error() && limited.error()->code == proof::FaultCode::Rejected && empty(*limited.error()) &&
            limited.message() == "native callback projection scope limit exceeded",
            "Expected projection refusal did not preserve the declared aggregate error");
        scopes.clear();
        require(owner.cancel({}).cancelled(), "Scope refusal did not restore admission");
    }
    require(published && published->error()->taskFaults == originals,
        "Published aggregate depended on its Source receiver");
}

void callbackHostValues()
{
    auto backend = std::make_unique<proof::TemporaryAggregateBackend>();
    auto* selected = backend.get();
    proof::TemporaryAggregateOwner owner(std::move(backend));
    std::stop_source execution;
    std::stop_token retained;
    int calls = 0;
    selected->supplied = [&](std::stop_token token) {
        require(token == execution.get_token(), "Host-returned callback used its admission token");
        retained = token;
        ++calls;
    };
    const auto returned = owner.callback({});
    require(returned.succeeded() && returned.value(), "Callback host result did not project");
    returned.value()(execution.get_token());
    require(calls == 1 && retained == execution.get_token(), "Callback host ownership or token identity changed");
    execution.request_stop();
    require(retained.stop_requested(), "Host-returned callback lost retained late cancellation");

    std::stop_source accepted;
    bool passed = false;
    require(owner.accept([&](std::stop_token token) {
        passed = token == accepted.get_token();
    }, accepted.get_token()).succeeded() && passed, "Callback host argument did not preserve identity");
    require(owner.accept({}, {}).succeeded(), "Nullable host callback argument changed absence");
    selected->supplied = {};
    const auto absent = owner.callback({});
    require(absent.succeeded() && !absent.value(), "Nullable host callback result changed absence");

    const auto original = std::make_exception_ptr(std::logic_error("host callback fault"));
    selected->supplied = [original](std::stop_token) { std::rethrow_exception(original); };
    const auto failure = owner.invokeReturned({});
    require(failure.error() && failure.error()->code == proof::FaultCode::UnexpectedTask &&
        failure.error()->taskFaults == std::vector<std::exception_ptr>({original}) &&
        failure.error()->primary == original && failure.message() == "host callback fault",
        "Host-returned callback recovery replaced its native cause");
}

void stagingLimits()
{
    std::weak_ptr<int> captured;
    {
        auto marker = std::make_shared<int>(1);
        captured = marker;
        auto primary = std::make_exception_ptr(TemporaryRetainedCause(marker));
        marker.reset();
        auto backend = std::make_unique<proof::TemporaryAggregateBackend>();
        auto* selected = backend.get();
        selected->diagnostic.taskFaults = {primary};
        selected->diagnostic.primary = primary;
        selected->diagnostic.positions.resize(model::maximumListElements + 1);
        selected->mode = proof::TemporaryAggregateBackend::Mode::Failure;
        primary = {};
        proof::TemporaryAggregateOwner owner(std::move(backend));
        bool bounded = false;
        try {
            (void)owner.ping({});
        } catch (const model::ExecutionFailure& error) {
            bounded = std::string(error.what()) == "hosted collection exceeds the element limit";
        }
        require(bounded, "Aggregate host staging exceeded the existing collection cap");
        selected->diagnostic.taskFaults.clear();
        selected->diagnostic.primary = {};
        require(captured.expired(), "Failed aggregate staging retained original exceptions");
        selected->mode = proof::TemporaryAggregateBackend::Mode::Success;
        require(owner.ping({}).succeeded(), "Failed host staging poisoned the receiver or scope");

        const auto calls = selected->calls;
        bool rejected = false;
        try {
            (void)owner.fail(std::vector<std::exception_ptr>(model::maximumListElements + 1,
                std::make_exception_ptr(std::runtime_error("bounded"))), {});
        } catch (const model::ExecutionFailure&) {
            rejected = true;
        }
        require(rejected && selected->calls == calls, "Oversized input invoked the host or bypassed its cap");
    }
    require(captured.expired(), "Aggregate staging leaked after receiver retirement");
}
}

int main()
{
    try {
        failuresAndCancellation();
        callbackHostValues();
        stagingLimits();
        std::cout << "Aggregate errors retained 65 exact faults and all fields; cancellation, typed guards, "
                     "owned host values and failed staging passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
