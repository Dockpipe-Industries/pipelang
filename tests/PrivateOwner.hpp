// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <array>
#include <filesystem>
#include <memory>
#include <stdexcept>

inline void ensurePrivateOwner(bool condition, const char* reason)
{
    if (!condition)
        throw std::runtime_error(reason);
}

// Elevated runners can assign new objects to the Administrators group.
// The installed workspace requires the actual process user as owner.
inline void assignPrivateOwner(const std::filesystem::path& path)
{
    HANDLE token = nullptr;
    ensurePrivateOwner(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token), "open process token");
    std::unique_ptr<void, decltype(&CloseHandle)> processToken(token, CloseHandle);
    alignas(TOKEN_USER) std::array<unsigned char, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> user{};
    DWORD size = 0;
    ensurePrivateOwner(GetTokenInformation(token, TokenUser, user.data(), user.size(), &size), "process user");
    const auto owner = reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;

    EXPLICIT_ACCESSW rule{};
    rule.grfAccessPermissions = FILE_ALL_ACCESS;
    rule.grfAccessMode = SET_ACCESS;
    rule.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    BuildTrusteeWithSidW(&rule.Trustee, owner);
    PACL acl = nullptr;
    ensurePrivateOwner(SetEntriesInAclW(1, &rule, nullptr, &acl) == ERROR_SUCCESS, "private access");
    std::unique_ptr<void, decltype(&LocalFree)> permissions(acl, LocalFree);

    auto name = path.native();
    ensurePrivateOwner(SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
        owner, nullptr, acl, nullptr) == ERROR_SUCCESS, "set private fixture ownership");
}
#endif
