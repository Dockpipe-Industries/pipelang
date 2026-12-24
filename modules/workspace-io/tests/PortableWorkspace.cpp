// SPDX-License-Identifier: Apache-2.0
#include <pipelang/workspace/WorkspaceIo.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <pipelang/workspace/primitives/WorkspacePath.hpp>
#ifdef _WIN32
#include <aclapi.h>
#include <array>
#include <memory>
#else
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;
using namespace pipelang::workspace;

namespace {
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::string utf8(const fs::path& path)
{
    const auto value = path.generic_u8string();
    return {value.begin(), value.end()};
}

#ifdef _WIN32
// Elevated runners can assign new objects to the Administrators group.
// The installed workspace requires the actual process user as owner.
void assignPrivateOwner(const fs::path& path)
{
    HANDLE token = nullptr;
    require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token), "open process token");
    std::unique_ptr<void, decltype(&CloseHandle)> processToken(token, CloseHandle);
    alignas(TOKEN_USER) std::array<unsigned char, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> user{};
    DWORD size = 0;
    require(GetTokenInformation(token, TokenUser, user.data(), user.size(), &size), "process user");
    const auto owner = reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;

    EXPLICIT_ACCESSW rule{};
    rule.grfAccessPermissions = FILE_ALL_ACCESS;
    rule.grfAccessMode = SET_ACCESS;
    rule.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    BuildTrusteeWithSidW(&rule.Trustee, owner);
    PACL acl = nullptr;
    require(SetEntriesInAclW(1, &rule, nullptr, &acl) == ERROR_SUCCESS, "private access");
    std::unique_ptr<void, decltype(&LocalFree)> permissions(acl, LocalFree);

    auto name = path.native();
    require(SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
        owner, nullptr, acl, nullptr) == ERROR_SUCCESS, "set private fixture ownership");
}
#endif

void writeFile(const fs::path& path, const std::string& content)
{
    std::ofstream output(path, std::ios::binary);
    output << content;
    output.close();
    require(output.good(), "write fixture");
#ifdef _WIN32
    assignPrivateOwner(path);
#endif
}

void makePrivate(const fs::path& path)
{
    require(fs::create_directory(path), "fresh private directory");
#ifdef _WIN32
    assignPrivateOwner(path);
#else
    require(chmod(path.c_str(), 0700) == 0, "private mode");
#endif
}

template<class Operation>
void refused(Operation operation, const char* code)
{
    try {
        operation();
    } catch (const WorkspaceError& error) {
        if (error.what() != std::string("workspace.") + code)
            throw std::runtime_error(std::string("expected workspace.") + code + ", received " + error.what());
        return;
    }
    throw std::runtime_error(std::string("workspace accepted operation requiring workspace.") + code);
}

void expect(ChangeFeed& feed, const std::string& path, const std::string& kind)
{
    auto batch = feed.changes(32, 200);
    require(!batch.overflow && std::any_of(batch.events.begin(), batch.events.end(), [&](const auto& event) {
        return event.path == path && event.kind == kind;
    }), "change observation");
}

