// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeWorkspace.hpp"
#include "NativeTextPool.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#endif

namespace {

namespace fs = std::filesystem;
using pipelang::native_app_v19::NativeTextPool;
using pipelang::native_app_v19::NativeWorkspace;
using pipelang::native_app_v19::TextView;
using WorkspaceResult = pipelang::model::Result<TextView>;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::string ownedPath(const WorkspaceResult& result)
{
    if (!result.is_success())
        throw std::runtime_error(result.error());
    const auto path = result.value();
    return std::string(path.bytes, path.size);
}

std::size_t descriptorCount()
{
#ifdef _WIN32
    DWORD count = 0;
    require(GetProcessHandleCount(GetCurrentProcess(), &count), "cannot count workspace handles");
    return count;
#else
#ifdef __APPLE__
    constexpr auto descriptors = "/dev/fd";
#else
    constexpr auto descriptors = "/proc/self/fd";
#endif
    return static_cast<std::size_t>(
        std::distance(fs::directory_iterator(descriptors), fs::directory_iterator{}));
#endif
}

void requireRetired(NativeWorkspace& owner, const fs::path& workspace, const char* context)
{
    const auto result = owner.dispose(workspace.string());
    if (!result.is_success())
        throw std::runtime_error(std::string(context) + ": " + result.error());
    require(!fs::exists(workspace), context);
}

void verifyOwnership(const fs::path& scratch)
{
    NativeTextPool firstPaths(8192, "test path storage exhausted");
    NativeTextPool secondPaths(8192, "test path storage exhausted");
    NativeWorkspace first;
    NativeWorkspace second;
    const auto callerDirectory = scratch / "caller-owned";
    fs::create_directory(callerDirectory);
    const auto sentinel = callerDirectory / "keep";
    std::ofstream(sentinel) << "previous caller data";

    pipelang::model::CancellationSource cancelled;
    cancelled.cancel();
    require(first.create(scratch.string(), cancelled.token(), firstPaths).is_cancelled(),
            "cancelled acquisition created a workspace");

    const auto scratchLink = scratch / "linked-scratch";
#ifndef _WIN32
    fs::create_directory_symlink(scratch, scratchLink);
#endif
    const auto redirected = first.create(scratchLink.string(), {}, firstPaths);
    require(redirected.is_failure() && redirected.error() == "workspace.scratch_open_failed",
            "acquisition followed a scratch symlink");
    const auto missing = first.create((scratch / "missing").string(), {}, firstPaths);
    require(missing.is_failure() && missing.error() == "workspace.scratch_open_failed",
            "missing scratch root was created");
#ifndef _WIN32
    const auto unsafeScratch = scratch / "shared-write";
    fs::create_directory(unsafeScratch);
    fs::permissions(unsafeScratch, fs::perms::group_write, fs::perm_options::add);
    const auto unsafe = first.create(unsafeScratch.string(), {}, firstPaths);
    require(unsafe.is_failure() && unsafe.error() == "workspace.unsafe_scratch",
            "acquisition accepted a shared writable scratch directory without the sticky bit");
#endif
    const auto preexisting = first.dispose(callerDirectory.string());
    require(preexisting.is_failure() && preexisting.error() == "workspace.not_owned",
            "pre-existing path was admitted for disposal");

    const fs::path workspace = ownedPath(first.create(scratch.string(), {}, firstPaths));
    const fs::path other = ownedPath(second.create(scratch.string(), {}, secondPaths));
    require(workspace != other, "independent acquisitions shared a path");
#ifdef _WIN32
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    PACL acl = nullptr;
    require(GetNamedSecurityInfoW(workspace.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                                  nullptr, &acl, nullptr, &descriptor) == ERROR_SUCCESS, "cannot read workspace ACL");
    SECURITY_DESCRIPTOR_CONTROL control{};
    DWORD revision = 0;
    const bool privateRoot = GetSecurityDescriptorControl(descriptor, &control, &revision) &&
                             (control & SE_DACL_PROTECTED) && acl && acl->AceCount == 1;
    LocalFree(descriptor);
    require(privateRoot, "workspace inherited permissions from its parent");
#else
    require(fs::status(workspace).permissions() == fs::perms::owner_all, "workspace was not private");
#endif
    const auto foreign = second.dispose(workspace.string());
    require(foreign.is_failure() && foreign.error() == "workspace.not_owned",
            "a different invocation disposed an owned path");

    require(first.createDirectory(workspace.string(), "cancelled", cancelled.token(), firstPaths).is_cancelled() &&
            !fs::exists(workspace / "cancelled"), "cancelled child creation changed the workspace");
    const auto traversal = first.createDirectory(workspace.string(), "../escaped", {}, firstPaths);
    require(traversal.is_failure() && traversal.error() == "workspace.invalid_name",
            "child creation accepted traversal");
    const auto child = ownedPath(first.createDirectory(workspace.string(), "role with spaces", {}, firstPaths));
#ifdef _WIN32
    fs::rename(scratch / "outside-link", fs::path(child) / "outside");
    for (const auto name : {"..\\escape", "file:stream", "NUL", "trail.", "trail "}) {
        const auto invalid = first.createDirectory(workspace.string(), name, {}, firstPaths);
        require(invalid.is_failure() && invalid.error() == "workspace.invalid_name", "invalid child accepted");
    }
    std::error_code moveError;
    fs::rename(workspace, scratch / "moved", moveError);
    require(moveError && fs::exists(workspace), "exclusive workspace handle allowed root substitution");
#else
    fs::create_directory_symlink(callerDirectory, fs::path(child) / "outside");

    const auto moved = scratch / "moved";
    fs::rename(workspace, moved);
    fs::create_directory(workspace);
    const auto replacementFile = workspace / "replacement";
    std::ofstream(replacementFile) << "replacement data";
    const auto lost = first.dispose(workspace.string());
    require(lost.is_failure() && lost.error() == "workspace.cleanup_ownership_lost",
            "cleanup accepted a replacement directory");
    require(fs::is_regular_file(replacementFile) && fs::is_directory(moved),
            "failed cleanup changed the replacement or moved tree");
    fs::remove(replacementFile);
    fs::remove(workspace);
    fs::rename(moved, workspace);
#endif

    require(first.dispose(workspace.string()).is_success(), "retry did not retire the original workspace");
    require(!fs::exists(workspace) && fs::exists(other), "disposal escaped the owned tree");
    const auto disposed = first.dispose(workspace.string());
    require(disposed.is_failure() && disposed.error() == "workspace.not_owned",
            "disposal left an active ownership entry");
    require(second.dispose(other.string()).is_success(), "second workspace did not retire");
    std::string contents;
    std::getline(std::ifstream(sentinel), contents);
    require(contents == "previous caller data", "cleanup followed a child symlink");
}

void verifyPathStorage(const fs::path& scratch)
{
    NativeTextPool exhausted(1, "test path storage exhausted");
    NativeTextPool paths(1024, "test path storage exhausted");
    NativeWorkspace owner;
    const auto selected = scratch / "path-storage";
    fs::create_directory(selected);
    fs::permissions(selected, fs::perms::owner_all);

    try {
        owner.create(selected.string(), {}, exhausted);
        throw std::runtime_error("workspace creation accepted an exhausted text pool");
    } catch (const pipelang::model::EvaluationLimitFailure&) {
        require(fs::is_empty(selected), "workspace creation mutated the filesystem without path storage");
    }

    const fs::path workspace = ownedPath(owner.create(selected.string(), {}, paths));
    try {
        owner.createDirectory(workspace.string(), "rejected", {}, exhausted);
        throw std::runtime_error("child creation accepted an exhausted text pool");
    } catch (const pipelang::model::EvaluationLimitFailure&) {
        require(fs::is_empty(workspace), "child creation mutated the filesystem without path storage");
    }

    for (int index = 0; index < 32; ++index) {
        const auto name = "existing-" + std::to_string(index);
        fs::create_directory(workspace / name);
        const auto duplicate = owner.createDirectory(workspace.string(), name, {}, paths);
        require(duplicate.is_failure() && duplicate.error() == "workspace.child_exists",
                "child creation replaced a pre-existing directory");
    }
    const auto child = ownedPath(owner.createDirectory(workspace.string(), "new-child", {}, paths));
    require(fs::is_directory(child), "failed child creations exhausted path storage");
    requireRetired(owner, workspace, "workspace with published paths did not retire");
}

void verifyDirectoryBatches(const fs::path& scratch)
{
    NativeTextPool paths(1024, "test path storage exhausted");
    NativeWorkspace owner;
    const fs::path workspace = ownedPath(owner.create(scratch.string(), {}, paths));
    // Cross several Windows enumeration buffers at both levels in one disposal.
    const auto nested = workspace / "nested";
    fs::create_directory(nested);
    for (int index = 0; index < 96; ++index) {
        const auto name = "directory-" + std::to_string(index);
        fs::create_directory(workspace / name);
        fs::create_directory(nested / name);
    }
    requireRetired(owner, workspace, "multi-batch workspace did not retire");
}

void verifyLimits(const fs::path& scratch)
{
    NativeTextPool paths(8192, "test path storage exhausted");
    NativeWorkspace owner;
    const fs::path workspace = ownedPath(owner.create(scratch.string(), {}, paths));
    auto leaf = workspace;
    for (int index = 0; index < 25; ++index) {
        leaf /= "d";
        fs::create_directory(leaf);
    }
    const auto deep = owner.dispose(workspace.string());
    require(deep.is_failure() && deep.error() == "workspace.cleanup_depth_limit",
            "cleanup did not report the depth bound");
    fs::remove(leaf);
    require(owner.dispose(workspace.string()).is_success(), "cleanup could not resume after the depth limit");

    const fs::path wide = ownedPath(owner.create(scratch.string(), {}, paths));
    for (int index = 0; index < 4097; ++index)
        std::ofstream(wide / std::to_string(index));
    const auto many = owner.dispose(wide.string());
    require(many.is_failure() && many.error() == "workspace.cleanup_entry_limit",
            "cleanup did not report the entry bound");
    require(owner.dispose(wide.string()).is_success(), "cleanup could not resume after the entry limit");
}

}

int main(int argc, char** argv)
{
    try {
#ifdef _WIN32
        if (argc != 3)
            return 2;
        // GetProcessHandleCount includes lazy CRT, ACL and filesystem handles.
        // Exercise the entire workload once, including failure and retry paths.
        verifyOwnership(argv[2]);
        verifyLimits(argv[2]);
        verifyPathStorage(argv[2]);
        verifyDirectoryBatches(argv[2]);
#else
        if (argc != 2)
            return 2;
#endif
        const auto before = descriptorCount();
        verifyOwnership(argv[1]);
        const auto afterOwnership = descriptorCount();
        verifyLimits(argv[1]);
        const auto afterLimits = descriptorCount();
        verifyPathStorage(argv[1]);
        verifyDirectoryBatches(argv[1]);
        const auto afterStorage = descriptorCount();
        if (before != afterOwnership || before != afterLimits || before != afterStorage) {
            std::cerr << "Descriptor counts before=" << before << " ownership=" << afterOwnership
                      << " limits=" << afterLimits << " storage=" << afterStorage << '\n';
            throw std::runtime_error("workspace descriptor count changed");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
