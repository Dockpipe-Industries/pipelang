// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/hosted_session.hpp>

#include <array>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

namespace native = pipelang::native_app_v19;
namespace model = pipelang::model;
extern "C" const native::HostedModel proof_json_owner;
extern "C" const native::HostedModel proof_async_json_owner;

namespace {
template<class Action>
void refusal(Action action, const std::string& expected)
{
    try {
        action();
        assert(false);
    } catch (const model::ExecutionFailure& failure) {
        if (std::string(failure.what()).find(expected) == std::string::npos) {
            std::cerr << "Expected " << expected << ", received " << failure.what() << '\n';
            assert(false);
        }
    }
}

class TemporaryGate final : public native::HostedService {
public:
    std::string_view interfaceName() const noexcept override
    {
        return "JsonOwnerProof.ReaderGate";
    }

    model::Result<native::HostedServiceValue> invoke(std::string_view,
        std::span<const native::HostedServiceValue>) override
    {
        std::unique_lock lock(mutex_);
        entered_ = true;
        condition_.notify_all();
        if (!condition_.wait_for(lock, std::chrono::seconds(3), [&] { return released_; }))
            return model::Result<native::HostedServiceValue>::Failure("gate timed out");
        return model::Result<native::HostedServiceValue>::Success(std::int64_t(1));
    }

    void awaitEntry()
    {
        std::unique_lock lock(mutex_);
        assert(condition_.wait_for(lock, std::chrono::seconds(3), [&] { return entered_; }));
    }

    void release()
    {
        std::lock_guard lock(mutex_);
        released_ = true;
        condition_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable condition_;
    bool entered_ = false;
    bool released_ = false;
};

void suspendedLocalOwner()
{
    auto gate = std::make_shared<TemporaryGate>();
    std::array<native::HostedConstructorArgument, 1> arguments{gate};
    auto made = native::HostedInstance::bind(proof_async_json_owner, arguments);
    assert(made.is_success());
    auto owner = std::move(made).value();
    model::TaskScope scope;
    std::array<native::HostedArgument, 1> inputs{model::CancellationToken{}};
    auto pending = owner.startValue(scope, inputs);
    gate->awaitEntry();
    assert(!pending.completed());
    auto other = owner.startMethod(scope, "Ping", {});
    assert(other.completed() && other.result().is_success());
    assert(other.result().value().integer() == 9);
    gate->release();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!pending.completed() && std::chrono::steady_clock::now() < deadline) {
        scope.poll();
        std::this_thread::yield();
    }
    assert(pending.completed() && pending.result().is_success());
    assert(pending.result().value().integer() == 7);
}

void scalarDoesNotRootAService()
{
    native::HostedSession owner(proof_json_owner, {});
    // Fresh-process first registry/generation/slot identity. This is an ordinary
    // scalar field, never a service field, even when its bits match a handle.
    constexpr std::int64_t firstHandle = 0x82000020;
    assert(owner.call("StoreInteger", {firstHandle}).integer() == firstHandle);
    refusal([&] { owner.call("LeakFailure", {}); }, "candidate refused");
    assert(owner.call("Hold", {std::int64_t(32)}).integer() == 32);
    assert(owner.call("Drop", {}).integer() == 0);
}

void ownership()
{
    native::HostedSession first(proof_json_owner, {});
    native::HostedSession second(proof_json_owner, {});
    assert(first.call("", {}).integer() > 0);
    assert(second.call("", {}).integer() > 0);
    refusal([&] { first.call("", {}); }, "busy");
    assert(second.call("Finish", {model::CancellationToken{}}).integer() == 7);

    model::CancellationSource cancelled;
    cancelled.cancel();
    for (int attempt = 0; attempt < 80; ++attempt) {
        refusal([&] { first.call("LeakFailure", {}); }, "candidate refused");
        refusal([&] { first.call("LeakFault", {std::int64_t(0)}); }, "zero");
        refusal([&] { first.call("ConstructorFault", {std::int64_t(0)}); }, "zero");
        refusal([&] { first.call("LeakCancelled", {cancelled.token()}); }, "candidate cancelled");
    }
    assert(first.call("Finish", {model::CancellationToken{}}).integer() == 7);
    for (int attempt = 0; attempt < 80; ++attempt) {
        assert(first.call("", {}).integer() > 0);
        assert(first.call("Forget", {}).integer() == 0);
    }
    assert(first.call("", {}).integer() > 0);
    bool rejected = false;
    std::thread worker([&] {
        refusal([&] { first.call("Finish", {model::CancellationToken{}}); }, "owner");
        rejected = true;
    });
    worker.join();
    assert(rejected);
    assert(first.call("Finish", {model::CancellationToken{}}).integer() == 7);
}

void writersAndStaleHandles()
{
    native::HostedSession owner(proof_json_owner, {});
    assert(owner.call("", {}).integer() > 0);
    assert(owner.call("OpenWriter", {model::CancellationToken{}}).integer() == 1);
    refusal([&] { owner.call("Retire", {}); }, "json.service.reader_in_use");
    assert(owner.call("FinishWriter", {model::CancellationToken{}}).integer() == 11);
    assert(owner.call("", {}).integer() > 0);
    assert(owner.call("Retire", {}).integer() == 1);
    assert(owner.call("", {}).integer() > 0);
    refusal([&] { owner.call("Stale", {model::CancellationToken{}}); }, "closed");
    assert(owner.call("Finish", {model::CancellationToken{}}).integer() == 7);
}

void slotAdmission()
{
    native::HostedSession owner(proof_json_owner, {});
    assert(owner.call("Hold", {std::int64_t(32)}).integer() == 32);
    refusal([&] { owner.call("LeakFailure", {}); }, "json.service.limit");
    assert(owner.call("Drop", {}).integer() == 0);
    for (int attempt = 0; attempt < 4; ++attempt) {
        refusal([&] { owner.call("Hold", {std::int64_t(33)}); }, "json.service.limit");
        assert(owner.call("", {}).integer() > 0);
        assert(owner.call("Finish", {model::CancellationToken{}}).integer() == 7);
    }
    for (int attempt = 0; attempt < 40; ++attempt) {
        assert(owner.call("OrphanWriter", {model::CancellationToken{}}).integer() == 1);
        assert(owner.call("FinishOrphan", {model::CancellationToken{}}).integer() == 11);
    }
}

void destruction()
{
    for (int attempt = 0; attempt < 40; ++attempt) {
        native::HostedSession owner(proof_json_owner, {});
        assert(owner.call("", {}).integer() > 0);
    }
    for (int attempt = 0; attempt < 40; ++attempt) {
        auto made = native::HostedInstance::bind(proof_json_owner, {});
        assert(made.is_success());
        auto owner = std::make_unique<native::HostedInstance>(std::move(made).value());
        {
            model::TaskScope scope;
            auto task = owner->startValue(scope, {});
            assert(task.completed() && task.result().is_success());
        }
        // Only the binding moves. TaskScope retains its owner-thread contract.
        std::thread worker([owned = std::move(owner)]() mutable { owned.reset(); });
        worker.join();
    }
    native::HostedSession finalOwner(proof_json_owner, {});
    assert(finalOwner.call("", {}).integer() > 0);
    assert(finalOwner.call("Finish", {model::CancellationToken{}}).integer() == 7);
}
}

int main()
{
    try {
        scalarDoesNotRootAService();
        suspendedLocalOwner();
        ownership();
        writersAndStaleHandles();
        slotAdmission();
        destruction();
        std::cout << "Hosted JSON ownership, isolation, rollback and retirement passed\n";
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
