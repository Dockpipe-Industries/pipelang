// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/workspace/primitives/WorkspaceError.hpp>
#include <pipelang/workspace/primitives/WorkspacePath.hpp>
#include <array>
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;
using namespace pipelang::workspace;

namespace {
void require(bool result, const char* message)
{
    if (!result)
        throw std::runtime_error(message);
}

std::string utf8(const fs::path& path)
{
    const auto bytes = path.generic_u8string();
    return {bytes.begin(), bytes.end()};
}

void requireMetadataRefusal(Descriptor parent, const std::string& component)
{
    try {
        auto metadata = WorkspacePath::openWorkspaceChild(parent, component, FILE_TRAVERSE);
        require(static_cast<bool>(metadata), "metadata fixture must exist");
    } catch (const WorkspaceError& error) {
        require(std::string_view(error.what()) == "workspace.invalid_path", "unexpected path refusal");
        return;
    }
    throw std::runtime_error("repository metadata name accepted");
}

void verify(const fs::path& parent)
{
    const auto checkout = parent / "checkout";
    const auto metadata = checkout / ".git";
    const auto moved = parent.parent_path() / "moved";
    require(fs::create_directories(metadata), "create repository");
    require(fs::create_directory(checkout / "GitNotes"), "create ordinary directory");

    {
        std::vector<OwnedFd> parents;
        auto held = WorkspacePath::openAbsoluteDirectory(utf8(checkout), &parents);
        auto ordinary = WorkspacePath::openWorkspaceChild(held.get(), "GitNotes", FILE_TRAVERSE);
        require(static_cast<bool>(ordinary), "ordinary entry");
        requireMetadataRefusal(held.get(), ".git");

        // Volumes can disable 8.3 names. Where one exists, exercise the
        // actual alias assigned to this fixture instead of guessing a suffix.
        std::array<wchar_t, 4097> buffer{};
        const auto size = GetShortPathNameW(metadata.c_str(), buffer.data(), buffer.size());
        require(size > 0 && size < buffer.size(), "query file system short name");
        const auto name = fs::path(buffer.data()).filename();
        if (name != metadata.filename())
            requireMetadataRefusal(held.get(), utf8(name));

        std::error_code error;
        fs::rename(checkout, moved, error);
        require(error && fs::is_directory(checkout), "checkout moved during inspection");
        fs::rename(parent, moved, error);
        require(error && fs::is_directory(parent), "ancestor moved during inspection");
    }

    fs::rename(checkout, moved);
    fs::rename(moved, checkout);
    fs::rename(parent, moved);
    fs::rename(moved, parent);
}
}

int main(int argc, char** argv)
{
    try {
        require(argc == 2, "expected fresh root");
        verify(fs::absolute(argv[1]));
        std::cout << "Windows workspace name and directory lifetime checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
