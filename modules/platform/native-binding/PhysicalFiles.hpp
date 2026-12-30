// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Included by Platform.cpp so directory leases use the same private creation rules.
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#ifdef PIPELANG_APPLICATION_PROVIDER
#include "sha256_digest.hpp"
#endif
#ifdef __linux__
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace {

void requirePath(bool accepted)
{
    if (!accepted)
        throw std::invalid_argument("invalid physical path");
}

fs::path decodePath(std::string_view text)
{
    requirePath(!text.empty() && text.size() < 4096 &&
                text.find_first_of("\n\r\\") == text.npos && text.find('\0') == text.npos);
    const auto path = fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size()));
    requirePath(path.is_absolute() && path != path.root_path() && path.lexically_normal().generic_u8string() == path.generic_u8string());
#ifdef _WIN32
    requirePath(path.root_name().native().size() == 2 && text.find(':', 2) == text.npos);
#endif
    return path;
}

fs::path decodeRequestPath(const Request& request)
{
    // The wire length is 64 bits even when the local string view uses ILP32.
    requirePath(request.bytes && request.size > 0 && request.size < 4096);
    const auto length = static_cast<std::size_t>(request.size);
    return decodePath({reinterpret_cast<const char*>(request.bytes), length});
}

fs::file_type physicalKind(const fs::path& path)
{
    const auto type = fs::symlink_status(path).type();
    if (type == fs::file_type::not_found)
        return type;
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    requirePath(attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT));
#endif
    if (type == fs::file_type::regular)
        requirePath(fs::hard_link_count(path) == 1);
    else
        requirePath(type == fs::file_type::directory);
    return type;
}

void directories(const fs::path& path, bool create = false)
{
    auto current = path.root_path();
    for (const auto& component : path.relative_path()) {
        requirePath(!component.empty() && component != "." && component != "..");
        current /= component;
        if (create && physicalKind(current) == fs::file_type::not_found)
            fs::create_directory(current);
        requirePath(physicalKind(current) == fs::file_type::directory);
    }
}

template<class Operation>
void withPaths(const Request& input, Reply& output, bool pair, Operation operation) noexcept
{
    output = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
        if (cancelled(input, output) || !input.size || input.size > 8192)
            return;
        std::string_view text(reinterpret_cast<const char*>(input.bytes), input.size);
        auto separator = text.find('\n');
        requirePath((separator != text.npos) == pair);
        const auto first = decodePath(text.substr(0, separator));
        fs::path second;
        if (pair) {
            second = decodePath(text.substr(separator + 1));
            directories(second.parent_path());
        }
        const auto value = operation(first, second);
        if (!cancelled(input, output))
            output = {PIPELANG_DEPENDENCY_SUCCESS_V1, value, 0};
    } catch (...) {
        // Filesystem errors are expected failures at the binding boundary.
    }
}

bool promote(const fs::path& source, const fs::path& target)
{
#ifdef _WIN32
    return MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
#elif defined(__APPLE__)
    return ::renamex_np(source.c_str(), target.c_str(), RENAME_EXCL) == 0;
#else
    return ::syscall(SYS_renameat2, AT_FDCWD, source.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE) == 0;
#endif
}

using Inventory = std::map<fs::path, fs::file_type>;
Inventory inventory(const fs::path& root, const Request& input)
{
    directories(root);
    Inventory entries;
    for (fs::recursive_directory_iterator item(root), end; item != end; ++item) {
        requirePath(entries.size() < 8192 && item.depth() < 64 &&
                    !input.cancelled(input.cancellation_context));
        const auto path = item->path();
        entries.emplace(path.lexically_relative(root), physicalKind(path));
    }
    return entries;
}

void compareFile(const fs::path& left, const fs::path& right, const Request& input)
{
    requirePath(fs::file_size(left) == fs::file_size(right));
    std::ifstream a(left, std::ios::binary);
    std::ifstream b(right, std::ios::binary);
    std::array<char, 32768> x{}, y{};
    while (a && b) {
        requirePath(!input.cancelled(input.cancellation_context));
        a.read(x.data(), x.size());
        b.read(y.data(), y.size());
        requirePath(a.gcount() == b.gcount() && !std::memcmp(x.data(), y.data(), a.gcount()));
    }
    requirePath(a.eof() && b.eof() && !a.bad() && !b.bad());
}

struct ScratchTree : TemporaryDirectory {
    bool removeTree() noexcept
    {
        if (path.empty())
            return true;
        try {
            directories(path);
            fs::remove_all(path);
            path.clear();
            return true;
        } catch (...) {
            return false;
        }
    }

    ~ScratchTree() { removeTree(); }
};
char scratchType;

