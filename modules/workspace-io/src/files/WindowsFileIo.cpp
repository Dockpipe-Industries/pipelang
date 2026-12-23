// SPDX-License-Identifier: Apache-2.0
#include "FileIo.hpp"
#include "../primitives/Hashing.hpp"
#include "../primitives/WorkspacePath.hpp"
#include <aclapi.h>
#include <array>
#include <memory>

namespace pipelang::workspace {
namespace {

bool admittedOwner(HANDLE file, bool requirePrivate)
{
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR raw = nullptr;
    if (GetSecurityInfo(file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
            &owner, nullptr, &acl, nullptr, &raw) != ERROR_SUCCESS)
        return false;
    std::unique_ptr<void, decltype(&LocalFree)> security(raw, LocalFree);

    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    std::unique_ptr<void, decltype(&CloseHandle)> processToken(token, CloseHandle);
    alignas(TOKEN_USER) std::array<unsigned char, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> user{};
    DWORD size = 0;
    if (!GetTokenInformation(token, TokenUser, user.data(), user.size(), &size) ||
        !owner || !EqualSid(owner, reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid))
        return false;
    if (!requirePrivate)
        return true;
    if (!acl || !IsValidAcl(acl))
        return false;

    for (DWORD i = 0; i < acl->AceCount; ++i) {
        void* rawAce = nullptr;
        if (!GetAce(acl, i, &rawAce))
            return false;
        auto* header = static_cast<ACE_HEADER*>(rawAce);
        if (header->AceType == ACCESS_DENIED_ACE_TYPE || (header->AceFlags & INHERIT_ONLY_ACE))
            continue;
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE)
            return false;
        auto* principal = &static_cast<ACCESS_ALLOWED_ACE*>(rawAce)->SidStart;
        if (!EqualSid(principal, owner) && !IsWellKnownSid(principal, WinLocalSystemSid) &&
            !IsWellKnownSid(principal, WinBuiltinAdministratorsSid))
            return false;
    }
    return true;
}

std::string parentOf(const std::string& path)
{
    const auto separator = path.rfind('/');
    return separator == std::string::npos ? "" : path.substr(0, separator);
}

}

FileIo::FileIo(std::string home, Cancellation cancelled)
    : home_(std::move(home)), root_(WorkspacePath::openAbsoluteDirectory(home_)), cancelled_(std::move(cancelled))
{
    if (!rootIdentity_.load(root_.get()) || !admittedOwner(root_.get(), true))
        throw WorkspaceError("insecure_root");
}

void FileIo::verifyRoot() const
{
    checkCancellation(cancelled_);
    auto current = WorkspacePath::openAbsoluteDirectory(home_);
    Metadata info;
    if (!info.load(current.get()) || !rootIdentity_.sameObject(info) || !admittedOwner(current.get(), true))
        throw WorkspaceError("root_changed");
}

OwnedFd FileIo::openDirectory(const std::string& relative) const
{
    auto components = WorkspacePath::components(relative, true);
    verifyRoot();
    auto directory = WorkspacePath::openAbsoluteDirectory(home_);
    if (!rootIdentity_.sameObject(WorkspacePath::metadata(directory.get())) || !admittedOwner(directory.get(), true))
        throw WorkspaceError("root_changed");
    for (const auto& component : components) {
        checkCancellation(cancelled_);
        auto child = WorkspacePath::openWorkspaceChild(directory.get(), component, FILE_LIST_DIRECTORY | FILE_TRAVERSE);
        Metadata info;
        if (!child || !info.load(child.get()) || !info.directory || info.st_dev != rootIdentity_.st_dev)
            throw WorkspaceError("invalid_path");
        directory = std::move(child);
    }
    return directory;
}

FileData FileIo::read(const std::string& relative) const
{
    const auto name = WorkspacePath::components(relative).back();
    auto parent = openDirectory(parentOf(relative));
    auto file = WorkspacePath::openWorkspaceChild(parent.get(), name, FILE_READ_DATA | READ_CONTROL);
    Metadata before;
    if (!file || !before.load(file.get()) || before.directory || before.st_nlink != 1 ||
        before.st_dev != rootIdentity_.st_dev || !admittedOwner(file.get(), false))
        throw WorkspaceError("not_regular");
    if (before.st_size < 0 || before.st_size > 1024 * 1024)
        throw WorkspaceError("limit");

    FileData data;
    data.bytes.reserve(before.st_size);
    std::array<std::uint8_t, 65536> block{};
    for (;;) {
        checkCancellation(cancelled_);
        DWORD count = 0;
        if (!ReadFile(file.get(), block.data(), block.size(), &count, nullptr))
            throw WorkspaceError("io_failure");
        if (count == 0)
            break;
        if (data.bytes.size() + count > static_cast<std::size_t>(before.st_size))
            throw WorkspaceError("changed");
        data.bytes.insert(data.bytes.end(), block.begin(), block.begin() + count);
    }

    auto currentParent = openDirectory(parentOf(relative));
    auto current = WorkspacePath::openWorkspaceChild(currentParent.get(), name, READ_CONTROL);
    Metadata after;
    if (data.bytes.size() != static_cast<std::size_t>(before.st_size) ||
        !after.load(file.get()) || before != after || !current || !after.load(current.get()) ||
        before != after || !admittedOwner(current.get(), false))
        throw WorkspaceError("changed");
    data.identity = WorkspacePath::identity(before);
    data.hash = Hashing::bytes(data.bytes);
    return data;
}

std::string FileIo::resolve(const std::string& relative) const
{
    if (relative.empty()) {
        verifyRoot();
        return home_;
    }
    const auto name = WorkspacePath::components(relative).back();
    auto parent = openDirectory(parentOf(relative));
    auto file = WorkspacePath::openWorkspaceChild(parent.get(), name, READ_CONTROL);
    Metadata info;
    if (!file || !info.load(file.get()) || info.st_dev != rootIdentity_.st_dev)
        throw WorkspaceError("invalid_path");
    if (!info.directory)
        (void)read(relative);
    return home_ + "/" + relative;
}

void FileIo::writeNew(const std::string&, const std::vector<std::uint8_t>&) const
{
    throw WorkspaceError("unsupported");
}

void FileIo::replace(const std::string&, const std::string&, const std::vector<std::uint8_t>&) const
{
    throw WorkspaceError("unsupported");
}

void FileIo::makeDirectory(const std::string&) const
{
    throw WorkspaceError("unsupported");
}

}
