// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "DocumentationOutput.hpp"
#include "manifest.hpp"

#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pipelang::tools {
namespace {

#ifdef _WIN32
struct CloseDirectory {
    void operator()(void* handle) const { CloseHandle(handle); }
};

using DirectoryHandle = std::unique_ptr<void, CloseDirectory>;

DirectoryHandle openDirectory(const fs::path& path)
{
    const auto handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    require(handle != INVALID_HANDLE_VALUE, "cannot pin documentation output directory");

    DirectoryHandle directory(handle);
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    require(GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &attributes, sizeof(attributes)) &&
            (attributes.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !(attributes.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT),
            "documentation output directories must be ordinary directories");
    return directory;
}
#else
class FileDescriptor final {
public:
    explicit FileDescriptor(int descriptor) : descriptor_(descriptor) {}
    ~FileDescriptor()
    {
        if (descriptor_ >= 0)
            ::close(descriptor_);
    }

    FileDescriptor(FileDescriptor&& other) noexcept : descriptor_(std::exchange(other.descriptor_, -1)) {}
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;

    void swap(FileDescriptor& other) noexcept { std::swap(descriptor_, other.descriptor_); }

    int get() const { return descriptor_; }

private:
    int descriptor_;
};

FileDescriptor openDirectory(const fs::path& path, bool create)
{
#if defined(O_SEARCH)
    constexpr int access = O_SEARCH;
#elif defined(O_PATH)
    constexpr int access = O_PATH;
#else
    constexpr int access = O_RDONLY;
#endif
    constexpr int flags = access | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
    FileDescriptor directory(::open(path.root_path().c_str(), flags));
    require(directory.get() >= 0, "cannot open documentation output root");

    for (const auto& component : path.relative_path()) {
        int child = ::openat(directory.get(), component.c_str(), flags);
        if (child < 0 && errno == ENOENT && create) {
            const int result = ::mkdirat(directory.get(), component.c_str(), 0700);
            require(result == 0 || errno == EEXIST, "cannot create documentation output directory");
            child = ::openat(directory.get(), component.c_str(), flags);
        }
        FileDescriptor opened(child);
        require(opened.get() >= 0, "cannot pin documentation output directory");
        // Keep the current directory alive until its verified child is open.
        directory.swap(opened);
    }
    return directory;
}

void stageAndPublish(int directory, const fs::path& name, std::string_view bytes)
{
    const auto temporary = ".pipelang-docs-" + uniqueName();
    const FileDescriptor stage(::openat(directory, temporary.c_str(),
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    require(stage.get() >= 0, "cannot stage documentation output");
    try {
        while (!bytes.empty()) {
            const auto written = ::write(stage.get(), bytes.data(), bytes.size());
            if (written < 0 && errno == EINTR)
                continue;
            require(written > 0, "cannot write staged documentation output");
            bytes.remove_prefix(static_cast<std::size_t>(written));
        }
        require(::fsync(stage.get()) == 0, "cannot synchronize staged documentation output");
        require(::renameat(directory, temporary.c_str(), directory, name.c_str()) == 0,
                "cannot publish staged documentation output");
    } catch (...) {
        ::unlinkat(directory, temporary.c_str(), 0);
        throw;
    }
}
#endif

}

class DocumentationOutput::Directory final {
public:
#ifdef _WIN32
    explicit Directory(const fs::path& path)
    {
        auto current = path.root_path();
        ancestors_.push_back(openDirectory(current));
        // Keep the traversed names in place until the atomic rename completes.
        for (const auto& component : path.relative_path()) {
            current /= component;
            fs::create_directory(current);
            ancestors_.push_back(openDirectory(current));
        }
    }

    void write(const fs::path& path, std::string_view bytes) const
    {
        atomicWriteWindowsOwnerOnly(path, bytes);
    }

private:
    std::vector<DirectoryHandle> ancestors_;
#else
    explicit Directory(const fs::path& path) : handle_(openDirectory(path, true)) {}

    void write(const fs::path& path, std::string_view bytes) const
    {
        const auto current = openDirectory(path.parent_path(), false);
        struct stat originalInfo{};
        struct stat currentInfo{};
        require(::fstat(handle_.get(), &originalInfo) == 0 &&
                ::fstat(current.get(), &currentInfo) == 0 &&
                originalInfo.st_dev == currentInfo.st_dev && originalInfo.st_ino == currentInfo.st_ino,
                "documentation output directory changed during compilation");
        stageAndPublish(handle_.get(), path.filename(), bytes);
    }

private:
    FileDescriptor handle_;
#endif
};

DocumentationOutput::DocumentationOutput(const fs::path& destination)
    : path_(destination), directory_(std::make_unique<Directory>(destination.parent_path()))
{
}

DocumentationOutput::~DocumentationOutput() = default;

void DocumentationOutput::write(std::string_view bytes) const
{
    directory_->write(path_, bytes);
}

}
