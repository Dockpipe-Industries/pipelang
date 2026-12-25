// SPDX-License-Identifier: Apache-2.0
#include "FileIo.hpp"
#include "../primitives/Hashing.hpp"
#include "../primitives/WorkspacePath.hpp"
#include <aclapi.h>
#include "../primitives/Uuid.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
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

namespace {
using NativeHandle = std::unique_ptr<void, decltype(&CloseHandle)>;
constexpr auto collision = static_cast<NTSTATUS>(0xc0000035u);

class MutationLock {
    NativeHandle mutex_{nullptr, CloseHandle};

public:
    MutationLock(const Metadata& root, const Cancellation& cancelled)
    {
        const auto identity = root.identity();
        const auto name = L"Global\\PipeLangWorkspace-" + std::wstring(identity.begin(), identity.end());
        mutex_.reset(CreateMutexW(nullptr, FALSE, name.c_str()));
        if (!mutex_)
            throw WorkspaceError("lock_failed");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        for (;;) {
            checkCancellation(cancelled);
            const auto result = WaitForSingleObject(mutex_.get(), 10);
            if (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED)
                return;
            if (result != WAIT_TIMEOUT)
                throw WorkspaceError("lock_failed");
            if (std::chrono::steady_clock::now() >= deadline)
                throw WorkspaceError("busy");
        }
    }

    ~MutationLock() { ReleaseMutex(mutex_.get()); }
};

std::wstring wideComponent(const std::string& component)
{
    std::wstring result(component.size(), wchar_t{});
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, component.data(),
        static_cast<int>(component.size()), result.data(), static_cast<int>(result.size()));
    if (!count)
        throw WorkspaceError("invalid_path");
    result.resize(count);
    return result;
}

