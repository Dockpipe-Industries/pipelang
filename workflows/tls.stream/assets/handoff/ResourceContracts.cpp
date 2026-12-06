// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeDependencyResources.hpp"

#include <cassert>
#include <thread>

using pipelang::native_app_v19::NativeDependencyResources;

namespace {

char streamType;
char otherType;
int released = 0;

void dispose(void* resource)
{
    delete static_cast<int*>(resource);
    ++released;
}

std::int64_t publish(NativeDependencyResources& owner, bool commit)
{
    pipelang_dependency_request_v1 request{};
    NativeDependencyResources::Call scope(owner, request);
    auto resource = std::make_unique<int>(42);
    std::int64_t ticket = 0;
    assert(pipelang_dependency_publish_v1(&request, &streamType, resource.get(), dispose, &ticket) == 1);
    resource.release();
    if (commit)
        scope.commit(ticket);
    return ticket;
}

void testLease()
{
    NativeDependencyResources owner;
    NativeDependencyResources unrelated;

    const auto rolledBack = publish(owner, false);
    assert(released == 1);
    pipelang_dependency_request_v1 request{};
    request.scalar = rolledBack;
    {
        NativeDependencyResources::Call scope(owner, request);
        assert(!pipelang_dependency_borrow_v1(&request, &streamType));
    }

    request.scalar = publish(owner, true);
    assert(!pipelang_dependency_borrow_v1(&request, &streamType));
    {
        NativeDependencyResources::Call scope(unrelated, request);
        assert(!pipelang_dependency_borrow_v1(&request, &streamType));
    }
    {
        NativeDependencyResources::Call scope(owner, request);
        assert(!pipelang_dependency_borrow_v1(&request, &otherType));
        auto copied = request;
        assert(!pipelang_dependency_borrow_v1(&copied, &streamType));
        std::jthread foreign([&] { assert(!pipelang_dependency_borrow_v1(&request, &streamType)); });
        foreign.join();

        const auto* value = static_cast<int*>(pipelang_dependency_borrow_v1(&request, &streamType));
        assert(value && *value == 42);
        {
            NativeDependencyResources::Call competing(owner, request);
            assert(!pipelang_dependency_borrow_v1(&request, &streamType));
        }
        pipelang_dependency_retire_v1(&request);
        assert(released == 1);
    }
    assert(released == 2);
    {
        NativeDependencyResources::Call scope(owner, request);
        assert(!pipelang_dependency_borrow_v1(&request, &streamType));
    }
}

void testDeferredPublication()
{
    NativeDependencyResources owner;
    pipelang_dependency_request_v1 request{};
    const auto initial = released;

    for (const bool commit : {false, true}) {
        {
            NativeDependencyResources::Publication publication;
            std::jthread worker([&] {
                NativeDependencyResources::Call scope(owner, request);
                auto resource = std::make_unique<int>(42);
                assert(pipelang_dependency_publish_v1(&request, &streamType, resource.get(), dispose, &request.scalar) == 1);
                resource.release();
                scope.deferPublication(request.scalar, publication);
            });
            worker.join();
            {
                NativeDependencyResources::Call scope(owner, request);
                assert(!pipelang_dependency_borrow_v1(&request, &streamType));
            }
            if (commit)
                publication.commit();
        }
        NativeDependencyResources::Call scope(owner, request);
        const auto* value = static_cast<int*>(pipelang_dependency_borrow_v1(&request, &streamType));
        if (commit) {
            assert(value && *value == 42);
            pipelang_dependency_retire_v1(&request);
        } else {
            assert(!value);
            assert(released == initial + 1);
        }
    }
    assert(released == initial + 2);
}

void testCapacityAndFallback()
{
    NativeDependencyResources owner;
    for (int index = 0; index < 128; ++index) {
        publish(owner, true);
    }
    pipelang_dependency_request_v1 request{};
    const auto resource = std::make_unique<int>(0);
    NativeDependencyResources::Call scope(owner, request);
    std::int64_t ticket = 0;
    assert(!pipelang_dependency_publish_v1(&request, &streamType, resource.get(), dispose, &ticket));
    assert(ticket == 0);
}

}

int main()
{
    testLease();
    testDeferredPublication();
    testCapacityAndFallback();
    assert(released == 132);
}
