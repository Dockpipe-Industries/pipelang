// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryScope.h"

#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {
using meter::FaultCode;
using meter::FirstScope;
using meter::SecondScope;

auto require(bool condition, std::string_view message) -> void
{
    if (!condition)
        throw std::runtime_error(std::string(message));
}

template<class T>
void failure(const meter::Reply<T>& reply, FaultCode code, std::string_view message)
{
    require(!reply.succeeded() && !reply.cancelled() && reply.error() == code && reply.message() == message,
        "Scope lost its typed failure or message");
}

void acquisitionAndRetry()
{
    auto first = FirstScope::createExclusive();
    require(first.succeeded() && first.value(), "First scope factory failed");
    failure(FirstScope::createExclusive(), FaultCode::Busy, "scope already claimed");
    auto second = SecondScope::ownCurrent();
    require(second.succeeded() && second.value(), "Alternative acquisition failed");
    failure(SecondScope::ownCurrent(), FaultCode::Busy, "scope already claimed");
    failure(first.value()->finish(), FaultCode::Busy, "dependent scope remains");
    require(second.value()->finish().succeeded(), "Dependent finish failed");
    require(second.value()->finish().succeeded(), "Repeated dependent finish failed");
    require(first.value()->finish().succeeded(), "Busy finish could not be retried");
    require(first.value()->finish().succeeded(), "Repeated primary finish failed");
}

void cancellation()
{
    std::stop_source stopped;
    stopped.request_stop();
    auto rejected = FirstScope::createExclusive(stopped.get_token());
    require(rejected.cancelled() && !rejected.error(), "Cancelled factory published a scope");
    auto secondRejected = SecondScope::ownCurrent(stopped.get_token());
    require(secondRejected.cancelled() && !secondRejected.error(), "Alternative cancelled factory published");
    auto first = FirstScope::createExclusive();
    require(first.succeeded(), "Cancelled acquisition leaked a claim");
    auto cancelled = first.value()->finish(stopped.get_token());
    require(cancelled.cancelled() && cancelled.message() == "finish cancelled", "Finish lost cancellation");
    failure(FirstScope::createExclusive(), FaultCode::Busy, "scope already claimed");
    require(first.value()->finish().succeeded(), "Cancelled finish could not be retried");
}

void destruction()
{
    {
        auto first = FirstScope::createExclusive();
        auto second = SecondScope::ownCurrent();
        require(first.succeeded() && second.succeeded(), "Destruction fixture acquisition failed");
    }
    auto first = FirstScope::createExclusive();
    auto second = SecondScope::ownCurrent();
    require(first.succeeded() && second.succeeded(), "Destructors did not release shared claims");
    require(second.value()->finish().succeeded() && first.value()->finish().succeeded(), "Cleanup retry failed");
}

void foreignThread()
{
    auto first = FirstScope::createExclusive();
    require(first.succeeded(), "Owner fixture acquisition failed");
    std::thread foreign([&] {
        failure(first.value()->finish(), FaultCode::WrongThread, "Scope requires its owning thread");
        std::stop_source stopped;
        stopped.request_stop();
        failure(first.value()->finish(stopped.get_token()), FaultCode::WrongThread,
            "Scope requires its owning thread");
    });
    foreign.join();
    failure(FirstScope::createExclusive(), FaultCode::Busy, "scope already claimed");
    require(first.value()->finish().succeeded(), "Foreign refusal mutated the claim");
}
}

int main()
{
    try {
        acquisitionAndRetry();
        cancellation();
        destruction();
        foreignThread();
        std::cout << "Generated scopes preserve shared ownership, cancellation and cleanup.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
