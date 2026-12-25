// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Hold the installed client's lease across a competing restore or registry write. Exit
// without releasing it explicitly to exercise OS cleanup after interruption.
#include <cstdlib>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#include <process.h>

int wmain(int argc, wchar_t** argv)
{
    const bool authorize = argc == 3 && std::wstring_view(argv[2]) == L"authorize";
    if (argc != 2 && !authorize)
        return 2;

    const auto lease = CreateFileW(L"cache\\.pipelang-lease", GENERIC_READ | GENERIC_WRITE,
        0, nullptr, authorize ? OPEN_ALWAYS : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (lease == INVALID_HANDLE_VALUE)
        return 3;

    const wchar_t* command[] = {L"pipelang", L"package", L"install", L"--offline",
        L"--project-root", L"project", L"--cache", L"cache", nullptr};
    const wchar_t* writer[] = {L"pipelang", L"package", L"authorize", L"--admin", L"cache",
        L"--registry", L"local", L"--name", L"Example", L"--publisher", L"team",
        L"--public-key", L"author.pem", nullptr};
    const auto result = _wspawnv(_P_WAIT, argv[1], authorize ? writer : command);
    std::_Exit(result == 2 ? 0 : 4);
}
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char** argv)
{
    const bool authorize = argc == 3 && std::string_view(argv[2]) == "authorize";
    if (argc != 2 && !authorize)
        return 2;

    const int lease = open("cache", O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    if (lease < 0 || flock(lease, LOCK_EX | LOCK_NB) != 0)
        return 3;

    const auto child = fork();
    if (child == 0) {
        if (authorize)
            execl(argv[1], "pipelang", "package", "authorize", "--admin", "cache", "--registry", "local",
                "--name", "Example", "--publisher", "team", "--public-key", "author.pem", nullptr);
        else
            execl(argv[1], "pipelang", "package", "install", "--offline",
                "--project-root", "project", "--cache", "cache", nullptr);
        std::_Exit(125);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child)
        return 4;
    std::_Exit(WIFEXITED(status) && WEXITSTATUS(status) == 2 ? 0 : 5);
}
#endif
