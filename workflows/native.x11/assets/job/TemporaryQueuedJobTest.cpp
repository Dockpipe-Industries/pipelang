// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryQueuedJob.h"
#include <pipelang/model/queued_job.hpp>
#include <pipelang/model/result.hpp>

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace qp = queueproof;
using namespace std::chrono_literals;

namespace {
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

class ManualExecutor final : public qp::Executor {
public:
    std::function<void(std::stop_token)> pending;
    int disposition = 0;
    int submissions = 0;

    qp::QueueResult enqueue(std::function<void(std::stop_token)> callback, std::stop_token token) override
    {
        ++submissions;
        if (disposition == 1)
            return qp::QueueResult::Failure(qp::QueueCode::Full, "queue full");
        if (disposition == 2 || token.stop_requested())
            return qp::QueueResult::Cancelled("queue cancelled");
        require(!pending, "Fixture accepted two tasks into one slot");
        pending = std::move(callback);
        return qp::QueueResult::Success();
    }

    void run(std::stop_token shutdown = {})
    {
        require(bool(pending), "No accepted job to execute");
        auto callback = std::move(pending);
        pending = {};
        std::thread worker([callback = std::move(callback), shutdown] { callback(shutdown); });
        worker.join();
    }
};

void requestOwnership()
{
    ManualExecutor executor;
    std::string label = "original";
    std::vector<std::uint8_t> bytes(2097153, 1);
    auto submitted = qp::Transfer::submit(executor, label, bytes);
    require(submitted.succeeded() && executor.submissions == 1 && bool(executor.pending),
        "Submission failed to retain an accepted task");
    require(submitted.value().wait_for(0ms) == std::future_status::timeout,
        "Submission executed or waited for worker I/O inline");
    label.assign("!");
    bytes.assign(3, 255);
    executor.run();
    const auto result = submitted.value().get();
    require(result.succeeded() && result.value() == 2097153,
        "Queued request lost owned input, bounded chunks or executing-thread binding");
}

void admission()
{
    ManualExecutor executor;
    auto invalid = qp::Transfer::submit(executor, std::string("a\0b", 3), {1});
    require(!invalid.succeeded() && !invalid.cancelled() && executor.submissions == 0 &&
            invalid.error()->code == qp::FaultCode::Invalid && invalid.error()->nativeCode == 7 &&
            invalid.error()->cleanup == 11 && invalid.message() == "embedded zero",
        "Source admission lost structured error or performed queueing");
    std::stop_source stopped;
    stopped.request_stop();
    auto cancelled = qp::Transfer::submit(executor, std::string("a\0b", 3), {1}, stopped.get_token());
    require(cancelled.cancelled() && executor.submissions == 0 && cancelled.message() == "before queue",
        "Caller cancellation lost precedence over invalid input");
    std::string largeLabel(2097153, 'x');
    largeLabel.push_back('\0');
    auto longInvalid = qp::Transfer::submit(executor, std::move(largeLabel), {1});
    require(!longInvalid.succeeded() && longInvalid.message() == "embedded zero" && executor.submissions == 0,
        "Raw owned metadata search was narrowed to the source string limit");
    auto tooLarge = qp::Transfer::submit(executor, "valid", std::vector<std::uint8_t>(3145729));
    require(!tooLarge.succeeded() && tooLarge.error()->nativeCode == 8 && executor.submissions == 0,
        "Source-defined queue admission size was bypassed");
}

void schedulerOutcomes()
{
    ManualExecutor executor;
    executor.disposition = 1;
    auto rejected = qp::Transfer::submit(executor, "valid", {1});
    require(!rejected.succeeded() && !rejected.cancelled() && !executor.pending &&
            rejected.error()->code == qp::FaultCode::Scheduler && rejected.error()->nativeCode == 23 &&
            rejected.error()->cleanup == 19 && rejected.message() == "queue full",
        "Source scheduler mapping lost code, details or diagnostic");
    executor.disposition = 2;
    auto cancelled = qp::Transfer::submit(executor, "valid", {1});
    require(cancelled.cancelled() && cancelled.message() == "queue cancelled" && !executor.pending,
        "Scheduler cancellation became failure or retained the callback");
}

void cancellation()
{
    for (bool caller : {false, true}) {
        ManualExecutor executor;
        std::stop_source stop;
        std::stop_source shutdown;
        auto submitted = qp::Transfer::submit(executor, "valid", {1}, stop.get_token());
        require(submitted.succeeded(), "Cancellation fixture did not queue");
        if (caller)
            stop.request_stop();
        else
            shutdown.request_stop();
        executor.run(shutdown.get_token());
        const auto completed = submitted.value().get();
        require(completed.cancelled() && completed.message() == "before work",
            "Queued caller or executor shutdown cancellation did not reach source");
    }
}

void abandonment()
{
    std::future<qp::Reply<std::int64_t>> future;
    {
        ManualExecutor executor;
        auto submitted = qp::Transfer::submit(executor, "valid", {1});
        require(submitted.succeeded(), "Abandonment fixture did not queue");
        future = std::move(submitted.value());
    }
    require(future.wait_for(0ms) == std::future_status::ready,
        "Destroying an accepted task left a pending completion or joined a worker");
    try {
        static_cast<void>(future.get());
        throw std::runtime_error("Abandoned job unexpectedly produced success");
    } catch (const std::future_error& error) {
        require(error.code() == std::make_error_code(std::future_errc::broken_promise),
            "Abandoned job changed promise-backed future behavior");
    }
}

void contextualFault()
{
    ManualExecutor executor;
    auto submitted = qp::Transfer::submit(executor, "!fault", {1});
    require(submitted.succeeded(), "Fault fixture did not queue");
    executor.run();
    try {
        static_cast<void>(submitted.value().get());
        throw std::runtime_error("Unexpected worker fault became a normal result");
    } catch (const qp::TransferFault& fault) {
        require(fault.close == -7 && fault.remove == 13 && bool(fault.primary),
            "Queued structured fault lost independent cleanup context");
        try {
            std::rethrow_exception(fault.primary);
        } catch (const pipelang::model::ExecutionFailure& primary) {
            require(std::string_view(primary.what()) == "original transfer fault" &&
                    std::current_exception() == fault.primary,
                "Queued structured fault reconstructed the primary exception");
        }
    }
}

void checkedInputBounds()
{
    for (const auto* label : {"#offset", "$count", "%search"}) {
        ManualExecutor executor;
        auto submitted = qp::Transfer::submit(executor, label, {1});
        require(submitted.succeeded(), "Invalid-access fixture did not queue");
        executor.run();
        try {
            static_cast<void>(submitted.value().get());
            throw std::runtime_error("Invalid source access reached an owned input slice");
        } catch (const pipelang::model::ExecutionFailure& error) {
            const std::string_view expected = label[0] == '%'
                ? "invalid queued input byte search" : "queued input slice exceeds its owned bounds";
            require(std::string_view(error.what()) == expected, "Owned input refusal lost its exact diagnostic");
        }
    }
}

void cancellationDuringExecution()
{
    for (bool caller : {false, true}) {
        ManualExecutor executor;
        std::stop_source stop;
        std::stop_source shutdown;
        using Submission = qp::Reply<std::future<qp::Status>>;
        const auto admitted = [](const auto&, std::stop_token) { return qp::Status::Success({}); };
        const auto rejected = [](const auto&, const auto&) {
            return qp::Status::Failure({qp::FaultCode::Scheduler, 0, {}, false}, "rejected");
        };
        auto execute = [&](const auto&, std::stop_token combined) {
            require(!combined.stop_requested(), "Combined token started cancelled");
            if (caller)
                stop.request_stop();
            else
                shutdown.request_stop();
            require(combined.stop_requested(), "Cancellation during execution missed the combined token");
            return qp::Status::Cancelled("during callback");
        };
        auto submitted = pipelang::native_app_v19::submitQueuedJob<Submission, qp::Status>(executor,
            std::make_shared<int>(7), stop.get_token(), admitted, execute, rejected);
        require(submitted.succeeded(), "Runtime cancellation fixture did not queue");
        executor.run(shutdown.get_token());
        require(submitted.value().get().cancelled(), "Runtime cancellation result changed");
    }
}
}

int main()
{
    try {
        requestOwnership();
        admission();
        schedulerOutcomes();
        cancellation();
        abandonment();
        contextualFault();
        cancellationDuringExecution();
        checkedInputBounds();
        std::cout << "Generated queued source jobs preserve owned bytes, admission, workers, futures and structured faults.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
