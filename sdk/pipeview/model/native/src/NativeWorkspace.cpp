// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeWorkspace.hpp"
#include "NativeTextPool.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <string>
#include <utility>
#include <vector>

#if defined(__linux__) || defined(__APPLE__)
#include <dirent.h>
#include <fcntl.h>
#ifdef __linux__
#include <linux/openat2.h>
#include <sys/random.h>
#include <sys/syscall.h>
#else
#include <cstdlib>
#endif
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pipelang::native_app_v19 {
namespace {

using WorkspaceResult = model::Result<TextView>;

#if defined(__linux__) || defined(__APPLE__)
constexpr std::size_t maximumWorkspaces = 8;
constexpr std::size_t maximumEntries = 4096;
constexpr std::size_t maximumDepth = 24;
constexpr std::size_t maximumScratchBytes = 3072;
constexpr std::size_t maximumChildNameBytes = 255;

class DirectoryDescriptor {
public:
    explicit DirectoryDescriptor(int descriptor) : descriptor_(descriptor) {}
    DirectoryDescriptor(DirectoryDescriptor&& other) noexcept : descriptor_(other.release()) {}

    DirectoryDescriptor& operator=(DirectoryDescriptor&& other) noexcept
    {
        std::swap(descriptor_, other.descriptor_);
        return *this;
    }

    ~DirectoryDescriptor()
    {
        if (descriptor_ >= 0)
            ::close(descriptor_);
    }

    int get() const { return descriptor_; }

    int release() { return std::exchange(descriptor_, -1); }

private:
    int descriptor_;
};

#ifdef __APPLE__
// Reject links in every component of the admitted scratch path. Child
// traversal uses single components relative to the held parent.
int openScratch(const char* path)
{
    return ::open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW_ANY);
}

int openChild(int parent, const char* name)
{
    DirectoryDescriptor child(::openat(parent, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    struct stat parentInfo {};
    struct stat childInfo {};
    if (child.get() < 0 || ::fstat(parent, &parentInfo) != 0 || ::fstat(child.get(), &childInfo) != 0 ||
        parentInfo.st_dev != childInfo.st_dev)
        return -1;
    return child.release();
}
#else
int openDirectory(int parent, const char* name, std::uint64_t resolution, std::uint64_t access = O_RDONLY)
{
    const open_how options{
        access | O_DIRECTORY | O_CLOEXEC,
        0,
        RESOLVE_NO_SYMLINKS | resolution,
    };
    return static_cast<int>(::syscall(SYS_openat2, parent, name, &options, sizeof(options)));
}

int openScratch(const char* path)
{
    return openDirectory(AT_FDCWD, path, 0, O_PATH);
}

int openChild(int parent, const char* name)
{
    return openDirectory(parent, name, RESOLVE_NO_XDEV);
}
#endif

bool validName(std::string_view name)
{
    return !name.empty() && name != "." && name != ".." &&
        name.find('/') == name.npos && name.find('\0') == name.npos;
}

bool validScratch(std::string_view path)
{
    if (path.size() <= 1 || path.size() > maximumScratchBytes || path.front() != '/')
        return false;

    path.remove_prefix(1);
    for (;;) {
        const auto separator = path.find('/');
        if (!validName(path.substr(0, separator)))
            return false;
        if (separator == path.npos)
            return true;
        path.remove_prefix(separator + 1);
    }
}

bool trustedScratch(int descriptor)
{
    struct stat metadata {};
    if (::fstat(descriptor, &metadata) != 0)
        return false;

    const auto owner = metadata.st_uid;
    const bool writableByOthers = (metadata.st_mode & (S_IWGRP | S_IWOTH)) != 0;
    const bool sticky = (metadata.st_mode & S_ISVTX) != 0;
    return (owner == ::geteuid() || owner == 0) && (!writableByOthers || sticky);
}

std::string workspaceName()
{
    std::array<unsigned char, 16> random{};
#ifdef __APPLE__
    ::arc4random_buf(random.data(), random.size());
#else
    if (::getrandom(random.data(), random.size(), GRND_NONBLOCK) != static_cast<ssize_t>(random.size()))
        return {};

#endif
    constexpr std::string_view hex = "0123456789abcdef";
    std::string name = "pipelang-";
    for (const auto byte : random) {
        name.push_back(hex[byte >> 4]);
        name.push_back(hex[byte & 15]);
    }
    return name;
}

bool sameDirectory(int parent, const char* name, int directory)
{
    struct stat expected {};
    struct stat actual {};
    return ::fstat(directory, &expected) == 0 &&
        ::fstatat(parent, name, &actual, AT_SYMLINK_NOFOLLOW) == 0 &&
        S_ISDIR(actual.st_mode) && expected.st_dev == actual.st_dev && expected.st_ino == actual.st_ino;
}

using CleanupError = const char*;

CleanupError removeContents(int directory, std::size_t depth, std::size_t& remaining)
{
    const int scan = openChild(directory, ".");
    if (scan < 0)
        return "workspace.cleanup_open_failed";
    DIR* stream = ::fdopendir(scan);
    if (!stream) {
        ::close(scan);
        return "workspace.cleanup_open_failed";
    }
    const auto closeStream = [](DIR* value) { ::closedir(value); };
    const std::unique_ptr<DIR, decltype(closeStream)> entries(stream, closeStream);

    for (;;) {
        errno = 0;
        const auto* entry = ::readdir(entries.get());
        if (!entry)
            return errno == 0 ? nullptr : "workspace.cleanup_read_failed";

        const std::string_view name(entry->d_name);
        if (name == "." || name == "..")
            continue;
        if (remaining == 0)
            return "workspace.cleanup_entry_limit";
        --remaining;

        struct stat metadata {};
        if (::fstatat(directory, entry->d_name, &metadata, AT_SYMLINK_NOFOLLOW) != 0)
            return "workspace.cleanup_inspect_failed";
        if (!S_ISDIR(metadata.st_mode)) {
            if (::unlinkat(directory, entry->d_name, 0) != 0)
                return "workspace.cleanup_remove_failed";
            continue;
        }

        if (depth == maximumDepth)
            return "workspace.cleanup_depth_limit";
        const DirectoryDescriptor child(openChild(directory, entry->d_name));
        if (child.get() < 0)
            return "workspace.cleanup_open_failed";
        if (const auto error = removeContents(child.get(), depth + 1, remaining))
            return error;
        if (!sameDirectory(directory, entry->d_name, child.get()))
            return "workspace.cleanup_ownership_lost";
        if (::unlinkat(directory, entry->d_name, AT_REMOVEDIR) != 0)
            return "workspace.cleanup_remove_failed";
    }
}

struct OwnedDirectory {
    std::string name;
    std::string path;
    DirectoryDescriptor parent;
    DirectoryDescriptor root;

    CleanupError remove() const
    {
        if (!sameDirectory(parent.get(), name.c_str(), root.get()))
            return "workspace.cleanup_ownership_lost";

        std::size_t remaining = maximumEntries;
        if (const auto error = removeContents(root.get(), 0, remaining))
            return error;
        if (!sameDirectory(parent.get(), name.c_str(), root.get()))
            return "workspace.cleanup_ownership_lost";
        if (::unlinkat(parent.get(), name.c_str(), AT_REMOVEDIR) != 0)
            return "workspace.cleanup_remove_failed";
        return nullptr;
    }
};
#endif

}

struct NativeWorkspace::Registry {
#if defined(__linux__) || defined(__APPLE__)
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
#endif
};

NativeWorkspace::NativeWorkspace() = default;
NativeWorkspace::~NativeWorkspace() = default;

WorkspaceResult NativeWorkspace::create(std::string_view scratch, const model::CancellationToken& cancellation,
                                          NativeTextPool& paths)
{
    if (cancellation.is_cancelled())
        return WorkspaceResult::Cancelled("workspace.cancelled");

#if defined(__linux__) || defined(__APPLE__)
    if (!validScratch(scratch))
        return WorkspaceResult::Failure("workspace.invalid_scratch");
    const std::string scratchPath(scratch);
    // The parent anchors relative operations and does not need to be listed.
    DirectoryDescriptor parent(openScratch(scratchPath.c_str()));
    if (parent.get() < 0) {
        if (errno == ENOSYS)
            return WorkspaceResult::Failure("workspace.unsupported");
        return WorkspaceResult::Failure("workspace.scratch_open_failed");
    }
    if (!trustedScratch(parent.get()))
        return WorkspaceResult::Failure("workspace.unsafe_scratch");

    if (!registry_)
        registry_ = std::make_unique<Registry>();
    if (registry_->directories.size() == maximumWorkspaces)
        return WorkspaceResult::Failure("workspace.active_limit");

    for (int attempt = 0; attempt < 8; ++attempt) {
        auto name = workspaceName();
        if (name.empty())
            return WorkspaceResult::Failure("workspace.random_failed");
        auto path = scratchPath + "/" + name;
        auto retainedPath = paths.reserve(path);
        if (cancellation.is_cancelled())
            return WorkspaceResult::Cancelled("workspace.cancelled");
        if (::mkdirat(parent.get(), name.c_str(), 0700) != 0) {
            if (errno == EEXIST)
                continue;
            return WorkspaceResult::Failure("workspace.create_failed");
        }
        DirectoryDescriptor root(openChild(parent.get(), name.c_str()));
        if (root.get() < 0) {
            if (::unlinkat(parent.get(), name.c_str(), AT_REMOVEDIR) != 0)
                return WorkspaceResult::Failure("workspace.open_failed | cleanup workspace.cleanup_remove_failed");
            return WorkspaceResult::Failure("workspace.open_failed");
        }

        registry_->directories.push_back({std::move(name), std::move(path), std::move(parent), std::move(root)});
        return WorkspaceResult::Success(retainedPath.commit());
    }
    return WorkspaceResult::Failure("workspace.name_collision");
#else
    (void)scratch;
    (void)paths;
    return WorkspaceResult::Failure("workspace.unsupported");
#endif
}

WorkspaceResult NativeWorkspace::createDirectory(std::string_view workspace, std::string_view name,
                                                  const model::CancellationToken& cancellation, NativeTextPool& paths)
{
    if (cancellation.is_cancelled())
        return WorkspaceResult::Cancelled("workspace.cancelled");

#if defined(__linux__) || defined(__APPLE__)
    if (!validName(name) || name.size() > maximumChildNameBytes)
        return WorkspaceResult::Failure("workspace.invalid_name");
    if (!registry_)
        return WorkspaceResult::Failure("workspace.not_owned");
    const auto directory = registry_->find(workspace);
    if (directory == registry_->directories.end())
        return WorkspaceResult::Failure("workspace.not_owned");
    if (!sameDirectory(directory->parent.get(), directory->name.c_str(), directory->root.get()))
        return WorkspaceResult::Failure("workspace.ownership_lost");

    const std::string child(name);
    auto retainedPath = paths.reserve(directory->path + "/" + child);
    if (cancellation.is_cancelled())
        return WorkspaceResult::Cancelled("workspace.cancelled");
    if (::mkdirat(directory->root.get(), child.c_str(), 0700) != 0) {
        if (errno == EEXIST)
            return WorkspaceResult::Failure("workspace.child_exists");
        return WorkspaceResult::Failure("workspace.child_create_failed");
    }
    return WorkspaceResult::Success(retainedPath.commit());
#else
    (void)workspace;
    (void)name;
    (void)paths;
    return WorkspaceResult::Failure("workspace.unsupported");
#endif
}

WorkspaceResult NativeWorkspace::dispose(std::string_view workspace)
{
#if defined(__linux__) || defined(__APPLE__)
    if (!registry_)
        return WorkspaceResult::Failure("workspace.not_owned");
    const auto directory = registry_->find(workspace);
    if (directory == registry_->directories.end())
        return WorkspaceResult::Failure("workspace.not_owned");
    if (const auto error = directory->remove())
        return WorkspaceResult::Failure(error);

    registry_->directories.erase(directory);
    return WorkspaceResult::Success({});
#else
    (void)workspace;
    return WorkspaceResult::Failure("workspace.unsupported");
#endif
}

}
