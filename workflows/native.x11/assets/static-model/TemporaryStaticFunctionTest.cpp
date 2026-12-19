// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryStaticFunctions.h"
#include "Model.hpp"

#include <cassert>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <new>
#include <string>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>

namespace {
thread_local bool countAllocations = false;
thread_local std::size_t allocations = 0;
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
double direct(const TemporaryStaticInput& input)
{
    pipelang::model::TaskOptions options;
    options.evaluationStepsPerSegment = pipelang::model::defaultEvaluationSteps;
    static_model::source::StaticModelProof::Operations model(options);
    const auto reply = model.Value({input.start, input.increment});
    if (!reply.is_success())
        throw pipelang::model::ExecutionFailure(reply.error());
    return reply.value();
}

void failurePolicies()
{
    bool failed = false;
    try {
        (void)TemporaryStaticFunctions::Budget(4.0);
    } catch (const pipelang::model::ExecutionFailure& error) {
        failed = std::string(error.what()).find("budget") != std::string::npos;
    }
    assert(failed);
    assert(TemporaryStaticFunctions::Value({2.0, 0.5}) == 2.5);
    const auto child = fork();
    assert(child >= 0);
    if (child == 0) {
        std::set_terminate([] { std::_Exit(91); });
        (void)TemporaryStaticFunctions::Fatal(4.0);
        std::_Exit(92);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 91);
}

void allocationAndTiming()
{
    const TemporaryStaticInput input{2.0, 0.5};
    for (int index = 0; index < 16; ++index) {
        assert(direct(input) == 2.5);
        assert(TemporaryStaticFunctions::Value(input) == 2.5);
    }
    allocations = 0;
    countAllocations = true;
    assert(direct(input) == 2.5);
    countAllocations = false;
    const auto directAllocations = allocations;
    allocations = 0;
    countAllocations = true;
    assert(TemporaryStaticFunctions::Value(input) == 2.5);
    countAllocations = false;
    assert(allocations <= directAllocations);
    const auto projectedAllocations = allocations;
    const auto measure = [&](auto operation) {
        const auto start = std::chrono::steady_clock::now();
        for (int index = 0; index < 256; ++index)
            assert(operation(input) == 2.5);
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    const auto directSeconds = measure(direct);
    const auto projectedSeconds = measure(TemporaryStaticFunctions::Value);
    std::cout << "direct_allocations=" << directAllocations << " projected_allocations=" << projectedAllocations
        << " direct_256_seconds=" << directSeconds << " projected_256_seconds=" << projectedSeconds << '\n';
}
}

int main()
{
    const TemporaryStaticInput input{2.0, 0.5};
    assert(TemporaryStaticFunctions::Value(input) == 2.5);
    const auto echoed = TemporaryStaticFunctions::Echo(input);
    assert(echoed.start == 2.5 && echoed.increment == 0.5);
    assert(input.start == 2.0 && input.increment == 0.5);
    pipelang::model::CancellationSource token;
    assert(TemporaryStaticFunctions::Cancel(4.0, token.token()) == 5.0);
    token.cancel();
    assert(TemporaryStaticFunctions::Cancel(4.0, token.token()) == -1.0);
    failurePolicies();
    std::thread worker([] { assert(TemporaryStaticFunctions::Value({4.0, 1.0}) == 5.0); });
    worker.join();
    assert(TemporaryStaticFunctions::Value(input) == 2.5);
    allocationAndTiming();
    std::cout << "Static ordinary model projection passed call-local effects, records, cancellation and failure policies.\n";
}
