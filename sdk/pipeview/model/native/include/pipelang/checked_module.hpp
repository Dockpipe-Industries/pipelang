// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "checked_operation.hpp"

#include <algorithm>
#include <dlfcn.h>

namespace pipelang::native::checked {

inline constexpr std::int64_t missingModule = 1LL << 33;
inline constexpr std::int64_t missingSymbol = missingModule + 1;

class ModuleReference final {
public:
    explicit ModuleReference(const char* soname) noexcept
        : handle_(dlopen(soname, RTLD_NOW | RTLD_LOCAL)) {}

    ~ModuleReference()
    {
        if (handle_)
            close(handle_);
    }

    ModuleReference(const ModuleReference&) = delete;
    ModuleReference& operator=(const ModuleReference&) = delete;

    bool loaded() const noexcept { return handle_ != nullptr; }
    void* lookup(const char* name) const noexcept { return dlsym(handle_, name); }

    static bool missing(Reply* reply) noexcept
    {
        reply->scalar = missingModule;
        return false;
    }

    static bool incomplete(Reply* reply) noexcept
    {
        reply->scalar = missingSymbol;
        return false;
    }

    bool retain(const Request* request, Reply* reply, const void* key) noexcept
    {
        const auto result = pipelang_dependency_pin_v1(request, key, handle_, close);
        if (result == 1)
            handle_ = nullptr;
        if (!result)
            reply->scalar = unavailable;
        return result != 0;
    }

private:
    static void close(void* handle) noexcept { dlclose(handle); }
    void* handle_;
};

template<std::size_t Size>
struct ModuleName {
    char data[Size];

    constexpr ModuleName(const char (&text)[Size])
    {
        std::copy_n(text, Size, data);
    }
};

// Identical imports in separately emitted lease start and frame objects must
// have the same address. Each admitted owner resolves its own dispatch
// targets. The registry keeps the module pinned until cleanup on that thread.
template<ModuleName Library, ModuleName Symbol, class Signature>
struct ModuleFunction;

template<ModuleName Library, ModuleName Symbol, class Result, class... Arguments>
struct ModuleFunction<Library, Symbol, Result(Arguments...)> {
    static bool resolve(const ModuleReference& module) noexcept
    {
        target_ = reinterpret_cast<Result (*)(Arguments...)>(module.lookup(Symbol.data));
        return target_ != nullptr;
    }

    static Result call(Arguments... arguments)
    {
        return target_(arguments...);
    }

private:
    inline static thread_local Result (*target_)(Arguments...) = nullptr;
};

}
