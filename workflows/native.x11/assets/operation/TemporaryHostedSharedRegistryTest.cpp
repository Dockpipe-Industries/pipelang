// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/native_host.hpp>

#include <array>
#include <barrier>
#include <cstdint>
#include <exception>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

using namespace pipelang::native_app_v19;
using pipelang::model::TaskScope;

extern "C" const HostedModel proof_hosted_shared_registry;

namespace {
void require(bool condition, std::string_view message)
{
    if (!condition)
        throw std::runtime_error(std::string(message));
}

HostedInstance bind(std::int64_t initial)
{
    const std::array<HostedConstructorArgument, 1> arguments{initial};
    auto bound = HostedInstance::bind(proof_hosted_shared_registry, arguments);
    require(bound.is_success(), bound.is_success() ? "" : bound.error());
    return std::move(bound).value();
}

std::int64_t invoke(const HostedInstance &instance, TaskScope &scope,
    std::string_view method, std::span<const HostedCallArgument> arguments = {})
{
    const auto task = method == "Shared"
        ? instance.startWithValues(scope, arguments)
        : instance.startMethod(scope, method, arguments);
    require(task.completed(), "Synchronous shared registry invocation suspended");
    const auto result = task.result();
    require(result.is_success(), result.is_success() ? "" : result.error());
    return result.value().integer();
}

std::int64_t invoke(const HostedInstance &instance, TaskScope &scope,
    std::string_view method, std::int64_t argument)
{
    const std::array<HostedCallArgument, 1> arguments{argument};
    return invoke(instance, scope, method, arguments);
}

void concurrentBindings()
{
    std::barrier ready(3);
    std::array<std::exception_ptr, 2> failures;
    std::array<std::int64_t, 2> local{};
    const auto worker = [&](std::size_t index) {
        bool synchronized = false;
        try {
            TaskScope scope;
            const auto instance = bind(0);
            ready.arrive_and_wait();
            synchronized = true;
            (void)invoke(instance, scope, "Advance", 128);
            local[index] = invoke(instance, scope, "Local");
        } catch (...) {
            failures[index] = std::current_exception();
            if (!synchronized)
                ready.arrive_and_drop();
        }
    };
    std::thread first(worker, 0);
    std::thread second(worker, 1);
    ready.arrive_and_wait();
    first.join();
    second.join();
    for (const auto &failure : failures) {
        if (failure)
            std::rethrow_exception(failure);
    }
    require(local[0] == 128 && local[1] == 128, "Independent worker bindings shared their local state");
}
}

int main()
{
    try {
        {
            TaskScope firstScope;
            const auto first = bind(3);
            require(invoke(first, firstScope, "Shared") == 3 && invoke(first, firstScope, "Local") == 3
                    && invoke(first, firstScope, "Separate") == -1,
                "First hosted constructor did not isolate declared shared fields");
            {
                TaskScope secondScope;
                const auto second = bind(7);
                require(invoke(first, firstScope, "Shared") == 10 && invoke(second, secondScope, "Shared") == 10
                        && invoke(first, firstScope, "Constructors") == 2
                        && invoke(first, firstScope, "Local") == 3 && invoke(second, secondScope, "Local") == 7,
                    "Independent hosted constructors did not share declarations or isolate local state");
                require(invoke(first, firstScope, "Advance", 32) == 42
                        && invoke(second, secondScope, "Advance", 16) == 58
                        && invoke(first, firstScope, "Local") == 35 && invoke(second, secondScope, "Local") == 23,
                    "Hosted methods did not preserve shared identity across calls");
                require(invoke(first, firstScope, "StoreSeparate", 91) == 91
                        && invoke(second, secondScope, "Separate") == 91
                        && invoke(second, secondScope, "Shared") == 58,
                    "Different Shared field declarations aliased each other");
            }
            {
                TaskScope replacementScope;
                const auto replacement = bind(5);
                require(invoke(replacement, replacementScope, "Shared") == 63
                        && invoke(first, firstScope, "Shared") == 63
                        && invoke(replacement, replacementScope, "Local") == 5
                        && invoke(first, firstScope, "Local") == 35
                        && invoke(replacement, replacementScope, "Separate") == 91,
                    "Destroying and rebinding one receiver replaced its declaration cells");
            }
        }
        // No prior receiver or TaskScope survives this boundary. Shared is
        // app-wide; its declaration identity is not a weak receiver cache.
        {
            TaskScope scope;
            const auto rebound = bind(0);
            require(invoke(rebound, scope, "Shared") == 63 && invoke(rebound, scope, "Constructors") == 4
                    && invoke(rebound, scope, "Separate") == 91 && invoke(rebound, scope, "Local") == 0
                    && invoke(rebound, scope, "Advance", 1) == 64,
                "Dropping the final hosted receiver discarded app-wide shared state");
        }
        concurrentBindings();
        TaskScope finalScope;
        const auto final = bind(0);
        require(invoke(final, finalScope, "Shared") == 320 && invoke(final, finalScope, "Constructors") == 7
                && invoke(final, finalScope, "Separate") == 91 && invoke(final, finalScope, "Local") == 0,
            "Independent hosted bindings did not share one lock across parallel updates and rebind");
        std::cout << "Hosted shared declarations retain app-wide identity and receiver-local isolation.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
