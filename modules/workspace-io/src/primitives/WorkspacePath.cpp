// SPDX-License-Identifier: Apache-2.0
#include "WorkspacePath.hpp"
#include "WorkspaceError.hpp"
#include <pipelang/model/byte_buffer.hpp>
#include <fcntl.h>
#include <algorithm>

namespace pipelang::workspace {
void WorkspacePath::validateText(const std::string& text) {
    try {
        (void)pipelang::model::ByteBuffer::FromUtf8(text);
    } catch (const pipelang::model::ExecutionFailure&) {
        throw WorkspaceError("invalid_path");
    }
}
std::vector<std::string> WorkspacePath::components(const std::string& relative, bool allowRoot) {
    if (relative.empty() && allowRoot)
        return {};
    if (relative.empty() || relative.size() > 4096 || relative.front() == '/' ||
        relative.find('\0') != std::string::npos || relative.find('\\') != std::string::npos)
        throw WorkspaceError("invalid_path");
    validateText(relative);
    std::vector<std::string> result;
    std::size_t position = 0;
    while (position <= relative.size()) {
        auto end = relative.find('/', position);
        auto component = relative.substr(position, end == std::string::npos ? end : end - position);
        std::string folded = component;
        std::transform(folded.begin(), folded.end(), folded.begin(), [](unsigned char value) {
            return value >= 'A' && value <= 'Z' ? static_cast<char>(value + 32) : static_cast<char>(value);
        });
        if (component.empty() || component == "." || component == ".." || folded == ".git" || component.size() > 255)
            throw WorkspaceError("invalid_path");
#ifdef _WIN32
        if (component.ends_with('.') || component.ends_with(' ') || component.find(':') != std::string::npos)
            throw WorkspaceError("invalid_path");
#endif
        result.push_back(component);
        if (end == std::string::npos)
            break;
        position = end + 1;
    }
    return result;
}
Metadata WorkspacePath::metadata(Descriptor file)
{
    Metadata info{};
#ifdef _WIN32
    if (!info.load(file))
#else
    if (::fstat(file, &info) != 0)
#endif
        throw WorkspaceError("io_failure");
    return info;
}

#ifdef _WIN32
OwnedFd WorkspacePath::openAbsoluteDirectory(const std::string& absolute)
{
    auto path = absolute;
    std::replace(path.begin(), path.end(), '\\', '/');
    if (!native_files::drivePath(path) || path.size() > 4096 || path.find('\0') != std::string::npos)
        throw WorkspaceError("invalid_root");
    validateText(path);

    auto directory = OwnedFd::open(nullptr, path.substr(0, 3), FILE_TRAVERSE);
    Metadata volume;
    if (!directory || !volume.load(directory.get()) || !volume.directory)
        throw WorkspaceError("invalid_root");

    std::size_t position = 3;
    while (position < path.size()) {
        auto end = path.find('/', position);
        const auto name = path.substr(position, end - position);
        const auto access = end == std::string::npos || end + 1 == path.size()
            ? FILE_TRAVERSE | FILE_LIST_DIRECTORY | READ_CONTROL : FILE_TRAVERSE;
        auto next = OwnedFd::open(directory.get(), name, access);
        Metadata info;
        if (!next || !info.load(next.get()) || !info.directory || info.st_dev != volume.st_dev)
            throw WorkspaceError("invalid_root");
        directory = std::move(next);
        if (end == std::string::npos)
            break;
        position = end + 1;
    }
    return directory;
}

std::string WorkspacePath::identity(const Metadata& info)
{
    return "windows:" + info.identity();
}

bool WorkspacePath::sameFile(const Metadata& left, const Metadata& right)
{
    return left.sameObject(right);
}

bool WorkspacePath::unchanged(const Metadata& left, const Metadata& right)
{
    return left == right;
}

std::string WorkspacePath::revision(const Metadata& info)
{
    return info.revision();
}
#else
OwnedFd WorkspacePath::openAbsoluteDirectory(const std::string& absolute) {
    if (absolute.empty() || absolute.front() != '/' || absolute.size() > 4096 || absolute.find('\0') != std::string::npos)
        throw WorkspaceError("invalid_root");
    validateText(absolute);
    OwnedFd current(::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    std::size_t position = 1;
    while (position < absolute.size()) {
        auto end = absolute.find('/', position);
        auto component = absolute.substr(position, end == std::string::npos ? end : end - position);
        if (component.empty() || component == "." || component == "..")
            throw WorkspaceError("invalid_root");
        OwnedFd next(::openat(current.get(), component.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (!next)
            throw WorkspaceError("invalid_root");
        current = std::move(next);
        if (end == std::string::npos)
            break;
        position = end + 1;
    }
    return current;
}
std::string WorkspacePath::identity(const struct stat& info) {
    return "unix:" + std::to_string(info.st_dev) + ":" + std::to_string(info.st_ino);
}
bool WorkspacePath::sameFile(const struct stat& left, const struct stat& right) {
    return left.st_dev == right.st_dev && left.st_ino == right.st_ino;
}
std::string WorkspacePath::revision(const Metadata& info)
{
#ifdef __APPLE__
    const auto modified = info.st_mtimespec;
    const auto changed = info.st_ctimespec;
#else
    const auto modified = info.st_mtim;
    const auto changed = info.st_ctim;
#endif
    return std::to_string(info.st_size) + ":" + std::to_string(modified.tv_sec) + ":" +
        std::to_string(modified.tv_nsec) + ":" + std::to_string(changed.tv_sec) + ":" +
        std::to_string(changed.tv_nsec);
}

bool WorkspacePath::unchanged(const Metadata& left, const Metadata& right)
{
    return sameFile(left, right) && revision(left) == revision(right);
}
#endif
}
