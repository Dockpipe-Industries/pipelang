// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <pipelang/model/byte_buffer.hpp>
#include <pipelang/model/cancellation.hpp>
#include <algorithm>
#include <new>
#include <span>
#include <atomic>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace pipelang::native_app_v19::windows_files {

class File {
public:
    explicit File(HANDLE handle) : handle_(handle) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    ~File()
    {
        if (valid())
            CloseHandle(handle_);
    }

    bool valid() const
    {
        return handle_ != INVALID_HANDLE_VALUE;
    }

    HANDLE get() const
    {
        return handle_;
    }

private:
    HANDLE handle_;
};

inline std::wstring absolutePath(std::string_view path)
{
    if (path.empty() || path.size() > 4 * 32767)
        return {};
    const auto count = static_cast<int>(path.size());
    const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), count, nullptr, 0);
    if (size <= 0 || size >= 32767)
        return {};
    std::wstring input(size, L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), count, input.data(), size) != size)
        return {};
    std::wstring result(32768, L'\0');
    const auto length = GetFullPathNameW(input.c_str(), static_cast<DWORD>(result.size()), result.data(), nullptr);
    if (!length || length >= result.size())
        return {};
    result.resize(length);
    // File operations accept ordinary local files, never devices or named streams.
    if (result.size() < 4 || result[1] != L':' || result[2] != L'\\' || result.find(L':', 2) != std::wstring::npos)
        return {};
    return result;
}

inline bool publish(HANDLE file, const std::wstring& destination)
{
    const auto bytes = static_cast<DWORD>(destination.size() * sizeof(wchar_t));
    const auto size = static_cast<DWORD>(sizeof(FILE_RENAME_INFO) + bytes);
    std::vector<std::uint64_t> storage((size + 7) / 8);
    auto* rename = new (storage.data()) FILE_RENAME_INFO{};
    rename->ReplaceIfExists = TRUE;
    rename->FileNameLength = bytes;
    std::memcpy(rename->FileName, destination.data(), bytes);
    return SetFileInformationByHandle(file, FileRenameInfo, rename, size) != 0;
}

/// Write the replacement to a temporary file before publishing the new contents.
inline model::Result<void> replace(const std::wstring& destination,
    std::span<const std::uint8_t> bytes,
    const model::CancellationToken& token)
{
    using Result = model::Result<void>;
    if (destination.empty())
        return Result::Failure("file.invalid_path");
    const auto prefix = destination.substr(0, destination.find_last_of(L'\\') + 1)
        + L".pipelang-output-" + std::to_wstring(GetCurrentProcessId()) + L"-";
    static std::atomic<unsigned long long> sequence{0};
    for (int attempt = 0; attempt < 128; ++attempt) {
        if (token.is_cancelled())
            return Result::Cancelled("file.cancelled");
        const auto path = prefix + std::to_wstring(sequence.fetch_add(1, std::memory_order_relaxed));
        File stage(CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!stage.valid()) {
            if (GetLastError() == ERROR_FILE_EXISTS)
                continue;
            return Result::Failure("file.stage_failed");
        }
        const auto abort = [&](const char* reason) {
            FILE_DISPOSITION_INFO discard{TRUE};
            if (!SetFileInformationByHandle(stage.get(), FileDispositionInfo, &discard, sizeof(discard)))
                return Result::Failure(std::string("file.cleanup_failed (") + reason + ")");
            if (std::string_view(reason) == "file.cancelled")
                return Result::Cancelled(reason);
            return Result::Failure(reason);
        };
        while (!bytes.empty()) {
            if (token.is_cancelled())
                return abort("file.cancelled");
            DWORD written = 0;
            const auto chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 65536));
            if (!WriteFile(stage.get(), bytes.data(), chunk, &written, nullptr) || !written)
                return abort("file.write_failed");
            bytes = bytes.subspan(written);
        }
        if (!FlushFileBuffers(stage.get()))
            return abort("file.write_failed");
        if (token.is_cancelled())
            return abort("file.cancelled");
        if (!publish(stage.get(), destination))
            return abort("file.publish_failed");
        return Result::Success();
    }
    return Result::Failure("file.stage_failed");
}

}