void createDirectoryBetweenPages(const fs::path& home)
{
#ifdef _WIN32
    // Reproduce a same-tick mutation even on runners with precise timestamps.
    const auto directory = CreateFileW(home.c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    require(directory != INVALID_HANDLE_VALUE, "open directory for timestamp fixture");
    std::unique_ptr<void, decltype(&CloseHandle)> held(directory, CloseHandle);
    FILE_BASIC_INFO originalTimes{};
    require(GetFileInformationByHandleEx(directory, FileBasicInfo, &originalTimes, sizeof(originalTimes)),
        "read directory timestamps");
#endif
    require(fs::create_directory(home / "changes"), "create directory between pages");
#ifdef _WIN32
    FILE_BASIC_INFO restored{};
    restored.LastWriteTime = originalTimes.LastWriteTime;
    restored.ChangeTime = originalTimes.ChangeTime;
    require(SetFileInformationByHandle(directory, FileBasicInfo, &restored, sizeof(restored)),
        "restore directory timestamps");
#endif
}

void exercise(const fs::path& home, const std::string& git)
{
    bool cancelled = false;
    FileIo files(utf8(home), [&] { return cancelled; });
    const auto input = home / u8"東京.txt";
    writeFile(input, "abc");
    writeFile(home / "A", "first");
    require(files.read("東京.txt").hash == Hashing::text("abc"), "Unicode read");
    refused([&] { files.read(".GiT/config"); }, "invalid_path");
    fs::create_hard_link(input, home / "alias");
    refused([&] { files.read("alias"); }, "not_regular");
    fs::remove(home / "alias");
#ifdef _WIN32
    refused([&] { files.read("A:extra"); }, "invalid_path");
#else
    fs::create_symlink(input, home / "redirect");
    refused([&] { files.read("redirect"); }, "not_regular");
    refused([&] { (void)files.resolve("redirect"); }, "invalid_path");
    require(files.resolve("東京.txt") == utf8(input), "resolve a regular file");
    require(::mkfifo((home / "fifo").c_str(), 0600) == 0, "create FIFO without a writer");
    refused([&] { (void)files.resolve("fifo"); }, "invalid_path");
    require(::chmod((home / "fifo").c_str(), 0000) == 0, "deny FIFO read access");
    refused([&] { (void)files.resolve("fifo"); }, "invalid_path");
    fs::remove(home / "fifo");
#endif

    DirectoryPager pager(files);
    auto page = pager.list("", "", 1);
    require(!page.complete && page.entries.at(0).name == "A", "byte order");
    const auto last = pager.list("", page.nextAfter, 1);
    require(last.complete && last.entries.at(0).name == "東京.txt", "cursor");

    createDirectoryBetweenPages(home);
    refused([&] { pager.list("", page.nextAfter, 1); }, "stale_cursor");
    for (int iteration = 0; iteration < 16; ++iteration) {
        ChangeFeed feed(files);
        feed.watch("changes");
        cancelled = true;
        refused([&] { feed.changes(1, 100); }, "cancelled");
        cancelled = false;
    }

    ChangeFeed feed(files);
    feed.watch("changes");
    const auto original = home / "changes" / u8"東京";
    writeFile(original, "one");
    expect(feed, "changes/東京", "created");
    writeFile(original, "second");
    expect(feed, "changes/東京", "modified");
    const auto renamed = home / "changes" / "New";
    fs::rename(original, renamed);
    expect(feed, "changes/New", "created");
    fs::remove(renamed);
    expect(feed, "changes/New", "deleted");
    fs::remove(home / "changes");
    require(feed.changes(16, 200).overflow, "removed watch requires rescan");

    const std::vector<std::uint8_t> originalBytes{0, 127, 255};
    const std::vector<std::uint8_t> updatedBytes{19, 0};
    files.makeDirectory("docs/nested");
    files.makeDirectory("docs/nested");
    const std::string document = "docs/nested/東京.bin";
    files.writeNew(document, originalBytes);
    const auto first = files.read(document);
    require(first.bytes == originalBytes, "new file bytes");
    refused([&] { files.writeNew(document, updatedBytes); }, "already_exists");
    refused([&] { files.replace(document, "bad", updatedBytes); }, "invalid_revision");
    refused([&] { files.replace(document, Hashing::text("stale"), updatedBytes); }, "stale_revision");
    refused([&] { files.replace("docs/missing", first.hash, updatedBytes); }, "not_found");
    require(files.read(document).bytes == originalBytes, "failed mutation changed the file");
    files.replace(document, first.hash, updatedBytes);
    refused([&] { files.replace(document, first.hash, originalBytes); }, "stale_revision");
    require(files.read(document).bytes == updatedBytes, "replacement bytes");
    refused([&] { files.writeNew("docs/oversize", std::vector<std::uint8_t>(1024 * 1024 + 1)); }, "limit");
    refused([&] { files.makeDirectory("../outside"); }, "invalid_path");
    cancelled = true;
    refused([&] { files.writeNew("docs/cancelled", originalBytes); }, "cancelled");
    refused([&] { files.makeDirectory("docs/cancelled"); }, "cancelled");
    cancelled = false;
    require(!fs::exists(home / "docs/cancelled"), "cancelled operation created an entry");
    require(std::distance(fs::directory_iterator(home / "docs/nested"), fs::directory_iterator{}) == 1,
            "publication retained temporary files");

    makePrivate(home / ".git");
    fs::create_directories(home / ".git/objects");
    fs::create_directories(home / ".git/refs/heads");
    writeFile(home / ".git/HEAD", "ref: refs/heads/main\n");
    writeFile(home / ".git/config", "[core]\nrepositoryformatversion=0\n[remote \"origin\"]\nurl=local\n");
    RepositoryInspector repos({{"fixture", utf8(home)}}, {}, git);
    require(repos.inspect("fixture").origin == "local", "read-only Git signals");
    refused([&] { repos.inspect("other"); }, "repository_not_admitted");
}
}

int main(int argc, char** argv)
{
    try {
        require(argc == 3 || argc == 4, "expected a fresh root, absolute Git executable and optional redirected root");
        if (argc == 4) {
            refused([&] {
                WorkspacePath::openAbsoluteDirectory(utf8(fs::path(argv[3])));
            }, "invalid_root");
        }
        auto path = fs::path(argv[1]);
        makePrivate(path);
        exercise(fs::canonical(path), argv[2]);
        fs::remove_all(path);
        std::cout << "Installed workspace contracts passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
