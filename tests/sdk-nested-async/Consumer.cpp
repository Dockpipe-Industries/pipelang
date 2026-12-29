#include "Model.hpp"

#include <chrono>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using App = scaling::source::Scaling::App;

void run(App& app, bool choose)
{
    auto task = app.Run(choose);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!task.completed()) {
        app.poll();
        if (std::chrono::steady_clock::now() >= deadline)
            throw std::runtime_error("async scaling task deadline exceeded");

        std::this_thread::yield();
    }

    const auto& result = task.result();
    if (!result.is_success() || result.value() != 2)
        throw std::runtime_error("nested async cleanup did not return Success(2)");

    std::cout << std::boolalpha << choose << " success " << result.value() << '\n';
}
}

int main()
{
    try {
        App app;
        run(app, false);
        run(app, true);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
