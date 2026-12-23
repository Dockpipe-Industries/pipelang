// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "Failure.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#include <string>

namespace pipelang::sqlite {

inline std::filesystem::path databasePath(const std::string& text)
{
    const std::filesystem::path path(std::u8string(text.begin(), text.end()));
    const auto& name = path.native();
    if (name.size() < 4 || name[1] != L':' || !path.is_absolute() ||
        name.find(L':', 2) != std::wstring::npos)
        throw Failure("sqlite.invalid_path: select an absolute local drive path");

    for (const auto& component : path.relative_path()) {
        const auto& part = component.native();
        if (part.empty() || part.back() == L' ' || part.back() == L'.')
            throw Failure("sqlite.invalid_path: ambiguous Windows path component");
    }

    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND)
            throw Failure("sqlite.storage: cannot inspect database path");
    } else if (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) {
        throw Failure("sqlite.invalid_path: a regular file is required");
    }
    return path;
}

/// Reserve a new backup name. SQLite reopens it using its own sharing flags.
/// On failure, identify and delete the original through the same handle.
class WindowsBackup {
public:
    explicit WindowsBackup(const std::string& path) : path_(databasePath(path))
    {
        HANDLE created = CreateFileW(path_.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (created == INVALID_HANDLE_VALUE)
            throw Failure("sqlite.storage: backup destination must be a new writable file");

        if (!GetFileInformationByHandle(created, &identity_)) {
            discard(created);
            CloseHandle(created);
            throw Failure("sqlite.storage: cannot identify new backup file");
        }
        CloseHandle(created);
    }

    WindowsBackup(const WindowsBackup&) = delete;
    WindowsBackup& operator=(const WindowsBackup&) = delete;

    void removeIfUnchanged() const noexcept
    {
        HANDLE file = CreateFileW(path_.c_str(), FILE_READ_ATTRIBUTES | DELETE, 0, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return;

        BY_HANDLE_FILE_INFORMATION current{};
        if (GetFileInformationByHandle(file, &current) &&
            !(current.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            current.dwVolumeSerialNumber == identity_.dwVolumeSerialNumber &&
            current.nFileIndexHigh == identity_.nFileIndexHigh &&
            current.nFileIndexLow == identity_.nFileIndexLow)
            discard(file);
        CloseHandle(file);
    }

private:
    static void discard(HANDLE handle) noexcept
    {
        FILE_DISPOSITION_INFO disposition{TRUE};
        SetFileInformationByHandle(handle, FileDispositionInfo, &disposition, sizeof(disposition));
    }

    std::filesystem::path path_;
    BY_HANDLE_FILE_INFORMATION identity_{};
};

}
