// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>

#include <array>
#include <atomic>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace native = pipelang::native_app_v19;
namespace model = pipelang::model;
extern "C" const native::HostedModel owned_work_receiver;
extern "C" const native::HostedModel owned_work_rejected;
extern "C" const native::HostedModel owned_work_RetainingOwner;
extern "C" const native::HostedModel owned_work_ExceptionOwner;

namespace {
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

native::HostedValue call(const native::HostedInstance& receiver, model::TaskScope& scope,
    std::string_view method, std::initializer_list<native::HostedCallArgument> arguments = {})
{
    auto task = method.empty()
        ? receiver.startWithValues(scope, arguments)
        : receiver.startMethod(scope, method, arguments);
    while (!task.completed())
        scope.poll();
    const auto& result = task.result();
    if (result.is_cancelled())
        throw std::runtime_error("Source callback qualification call cancelled");
    if (result.is_failure())
        throw std::runtime_error(std::string(method.empty() ? "Run" : method) + " failed with " + result.error());
    // Result<T,string> uses the hosted task outcome directly.
    return result.value();
}

native::HostedValueCodec<model::CancellationCallback> callbackCodec()
{
    return {"CancellationCallback",
        [](const auto& callback) { return native::HostedValue::fromCallback(callback); },
        [](const auto& value) { return value.callback(); }};
}

native::HostedValueCodec<model::CapturedException> exceptionCodec()
{
    return {"CapturedException",
        [](const auto& exception) { return native::HostedValue::fromException(exception); },
        [](const auto& value) { return value.capturedException(); }};
}

struct Lifetime {
    explicit Lifetime(std::atomic<int>& count) : count(count) {}
    ~Lifetime() { count.fetch_add(1, std::memory_order_relaxed); }
    std::atomic<int>& count;
};

void transferAndAbandon()
{
    model::ConcurrentQueue<model::CancellationCallback> work;
    model::ConcurrentQueue<model::CapturedException> faults;
    const std::array<native::HostedConstructorArgument, 2> arguments{
        native::HostedValue::fromConcurrentQueue(work, callbackCodec()),
        native::HostedValue::fromConcurrentQueue(faults, exceptionCodec())};
    auto producer = native::HostedInstance::bind(owned_work_receiver, arguments);
    require(producer.is_success(), "Producer binding failed");
    model::TaskScope scope;
    std::atomic<int> destroyed{0};
    std::atomic<int> invoked{0};
    std::atomic<bool> sawStopped{false};
    const auto creatingThread = std::this_thread::get_id();
    {
        auto lifetime = std::make_shared<Lifetime>(destroyed);
        auto callback = native::HostedValue::fromCallback(model::CancellationCallback(
            [lifetime, &invoked, &sawStopped, creatingThread](model::CancellationToken token) {
                require(std::this_thread::get_id() != creatingThread, "Callback stayed on its producer owner");
                sawStopped.store(token.is_cancelled(), std::memory_order_relaxed);
                invoked.fetch_add(1, std::memory_order_relaxed);
            }));
        require(call(producer.value(), scope, "Post", {callback}).integer() == 1,
            "Transferred callback was not queued once");
    }
    require(destroyed == 0, "Callback ownership ended before consumption");
    std::exception_ptr workerFailure;
    std::thread worker([&] {
        try {
            auto consumer = native::HostedInstance::bind(owned_work_receiver, arguments);
            require(consumer.is_success(), "Independent consumer binding failed");
            model::TaskScope workerScope;
            model::CancellationSource stopped;
            stopped.cancel();
            require(call(consumer.value(), workerScope, "", {stopped.token()}).integer() == 1,
                "Stopped callback was not drained");
            require(call(consumer.value(), workerScope, "", {model::CancellationToken{}}).integer() == 0,
                "Consumed callback remained queued");
        } catch (...) {
            workerFailure = std::current_exception();
        }
    });
    worker.join();
    if (workerFailure)
        std::rethrow_exception(workerFailure);
    require(invoked == 1 && sawStopped && destroyed == 1,
        "Transferred callback lost cancellation, invocation count or exactly-once retirement");
    {
        auto lifetime = std::make_shared<Lifetime>(destroyed);
        auto callback = native::HostedValue::fromCallback(model::CancellationCallback(
            [lifetime, &invoked](model::CancellationToken) { invoked.fetch_add(1); }));
        call(producer.value(), scope, "Post", {callback});
    }
    require(destroyed == 1, "Unconsumed callback retired before abandonment");
    call(producer.value(), scope, "Forget");
    require(destroyed == 2 && invoked == 1, "Abandonment invoked or retained a callback");
}

struct IdentifiedFault final : std::runtime_error {
    explicit IdentifiedFault(int id) : std::runtime_error("original callback fault"), id(id) {}
    int id;
};

void reentrantRetirement()
{
    model::ConcurrentQueue<model::CancellationCallback> queue;
    model::ConcurrentStack<model::CancellationCallback> stack;
    model::ConcurrentDictionary<std::int64_t, model::CancellationCallback> dictionary;
    struct Retirement {
        explicit Retirement(std::function<void()> observe) : observe(std::move(observe)) {}
        ~Retirement() { observe(); }
        std::function<void()> observe;
    };
    int retired = 0;
    const auto callback = [&](std::function<void()> observe) {
        auto owner = std::make_shared<Retirement>(std::move(observe));
        return model::CancellationCallback([owner](model::CancellationToken) {});
    };
    queue.enqueue(callback([&] { require(queue.count() == 0, "Queue was not detached before retirement"); ++retired; }));
    queue.clear();
    queue.enqueue(callback([&] { require(queue.count() == 0, "Projected queue item retired while still present"); ++retired; }));
    queue.tryDequeueProjected([](const auto&) {});
    stack.push(callback([&] { require(stack.count() == 0, "Stack was not detached before retirement"); ++retired; }));
    stack.clear();
    stack.push(callback([&] { require(stack.count() == 0, "Projected stack item retired while still present"); ++retired; }));
    stack.tryPopProjected([](const auto&) {});
    dictionary.set(1, callback([&] { require(dictionary.count() == 1, "Replacement was not published before retirement"); ++retired; }));
    dictionary.set(1, model::CancellationCallback([](model::CancellationToken) {}));
    dictionary.set(2, callback([&] { require(dictionary.count() == 1, "Removal was not published before retirement"); ++retired; }));
    dictionary.tryRemoveProjected(2, [](const auto&) {});
    dictionary.clear();
    dictionary.set(3, callback([&] { require(dictionary.count() == 0, "Dictionary was not detached before retirement"); ++retired; }));
    dictionary.clear();
    require(retired == 7, "Concurrent collection retirement lost or repeated payload destruction");
}

void directFieldOwnership()
{
    std::atomic<int> destroyed{0};
    int invoked = 0;
    std::optional<native::HostedInstance> receiver;
    {
        auto lifetime = std::make_shared<Lifetime>(destroyed);
        auto callback = native::HostedValue::fromCallback(model::CancellationCallback(
            [lifetime, &invoked](model::CancellationToken) { ++invoked; }));
        const std::array<native::HostedConstructorArgument, 1> input{callback};
        auto made = native::HostedInstance::bind(owned_work_RetainingOwner, input);
        require(made.is_success(), "Direct callback field binding failed");
        receiver = made.value();
    }
    require(destroyed == 0, "Direct callback field did not own its constructor input");
    model::TaskScope scope;
    call(*receiver, scope, "", {model::CancellationToken{}});
    call(*receiver, scope, "", {model::CancellationToken{}});
    require(invoked == 2 && destroyed == 0, "Direct callback field became stale between invocations");
    receiver.reset();
    require(destroyed == 1, "Direct callback field did not retire with its receiver");
    auto captured = native::HostedInstance::bind(owned_work_ExceptionOwner, {});
    require(captured.is_success(), "Direct captured-exception field binding failed");
    const auto first = call(captured.value(), scope, "");
    const auto second = call(captured.value(), scope, "");
    require(first.exception() && first.exception() == second.exception() &&
            first.capturedException().message() == "constructor original",
        "Captured constructor fault lost its identity between invocations");
}

void capturedIdentity()
{
    model::ConcurrentQueue<model::CancellationCallback> work;
    model::ConcurrentQueue<model::CapturedException> faults;
    const std::array<native::HostedConstructorArgument, 2> arguments{
        native::HostedValue::fromConcurrentQueue(work, callbackCodec()),
        native::HostedValue::fromConcurrentQueue(faults, exceptionCodec())};
    std::array<std::exception_ptr, 2> originals;
    for (int index = 0; index < 2; ++index) {
        try {
            throw IdentifiedFault(index + 1);
        } catch (...) {
            originals[index] = std::current_exception();
        }
    }
    {
        auto producer = native::HostedInstance::bind(owned_work_receiver, arguments);
        require(producer.is_success(), "Fault producer binding failed");
        model::TaskScope scope;
        for (const auto& original : originals) {
            auto callback = native::HostedValue::fromCallback(model::CancellationCallback(
                [original](model::CancellationToken) { std::rethrow_exception(original); }));
            call(producer.value(), scope, "Post", {callback});
        }
    }
    native::HostedValue retained;
    std::exception_ptr workerFailure;
    std::thread worker([&] {
        try {
            auto consumer = native::HostedInstance::bind(owned_work_receiver, arguments);
            require(consumer.is_success(), "Fault consumer binding failed");
            model::TaskScope scope;
            for (int index = 0; index < 2; ++index)
                call(consumer.value(), scope, "", {model::CancellationToken{}});
            require(call(consumer.value(), scope, "FirstMessage").text() == "original callback fault",
                "Captured exception lost its source-visible diagnostic");
            retained = call(consumer.value(), scope, "Errors");
            call(consumer.value(), scope, "Forget");
        } catch (...) {
            workerFailure = std::current_exception();
        }
    });
    worker.join();
    if (workerFailure)
        std::rethrow_exception(workerFailure);
    require(retained.size() == 2 && faults.count() == 0 && work.count() == 0,
        "Captured errors were not independently owned in order");
    for (int index = 0; index < 2; ++index) {
        const auto original = retained.at(index).exception();
        require(original == originals[index], "Original exception pointer identity changed after recovery retirement");
        try {
            std::rethrow_exception(original);
        } catch (const IdentifiedFault& fault) {
            require(fault.id == index + 1, "Captured exception dynamic type, payload or order changed");
        }
    }
}

void opaqueExceptionPayloadBounds()
{
    model::ConcurrentQueue<model::CancellationCallback> work;
    model::ConcurrentQueue<model::CapturedException> faults;
    const std::array<native::HostedConstructorArgument, 2> arguments{
        native::HostedValue::fromConcurrentQueue(work, callbackCodec()),
        native::HostedValue::fromConcurrentQueue(faults, exceptionCodec())};
    auto receiver = native::HostedInstance::bind(owned_work_receiver, arguments);
    require(receiver.is_success(), "Opaque exception payload binding failed");
    std::exception_ptr original;
    try {
        throw std::runtime_error(std::string(model::maximumStringBytes, 'x'));
    } catch (...) {
        original = std::current_exception();
    }
    model::TaskScope scope;
    for (int index = 0; index < 65; ++index) {
        auto callback = native::HostedValue::fromCallback(model::CancellationCallback(
            [original](model::CancellationToken) { std::rethrow_exception(original); }));
        call(receiver.value(), scope, "Post", {callback});
        call(receiver.value(), scope, "", {model::CancellationToken{}});
    }
    const auto captured = call(receiver.value(), scope, "Errors");
    require(captured.size() == 65, "Opaque native exception text consumed the owned collection byte quota");
    for (std::size_t index = 0; index < captured.size(); ++index)
        require(captured.at(index).exception() == original, "Large original exception pointer identity changed");
    call(receiver.value(), scope, "Forget");
}

void rollbackAndWrongOwner()
{
    model::ConcurrentQueue<model::CancellationCallback> work;
    model::ConcurrentQueue<model::CapturedException> faults;
    const std::array<native::HostedConstructorArgument, 2> arguments{
        native::HostedValue::fromConcurrentQueue(work, callbackCodec()),
        native::HostedValue::fromConcurrentQueue(faults, exceptionCodec())};
    auto receiver = native::HostedInstance::bind(owned_work_receiver, arguments);
    require(receiver.is_success(), "Rollback binding failed");
    model::TaskScope scope;
    std::atomic<int> destroyed{0};
    {
        auto lifetime = std::make_shared<Lifetime>(destroyed);
        auto callback = native::HostedValue::fromCallback(model::CancellationCallback(
            [lifetime](model::CancellationToken) { throw std::runtime_error("unpublished callback invoked"); }));
        const std::array<native::HostedCallArgument, 1> input{callback};
        auto task = receiver.value().startMethod(scope, "FailStaging", input);
        while (!task.completed())
            scope.poll();
        require(task.result().is_failure() && task.result().error() == "staging declined",
            "Failed segment lost its original diagnostic");
    }
    require(destroyed == 1 && !call(receiver.value(), scope, "HasStaged").boolean(),
        "Failed segment published or retained its callback field");
    {
        auto lifetime = std::make_shared<Lifetime>(destroyed);
        auto callback = native::HostedValue::fromCallback(model::CancellationCallback(
            [lifetime](model::CancellationToken) {}));
        const std::array<native::HostedConstructorArgument, 1> input{callback};
        const auto rejected = native::HostedInstance::bind(owned_work_rejected, input);
        require(rejected.is_failure() && rejected.error() == "constructor declined",
            "Failed construction changed its outcome");
    }
    require(destroyed == 2, "Failed construction retained callback ownership");
    std::atomic<bool> refused{false};
    std::thread foreign([&] {
        try {
            model::TaskScope otherScope;
            auto task = receiver.value().startMethod(otherScope, "Forget", {});
            while (!task.completed())
                otherScope.poll();
            refused = task.result().is_failure();
        } catch (const model::ExecutionFailure&) {
            refused = true;
        }
    });
    foreign.join();
    require(refused && work.count() == 0, "Foreign owner was admitted to the source receiver");
}
}

int main()
{
    try {
        std::cerr << "Checking transferAndAbandon\n";
        transferAndAbandon();
        std::cerr << "Checking capturedIdentity\n";
        capturedIdentity();
        std::cerr << "Checking directFieldOwnership\n";
        directFieldOwnership();
        std::cerr << "Checking reentrantRetirement\n";
        reentrantRetirement();
        std::cerr << "Checking rollbackAndWrongOwner\n";
        rollbackAndWrongOwner();
        std::cerr << "Checking opaqueExceptionPayloadBounds\n";
        opaqueExceptionPayloadBounds();
        std::cout << "Transferred callbacks, stopped draining, rollback and ordered original exception identities passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
