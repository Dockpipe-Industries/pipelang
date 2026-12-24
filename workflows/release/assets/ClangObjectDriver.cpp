// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// The package runners on Windows and macOS supply Clang without standalone
// llc. Adapt just objectc's stdin/stdout invocation for these tests. The
// installed compiler still validates the target and relocatable object.
#include <string_view>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

int main(int argc, char** argv)
{
    if (argc != 5 ||
        (std::string_view(argv[1]) != "-O0" && std::string_view(argv[1]) != "-O2") ||
        std::string_view(argv[2]) != "-filetype=obj" ||
        std::string_view(argv[3]) != "-o" || std::string_view(argv[4]) != "-")
        return 2;

    const char* arguments[] = {
        PARITY_CLANG, "-target", PARITY_TRIPLE, "-c", argv[1], "-x", "ir", "-", "-o", "-", nullptr
    };
#ifdef _WIN32
    return static_cast<int>(_spawnv(_P_WAIT, PARITY_CLANG, arguments));
#else
    execv(PARITY_CLANG, const_cast<char* const*>(arguments));
    return 1;
#endif
}
