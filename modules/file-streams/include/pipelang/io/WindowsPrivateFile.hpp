// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "LinuxFiles.hpp"
#include <aclapi.h>
#include <memory>

namespace pipelang::io::detail {

inline bool privateAccess(HANDLE file, Work& work)
{
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR raw = nullptr;
    work.attempt();
    if (GetSecurityInfo(file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                        &owner, nullptr, &acl, nullptr, &raw) != ERROR_SUCCESS)
        return false;
    std::unique_ptr<void, decltype(&LocalFree)> descriptor(raw, LocalFree);
    if (!owner || !acl || !IsValidAcl(acl))
        return false;

    Reservation tokenSlot(Reservation::Kind::Descriptors);
    HANDLE token = nullptr;
    work.attempt();
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    std::unique_ptr<void, decltype(&CloseHandle)> held(token, CloseHandle);
    alignas(TOKEN_USER) std::array<unsigned char, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> storage{};
    DWORD length = 0;
    work.attempt();
    if (!GetTokenInformation(token, TokenUser, storage.data(), storage.size(), &length) ||
        !EqualSid(owner, reinterpret_cast<TOKEN_USER*>(storage.data())->User.Sid))
        return false;

    for (DWORD index = 0; index < acl->AceCount; ++index) {
        void* entry = nullptr;
        work.attempt();
        if (!GetAce(acl, index, &entry))
            return false;
        const auto* header = static_cast<const ACE_HEADER*>(entry);
        if (header->AceType == ACCESS_DENIED_ACE_TYPE)
            continue;
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE)
            return false;
        auto* principal = &static_cast<ACCESS_ALLOWED_ACE*>(entry)->SidStart;
        if (!EqualSid(principal, owner) && !IsWellKnownSid(principal, WinLocalSystemSid))
            return false;
    }
    return true;
}

}
