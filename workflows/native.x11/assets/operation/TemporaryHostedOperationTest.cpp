// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// The host invokes the installed SDK only. All resource policy lives in PipeLang.
#include <pipelang/model/native_host.hpp>

#include <array>
#include <cstdint>
#include <dlfcn.h>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

using namespace pipelang::native_app_v19;
using pipelang::model::TaskScope;

extern "C" const HostedModel proof_hosted_operations;

namespace {
void require(bool condition, std::string_view message)
{
    if (!condition)
        throw std::runtime_error(std::string(message));
}

HostedInstance bind()
{
    auto instance = HostedInstance::bind(proof_hosted_operations, {});
    require(instance.is_success(), instance.is_success() ? "" : instance.error());
    return std::move(instance).value();
}

HostedValueResult invoke(const HostedInstance &instance, TaskScope &scope,
    std::string_view method, std::span<const HostedCallArgument> arguments = {})
{
    if (method == "Open") {
        const auto task = instance.startWithValues(scope, arguments);
        require(task.completed(), "Synchronous hosted operation suspended unexpectedly");
        return task.result();
    }
    const auto task = instance.startMethod(scope, method, arguments);
    require(task.completed(), "Synchronous hosted operation suspended unexpectedly");
    return task.result();
}

std::int64_t integer(const HostedValueResult &result)
{
    require(result.is_success(), result.is_success() ? "" : result.error());
    return result.value().integer();
}

std::int64_t invoke(const HostedInstance &instance, TaskScope &scope,
    std::string_view method, std::int64_t argument)
{
    const std::array<HostedCallArgument, 1> arguments{argument};
    return integer(invoke(instance, scope, method, arguments));
}
}

static int exercise(int argc, char** argv)
{
    try {
        TaskScope scope;
        if (argc == 2 && std::string_view(argv[1]) == "module-only") {
            auto reader = bind();
            require(integer(invoke(reader, scope, "Closes")) == 0, "Module-only call failed");
            std::thread drop([receiver = std::move(reader)] {
                static_cast<void>(receiver);
            });
            drop.join();
            auto* pinned = dlopen("libPipeLangCounter.so.1", RTLD_NOLOAD | RTLD_NOW);
            require(pinned != nullptr, "Foreign thread unloaded a module before the owner boundary");
            dlclose(pinned);
            const auto next = bind();
            require(integer(invoke(next, scope, "Closes")) == 0, "Owner boundary failed");
            return 0;
        }
        const auto first = bind();
        if (argc == 2) {
            require(integer(invoke(first, scope, "Probe")) == std::stoll(argv[1]),
                "Optional module failure lost its typed diagnostic");
            return 0;
        }
        const auto second = bind();
        require(integer(invoke(first, scope, "Closes")) == 0, "Provider fixture was not initially empty");
        const auto retired = invoke(first, scope, "Open", 10);
        require(retired > 0 && integer(invoke(first, scope, "Ticket")) == retired,
            "Receiver did not retain its native ticket across calls");
        require(integer(invoke(first, scope, "Read")) == 11, "First owner lost its live provider");
        require(invoke(second, scope, "RejectForeignRead", retired) == 1
                && invoke(second, scope, "RejectForeignClose", retired) == 1
                && integer(invoke(second, scope, "Ticket")) == 0,
            "Another hosted receiver accessed or retired the owner's ticket");
        require(integer(invoke(first, scope, "Read")) == 12,
            "Foreign ticket attempts entered or changed the native provider");
        require(integer(invoke(first, scope, "Close")) == 0
                && integer(invoke(first, scope, "Close")) == 0
                && integer(invoke(first, scope, "Closes")) == 1,
            "Explicit hosted close did not retire the resource exactly once");
        require(invoke(first, scope, "RejectForeignRead", retired) == 1,
            "Retired ticket remained usable by its previous owner");

        const std::array<HostedCallArgument, 1> failArguments{std::int64_t{20}};
        const auto failed = invoke(first, scope, "OpenThenFail", failArguments);
        require(failed.is_failure() && failed.error() == "hosted segment failure",
            "Source segment failure lost its primary diagnostic");
        require(integer(invoke(first, scope, "Ticket")) == 0
                && integer(invoke(first, scope, "Closes")) == 2,
            "Failed source segment retained its field or leaked the unpublished ticket");
        const auto replacement = invoke(first, scope, "Open", 30);
        require(replacement > 0 && replacement != retired
                && integer(invoke(first, scope, "Read")) == 31
                && integer(invoke(first, scope, "Close")) == 0
                && integer(invoke(first, scope, "Closes")) == 3,
            "Receiver could not recover after failed-segment rollback");

        {
            TaskScope abandonedScope;
            const auto abandoned = bind();
            require(invoke(abandoned, abandonedScope, "Open", 40) > 0,
                "Disposable receiver did not acquire its provider");
        }
        require(integer(invoke(first, scope, "Closes")) == 4,
            "Disposing a hosted receiver did not release its retained ticket exactly once");

        auto foreignDisposed = bind();
        {
            TaskScope foreignScope;
            require(invoke(foreignDisposed, foreignScope, "Open", 50) > 0,
                "Foreign-thread disposal fixture did not acquire its provider");
        }
        std::thread release([receiver = std::move(foreignDisposed)] {
            // Releasing the SDK owner here must defer native cleanup. The
            // test provider aborts if CounterClose actually runs off-owner.
            static_cast<void>(receiver);
        });
        release.join();
        TaskScope observerScope;
        const auto observer = bind();
        require(integer(invoke(observer, observerScope, "Closes")) == 5,
            "Next owner-thread native call did not drain deferred receiver disposal");
        std::cout << "Hosted checked operations preserve owner isolation, rollback and disposal.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int main(int argc, char** argv)
{
    int result = 1;
    if (argc >= 2 && std::string_view(argv[1]) == "worker") {
        std::thread worker([&] { result = exercise(argc - 1, argv + 1); });
        worker.join();
    } else {
        result = exercise(argc, argv);
    }
    if (auto* handle = dlopen("libPipeLangCounter.so.1", RTLD_NOLOAD | RTLD_NOW)) {
        dlclose(handle);
        std::cerr << "Module retained after the last receiver was destroyed.\n";
        return 1;
    }
    return result;
}
