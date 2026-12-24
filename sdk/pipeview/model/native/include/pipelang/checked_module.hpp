// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "checked_operation.hpp"

#include <algorithm>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace pipelang::native::checked {

inline constexpr std::int64_t missingModule = 1LL << 33;
inline constexpr std::int64_t missingSymbol = missingModule + 1;

class ModuleReference final {
public:
    explicit ModuleReference(const char* soname) noexcept
#ifdef _WIN32
        : handle_(LoadLibraryExA(soname, nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
#elif defined(__APPLE__)
    {
        constexpr char prefix[] = "@loader_path/";
        char path[sizeof(prefix) + 128]{};
        if (std::strlen(soname) > 128)
            return;
        std::memcpy(path, prefix, sizeof(prefix) - 1);
        std::memcpy(path + sizeof(prefix) - 1, soname, std::strlen(soname));
        handle_ = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    }
#else
        : handle_(dlopen(soname, RTLD_NOW | RTLD_LOCAL)) {}
#endif

    ~ModuleReference()
    {
        if (handle_)
            close(handle_);
    }

    ModuleReference(const ModuleReference&) = delete;
    ModuleReference& operator=(const ModuleReference&) = delete;

    bool loaded() const noexcept { return handle_ != nullptr; }
    void* lookup(const char* name) const noexcept
    {
#ifdef _WIN32
        return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle_), name));
#else
        return dlsym(handle_, name);
#endif
    }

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
    static void close(void* handle) noexcept
    {
#ifdef _WIN32
        FreeLibrary(static_cast<HMODULE>(handle));
#else
        dlclose(handle);
#endif
    }
    void* handle_ = nullptr;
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