std::string_view hostTarget()
{
#if defined(_WIN32) && (defined(__aarch64__) || defined(_M_ARM64))
    return "windows-arm64";
#elif defined(_WIN32) && (defined(__x86_64__) || defined(_M_X64))
    return "windows-x64";
#elif defined(__APPLE__) && defined(__aarch64__)
    return "macos-arm64";
#elif defined(__APPLE__) && defined(__x86_64__)
    return "macos-x64";
#elif defined(__linux__) && defined(__aarch64__)
    return "linux-arm64";
#elif defined(__linux__) && defined(__x86_64__)
    return "linux-x64";
#elif defined(__linux__) && defined(__i686__) && __SIZEOF_POINTER__ == 4
    return "linux-i686";
#elif defined(__linux__) && defined(__riscv) && __riscv_xlen == 64 && defined(__riscv_float_abi_double) && \
      defined(__riscv_mul) && defined(__riscv_atomic) && defined(__riscv_compressed) && __riscv_flen >= 64 && \
      __SIZEOF_POINTER__ == 8 && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    return "linux-rv64gc-hosted";
#else
    return {};
#endif
}

bool matchesHost(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    std::array<unsigned char, 64> header{};
    if (!input.read(reinterpret_cast<char*>(header.data()), header.size()))
        return false;
#ifdef _WIN32
    if (header[0] != 'M' || header[1] != 'Z')
        return false;
    std::uint32_t offset = 0;
    std::memcpy(&offset, header.data() + 60, sizeof(offset));
    const auto signature = hostTarget() == "windows-arm64" ? "PE\0\0\x64\xaa" : "PE\0\0\x64\x86";
    input.seekg(offset);
    return input.read(reinterpret_cast<char*>(header.data()), header.size()) &&
           !std::memcmp(header.data(), signature, 6) &&
           (header[22] & 2) && !(header[23] & 0x20) && header[24] == 11 && header[25] == 2;
#elif defined(__APPLE__)
#if defined(__x86_64__)
    constexpr auto signature = "\xcf\xfa\xed\xfe\x07\0\0\x01";
#else
    constexpr auto signature = "\xcf\xfa\xed\xfe\x0c\0\0\x01";
#endif
    return !std::memcmp(header.data(), signature, 8) && header[12] == 2 && ::access(path.c_str(), X_OK) == 0;
#else
    unsigned machine = 62;
    unsigned elfClass = 2;
    if (hostTarget() == "linux-i686") {
        machine = 3;
        elfClass = 1;
        if (header[36] || header[37] || header[38] || header[39])
            return false;
    } else if (hostTarget() == "linux-arm64") {
        machine = 183;
    } else if (hostTarget() == "linux-rv64gc-hosted") {
        machine = 243;
        // LP64D with optional compressed instructions. Reject other ABI and extension flags.
        if ((header[48] & ~1U) != 4 || header[49] || header[50] || header[51])
            return false;
    } else if (hostTarget() != "linux-x64") {
        return false;
    }
    // Accept ET_EXEC and ET_DYN (PIE), never ET_REL.
    return !std::memcmp(header.data(), "\x7f" "ELF", 4) &&
           header[4] == elfClass && header[5] == 1 && header[6] == 1 &&
           (header[16] == 2 || header[16] == 3) && header[17] == 0 &&
           header[18] == machine && header[19] == 0 && ::access(path.c_str(), X_OK) == 0;
#endif
}
}

/// Report the operating system and architecture used to select package tools.
PIPELANG_DEFINE_DEPENDENCY_V1(host_target)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    const auto name = hostTarget();
    if (name.empty() || name.size() > request->output_capacity)
        return;
    std::memcpy(request->output, name.data(), name.size());
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, name.size()};
}

/// Locate the system archive program without invoking a shell.
PIPELANG_DEFINE_DEPENDENCY_V1(archive_program)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
#ifdef _WIN32
        wchar_t directory[MAX_PATH + 1]{};
        const auto count = GetSystemDirectoryW(directory, MAX_PATH + 1);
        if (count && count <= MAX_PATH)
            outputPath(*request, *reply, fs::path(directory) / L"tar.exe");
#else
        outputPath(*request, *reply, "/usr/bin/tar");
#endif
    } catch (...) {
        return;
    }
}

/// Create or validate a directory without accepting a symbolic path.
PIPELANG_DEFINE_DEPENDENCY_V1(physical_directory)
{
    withPaths(*request, *reply, false, [&](const auto& path, const auto&) -> int64_t {
        if (request->scalar == 1) {
            directories(path.parent_path());
            requirePath(fs::create_directory(path));
        } else {
            directories(path, true);
        }
        return 0;
    });
}

