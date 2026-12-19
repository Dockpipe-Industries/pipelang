// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/cancellation_callback.hpp>
#include <pipelang/model/hosted_session.hpp>

#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <memory>
#include <stop_token>
#include <thread>
#include <vector>

namespace model = pipelang::model;
namespace native = pipelang::native_app_v19;

// These are the installed baseline representations, not a new cancellation ABI.
static_assert(sizeof(model::CancellationToken) ==
    sizeof(std::vector<std::shared_ptr<std::atomic<bool>>>));
static_assert(sizeof(model::CancellationSource) == sizeof(std::shared_ptr<std::atomic<bool>>));

int main()
{
    std::stop_source admission;
    model::CancellationSource shutdown;
    std::promise<void> entered;
    auto started = entered.get_future();
    std::promise<bool> result;
    auto finished = result.get_future();
    model::CancellationCallback callback([saved = admission.get_token(), &entered, &result](model::CancellationToken execution) {
        entered.set_value();
        while (!execution.is_cancelled())
            std::this_thread::yield();
        result.set_value(!saved.stop_requested());
    });
    std::thread worker([&] { callback.invoke(shutdown.token()); });
    if (started.wait_for(std::chrono::seconds(3)) != std::future_status::ready)
        std::terminate();
    shutdown.cancel();
    if (finished.wait_for(std::chrono::seconds(3)) != std::future_status::ready || !finished.get())
        std::terminate();
    worker.join();

    std::stop_source running;
    native::HostedStopToken forward(running.get_token());
    const auto source = forward.token();
    if (source.is_cancelled())
        return 1;
    running.request_stop();
    if (!source.is_cancelled())
        return 1;
    std::cout << "Live Source cancellation arrives; a saved admission token cannot represent later worker shutdown. "
                 "Installed cancellation representation sizes are unchanged.\n";
}
