// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryMeterFacade.h"

#include <array>
#include <cassert>
#include <exception>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {
bool countAllocations = false;
std::size_t allocations = 0;
}

void* operator new(std::size_t bytes)
{
    if (countAllocations)
        ++allocations;
    if (void* memory = std::malloc(bytes == 0 ? 1 : bytes))
        return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t bytes)
{
    return ::operator new(bytes);
}
void operator delete(void* memory) noexcept
{
    std::free(memory);
}
void operator delete[](void* memory) noexcept
{
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept
{
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept
{
    std::free(memory);
}

namespace {
using namespace instrument;

void admissionAndRecovery()
{
    int getters = 0;
    const auto missing = MeterFacade::measure(Calibration{2.0f, &getters, true}, {});
    assert(!missing.succeeded() && missing.message() == "missing reader" && getters == 0);
    bool configurationFailed = false;
    try {
        const auto ignored = MeterFacade::first(Calibration{2.0f, &getters, true}, {{5.0f}});
        (void)ignored;
    } catch (const std::runtime_error& error) {
        configurationFailed = std::string(error.what()) == "configuration observed";
    }
    assert(configurationFailed && getters == 1);
    assert(MeterFacade::first(Calibration{2.0f}, {}).message() == "no readings");
    assert(MeterFacade::first(Calibration{2.0f}, {{5.0f}}).value() == 5.0f);
}

void borrowedOutcomes()
{
    for (int outcome = 0; outcome < 6; ++outcome) {
        std::weak_ptr<int> retained;
        {
            auto marker = std::make_shared<int>(7);
            retained = marker;
            Reader reader = [marker, outcome](float offset) -> Reading<float> {
                assert(marker.use_count() == 1 && offset == 2.0f);
                if (outcome == 1)
                    return Reading<float>::Cancelled("");
                if (outcome == 2)
                    return Reading<float>::Failure("");
                if (outcome == 3)
                    return Reading<float>::Success(-1.0f);
                if (outcome == 4)
                    throw std::runtime_error("facade fault");
                if (outcome == 5)
                    throw 37;
                return Reading<float>::Success(float(*marker));
            };
            marker.reset();
            const auto reply = MeterFacade::measure(Calibration{2.0f}, reader);
            if (outcome == 0)
                assert(reply.succeeded() && reply.value().value() == 7.0f);
            else if (outcome == 1)
                assert(reply.cancelled() && reply.message().empty());
            else if (outcome == 2)
                assert(!reply.succeeded() && !reply.cancelled() && reply.message().empty());
            else if (outcome == 3)
                assert(reply.succeeded() && !reply.value());
            else if (outcome == 4)
                assert(!reply.succeeded() && reply.message() == "facade fault");
            else
                assert(!reply.succeeded() && reply.message() == "unexpected synchronous host service failure");
        }
        assert(retained.expired());
        const auto recovered = MeterFacade::measure(Calibration{3.0f}, [](float value) {
            return Reading<float>::Success(value);
        });
        assert(recovered.value().value() == 3.0f);
    }
}

void allocationBound()
{
    const Calibration config{2.0f};
    const Reader reader = [](float offset) {
        return Reading<float>::Success(offset);
    };
    // Warm any runtime process state before measuring independent scopes.
    assert(MeterFacade::measure(config, reader).succeeded());
    for (int iteration = 0; iteration < 32; ++iteration) {
        allocations = 0;
        countAllocations = true;
        const auto fresh = MeterFacade::measure(config, reader);
        countAllocations = false;
        const auto facadeAllocations = allocations;
        assert(fresh.succeeded());

        allocations = 0;
        countAllocations = true;
        {
            Meter session(config);
            const auto persistent = session.measure(reader);
            assert(persistent.succeeded());
        }
        countAllocations = false;
        // Both paths own the same port/model state. Only the public persistent
        // ABI requires an additional heap allocation for its private Impl.
        assert(facadeAllocations > 0);
        assert(allocations == facadeAllocations + 1);
    }
}

void independentCalls()
{
    int getters = 0;
    const auto outer = MeterFacade::measure(Calibration{2.0f, &getters}, [](float offset) {
        const auto nested = MeterFacade::measure(Calibration{4.0f}, [](float value) {
            return Reading<float>::Success(value);
        });
        return Reading<float>::Success(offset + nested.value().value());
    });
    assert(outer.value().value() == 6.0f && getters == 1);
    std::array<std::exception_ptr, 2> failures;
    std::array<std::thread, 2> workers;
    for (std::size_t worker = 0; worker < workers.size(); ++worker) {
        workers[worker] = std::thread([&, worker] {
            try {
                for (int iteration = 0; iteration < 64; ++iteration) {
                    const auto reply = MeterFacade::measure(Calibration{float(worker + 1)}, [](float value) {
                        return Reading<float>::Success(value);
                    });
                    assert(reply.value().value() == float(worker + 1));
                }
            } catch (...) {
                failures[worker] = std::current_exception();
            }
        });
    }
    for (auto& worker : workers)
        worker.join();
    for (const auto& failure : failures) {
        if (failure)
            std::rethrow_exception(failure);
    }
}
}

int main()
{
    admissionAndRecovery();
    borrowedOutcomes();
    independentCalls();
    allocationBound();
}
