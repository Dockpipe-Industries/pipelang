// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeWorkspace.hpp"
#include "NativeTextPool.hpp"
#include <pipelang/native/WindowsEntry.hpp>

#include <aclapi.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <vector>

namespace pipelang::native_app_v19 {
namespace {

using WorkspaceResult = model::Result<TextView>;
using native_files::WindowsEntry;
using native_files::WindowsMetadata;
constexpr std::size_t maximumWorkspaces = 8;
constexpr std::size_t maximumEntries = 4096;
constexpr unsigned maximumDepth = 24;
constexpr NTSTATUS nameCollision = static_cast<NTSTATUS>(0xc0000035u);

struct Handle {
    HANDLE value = nullptr;

    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept
    {
        std::swap(value, other.value);
        return *this;
    }
    ~Handle()
    {
        if (value)
            CloseHandle(value);
    }
};

// Never inherit a writable parent ACL on a new workspace. Both files and
// subdirectories inherit the current user's access inside the private root.
class PrivateDirectoryAccess {
    alignas(TOKEN_USER) std::array<std::byte, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> user_{};
    alignas(ACL) std::array<std::byte, sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE> acl_{};
    SECURITY_DESCRIPTOR descriptor_{};

public:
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

bool validComponent(std::string_view name)
{
    if (name.empty() || name.size() > 255 || name.back() == ' ' || name.back() == '.' ||
        name.find_first_of("\\/:*?\"<>|") != name.npos ||
        std::ranges::any_of(name, [](unsigned char value) { return value < 32; }))
        return false;
    auto stem = std::string(name.substr(0, name.find('.')));
    for (auto& letter : stem) {
        if (letter >= 'a' && letter <= 'z')
            letter -= 'a' - 'A';
    }
    while (!stem.empty() && stem.back() == ' ')
        stem.pop_back();
    if (stem == "CONIN$" || stem == "CONOUT$" || stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL")
        return false;
    return !(stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
             stem.back() >= '0' && stem.back() <= '9');
}

WindowsEntry openScratch(std::string_view path)
{
    auto parent = WindowsEntry::open(nullptr, path.substr(0, 3), FILE_TRAVERSE);
    WindowsMetadata metadata;
    if (!parent || !metadata.load(parent.get()) || !metadata.directory)
        return {};
    path.remove_prefix(3);
    for (;;) {
        const auto separator = path.find('/');
        const auto component = path.substr(0, separator);
        if (!validComponent(component))
            return {};
        const bool last = separator == path.npos;
        auto child = WindowsEntry::open(parent.get(), component,
            last ? FILE_TRAVERSE | FILE_ADD_SUBDIRECTORY | READ_CONTROL : FILE_TRAVERSE);
        if (!child || !metadata.load(child.get()) || !metadata.directory)
            return {};
        if (last)
            return child;
        parent = std::move(child);
        path.remove_prefix(separator + 1);
    }
}

// A relative open refers to exactly one entry. Denying delete sharing pins the
// object against renames until the held handle is released.
NTSTATUS openRelative(Handle& result, HANDLE parent, std::wstring_view name,
                      ACCESS_MASK access, PSECURITY_DESCRIPTOR security, bool create)
{
    const auto size = static_cast<USHORT>(name.size() * sizeof(wchar_t));
    UNICODE_STRING component{size, size, const_cast<wchar_t*>(name.data())};
    OBJECT_ATTRIBUTES attributes{};
    InitializeObjectAttributes(&attributes, &component, OBJ_CASE_INSENSITIVE, parent, security);
    IO_STATUS_BLOCK status{};
    const ULONG options = FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT |
                          (create ? FILE_DIRECTORY_FILE : 0);
    return NtCreateFile(&result.value, access | SYNCHRONIZE | FILE_READ_ATTRIBUTES, &attributes,
                        &status, nullptr, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        create ? FILE_CREATE : FILE_OPEN, options, nullptr, 0);
}

bool markDeleted(HANDLE entry)
{
    FILE_DISPOSITION_INFO disposition{TRUE};
    return SetFileInformationByHandle(entry, FileDispositionInfo, &disposition, sizeof(disposition));
}

const char* removeContents(HANDLE directory, unsigned depth, std::size_t& remaining)
{
    alignas(FILE_ID_BOTH_DIR_INFO) std::array<std::byte, 4096> buffer;
    auto query = FileIdBothDirectoryRestartInfo;
    for (;;) {
        if (!GetFileInformationByHandleEx(directory, query, buffer.data(), sizeof(buffer)))
            return GetLastError() == ERROR_NO_MORE_FILES ? nullptr : "workspace.cleanup_read_failed";
        query = FileIdBothDirectoryInfo;
        const auto* record = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(buffer.data());
        for (;;) {
            const std::wstring_view name(record->FileName, record->FileNameLength / sizeof(wchar_t));
            if (name != L"." && name != L"..") {
                if (remaining == 0)
                    return "workspace.cleanup_entry_limit";
                --remaining;
                const bool descend = (record->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                                     !(record->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
                Handle entry;
                if (openRelative(entry, directory, name, DELETE | (descend ? FILE_LIST_DIRECTORY : 0),
                                 nullptr, false) < 0)
                    return "workspace.cleanup_open_failed";
                BY_HANDLE_FILE_INFORMATION actual{};
                if (!GetFileInformationByHandle(entry.value, &actual) ||
                    actual.nFileIndexHigh != static_cast<DWORD>(record->FileId.HighPart) ||
                    actual.nFileIndexLow != record->FileId.LowPart ||
                    ((actual.dwFileAttributes ^ record->FileAttributes) &
                     (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
                    return "workspace.cleanup_ownership_lost";
                if (descend) {
                    if (depth == maximumDepth)
                        return "workspace.cleanup_depth_limit";
                    if (const auto failure = removeContents(entry.value, depth + 1, remaining))
                        return failure;
                }
                if (!markDeleted(entry.value))
                    return "workspace.cleanup_remove_failed";
            }
            if (!record->NextEntryOffset)
                break;
            record = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(
                reinterpret_cast<const std::byte*>(record) + record->NextEntryOffset);
        }
    }
}

struct OwnedDirectory {
    std::string path;
    Handle root;
    const char* remove() const
    {
        std::size_t remaining = maximumEntries;
        if (const auto failure = removeContents(root.value, 0, remaining))
            return failure;
        return markDeleted(root.value) ? nullptr : "workspace.cleanup_remove_failed";
    }
};

}

struct NativeWorkspace::Registry {
    std::vector<OwnedDirectory> directories;
    Registry() { directories.reserve(maximumWorkspaces); }
    ~Registry()
    {
        for (const auto& directory : directories)
            directory.remove();
    }
    auto find(std::string_view path)
    {
        return std::ranges::find(directories, path, &OwnedDirectory::path);
    }
};

NativeWorkspace::NativeWorkspace() = default;
NativeWorkspace::~NativeWorkspace() = default;

WorkspaceResult NativeWorkspace::create(std::string_view scratch, const model::CancellationToken& cancellation,
                                         NativeTextPool& paths)
{
    if (cancellation.is_cancelled())
        return WorkspaceResult::Cancelled("workspace.cancelled");
    if (scratch.size() <= 3 || scratch.size() > 3072)
        return WorkspaceResult::Failure("workspace.invalid_scratch");
    std::string path(scratch);
    std::ranges::replace(path, '\\', '/');
    if (!native_files::drivePath(path))
        return WorkspaceResult::Failure("workspace.invalid_scratch");
    auto parent = openScratch(path);
    if (!parent)
        return WorkspaceResult::Failure("workspace.scratch_open_failed");
    PrivateDirectoryAccess access;
    DWORD fileSystemFlags = 0;
    if (!GetVolumeInformationByHandleW(parent.get(), nullptr, 0, nullptr, nullptr, &fileSystemFlags, nullptr, 0) ||
        !(fileSystemFlags & FILE_PERSISTENT_ACLS))
        return WorkspaceResult::Failure("workspace.unsafe_scratch");
    const auto security = access.prepare(parent.get());
    if (!security)
        return WorkspaceResult::Failure("workspace.unsafe_scratch");
    if (!registry_)
        registry_ = std::make_unique<Registry>();
    if (registry_->directories.size() == maximumWorkspaces)
        return WorkspaceResult::Failure("workspace.active_limit");

    for (int attempt = 0; attempt < 8; ++attempt) {
        std::array<unsigned char, 16> bytes{};
        if (BCryptGenRandom(nullptr, bytes.data(), bytes.size(), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
            return WorkspaceResult::Failure("workspace.random_failed");
        constexpr std::string_view digits = "0123456789abcdef";
        std::string name = "pipelang-";
        for (auto byte : bytes) {
            name += digits[byte >> 4];
            name += digits[byte & 15];
        }
        const std::wstring wide(name.begin(), name.end());
        auto child = path + "/" + name;
        auto retained = paths.reserve(child);
        if (cancellation.is_cancelled())
            return WorkspaceResult::Cancelled("workspace.cancelled");
        Handle root;
        const auto result = openRelative(root, parent.get(), wide,
            FILE_LIST_DIRECTORY | FILE_ADD_SUBDIRECTORY | FILE_TRAVERSE | DELETE, security, true);
        if (result == nameCollision)
            continue;
        if (result < 0)
            return WorkspaceResult::Failure("workspace.create_failed");
        registry_->directories.push_back({std::move(child), std::move(root)});
        return WorkspaceResult::Success(retained.commit());
    }
    return WorkspaceResult::Failure("workspace.name_collision");
}

WorkspaceResult NativeWorkspace::createDirectory(std::string_view workspace, std::string_view name,
                                                  const model::CancellationToken& cancellation, NativeTextPool& paths)
{
    if (cancellation.is_cancelled())
        return WorkspaceResult::Cancelled("workspace.cancelled");
    if (!validComponent(name))
        return WorkspaceResult::Failure("workspace.invalid_name");
    std::array<wchar_t, 255> wide;
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()),
                                         wide.data(), static_cast<int>(wide.size()));
    if (!size)
        return WorkspaceResult::Failure("workspace.invalid_name");
    if (!registry_)
        return WorkspaceResult::Failure("workspace.not_owned");
    const auto directory = registry_->find(workspace);
    if (directory == registry_->directories.end())
        return WorkspaceResult::Failure("workspace.not_owned");
    auto retained = paths.reserve(directory->path + "/" + std::string(name));
    if (cancellation.is_cancelled())
        return WorkspaceResult::Cancelled("workspace.cancelled");
    Handle child;
    const auto result = openRelative(child, directory->root.value,
        std::wstring_view(wide.data(), static_cast<std::size_t>(size)), FILE_TRAVERSE, nullptr, true);
    if (result == nameCollision)
        return WorkspaceResult::Failure("workspace.child_exists");
    if (result < 0)
        return WorkspaceResult::Failure("workspace.child_create_failed");
    return WorkspaceResult::Success(retained.commit());
}

WorkspaceResult NativeWorkspace::dispose(std::string_view workspace)
{
    if (!registry_)
        return WorkspaceResult::Failure("workspace.not_owned");
    const auto directory = registry_->find(workspace);
    if (directory == registry_->directories.end())
        return WorkspaceResult::Failure("workspace.not_owned");
    if (const auto error = directory->remove())
        return WorkspaceResult::Failure(error);
    registry_->directories.erase(directory);
    return WorkspaceResult::Success({});
}

}
