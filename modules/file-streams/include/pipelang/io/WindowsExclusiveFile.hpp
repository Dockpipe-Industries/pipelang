// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "WindowsPrivateFile.hpp"

namespace pipelang::io::detail {

class WindowsExclusiveFile {
    HANDLE handle_ = nullptr;

public:
    WindowsExclusiveFile() = default;
    WindowsExclusiveFile(const WindowsExclusiveFile&) = delete;
    WindowsExclusiveFile& operator=(const WindowsExclusiveFile&) = delete;
    ~WindowsExclusiveFile() { close(); }

    /// Borrow the handle until close or destruction. The caller must not close it.
    HANDLE get() const { return handle_; }

    /// Release ownership even if CloseHandle fails. Return false on failure.
    /// Closing an empty owner succeeds and never removes a created file.
    bool close() noexcept
    {
        return !handle_ || CloseHandle(std::exchange(handle_, nullptr));
    }

    /// Create a persistent private file relative to parent on an empty owner.
    /// On success this object owns the handle until close or destruction.
    /// Return the native status so callers can distinguish a name collision
    /// from other creation failures. Invalid input, access setup failure,
    /// cancellation and work budget exhaustion can throw before creation.
    NTSTATUS create(HANDLE parent, const std::string& name, const model::CancellationToken& token, Work& work)
    {
        if (name.size() > 1020 || name.back() == '.' || name.back() == ' ' ||
            name.find_first_of(":*?\"<>|") != name.npos)
            throw Error("io.invalid_path");
        std::array<wchar_t, 255> buffer{};
        work.attempt();
        const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(),
                                                static_cast<int>(name.size()), buffer.data(), buffer.size());
        if (!count)
            throw Error("io.invalid_path");

        Reservation tokenSlot(Reservation::Kind::Descriptors);
        HANDLE processToken = nullptr;
        work.attempt();
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &processToken))
            throw Error("io.output_mode");
        std::unique_ptr<void, decltype(&CloseHandle)> held(processToken, CloseHandle);
        alignas(TOKEN_USER) std::array<unsigned char, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> storage{};
        DWORD returned = 0;
        work.attempt();
        if (!GetTokenInformation(processToken, TokenUser, storage.data(), storage.size(), &returned))
            throw Error("io.output_mode");
        auto* user = reinterpret_cast<TOKEN_USER*>(storage.data())->User.Sid;
        alignas(ACL) std::array<unsigned char, sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE> raw{};
        auto* acl = reinterpret_cast<ACL*>(raw.data());
        SECURITY_DESCRIPTOR security{};
        if (!InitializeAcl(acl, raw.size(), ACL_REVISION) ||
            !AddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, user) ||
            !InitializeSecurityDescriptor(&security, SECURITY_DESCRIPTOR_REVISION) ||
            !SetSecurityDescriptorOwner(&security, user, FALSE) ||
            !SetSecurityDescriptorDacl(&security, TRUE, acl, FALSE) ||
            !SetSecurityDescriptorControl(&security, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
            throw Error("io.output_mode");

        const auto size = static_cast<USHORT>(count * sizeof(wchar_t));
        UNICODE_STRING component{size, size, buffer.data()};
        OBJECT_ATTRIBUTES attributes{};
        InitializeObjectAttributes(&attributes, &component, OBJ_CASE_INSENSITIVE | OBJ_DONT_REPARSE,
                                   parent, &security);
        IO_STATUS_BLOCK status{};
        checkCancelled(token);
        work.attempt();
        return NtCreateFile(&handle_, FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE | READ_CONTROL,
                            &attributes, &status, nullptr, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
                            FILE_CREATE, FILE_NON_DIRECTORY_FILE | FILE_OPEN_REPARSE_POINT |
                            FILE_SYNCHRONOUS_IO_NONALERT, nullptr, 0);
    }
};

}