/// Inspect a physical file and return its size without opening a data stream.
PIPELANG_DEFINE_DEPENDENCY_V1(physical_stat)
{
    withPaths(*request, *reply, false, [](const auto& path, const auto&) -> int64_t {
        directories(path.parent_path());
        const auto kind = physicalKind(path);
        if (kind == fs::file_type::not_found)
            return -1;
        if (kind == fs::file_type::directory)
            return -2;
        return static_cast<int64_t>(fs::file_size(path));
    });
}

#ifdef PIPELANG_APPLICATION_PROVIDER
/// Measure the size of a physical tree or count flat files (1) or nested entries (2).
PIPELANG_DEFINE_DEPENDENCY_V1(physical_measure)
{
    withPaths(*request, *reply, false, [&](const auto& root, const auto&) -> int64_t {
        requirePath(request->scalar >= 0 && request->scalar <= 2);
        directories(root);
        std::int64_t total = 0;
        unsigned entries = 0;
        for (fs::recursive_directory_iterator item(root), end; item != end; ++item) {
            if (cancelled(*request, *reply))
                return 0;
            requirePath(++entries <= 8192 && item.depth() < 64);
            const auto kind = physicalKind(item->path());
            if (request->scalar != 0) {
                requirePath(kind == fs::file_type::regular ||
                            (request->scalar == 2 && kind == fs::file_type::directory));
                ++total;
            } else {
                const auto size = kind == fs::file_type::directory ? 4096 : item->file_size();
                requirePath(size <= static_cast<std::uint64_t>(INT32_MAX - total));
                total += static_cast<std::int64_t>(size);
            }
        }
        return total;
    });
}

/// Read the host clock without interpreting a locale-dependent date string.
PIPELANG_DEFINE_DEPENDENCY_V1(unix_seconds)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (cancelled(*request, *reply) || request->size || request->scalar || request->output_capacity)
        return;

    using namespace std::chrono;
    const auto secondsSinceEpoch = duration_cast<seconds>(system_clock::now().time_since_epoch());
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, secondsSinceEpoch.count(), 0};
}

/// Hash the admitted file through the SDK's pinned streaming digest provider.
PIPELANG_DEFINE_DEPENDENCY_V1(physical_sha256)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
        if (cancelled(*request, *reply) || !request->size || request->size >= 4096 ||
            request->output_capacity < 64)
            return;

        const auto path = decodeRequestPath(*request);
        directories(path.parent_path());
        requirePath(physicalKind(path) == fs::file_type::regular && fs::file_size(path) <= (256U << 20));
        std::ifstream input(path, std::ios::binary);
        const auto digest = pipelang::hash::sha256(input, path);
        if (cancelled(*request, *reply))
            return;

        std::memcpy(request->output, digest.data(), digest.size());
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, digest.size()};
    } catch (...) {
        // Preserve the failure outcome on invalid paths or digest input errors.
    }
}
#endif

/// Copy a regular file to a new destination and refuse to overwrite existing data.
PIPELANG_DEFINE_DEPENDENCY_V1(copy_exclusive)
{
    withPaths(*request, *reply, true, [&](const auto& source, const auto& target) -> int64_t {
        directories(source.parent_path());
        requirePath(request->scalar >= 0 && physicalKind(source) == fs::file_type::regular &&
                    fs::file_size(source) <= static_cast<uint64_t>(request->scalar) &&
                    fs::copy_file(source, target, fs::copy_options::none));
        return 0;
    });
}

/// Promote a staged file only when the destination is absent.
PIPELANG_DEFINE_DEPENDENCY_V1(rename_exclusive)
{
    withPaths(*request, *reply, true, [](const auto& source, const auto& target) -> int64_t {
        directories(source.parent_path());
        requirePath(physicalKind(source) != fs::file_type::not_found && promote(source, target));
        return 0;
    });
}

/// Remove only the selected regular file.
PIPELANG_DEFINE_DEPENDENCY_V1(unlink_regular)
{
    withPaths(*request, *reply, false, [](const auto& path, const auto&) -> int64_t {
        directories(path.parent_path());
        requirePath(physicalKind(path) == fs::file_type::regular && fs::remove(path));
        return 0;
    });
}

/// Compare two physical trees without treating symlinks as regular members.
PIPELANG_DEFINE_DEPENDENCY_V1(same_tree)
{
    withPaths(*request, *reply, true, [&](const auto& source, const auto& target) -> int64_t {
        const auto entries = inventory(source, *request);
        requirePath(entries == inventory(target, *request));
        for (const auto& [path, kind] : entries) {
            if (kind == fs::file_type::regular)
                compareFile(source / path, target / path, *request);
        }
        return 0;
    });
}

/// Require a regular executable whose header matches the running host.
PIPELANG_DEFINE_DEPENDENCY_V1(executable_target)
{
    withPaths(*request, *reply, false, [](const auto& path, const auto&) -> int64_t {
        directories(path.parent_path());
        requirePath(!hostTarget().empty() && physicalKind(path) == fs::file_type::regular && matchesHost(path));
        return 0;
    });
}

