// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "WorkspaceHandle.hpp"
#include <aclapi.h>
#include <array>

namespace pipelang::native_app_v19::windows_workspace {

// Never inherit a writable parent ACL on a new workspace. Both files and
// subdirectories inherit the current user's access inside the private root.
class PrivateDirectoryAccess {
    alignas(TOKEN_USER) std::array<std::byte, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> user_{};
    alignas(ACL) std::array<std::byte, sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE> acl_{};
    SECURITY_DESCRIPTOR descriptor_{};

public:
    /// Return a descriptor borrowed from this object, or null if ownership
    /// cannot be trusted or the private access rules cannot be prepared.
    PSECURITY_DESCRIPTOR prepare(HANDLE scratch)
    {
        Handle token;
        DWORD length = 0;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.value) ||
            !GetTokenInformation(token.value, TokenUser, user_.data(), sizeof(user_), &length))
            return nullptr;
        const auto sid = reinterpret_cast<const TOKEN_USER*>(user_.data())->User.Sid;
        PSID owner = nullptr;
        PSECURITY_DESCRIPTOR info = nullptr;
        if (GetSecurityInfo(scratch, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr,
                            nullptr, nullptr, &info) != ERROR_SUCCESS)
            return nullptr;
        const bool trusted = owner && (EqualSid(owner, sid) || IsWellKnownSid(owner, WinLocalSystemSid) ||
                                      IsWellKnownSid(owner, WinBuiltinAdministratorsSid));
        LocalFree(info);
        auto* acl = reinterpret_cast<ACL*>(acl_.data());
        if (!trusted || !InitializeAcl(acl, sizeof(acl_), ACL_REVISION) ||
            !AddAccessAllowedAceEx(acl, ACL_REVISION, OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE,
                                   FILE_ALL_ACCESS, sid) ||
            !InitializeSecurityDescriptor(&descriptor_, SECURITY_DESCRIPTOR_REVISION) ||
            !SetSecurityDescriptorDacl(&descriptor_, TRUE, acl, FALSE) ||
            !SetSecurityDescriptorControl(&descriptor_, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
            return nullptr;
        return &descriptor_;
    }
};

}
