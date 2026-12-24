// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

// LLVM-MinGW's dynamic ASan runtime imports operator new and delete.
// Its allocator callbacks preserve the no-allocation assertion without
// introducing another definition of the imported functions.
inline std::string numericAllocationTrap(const std::string& guard)
{
    return R"cpp(
#if defined(_WIN32) && defined(__clang__)
#if __has_feature(address_sanitizer)
#define PIPELANG_USE_ALLOCATION_HOOKS
#endif
#endif

#ifdef PIPELANG_USE_ALLOCATION_HOOKS
#include <sanitizer/allocator_interface.h>
namespace {
void checkAllocation(const volatile void*, std::size_t)
{
    if ()cpp" + guard + R"cpp()
        std::abort();
}

void observeFree(const volatile void*)
{
}

struct AllocationMonitor {
    AllocationMonitor()
    {
        if (__sanitizer_install_malloc_and_free_hooks(checkAllocation, observeFree) == 0)
            std::abort();
    }
};

AllocationMonitor monitor;
}
#else
void* operator new(std::size_t bytes)
{
    if ()cpp" + guard + R"cpp()
        std::abort();
    if (void* value = std::malloc(bytes))
        return value;
    throw std::bad_alloc();
}

void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* value) noexcept { std::free(value); }
void operator delete[](void* value) noexcept { std::free(value); }
void operator delete(void* value, std::size_t) noexcept { std::free(value); }
void operator delete[](void* value, std::size_t) noexcept { std::free(value); }
#endif
)cpp";
}
