// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_v1.h>

#include <array>
#include <charconv>
#include <cstddef>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

PIPELANG_DEFINE_DEPENDENCY_V1(tls_witness_listening)
{
    const auto port = request->scalar;
    if (port < 1 || port > 65'535) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
        return;
    }
    std::array<char, 6> line{};
    const auto formatted = std::to_chars(line.data(), line.data() + line.size() - 1, port);
    if (formatted.ec != std::errc{}) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
        return;
    }
    *formatted.ptr = '\n';
    const auto length = formatted.ptr - line.data() + 1;
#ifdef _WIN32
    DWORD count = 0;
    if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line.data(), static_cast<DWORD>(length), &count, nullptr)) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 2, 0};
        return;
    }
    const auto written = static_cast<std::ptrdiff_t>(count);
#else
    const auto written = ::write(STDOUT_FILENO, line.data(), static_cast<std::size_t>(length));
#endif
    if (written != length) {
        *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 2, 0};
        return;
    }
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, port, 0};
}
