// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <exception>
#include <future>
#include <memory>
#include <stop_token>
#include <stdexcept>
#include <utility>

namespace pipelang::native_app_v19 {

// Executor owns the accepted callback. Submission performs admission only;
// construction of worker-owned source state belongs inside execute. Neither
// this helper nor the returned promise-backed future creates or joins a worker.
template<class Submission, class Completion, class Executor, class Request,
    class Admit, class Execute, class Rejected>
Submission submitQueuedJob(Executor& executor, Request request, std::stop_token cancellation,
    Admit admit, Execute execute, Rejected rejected)
{
    const auto admitted = admit(request, cancellation);
    if (admitted.cancelled())
        return Submission::Cancelled(admitted.message());
    if (!admitted.succeeded())
        return Submission::Failure(*admitted.error(), admitted.message());

    auto promise = std::make_shared<std::promise<Completion>>();
    auto future = promise->get_future();
    auto callback = [request = std::move(request), promise, cancellation,
                        execute = std::move(execute)](std::stop_token shutdown) {
        std::stop_source combined;
        std::stop_callback caller(cancellation, [&] { combined.request_stop(); });
        std::stop_callback worker(shutdown, [&] { combined.request_stop(); });
        try {
            promise->set_value(execute(request, combined.get_token()));
        } catch (...) {
            promise->set_exception(std::current_exception());
        }
    };
    const auto queued = executor.enqueue(std::move(callback), cancellation);
    if (queued.cancelled())
        return Submission::Cancelled(queued.message());
    if (!queued.succeeded()) {
        const auto failure = rejected(*queued.error(), queued.message());
        if (failure.cancelled())
            return Submission::Cancelled(failure.message());
        if (!failure.succeeded())
            return Submission::Failure(*failure.error(), failure.message());
        throw std::logic_error("queued job rejection handler returned success");
    }
    return Submission::Success(std::move(future));
}

}
