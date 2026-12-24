// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Hold the installed client's cache lease across a competing restore. Exit
// without releasing it explicitly to exercise OS cleanup after interruption.
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#include <process.h>

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2)
        return 2;

    const auto lease = CreateFileW(L"cache\\.pipelang-lease", GENERIC_READ | GENERIC_WRITE,
        0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (lease == INVALID_HANDLE_VALUE)
        return 3;

    const wchar_t* command[] = {L"pipelang", L"package", L"install", L"--offline",
        L"--project-root", L"project", L"--cache", L"cache", nullptr};
    const auto result = _wspawnv(_P_WAIT, argv[1], command);
    std::_Exit(result == 2 ? 0 : 4);
}
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;

    const int lease = open("cache", O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    if (lease < 0 || flock(lease, LOCK_EX | LOCK_NB) != 0)
        return 3;

    const auto child = fork();
    if (child == 0) {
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