// The validated root's user is also the owner of new entries on elevated hosts.
// Set the private ACL at creation so a staging file never inherits wider access.
NativeHandle createEntry(HANDLE root, HANDLE parent, const std::string& component, bool directory)
{
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR raw = nullptr;
    if (GetSecurityInfo(root, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr,
                        nullptr, nullptr, &raw) != ERROR_SUCCESS)
        throw WorkspaceError("io_failure");
    std::unique_ptr<void, decltype(&LocalFree)> original(raw, LocalFree);
    alignas(ACL) std::array<unsigned char, sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE> storage{};
    auto* acl = reinterpret_cast<ACL*>(storage.data());
    SECURITY_DESCRIPTOR security{};
    if (!owner || !InitializeAcl(acl, storage.size(), ACL_REVISION) ||
        !AddAccessAllowedAceEx(acl, ACL_REVISION, directory ? OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE : 0,
                               FILE_ALL_ACCESS, owner) ||
        !InitializeSecurityDescriptor(&security, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorOwner(&security, owner, FALSE) ||
        !SetSecurityDescriptorDacl(&security, TRUE, acl, FALSE) ||
        !SetSecurityDescriptorControl(&security, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
        throw WorkspaceError("io_failure");

    auto wide = wideComponent(component);
    const auto length = static_cast<USHORT>(wide.size() * sizeof(wchar_t));
    UNICODE_STRING name{length, length, wide.data()};
    OBJECT_ATTRIBUTES attributes{};
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | OBJ_DONT_REPARSE, parent, &security);
    IO_STATUS_BLOCK io{};
    HANDLE opened = nullptr;
    const auto access = directory ? FILE_TRAVERSE : FILE_WRITE_DATA | DELETE;
    const auto kind = directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE;
    const auto status = NtCreateFile(&opened, access | READ_CONTROL | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
        &attributes, &io, nullptr, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_CREATE,
        kind | FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT, nullptr, 0);
    if (directory && status == collision)
        return {nullptr, CloseHandle};
    if (status < 0)
        throw WorkspaceError("io_failure");
    return {opened, CloseHandle};
}

void publishByHandle(HANDLE file, HANDLE parent, const std::string& name, bool replace)
{
    const auto destination = wideComponent(name);
    alignas(FILE_RENAME_INFORMATION) std::array<unsigned char,
        sizeof(FILE_RENAME_INFORMATION) + 255 * sizeof(wchar_t)> buffer{};
    auto* rename = reinterpret_cast<FILE_RENAME_INFORMATION*>(buffer.data());
    rename->ReplaceIfExists = replace;
    rename->RootDirectory = parent;
    rename->FileNameLength = static_cast<ULONG>(destination.size() * sizeof(wchar_t));
    std::memcpy(rename->FileName, destination.data(), rename->FileNameLength);
    IO_STATUS_BLOCK io{};
    const auto size = static_cast<ULONG>(offsetof(FILE_RENAME_INFORMATION, FileName) + rename->FileNameLength);
    const auto result = NtSetInformationFile(file, &io, rename, size, FileRenameInformation);
    if (!replace && result == collision)
        throw WorkspaceError("already_exists");
    if (result < 0)
        throw WorkspaceError("io_failure");
}
}

void FileIo::writeNew(const std::string& relative, const std::vector<std::uint8_t>& bytes) const
{
    publish(relative, bytes, nullptr);
}

void FileIo::replace(const std::string& relative, const std::string& expectedHash,
                     const std::vector<std::uint8_t>& bytes) const
{
    if (expectedHash.size() != 64 || expectedHash.find_first_not_of("0123456789abcdef") != std::string::npos)
        throw WorkspaceError("invalid_revision");
    publish(relative, bytes, &expectedHash);
}

void FileIo::publish(const std::string& relative, const std::vector<std::uint8_t>& bytes,
                     const std::string* expectedHash) const
{
    const auto name = WorkspacePath::components(relative).back();
    if (bytes.size() > 1024 * 1024)
        throw WorkspaceError("limit");
    MutationLock lock(rootIdentity_, cancelled_);
    const auto parentPath = parentOf(relative);
    auto parent = openDirectory(parentPath);
    const auto identity = WorkspacePath::metadata(parent.get());
    Metadata previous;
    if (expectedHash) {
        auto current = WorkspacePath::openWorkspaceChild(parent.get(), name, READ_CONTROL);
        if (!current)
            throw WorkspaceError("not_found");
        previous = WorkspacePath::metadata(current.get());
        if (read(relative).hash != *expectedHash)
            throw WorkspaceError("stale_revision");
    }

    checkCancellation(cancelled_);
    auto file = createEntry(root_.get(), parent.get(), ".workspace-save-" + Uuid::create(), false);
    bool published = false;
    try {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            checkCancellation(cancelled_);
            DWORD written = 0;
            const auto count = static_cast<DWORD>(std::min<std::size_t>(65536, bytes.size() - offset));
            if (!WriteFile(file.get(), bytes.data() + offset, count, &written, nullptr) || !written)
                throw WorkspaceError("io_failure");
            offset += written;
        }
        if (!FlushFileBuffers(file.get()))
            throw WorkspaceError("io_failure");
        const auto staged = WorkspacePath::metadata(file.get());
        const auto currentParent = openDirectory(parentPath);
        if (!identity.sameObject(WorkspacePath::metadata(currentParent.get())) || staged.st_nlink != 1)
            throw WorkspaceError("changed");
        if (expectedHash) {
            auto current = WorkspacePath::openWorkspaceChild(parent.get(), name, READ_CONTROL);
            if (!current || previous != WorkspacePath::metadata(current.get()))
                throw WorkspaceError("stale_revision");
        }
        checkCancellation(cancelled_);
        publishByHandle(file.get(), parent.get(), name, expectedHash != nullptr);
        published = true;
        file.reset();
        if (read(relative).hash != Hashing::bytes(bytes))
            throw WorkspaceError("unknown_effect");
    } catch (...) {
        FILE_DISPOSITION_INFO disposition{TRUE};
        if (published || !SetFileInformationByHandle(file.get(), FileDispositionInfo,
                                                     &disposition, sizeof(disposition)))
            throw WorkspaceError("unknown_effect");
        throw;
    }
}

void FileIo::makeDirectory(const std::string& relative) const
{
    const auto components = WorkspacePath::components(relative);
    MutationLock lock(rootIdentity_, cancelled_);
    auto parent = openDirectory("");
    std::string prefix;
    bool changed = false;
    try {
        for (const auto& component : components) {
            checkCancellation(cancelled_);
            auto created = createEntry(root_.get(), parent.get(), component, true);
            if (created) {
                changed = true;
                created.reset();
            }
            if (!prefix.empty())
                prefix += '/';
            prefix += component;
            parent = openDirectory(prefix);
        }
    } catch (...) {
        if (changed)
            throw WorkspaceError("unknown_effect");
        throw;
    }
}
}
