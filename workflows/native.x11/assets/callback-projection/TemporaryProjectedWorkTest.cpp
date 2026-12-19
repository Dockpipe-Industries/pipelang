// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryNativePort.h"
#include "TemporaryProbeBackend.h"
#include "TemporaryProjectedWork.h"

#include <pipelang/model/hosted_callback.hpp>
#include <pipelang/model/hosted_session.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <type_traits>

namespace proof = callback_projection_proof;
namespace model = pipelang::model;
namespace native = pipelang::native_app_v19;
using Value = native::HostedValue;
extern "C" const native::HostedModel callback_projection_owner;
static_assert(!std::is_constructible_v<native::HostedNativeTokenScope,
    model::CancellationToken, std::stop_token>);

namespace {
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void requireRejected(const model::CancellationToken& token, std::string_view expected)
{
    bool refused = false;
    try {
        native::HostedNativeStopToken projection(token);
    } catch (const model::ExecutionFailure& error) {
        refused = std::string_view(error.what()) == expected;
    }
    require(refused, "Unsupported cancellation provenance did not reject exactly");
}

constexpr auto unsupported =
    "native callback cancellation requires an active native stop-token projection";
constexpr auto combined =
    "native callback cancellation cannot combine distinct native stop tokens";

void scopedProvenance()
{
    native::HostedNativeStopToken none(model::CancellationToken{});
    require(!none.token().stop_possible(), "None gained a native cancellation source");
    model::CancellationSource unknown;
    requireRejected(unknown.token(), unsupported);
    unknown.cancel();
    native::HostedNativeStopToken stopped(unknown.token());
    require(stopped.token().stop_requested(), "Stopped Source token did not project");

    std::stop_source first;
    std::stop_source second;
    auto outer = std::make_unique<native::HostedCallbackToken>(first.get_token());
    const auto savedSource = outer->token();
    std::stop_token retained;
    {
        native::HostedCallbackToken inner(second.get_token());
        native::HostedNativeStopToken nested(savedSource);
        require(nested.token() == first.get_token(), "Nested scope substituted the inner token");
        retained = nested.token();
        requireRejected(model::CancellationToken::combine(savedSource, inner.token()), combined);
        model::CancellationSource stoppedUnknown;
        stoppedUnknown.cancel();
        const auto knownPair = model::CancellationToken::combine(savedSource, inner.token());
        native::HostedNativeStopToken stoppedFirst(model::CancellationToken::combine(stoppedUnknown.token(), knownPair));
        native::HostedNativeStopToken stoppedLast(model::CancellationToken::combine(knownPair, stoppedUnknown.token()));
        require(stoppedFirst.token().stop_requested() && stoppedLast.token().stop_requested(),
            "Stopped ancestry depended on state ordering");
        native::HostedCallbackToken duplicate(first.get_token());
        native::HostedNativeStopToken same(model::CancellationToken::combine(savedSource, duplicate.token()));
        require(same.token() == first.get_token(), "Identical native ancestry lost identity");
    }
    outer.reset();
    requireRejected(savedSource, unsupported);
    require(!retained.stop_requested(), "A retained original native token stopped early");
    first.request_stop();
    require(retained.stop_requested(), "Native token retention lost late cancellation");

    native::HostedCallbackToken stoppedScope(first.get_token());
    native::HostedNativeStopToken cancelled(stoppedScope.token());
    require(cancelled.token() == first.get_token(), "Stopped native token identity changed");

    std::stop_source live;
    native::HostedCallbackToken foreign(live.get_token());
    auto wrong = std::async(std::launch::async, [token = foreign.token()] {
        requireRejected(token, unsupported);
        return true;
    });
    require(wrong.get(), "Foreign thread accessed an active owner's provenance");

    auto earlier = std::make_unique<native::HostedCallbackToken>(live.get_token());
    auto later = std::make_unique<native::HostedCallbackToken>(second.get_token());
    const auto retired = earlier->token();
    earlier.reset();
    requireRejected(retired, unsupported);
    native::HostedNativeStopToken stillActive(later->token());
    require(stillActive.token() == second.get_token(), "Non-LIFO retirement invalidated a live inner frame");
}

void nativeProjection()
{
    proof::TemporaryProjectedWork work(std::make_unique<proof::TemporaryProbeBackend>());
    require(work.ping({}).succeeded(), "Generated port control failed");
    const auto empty = work.retain({}, {});
    require(!empty.succeeded() && empty.error() == proof::FaultCode::Rejected &&
        empty.message() == "callback is empty", "Nullable callback admission changed");
    std::stop_source before;
    before.request_stop();
    const auto cancelled = work.retain({}, before.get_token());
    require(cancelled.cancelled() && cancelled.message() == "retention cancelled",
        "Cancellation did not precede nullable validation");

    bool reentry = false;
    require(work.retain([&](std::stop_token) {
        const auto nested = work.invoke({});
        reentry = nested.error() == proof::FaultCode::ReentrantCall && nested.message() == "projection is active";
        proof::TemporaryProjectedWork independent(std::make_unique<proof::TemporaryProbeBackend>());
        require(independent.retain([](std::stop_token) {}, {}).succeeded() && independent.invoke({}).succeeded(),
            "Independent nested receiver did not run");
    }, {}).succeeded(), "Reentrant callback retention failed");
    require(work.invoke({}).succeeded() && reentry, "Reentry bypassed the typed active guard");

    auto wrong = std::async(std::launch::async, [&] { return work.invoke({}); });
    const auto wrongResult = wrong.get();
    require(wrongResult.error() == proof::FaultCode::WrongThread && wrongResult.message() == "projection requires its owner",
        "Generated receiver allowed wrong-thread use");

    std::stop_source running;
    std::stop_token retainedToken;
    std::promise<void> entered;
    auto started = entered.get_future();
    require(work.retain([&](std::stop_token token) {
        require(token == running.get_token(), "Worker boundary substituted another cancellation token");
        retainedToken = token;
        entered.set_value();
        while (!token.stop_requested())
            std::this_thread::yield();
    }, {}).succeeded(), "Live callback retention failed");
    std::thread canceller([&] {
        if (started.wait_for(std::chrono::seconds(3)) != std::future_status::ready)
            std::terminate();
        running.request_stop();
    });
    require(work.invoke(running.get_token()).succeeded(), "Live native cancellation did not settle");
    canceller.join();
    require(retainedToken.stop_requested(), "Callback lost its retained stopped token");

    const std::array originals{
        std::make_exception_ptr(std::runtime_error("native-primary")),
        std::make_exception_ptr(std::logic_error("native-secondary"))};
    for (const auto& primary : originals) {
        require(work.retain([primary](std::stop_token) { std::rethrow_exception(primary); }, {}).succeeded(),
            "Fault callback retention failed");
        const auto failed = work.invoke({});
        require(!failed.succeeded() && failed.error() == proof::FaultCode::Rejected,
            "Source did not publish its typed callback fault");
    }
    const auto faults = work.errors({});
    require(faults.succeeded() && faults.value().size() == originals.size(), "Fault list did not publish");
    for (std::size_t index = 0; index < originals.size(); ++index)
        require(faults.value()[index] == originals[index], "Captured fault identity or order changed");
    require(work.echoError(originals[0], {}).value() == originals[0] && !work.echoError({}, {}).value(),
        "Nullable exception projection changed identity or absence");
    require(work.echoErrors({originals.begin(), originals.end()}, {}).value() == faults.value(),
        "Owned exception sequence did not round trip");
    require(work.echoErrorArray({originals.begin(), originals.end()}, {}).value() == faults.value(),
        "Captured exception array shape or identity changed");
    int sequenceCalls = 0;
    const auto callbackSequence = work.echoCallbacks({[&](std::stop_token) { ++sequenceCalls; },
        [&](std::stop_token) { ++sequenceCalls; }}, {});
    require(callbackSequence.succeeded() && callbackSequence.value().size() == 2,
        "Owned callback sequence did not round trip");
    for (const auto& callback : callbackSequence.value())
        callback({});
    require(sequenceCalls == 2, "Owned callback sequence lost or duplicated work");
    const auto throwing = work.echoCallback([primary = originals[0]](std::stop_token) {
        std::rethrow_exception(primary);
    }, {});
    bool originalReturned = false;
    try {
        throwing.value()({});
    } catch (...) {
        originalReturned = std::current_exception() == originals[0];
    }
    require(originalReturned, "Returned callback wrapped or replaced its original native exception");
    const auto envelope = work.echoEnvelope({[](std::stop_token) {}, originals[0], faults.value()}, {});
    require(envelope.succeeded() && envelope.value().primary == originals[0] &&
        envelope.value().faults == faults.value() && envelope.value().callback,
        "Owned record fields did not round trip");
    envelope.value().callback({});
    const auto absent = work.echoEnvelope({{}, {}, {}}, {});
    require(absent.succeeded() && !absent.value().callback && !absent.value().primary && absent.value().faults.empty(),
        "Nullable owned record fields did not preserve absence");

    bool bounded = false;
    try {
        (void)work.echoErrors(std::vector<std::exception_ptr>(model::maximumListElements + 1, originals[0]), {});
    } catch (const model::ExecutionFailure&) {
        bounded = true;
    }
    require(bounded, "Native exception sequence exceeded the existing element cap");
    require(work.clear({}).succeeded(), "Source references did not retire");
    require(faults.value()[0] == originals[0], "Published fault depended on receiver storage");
}

void scopeCeiling()
{
    proof::TemporaryProjectedWork work(std::make_unique<proof::TemporaryProbeBackend>());
    int invoked = 0;
    require(work.retain([&](std::stop_token) { ++invoked; }, {}).succeeded(), "Ceiling callback retention failed");
    std::stop_source running;
    std::vector<std::unique_ptr<native::HostedCallbackToken>> scopes;
    for (std::size_t index = 0; index < native::maximumHostedCallbackScopes; ++index)
        scopes.push_back(std::make_unique<native::HostedCallbackToken>(running.get_token()));
    const auto refused = work.invoke({});
    require(!refused.succeeded() && refused.error() == proof::FaultCode::Rejected &&
        refused.message() == "native callback projection scope limit exceeded" && invoked == 0,
        "Scope ceiling invoked native work or lost its declared typed rejection");
    native::HostedNativeStopToken last(scopes.back()->token());
    require(last.token() == running.get_token(), "Insertion refusal invalidated an existing scope");
    scopes.clear();
    require(work.invoke({}).succeeded() && invoked == 1, "Retired scopes did not restore admission");
}

void ownershipAndTypedRefusal()
{
    proof::Callback escaped;
    std::weak_ptr<int> capture;
    {
        proof::TemporaryProjectedWork work(std::make_unique<proof::TemporaryProbeBackend>());
        auto marker = std::make_shared<int>(7);
        capture = marker;
        const auto projected = work.echoCallback([marker](std::stop_token) { require(*marker == 7, "Capture corrupted"); }, {});
        require(projected.succeeded(), "Callback result did not project");
        escaped = projected.value();
        marker.reset();
        require(!capture.expired(), "Callback capture retired before native publication");
    }
    escaped({});
    escaped = {};
    require(capture.expired(), "Published callback capture leaked after its final native copy");

    auto port = std::make_shared<proof::TemporaryNativePort>();
    const std::array<native::HostedConstructorArgument, 1> arguments{port};
    native::HostedSession direct(callback_projection_owner, arguments);
    int invoked = 0;
    const auto callback = native::hostedCallback([&](std::stop_token) { ++invoked; });
    const auto admitted = direct.call("Retain", {
        Value::fromOptional("Optional<CancellationCallback>", callback), model::CancellationToken{}});
    require(admitted.outcome() == model::Outcome::Success, "Direct Source retention failed");
    model::CancellationSource liveUnknown;
    const auto refused = direct.call("Invoke", {liveUnknown.token()});
    require(refused.outcome() == model::Outcome::Failure &&
        refused.error().field("code").enumerator() == "Rejected" &&
        refused.error().field("message").text() == unsupported && invoked == 0,
        "Unknown live token invoked native code or lost its typed diagnostic");
    const auto none = direct.call("Invoke", {model::CancellationToken{}});
    require(none.outcome() == model::Outcome::Success && invoked == 1, "None callback was skipped");
    liveUnknown.cancel();
    const auto stopped = direct.call("Invoke", {liveUnknown.token()});
    require(stopped.outcome() == model::Outcome::Success && invoked == 2, "Stopped callback was skipped");
}
}

int main()
{
    try {
        scopedProvenance();
        nativeProjection();
        scopeCeiling();
        ownershipAndTypedRefusal();
        std::cout << "Owned callback and captured-fault projections preserved cancellation identity, late stop, "
                     "typed refusal, reentry, wrong-thread rejection, bounds and lifetime\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