/// Allocate an owned working tree and a handle for deterministic cleanup.
PIPELANG_DEFINE_DEPENDENCY_V1(scratch_tree)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
        if (!request->size || request->size >= 4096)
            return;
        auto parent = decodeRequestPath(*request);
        directories(parent);
        auto tree = std::make_unique<ScratchTree>();
        if (!tree->create(parent) || !outputPath(*request, *reply, tree->path))
            return;
        if (!pipelang_dependency_publish_v1(request, &scratchType, tree.get(),
                [](void* value) { delete static_cast<ScratchTree*>(value); }, &reply->scalar)) {
            *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
            return;
        }
        tree.release();
    } catch (...) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    }
}

/// Remove the scratch tree associated with the issued handle.
PIPELANG_DEFINE_DEPENDENCY_V1(release_tree)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* tree = static_cast<ScratchTree*>(pipelang_dependency_borrow_v1(request, &scratchType));
    if (tree && tree->removeTree()) {
        pipelang_dependency_retire_v1(request);
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    }
}

#ifndef PIPELANG_TRANSFER_CLIENT
// Return a private, persistent directory. Unlike scratch_tree it belongs to the caller.
PIPELANG_DEFINE_DEPENDENCY_V1(unique_directory)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
        if (cancelled(*request, *reply) || !request->size || request->size >= 4096)
            return;
        auto parent = decodeRequestPath(*request);
        directories(parent);
        TemporaryDirectory directory;
        if (directory.create(parent) && outputPath(*request, *reply, directory.path))
            directory.path.clear();
    } catch (...) {
        return;
    }
}


#endif

#ifndef PIPELANG_TRANSFER_PROVIDER
/// Sorted regular names with optional in-tree aliases. Never traverse directory links.
PIPELANG_DEFINE_DEPENDENCY_V1(physical_files)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
        if (!request->size || request->size > 4096 || cancelled(*request, *reply))
            return;
        const auto root = decodeRequestPath(*request);
        directories(root);
        std::set<std::u8string> names;
        size_t length = 0;
        size_t count = 0;
        for (fs::recursive_directory_iterator item(root), end; item != end; ++item) {
            if (cancelled(*request, *reply))
                return;
            requirePath(++count <= (request->scalar == 1 ? 20000u : 8192u) && item.depth() < 64);
            const auto& path = item->path();
            const auto name = path.lexically_relative(root).generic_u8string();
            requirePath(name.find_first_of(u8"\r\n\\") == name.npos);
            if (!fs::is_symlink(fs::symlink_status(path))) {
                if (physicalKind(path) == fs::file_type::directory) {
                    // Flat source inventories must also reject empty subdirectories.
                    requirePath(request->scalar != 2);
                    continue;
                }
            } else {
                requirePath(request->scalar == 1);
                const auto target = fs::canonical(path);
                const auto relative = target.lexically_relative(root);
                requirePath(!relative.empty() && *relative.begin() != ".." &&
                            physicalKind(target) == fs::file_type::regular);
            }
            length += name.size() + 1;
            requirePath(length <= request->output_capacity);
            names.insert(name);
        }

        size_t offset = 0;
        for (const auto& name : names) {
            std::memcpy(request->output + offset, name.data(), name.size());
            offset += name.size();
            request->output[offset++] = '\n';
        }
        if (!cancelled(*request, *reply))
            *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, offset};
    } catch (...) {
        cancelled(*request, *reply);
    }
}

/// Resolve a file under a physical directory and report whether any execute bit is set.
PIPELANG_DEFINE_DEPENDENCY_V1(physical_member)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    try {
        if (cancelled(*request, *reply) || !request->size || request->size > 8192)
            return;
        std::string_view text(reinterpret_cast<const char*>(request->bytes), request->size);
        const auto separator = text.find('\n');
        requirePath(separator != text.npos);
        const auto root = decodePath(text.substr(0, separator));
        const auto path = decodePath(text.substr(separator + 1));
        directories(root);
        directories(path.parent_path());
        const auto source = path.lexically_relative(root);
        requirePath(!source.empty() && *source.begin() != "..");
        const auto target = fs::canonical(path);
        const auto relative = target.lexically_relative(root);
        requirePath(!relative.empty() && *relative.begin() != ".." &&
                    physicalKind(target) == fs::file_type::regular);

        const auto value = target.generic_u8string();
        requirePath(value.size() <= request->output_capacity);
        const auto executable = fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec;
        const bool runnable = (fs::status(target).permissions() & executable) != fs::perms::none;
        std::memcpy(request->output, value.data(), value.size());
        if (!cancelled(*request, *reply))
            *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, runnable ? 1 : 0, value.size()};
    } catch (...) {
        cancelled(*request, *reply);
    }
}
#endif
