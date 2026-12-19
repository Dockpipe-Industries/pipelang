// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryQueuedBytes.h"
#include <pipelang/model/result.hpp>
#include <pipelang/model/byte_graph.hpp>

#include <chrono>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace bq = bytequeueproof;
using namespace std::chrono_literals;

namespace {
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

class ManualExecutor final : public bq::Executor {
public:
    std::function<void(std::stop_token)> pending;
    bool reject = false;
    int submissions = 0;

    bq::QueueResult enqueue(std::function<void(std::stop_token)> callback, std::stop_token) override
    {
        ++submissions;
        if (reject)
            return bq::QueueResult::Failure(bq::QueueCode::Full, "copy queue full");
        pending = std::move(callback);
        return bq::QueueResult::Success();
    }

    void run(std::stop_token shutdown = {})
    {
        require(bool(pending), "Expected one pending byte job");
        auto callback = std::move(pending);
        pending = {};
        std::thread worker([callback = std::move(callback), shutdown] { callback(shutdown); });
        worker.join();
    }
};

void fullWidth()
{
    static_assert(sizeof(std::size_t) == sizeof(std::uint64_t));
    for (const std::uint64_t limit : {std::uint64_t(0), std::uint64_t(16777217), std::uint64_t(1) << 32,
             std::uint64_t(1) << 63, std::numeric_limits<std::uint64_t>::max()}) {
        ManualExecutor executor;
        const auto result = bq::Collector::submit(executor, static_cast<std::size_t>(limit), {});
        require(!result.succeeded() && !result.cancelled() && executor.submissions == 0,
            "Full-width rejected input entered the queue");
        require(result.error()->code == bq::FaultCode::Invalid &&
                result.error()->high == static_cast<std::uint32_t>(limit >> 32) &&
                result.error()->low == static_cast<std::uint32_t>(limit) && result.message() == "invalid limit",
            "Unsigned input lost high or low bits before source admission");
    }
    ManualExecutor executor;
    std::stop_source stop;
    stop.request_stop();
    const auto cancelled = bq::Collector::submit(executor, std::numeric_limits<std::size_t>::max(), {}, stop.get_token());
    require(cancelled.cancelled() && cancelled.message() == "before queue" && executor.submissions == 0,
        "Cancellation lost precedence over a full-width invalid limit");
}

void fullCapacity()
{
    ManualExecutor executor;
    std::vector<std::uint8_t> data(1024);
    for (std::size_t index = 0; index < data.size(); ++index)
        data[index] = static_cast<std::uint8_t>(index % 251);
    const auto seed = data;
    std::vector<std::uint8_t> expected(16777216);
    for (std::size_t index = 0; index < expected.size(); ++index)
        expected[index] = seed[index % seed.size()];
    auto submitted = bq::Collector::submit(executor, expected.size(), data);
    require(submitted.succeeded() && submitted.value().wait_for(0ms) == std::future_status::timeout,
        "Byte graph result executed inline or failed admission");
    data.assign(1, 255);
    executor.run();
    const auto completed = submitted.value().get();
    require(completed.succeeded() && completed.value() == expected,
        "Complete 16MiB byte graph lost owned input or changed bytes on publication");

    for (int iteration = 0; iteration < 2; ++iteration) {
        auto again = bq::Collector::submit(executor, expected.size(), seed);
        require(again.succeeded(), "Repeated complete snapshot failed admission");
        executor.run();
        const auto copy = again.value().get();
        require(copy.succeeded() && copy.value() == expected, "Repeated complete snapshot changed bytes");
        require(pipelang::model::ByteGraphBudget::reservedBytes() == 0,
            "Completed queued snapshot retained its graph reservation");
    }
    auto empty = bq::Collector::submit(executor, 1, {});
    require(empty.succeeded(), "Empty result fixture failed admission");
    executor.run();
    const auto zero = empty.value().get();
    require(zero.succeeded() && zero.value().empty(), "Empty byte graph became failure or nonempty output");
    require(completed.value() == expected, "A later call changed an already published byte vector");
}

void outputBound()
{
    ManualExecutor executor;
    auto submitted = bq::SmallCollector::submit(executor, 65537, std::vector<std::uint8_t>(65537, 7));
    require(submitted.succeeded(), "Output-bound fixture did not queue");
    executor.run();
    try {
        static_cast<void>(submitted.value().get());
        throw std::runtime_error("Oversized logical byte sequence was published");
    } catch (const pipelang::model::ExecutionFailure& error) {
        require(std::string_view(error.what()) == "queued byte result exceeds its selected bound",
            "Byte publication bound lost its precise diagnostic");
    }
}

void malformedSnapshot()
{
    for (std::size_t limit : {3U, 4U, 5U}) {
        ManualExecutor executor;
        const auto count = limit == 4 ? 3U : 2U;
        auto submitted = bq::Collector::submit(executor, limit, std::vector<std::uint8_t>(count, 9));
        require(submitted.succeeded(), "Malformed snapshot fixture did not queue");
        executor.run();
        try {
            static_cast<void>(submitted.value().get());
            throw std::runtime_error("Malformed byte snapshot published a prefix");
        } catch (const pipelang::model::ExecutionFailure& error) {
            std::string_view expected = "queued byte result exceeds its declared length";
            if (limit == 4)
                expected = "queued byte snapshot length mismatch";
            else if (limit == 5)
                expected = "queued byte snapshot count exceeds its selected bound";
            require(std::string_view(error.what()) == expected, "Malformed snapshot diagnostic changed");
        }
    }
    for (std::size_t limit : {70000U, 70001U}) {
        ManualExecutor executor;
        auto submitted = bq::Collector::submit(executor, limit, std::vector<std::uint8_t>(65537, 9));
        require(submitted.succeeded(), "Failed snapshot getter fixture did not queue");
        executor.run();
        const auto result = submitted.value().get();
        if (limit == 70000)
            require(!result.succeeded() && result.error()->low == 70000 && result.message() == "chunk refused",
                "Snapshot getter failure published a prefix or lost its typed detail");
        else
            require(result.cancelled() && result.message() == "chunk cancelled",
                "Snapshot getter cancellation published a prefix or became failure");
    }
}

void schedulerAndCancellation()
{
    ManualExecutor executor;
    executor.reject = true;
    const auto rejected = bq::Collector::submit(executor, 65537, {});
    require(!rejected.succeeded() && rejected.error()->code == bq::FaultCode::Scheduler &&
            rejected.error()->high == 0 && rejected.error()->low == 65537 && rejected.error()->queueCode == 23 &&
            rejected.message() == "copy queue full", "Scheduler mapping lost its original unsigned request");
    executor.reject = false;
    for (bool caller : {false, true}) {
        std::stop_source stop;
        std::stop_source shutdown;
        auto submitted = bq::Collector::submit(executor, 1, {9}, stop.get_token());
        require(submitted.succeeded(), "Cancellation fixture did not queue");
        if (caller)
            stop.request_stop();
        else
            shutdown.request_stop();
        executor.run(shutdown.get_token());
        const auto completed = submitted.value().get();
        require(completed.cancelled() && completed.message() == "before copy",
            "Caller or shutdown cancellation changed byte-result publication");
    }
}
}

int main()
{
    try {
        fullWidth();
        fullCapacity();
        outputBound();
        malformedSnapshot();
        schedulerAndCancellation();
        require(pipelang::model::ByteGraphBudget::reservedBytes() == 0,
            "Failed or cancelled snapshot retained its graph reservation");
        std::cout << "Queued full-width unsigned admission and bounded 16MiB byte publication passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
