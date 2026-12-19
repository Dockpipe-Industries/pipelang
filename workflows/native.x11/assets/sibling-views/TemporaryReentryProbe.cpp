// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// This test-only forwarding entry uses the real installed runtime registry and
// original active request. It does not replace or fabricate registry callbacks.
#include <pipelang/checked_operation.hpp>
#include <cassert>

namespace checked = pipelang::native::checked;
extern "C" pipelang_dependency_function_v1 pipelang_dependency_v1_siblings_submit_impl;
namespace {
thread_local const checked::Request* active = nullptr;
thread_local bool probing = false;
int refused = 0;
}
PIPELANG_DEFINE_DEPENDENCY_V1(siblings_submit)
{
    const auto* previous = active;
    active = request;
    pipelang_dependency_v1_siblings_submit_impl(request, reply);
    active = previous;
}
extern "C" void SiblingReentryProbe() noexcept
{
    if (!active || probing)
        return;
    probing = true;
    checked::Reply reply{};
    pipelang_dependency_v1_siblings_submit_impl(active, &reply);
    assert(reply.outcome == PIPELANG_DEPENDENCY_FAILURE_V1);
    assert(reply.scalar == checked::stale || reply.scalar == checked::unavailable);
    ++refused;
    probing = false;
}
extern "C" int SiblingReentryRefusals() noexcept
{
    return refused;
}
