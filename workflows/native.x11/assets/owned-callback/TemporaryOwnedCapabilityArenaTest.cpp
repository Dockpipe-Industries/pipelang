// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeLists.hpp"
#include "native_host_projection.hpp"

#include <atomic>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace native = pipelang::native_app_v19;
namespace model = pipelang::model;

namespace {
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template<class Action>
void refuses(Action action, std::string_view diagnostic)
{
    try {
        action();
        throw std::runtime_error("Invalid capability operation was accepted");
    } catch (const model::ExecutionFailure& failure) {
        require(failure.what() == diagnostic, "Capability admission diagnostic changed");
    }
}

void rejectVoidByteInput()
{
    const auto reservation = model::ByteGraphBudget::reserve(128);
    require(reservation.is_success(), "Could not reserve a byte graph");
    native::HostedInput input(nullptr, reservation.value());
    constexpr auto words = sizeof(native::ByteView) / sizeof(std::uint64_t);
    const native::OwnedShape shape{native::OwnedKind::ByteBuffer, words, 0, nullptr, "ByteBuffer", 0, nullptr};
    std::uint64_t output[words]{99};
    refuses([&] { input.pack(shape, native::HostedValue{}, output); },
        "native hosted value has a different kind");
    require(output[0] == 99, "Void byte input changed its output");
    require(reservation.value().retainedBytes() == 0, "Void byte input retained storage");
}

struct Lifetime {
    explicit Lifetime(std::atomic<int>& retired) : retired(retired) {}
    ~Lifetime() { retired.fetch_add(1); }
    std::atomic<int>& retired;
};
}

int main()
{
    try {
        rejectVoidByteInput();
        native::NativeLists owner;
        native::NativeLists foreign;
        std::atomic<int> retired{0};
        const auto checkpoint = owner.constructionCheckpoint();
        std::uint64_t identity;
        {
            auto lifetime = std::make_shared<Lifetime>(retired);
            auto value = native::HostedValue::fromCallback(model::CancellationCallback(
                [lifetime](model::CancellationToken) {}));
            identity = owner.retainCapability(value);
            require(owner.capability(identity).callback().identity() == value.callback().identity(),
                "Invocation arena changed callback ownership identity");
        }
        require(retired == 0, "Invocation arena did not retain its callback");
        refuses([&] { (void)foreign.capability(identity); },
            "owned capability is stale or belongs to another invocation");
        owner.restoreConstruction(checkpoint);
        require(retired == 1, "Construction rollback did not retire its callback exactly once");
        refuses([&] { (void)owner.capability(identity); },
            "owned capability is stale or belongs to another invocation");
        const auto callback = native::HostedValue::fromCallback(model::CancellationCallback(
            [](model::CancellationToken) {}));
        require(owner.retainCapability(callback) == owner.retainCapability(callback),
            "Repeated reads allocated new capability identities");
        for (std::size_t index = 1; index < model::maximumListElements; ++index) {
            owner.retainCapability(native::HostedValue::fromCallback(model::CancellationCallback(
                [](model::CancellationToken) {})));
        }
        const auto duplicate = owner.retainCapability(callback);
        require(owner.capability(duplicate).callback().identity() == callback.callback().identity(),
            "A repeated capability could not be read at the arena limit");
        refuses([&] { (void)owner.retainCapability(native::HostedValue::fromCallback(model::CancellationCallback(
            [](model::CancellationToken) {}))); },
            "native invocation owned capability limit exceeded");
        owner.restoreConstruction(checkpoint);
        native::HostedInput input;
        const native::OwnedShape callbackShape{
            native::OwnedKind::CancellationCallback, 1, 0, nullptr, "CancellationCallback", 0, nullptr};
        std::uint64_t output = 99;
        refuses([&] { input.pack(callbackShape, native::HostedValue::fromInteger(7), &output, &owner); },
            "native hosted value has a different kind");
        require(output == 99, "Wrong-kind capability input changed its output");
        refuses([&] { (void)callback.exception(); }, "native hosted value has a different kind");
        refuses([&] { (void)native::HostedValue::fromCallback({}); }, "owned cancellation callback is empty");
        refuses([&] { (void)native::HostedValue::fromException({}); }, "captured exception value is empty");
        std::cout << "Capability arenas refused foreign, stale, wrong-kind and excessive values; rollback retired ownership once.\n";
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
