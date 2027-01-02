#include "BoundedProcess.h"
#include <windows.h>
#include <algorithm>
#include <memory>
#include <stdexcept>
#include <system_error>

namespace native_app {
namespace {
struct Close {
    void operator()(HANDLE handle) const {
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
    }
};
using Handle = std::unique_ptr<void, Close>;

[[noreturn]] void fail(const char* operation) {
    throw std::system_error(GetLastError(), std::system_category(), operation);
}

// Quote for the Windows C runtime. Backslashes before quotes and the closing
// delimiter must be doubled. No command interpreter participates.
std::wstring quote(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return argument;

    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t ch : argument) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        if (ch == L'"')
            result.append(slashes + 1, L'\\');
        result.append(slashes, L'\\');
        slashes = 0;
        result += ch;
    }
    result.append(slashes * 2, L'\\');
    result += L'"';
    return result;
}

void drain(HANDLE pipe, std::string& output, bool& truncated) {
    char buffer[8192];
    for (int batch = 0; batch < 32; ++batch) {
        DWORD available = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
            if (GetLastError() == ERROR_BROKEN_PIPE)
                return;
            fail("Read child pipe status");
        }
        if (!available)
            return;
        DWORD count = 0;
        if (!ReadFile(pipe, buffer, std::min<DWORD>(available, sizeof(buffer)), &count, nullptr))
            fail("Read child output");
        auto keep = std::min<size_t>(count, 65536 - output.size());
        output.append(buffer, keep);
        if (count > keep)
            truncated = true;
    }
}
}

Completion execute(const fs::path& root, const Request& request) {
    const auto executable = fs::u8path(request.argv.front());
    std::wstring command;
    for (const auto& arg : request.argv) {
        if (!command.empty())
            command += L' ';
        command += quote(fs::u8path(arg).native());
    }

    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job)
        fail("Create child job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        fail("Configure child job");

    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE reader = nullptr;
    HANDLE writer = nullptr;
    if (!CreatePipe(&reader, &writer, &attributes, 0))
        fail("Create child pipe");
    Handle inputPipe(reader);
    Handle outputPipe(writer);
    if (!SetHandleInformation(reader, HANDLE_FLAG_INHERIT, 0))
        fail("Configure child pipe");
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &attributes, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (input.get() == INVALID_HANDLE_VALUE)
        fail("Open null input");

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input.get();
    startup.hStdOutput = writer;
    startup.hStdError = writer;
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, root.c_str(), &startup, &info))
        fail("Create child process");
    Handle process(info.hProcess);
    Handle thread(info.hThread);
    outputPipe.reset();
    if (!AssignProcessToJobObject(job.get(), process.get())) {
        auto error = GetLastError();
        TerminateProcess(process.get(), 1);
        throw std::system_error(error, std::system_category(), "Assign child job");
    }
    const auto deadline = GetTickCount64() + request.seconds * 1000;
    if (ResumeThread(thread.get()) == static_cast<DWORD>(-1))
        fail("Resume child process");

    bool expired = false;
    bool truncated = false;
    std::string log;
    for (;;) {
        drain(reader, log, truncated);
        auto state = WaitForSingleObject(process.get(), 5);
        if (state == WAIT_OBJECT_0)
            break;
        if (state == WAIT_FAILED)
            fail("Wait for test");
        if (GetTickCount64() >= deadline) {
            expired = true;
            break;
        }
    }
    // Kill-on-close requests termination. Confirm the child has actually
    // exited before draining the final bytes and reporting a timeout.
    job.reset();
    if (expired) {
        const auto stopped = WaitForSingleObject(process.get(), 5000);
        if (stopped == WAIT_FAILED)
            fail("Wait for timed-out child");
        if (stopped != WAIT_OBJECT_0)
            throw std::runtime_error("Timed-out child did not terminate");
    }
    drain(reader, log, truncated);

    if (truncated)
        log += "\n[output truncated]";
    DWORD code = 0;
    if (!GetExitCodeProcess(process.get(), &code))
        fail("Get child exit code");
    auto outcome = code == 0 ? Exit::success : Exit::failure;
    std::string detail = "Exit " + std::to_string(code);
    if (expired) {
        outcome = Exit::timeout;
        detail = "Exceeded " + std::to_string(request.seconds) + " seconds";
    }
    return {outcome, std::move(detail), std::move(log)};
}
}
