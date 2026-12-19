// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/hosted_session.hpp>

#include <cassert>
#include <iostream>
#include <string>

namespace native = pipelang::native_app_v19;
namespace model = pipelang::model;
extern "C" const native::HostedModel proof_byte_owner;

namespace {
constexpr std::size_t mib = 1024 * 1024;

void build(native::HostedSession& session, int count)
{
    const auto result = session.call("", {std::int64_t(count), model::CancellationToken{}});
    assert(result.outcome() == model::Outcome::Success);
    assert(result.value().integer() == count);
}

void defaults()
{
    native::HostedSession session(proof_byte_owner, {});
    build(session, 1);
    try {
        build(session, 33);
        assert(false);
    } catch (const model::ExecutionFailure& failure) {
        assert(std::string(failure.what()).find("storage limit") != std::string::npos);
    }
    assert(session.call("Count", {}).integer() == 1);
    assert(session.call("LastByte", {std::int64_t(0)}).integer() == 0);
}

void selected()
{
    auto reservation = model::ByteGraphBudget::reserve(128 * mib);
    assert(reservation.is_success());
    auto budget = reservation.value();
    {
        native::HostedSession session(proof_byte_owner, {}, budget);
        for (int iteration = 0; iteration < 4; ++iteration) {
            build(session, 33);
            assert(session.call("Count", {}).integer() == 33);
            assert(session.call("LastByte", {std::int64_t(32)}).integer() == 32);
            assert(budget.retainedBytes() == 33 * mib);
        }
        try {
            build(session, 160);
            assert(false);
        } catch (const model::ExecutionFailure& failure) {
            assert(std::string(failure.what()).find("storage limit") != std::string::npos);
        }
        assert(session.call("Count", {}).integer() == 33);
        assert(session.call("LastByte", {std::int64_t(32)}).integer() == 32);
        assert(budget.retainedBytes() == 33 * mib);
        auto cancelled = model::CancellationSource{};
        cancelled.cancel();
        const auto empty = session.call("", {std::int64_t(0), cancelled.token()});
        assert(empty.outcome() == model::Outcome::Cancelled);
        assert(session.call("Count", {}).integer() == 33);
        assert(session.call("LastByte", {std::int64_t(32)}).integer() == 32);
        assert(budget.retainedBytes() == 33 * mib);

        const auto result = session.call("", {std::int64_t(33), cancelled.token()});
        assert(result.outcome() == model::Outcome::Cancelled);
        assert(session.call("Count", {}).integer() == 33);
        assert(budget.retainedBytes() == 33 * mib);
        assert(session.call("Clear", {}).integer() == 0);
        assert(budget.retainedBytes() == 0);
    }
    assert(budget.retainedBytes() == 0);
}
void maximumGraph()
{
    auto reservation = model::ByteGraphBudget::reserve(512 * mib);
    assert(reservation.is_success());
    auto budget = reservation.value();
    {
        native::HostedSession session(proof_byte_owner, {}, budget);
        for (int iteration = 0; iteration < 3; ++iteration) {
            std::cerr << "Maximum graph replacement " << iteration << ", retained " << budget.retainedBytes() << '\n';
            build(session, 192);
            assert(session.call("Count", {}).integer() == 192);
            assert(session.call("LastByte", {std::int64_t(191)}).integer() == 191);
            assert(budget.retainedBytes() == 192 * mib);
        }
        assert(model::ByteGraphBudget::reserve(1).is_failure());
        assert(session.call("Clear", {}).integer() == 0);
        assert(budget.retainedBytes() == 0);
    }
    assert(budget.retainedBytes() == 0);
}
}

int main()
{
    static_assert(model::TaskOptions{3, 77}.evaluationStepsPerSegment == 65536);
    static_assert(model::TaskOptions{}.byteGraphBytes == 32 * mib);
    defaults();
    selected();
    maximumGraph();
    assert(model::ByteGraphBudget::reservedBytes() == 0);
    std::cout << "Hosted byte graph defaults, rollback and retirement passed\n";
}
