// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeWorkspace.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {

namespace fs = std::filesystem;
using pipelang::native_app_v19::NativeWorkspace;
using WorkspaceResult = pipelang::model::Result<std::string>;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::string ownedPath(const WorkspaceResult& result)
{
    if (!result.is_success())
        throw std::runtime_error(result.error());
    return result.value();
}

std::size_t descriptorCount()
{
    return static_cast<std::size_t>(
        std::distance(fs::directory_iterator("/proc/self/fd"), fs::directory_iterator{}));
}

void verifyOwnership(const fs::path& scratch)
{
    NativeWorkspace first;
    NativeWorkspace second;
    const auto callerDirectory = scratch / "caller-owned";
    fs::create_directory(callerDirectory);
    const auto sentinel = callerDirectory / "keep";
    std::ofstream(sentinel) << "previous caller data";

    const auto scratchLink = scratch / "linked-scratch";
    fs::create_directory_symlink(scratch, scratchLink);
    const auto redirected = first.create(scratchLink.string(), {});
    require(redirected.is_failure() && redirected.error() == "workspace.scratch_open_failed",
            "acquisition followed a scratch symlink");
    const auto missing = first.create((scratch / "missing").string(), {});
    require(missing.is_failure() && missing.error() == "workspace.scratch_open_failed",
            "missing scratch root was created");
    const auto unsafeScratch = scratch / "shared-write";
    fs::create_directory(unsafeScratch);
    fs::permissions(unsafeScratch, fs::perms::group_write, fs::perm_options::add);
    const auto unsafe = first.create(unsafeScratch.string(), {});
    require(unsafe.is_failure() && unsafe.error() == "workspace.unsafe_scratch",
            "acquisition accepted a shared writable scratch directory without the sticky bit");
    const auto preexisting = first.dispose(callerDirectory.string());
    require(preexisting.is_failure() && preexisting.error() == "workspace.not_owned",
            "pre-existing path was admitted for disposal");

    const fs::path workspace = ownedPath(first.create(scratch.string(), {}));
    const fs::path other = ownedPath(second.create(scratch.string(), {}));
    require(workspace != other, "independent acquisitions shared a path");
    require(fs::status(workspace).permissions() == fs::perms::owner_all, "workspace was not private");
    const auto foreign = second.dispose(workspace.string());
    require(foreign.is_failure() && foreign.error() == "workspace.not_owned",
            "a different invocation disposed an owned path");

    const auto traversal = first.createDirectory(workspace.string(), "../escaped", {});
    require(traversal.is_failure() && traversal.error() == "workspace.invalid_name",
            "child creation accepted traversal");
    const auto child = ownedPath(first.createDirectory(workspace.string(), "role with spaces", {}));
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

void verifyLimits(const fs::path& scratch)
{
    NativeWorkspace owner;
    const fs::path workspace = ownedPath(owner.create(scratch.string(), {}));
    auto leaf = workspace;
    for (int index = 0; index < 25; ++index) {
        leaf /= "depth";
        fs::create_directory(leaf);
    }
    const auto deep = owner.dispose(workspace.string());
    require(deep.is_failure() && deep.error() == "workspace.cleanup_depth_limit",
            "cleanup did not report the depth bound");
    fs::remove(leaf);
    require(owner.dispose(workspace.string()).is_success(), "cleanup could not resume after the depth limit");

    const fs::path wide = ownedPath(owner.create(scratch.string(), {}));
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
    if (argc != 2)
        return 2;
    try {
        const auto descriptors = descriptorCount();
        verifyOwnership(argv[1]);
        verifyLimits(argv[1]);
        require(descriptorCount() == descriptors, "workspace operations leaked directory descriptors");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
