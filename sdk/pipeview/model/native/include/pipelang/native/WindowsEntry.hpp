// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace pipelang::native_files {

inline bool drivePath(std::string_view path)
{
    if (path.size() < 3 || path[1] != ':' || path[2] != '/')
        return false;
    return (path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z');
}

struct WindowsMetadata {
    std::uint32_t st_dev{};
    std::uint64_t st_ino{};
    std::uint32_t st_nlink{};
    std::int64_t st_size{};
    std::int64_t modified{};
    std::int64_t changed{};
    bool directory{};

    bool load(HANDLE file)
    {
        BY_HANDLE_FILE_INFORMATION info{};
        FILE_BASIC_INFO basic{};
        if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandle(file, &info) ||
            !GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic)) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return false;

        directory = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        st_dev = info.dwVolumeSerialNumber;
        st_ino = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
        st_nlink = info.nNumberOfLinks;
        st_size = static_cast<std::int64_t>((static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) |
            info.nFileSizeLow);
        modified = basic.LastWriteTime.QuadPart;
        changed = basic.ChangeTime.QuadPart;
        return st_ino != 0;
    }

    bool sameObject(const WindowsMetadata& other) const
    {
        return st_dev == other.st_dev && st_ino == other.st_ino && directory == other.directory;
    }

    bool operator==(const WindowsMetadata&) const = default;

    std::string identity() const
    {
        return std::to_string(st_dev) + ":" + std::to_string(st_ino);
    }

    std::string revision() const
    {
        return std::to_string(st_size) + ":" + std::to_string(modified) + ":" + std::to_string(changed);
    }
};

/// Owns a single local entry opened relative to a held directory.
class WindowsEntry {
public:
    WindowsEntry() = default;
    WindowsEntry(const WindowsEntry&) = delete;
    WindowsEntry& operator=(const WindowsEntry&) = delete;
    WindowsEntry(WindowsEntry&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}

    WindowsEntry& operator=(WindowsEntry&& other) noexcept
    {
        if (this != &other) {
            close();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~WindowsEntry() { close(); }
    HANDLE get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

    bool close() noexcept
    {
        return !handle_ || CloseHandle(std::exchange(handle_, nullptr));
    }

    /// Without a parent only a drive root is valid. A child is exactly one
    /// UTF-8 component. Callers must inspect metadata before using the handle.
    static WindowsEntry open(HANDLE parent,
        std::string_view name,
        ACCESS_MASK access,
        bool asynchronous = false,
        ULONG sharing = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)
    {
        WindowsEntry result;
        if (!parent && (!drivePath(name) || name.size() != 3))
            return result;
        if (parent && (name.empty() || name.size() > 1020 || name.back() == '.' || name.back() == ' ' ||
            name.find_first_of(":/\\") != std::string_view::npos || name.find('\0') != std::string_view::npos))
            return result;

        std::wstring path;
        if (parent) {
            path.resize(name.size());
            const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(),
                static_cast<int>(name.size()), path.data(), static_cast<int>(path.size()));
            if (count <= 0 || count > 255)
                return result;
            path.resize(count);
        } else {
            path = L"\\??\\";
            path += static_cast<wchar_t>(name.front());
            path += L":\\";
        }

        const auto size = static_cast<USHORT>(path.size() * sizeof(wchar_t));
        UNICODE_STRING component{size, size, path.data()};
        OBJECT_ATTRIBUTES attributes{};
        InitializeObjectAttributes(&attributes, &component, OBJ_CASE_INSENSITIVE | OBJ_DONT_REPARSE, parent, nullptr);
        IO_STATUS_BLOCK status{};
        HANDLE opened = nullptr;
        const ULONG options = FILE_OPEN_REPARSE_POINT | (asynchronous ? 0 : FILE_SYNCHRONOUS_IO_NONALERT);
        const auto code = NtCreateFile(&opened, access | SYNCHRONIZE | FILE_READ_ATTRIBUTES, &attributes,
            &status, nullptr, FILE_ATTRIBUTE_NORMAL, sharing,
            FILE_OPEN, options, nullptr, 0);
        if (code >= 0)
            result.handle_ = opened;
        return result;
    }

private:
    HANDLE handle_ = nullptr;
};

}
