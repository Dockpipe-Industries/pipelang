// SPDX-License-Identifier: Apache-2.0
#include "DirectoryScan.hpp"
#include <array>
#include <memory>
#ifndef _WIN32
#include <dirent.h>
#include <fcntl.h>
#endif

namespace pipelang::workspace {

void scanDirectory(Descriptor directory,
    const Metadata& before,
    const Cancellation& cancelled,
    const DirectoryVisitor& visit,
    std::chrono::steady_clock::time_point deadline)
{
    std::size_t scanned = 0;
    auto admit = [&](const std::string& name) {
        checkCancellation(cancelled);
        if (name == "." || name == "..")
            return false;
        if (++scanned > 10000 || std::chrono::steady_clock::now() >= deadline)
            throw WorkspaceError("directory_limit");
        try {
            WorkspacePath::components(name);
        } catch (const WorkspaceError&) {
            return false;
        }
        return true;
    };

#ifdef _WIN32
    alignas(FILE_ID_BOTH_DIR_INFO) std::array<unsigned char, 65536> buffer{};
    auto mode = FileIdBothDirectoryRestartInfo;
    for (;;) {
        if (!GetFileInformationByHandleEx(directory, mode, buffer.data(), buffer.size())) {
            if (GetLastError() == ERROR_NO_MORE_FILES)
                break;
            throw WorkspaceError("io_failure");
        }
        mode = FileIdBothDirectoryInfo;
        std::size_t offset = 0;
        for (;;) {
            if (offset > buffer.size() - sizeof(FILE_ID_BOTH_DIR_INFO))
                throw WorkspaceError("io_failure");
            const auto* entry = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(buffer.data() + offset);
            if (entry->FileNameLength > buffer.size() - offset - offsetof(FILE_ID_BOTH_DIR_INFO, FileName) ||
                entry->FileNameLength % sizeof(wchar_t) != 0)
                throw WorkspaceError("io_failure");

            std::string name(1020, '\0');
            int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, entry->FileName,
                entry->FileNameLength / sizeof(wchar_t), name.data(), name.size(), nullptr, nullptr);
            name.resize(size);
            if (admit(name) && !(entry->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                Metadata info;
                info.st_dev = before.st_dev;
                info.st_ino = entry->FileId.QuadPart;
                info.st_size = entry->EndOfFile.QuadPart;
                info.directory = (entry->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                info.modified = entry->LastWriteTime.QuadPart;
                info.changed = entry->ChangeTime.QuadPart;
                if (info.st_ino == 0)
                    throw WorkspaceError("io_failure");
                visit(name, info);
            }
            if (entry->NextEntryOffset == 0)
                break;
            offset += entry->NextEntryOffset;
        }
    }
#else
    int duplicate = ::fcntl(directory, F_DUPFD_CLOEXEC, 3);
    if (duplicate < 0)
        throw WorkspaceError("io_failure");
    DIR* stream = ::fdopendir(duplicate);
    if (!stream) {
        ::close(duplicate);
        throw WorkspaceError("io_failure");
    }
    auto closeDirectory = [](DIR* value) { ::closedir(value); };
    std::unique_ptr<DIR, decltype(closeDirectory)> owner(stream, closeDirectory);
    for (;;) {
        errno = 0;
        auto* entry = ::readdir(stream);
        if (!entry) {
            if (errno != 0)
                throw WorkspaceError("io_failure");
            break;
        }

        std::string name(entry->d_name);
        if (!admit(name))
            continue;
        Metadata info{};
        if (::fstatat(directory, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0)
            throw WorkspaceError("changed");
        if ((S_ISDIR(info.st_mode) || S_ISREG(info.st_mode)) && info.st_dev == before.st_dev)
            visit(name, info);
    }
#endif
    if (!WorkspacePath::unchanged(before, WorkspacePath::metadata(directory)))
        throw WorkspaceError("stale_cursor");
}

}
