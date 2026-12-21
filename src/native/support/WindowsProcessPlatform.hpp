// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pipelang::windows_process {

inline void check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle()
    {
        close();
    }

    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const
    {
        return value_;
    }

    HANDLE* address()
    {
        return &value_;
    }

    /// Transfer ownership of the native handle to the caller.
    HANDLE release()
    {
        return std::exchange(value_, nullptr);
    }

    void close()
    {
        if (value_ && value_ != INVALID_HANDLE_VALUE)
            CloseHandle(std::exchange(value_, nullptr));
    }

private:
    HANDLE value_;
};

inline std::wstring wide(std::string_view value) {
    check(value.find('\0') == std::string_view::npos, "native argument contains NUL");
    check(value.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max()), "native argument exceeds UTF-8 capacity");
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    check(count > 0 || value.empty(), "native argument is not UTF-8");
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    check(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), count) == count,
        "cannot convert native argument");
    return result;
}

inline std::wstring quoted(std::string_view value) {
    const auto argument = wide(value);
    std::wstring result(1, L'"');
    std::size_t slashes = 0;
    for (wchar_t character : argument) {
        if (character == L'\\') {
            ++slashes;
            continue;
        }
        result.append(character == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        result += character;
    }
    result.append(slashes * 2, L'\\');
    result += L'"';
    return result;
}

class Attributes {
public:
    explicit Attributes(const std::array<HANDLE, 3>& handles) {
        SIZE_T capacity = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &capacity);
        check(capacity > 0, "cannot size native inherited handles");
        storage_.resize(capacity);
        value_ = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
        check(InitializeProcThreadAttributeList(value_, 1, 0, &capacity), "cannot initialize native inherited handles");
        if (!UpdateProcThreadAttribute(value_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                const_cast<HANDLE*>(handles.data()), sizeof(HANDLE) * handles.size(), nullptr, nullptr)) {
            DeleteProcThreadAttributeList(value_);
            value_ = nullptr;
            throw std::runtime_error("cannot select native inherited handles");
        }
    }
    ~Attributes() {
        if (value_)
            DeleteProcThreadAttributeList(value_);
    }

    LPPROC_THREAD_ATTRIBUTE_LIST get() const
    {
        return value_;
    }

private:
    std::vector<unsigned char> storage_;
    LPPROC_THREAD_ATTRIBUTE_LIST value_ = nullptr;
};
inline void pipe(Handle& read, Handle& write, bool inheritRead) {
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    check(CreatePipe(read.address(), write.address(), &security, 65536), "cannot create native process pipe");
    check(SetHandleInformation(inheritRead ? write.get() : read.get(), HANDLE_FLAG_INHERIT, 0), "cannot protect native process pipe");
}

}
