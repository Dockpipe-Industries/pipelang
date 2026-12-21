// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>

namespace {
enum class Access { Read, Lock, Sync, Directory, Create };

struct Descriptor {
    HANDLE handle = nullptr;
    Descriptor() = default;
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor()
    {
        if (handle)
            CloseHandle(handle);
    }

    bool open(const pipelang_dependency_request_v1& input, Access access, DWORD* error = nullptr)
    {
        if (input.size < 3 || input.size >= 4096 || input.bytes[1] != ':' ||
            (input.bytes[2] != '/' && input.bytes[2] != '\\') ||
            std::memchr(input.bytes, 0, input.size) || std::memchr(input.bytes + 2, ':', input.size - 2))
            return false;
        const auto drive = input.bytes[0];
        if (!((drive >= 'A' && drive <= 'Z') || (drive >= 'a' && drive <= 'z')))
            return false;

        wchar_t path[4100] = L"\\??\\";
        const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            reinterpret_cast<const char*>(input.bytes), static_cast<int>(input.size), path + 4, 4096);
        if (!length)
            return false;
        for (int index = 4; index < length + 4; ++index) {
            if (path[index] == '/')
                path[index] = '\\';
        }
        const auto bytes = static_cast<USHORT>((length + 4) * sizeof(wchar_t));
        UNICODE_STRING name{bytes, bytes, path};
        OBJECT_ATTRIBUTES attributes{};
        // Reject reparse points during lookup, including intermediate components.
        InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | OBJ_DONT_REPARSE, nullptr, nullptr);
        IO_STATUS_BLOCK status{};
        const DWORD type = access == Access::Directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE;
        DWORD disposition = FILE_OPEN;
        if (access == Access::Lock)
            disposition = FILE_OPEN_IF;
        else if (access == Access::Create)
            disposition = FILE_CREATE;
        DWORD rights = GENERIC_READ | SYNCHRONIZE;
        if (access != Access::Read)
            rights |= GENERIC_WRITE;
        HANDLE opened = nullptr;
        const auto result = NtCreateFile(&opened, rights, &attributes, &status, nullptr, FILE_ATTRIBUTE_NORMAL,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, disposition,
            type | FILE_SYNCHRONOUS_IO_NONALERT, nullptr, 0);
        if (result < 0) {
            if (error)
                *error = RtlNtStatusToDosError(result);
            return false;
        }
        handle = opened;
        return GetFileType(handle) == FILE_TYPE_DISK;
    }

    bool lock(const pipelang_dependency_request_v1& input)
    {
        OVERLAPPED offset{};
        return open(input, Access::Lock) &&
            LockFileEx(handle, LOCKFILE_FAIL_IMMEDIATELY | LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &offset);
    }
};

void readRange(const pipelang_dependency_request_v1& input, pipelang_dependency_reply_v1& reply)
{
    Descriptor file;
    LARGE_INTEGER offset{};
    offset.QuadPart = input.scalar;
    DWORD count = 0;
    if (file.open(input, Access::Read) && SetFilePointerEx(file.handle, offset, nullptr, FILE_BEGIN) &&
        ReadFile(file.handle, input.output, static_cast<DWORD>(input.output_capacity), &count, nullptr))
        reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, count};
}

void filePresent(const pipelang_dependency_request_v1& input, pipelang_dependency_reply_v1& reply)
{
    Descriptor file;
    DWORD error = ERROR_INVALID_NAME;
    if (file.open(input, Access::Read, &error))
        reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 1, 0};
    else if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}

void syncReplacement(const pipelang_dependency_request_v1& input, pipelang_dependency_reply_v1& reply)
{
    Descriptor file;
    if (!file.open(input, Access::Sync) || !FlushFileBuffers(file.handle))
        return;
    auto parent = input;
    while (parent.size > 3 && parent.bytes[parent.size - 1] != '/' && parent.bytes[parent.size - 1] != '\\')
        --parent.size;
    if (parent.size > 3)
        --parent.size;
    Descriptor directory;
    if (directory.open(parent, Access::Directory) && FlushFileBuffers(directory.handle))
        reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
}
}
