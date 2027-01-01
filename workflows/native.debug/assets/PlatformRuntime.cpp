// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_v1.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

extern "C" {
pipelang_dependency_function_v1 pipelang_dependency_v1_copy_exclusive;
pipelang_dependency_function_v1 pipelang_dependency_v1_physical_files;
pipelang_dependency_function_v1 pipelang_dependency_v1_host_target;
pipelang_dependency_function_v1 pipelang_dependency_v1_executable_target;
pipelang_dependency_function_v1 pipelang_dependency_v1_system_root;
pipelang_dependency_function_v1 pipelang_dependency_v1_write_stdout;
}

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

void check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

struct Fixture {
    std::array<uint8_t, 64> output{};
    Clock::time_point deadline = Clock::time_point::max();

    int64_t call(pipelang_dependency_function_v1* invoke, std::string_view input = {},
                 int64_t scalar = 0, size_t capacity = 64, uint64_t extraLength = 0)
    {
        pipelang_dependency_request_v1 request{};
        pipelang_dependency_reply_v1 reply{};
        request.request_size = sizeof(request);
        request.reply_size = sizeof(reply);
        request.bytes = reinterpret_cast<const uint8_t*>(input.data());
        request.size = input.size() + extraLength;
        request.scalar = scalar;
        request.output = output.data();
        request.output_capacity = capacity;
        request.cancellation_context = this;
        request.cancelled = [](const void* context) -> int32_t {
            return Clock::now() >= static_cast<const Fixture*>(context)->deadline;
        };
        invoke(&request, &reply);
        check(reply.size <= capacity, "output capacity");
        return reply.outcome;
    }
};

void blockedOutput(Fixture& fixture)
{
#ifdef _WIN32
    HANDLE reader{}, writer{};
    const auto original = GetStdHandle(STD_OUTPUT_HANDLE);
    check(CreatePipe(&reader, &writer, nullptr, 4096) && SetStdHandle(STD_OUTPUT_HANDLE, writer), "redirect");
#else
    int descriptors[2];
    const int original = dup(STDOUT_FILENO);
    check(original >= 0 && pipe(descriptors) == 0 && dup2(descriptors[1], STDOUT_FILENO) >= 0, "redirect");
    close(descriptors[1]);
#endif
    const std::string bytes(1048576, 'a');
    fixture.deadline = Clock::now() + 100ms;
    const auto outcome = fixture.call(pipelang_dependency_v1_write_stdout, bytes);
#ifdef _WIN32
    SetStdHandle(STD_OUTPUT_HANDLE, original);
    CloseHandle(writer);
    CloseHandle(reader);
#else
    check(dup2(original, STDOUT_FILENO) >= 0, "restore stdout");
    close(original);
    close(descriptors[0]);
#endif
    check(outcome == PIPELANG_DEPENDENCY_CANCELLED_V1 && Clock::now() < fixture.deadline + 2s,
          "cancel blocked stdout");
    fixture.deadline = Clock::time_point::max();
    check(fixture.call(pipelang_dependency_v1_write_stdout, "platform passed\n") == PIPELANG_DEPENDENCY_SUCCESS_V1,
          "write after cancellation");
}
}

int main(int, char** argv)
{
    try {
        Fixture fixture;
        constexpr auto success = PIPELANG_DEPENDENCY_SUCCESS_V1;
        constexpr auto failure = PIPELANG_DEPENDENCY_FAILURE_V1;
        check(fixture.call(pipelang_dependency_v1_host_target) == success, "host target");
#if defined(__linux__) && defined(__i686__)
        constexpr std::string_view expected = "linux-i686";
        check(std::string_view(reinterpret_cast<const char*>(fixture.output.data()), fixture.output.size())
                  .starts_with(expected) && fixture.output[expected.size()] == 0, "i686 host target");
#elif defined(__linux__) && defined(__riscv)
        constexpr std::string_view expected = "linux-rv64gc-hosted";
        check(std::string_view(reinterpret_cast<const char*>(fixture.output.data()), fixture.output.size())
                  .starts_with(expected) && fixture.output[expected.size()] == 0, "RV64 host target");
#endif
        const auto executable = fs::canonical(argv[0]);
        const auto empty = fs::absolute("empty");
        check(fs::create_directory(empty), "fresh directory");
        check(fixture.call(pipelang_dependency_v1_physical_files, empty.generic_string()) == success,
              "enumerate empty directory");
        check(fixture.call(pipelang_dependency_v1_physical_files, empty.generic_string(), 0, 64, 1ULL << 32) == failure,
              "reject oversized wire path before narrowing");
        check(fixture.call(pipelang_dependency_v1_executable_target, executable.generic_string()) == success,
              "native executable");
#ifdef __linux__
        const auto object = fs::absolute("relocatable.o");
        fs::copy_file(executable, object);
        std::fstream file(object, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(16);
        file.put(1);
        file.close();
        check(fixture.call(pipelang_dependency_v1_executable_target, object.generic_string()) == failure,
              "reject ET_REL");
#if defined(__riscv) || defined(__i686__)
        const auto rejectHeader = [&](int offset, unsigned char value, const char* message) {
            fs::copy_file(executable, object, fs::copy_options::overwrite_existing);
            std::fstream modified(object, std::ios::in | std::ios::out | std::ios::binary);
            modified.seekp(offset);
            modified.put(static_cast<char>(value));
            modified.close();
            check(modified.good(), "change ELF header");
            check(fixture.call(pipelang_dependency_v1_executable_target, object.generic_string()) == failure,
                  message);
        };
#ifdef __i686__
        rejectHeader(4, 2, "reject ELF64");
        rejectHeader(5, 2, "reject big endian");
        rejectHeader(18, 62, "reject x64");
        rejectHeader(18, 40, "reject ARM32");
        rejectHeader(36, 1, "reject processor flags");
        rejectHeader(39, 1, "reject high processor flags");
#else
        rejectHeader(4, 1, "reject ELF32");
        rejectHeader(5, 2, "reject big endian");
        rejectHeader(18, 62, "reject x64");
        rejectHeader(18, 183, "reject ARM64");
        rejectHeader(48, 1, "reject soft float");
        rejectHeader(48, 3, "reject single float");
        rejectHeader(48, 7, "reject quad float");
        rejectHeader(48, 13, "reject reduced register ABI");
        rejectHeader(49, 1, "reject unknown flags");
#endif
#endif
#endif
#ifdef _WIN32
        check(fixture.call(pipelang_dependency_v1_system_root, {}, 0, 0) == failure, "empty system root buffer");
#endif
        const auto source = fs::canonical(".") / "source";
        const auto target = fs::canonical(".") / "target";
        const auto paths = source.generic_string() + "\n" + target.generic_string();
        std::ofstream(source) << "data";
        check(fixture.call(pipelang_dependency_v1_copy_exclusive, paths, -1) == failure && !fs::exists(target),
              "negative copy limit");
        std::ofstream(source).close();
        check(fixture.call(pipelang_dependency_v1_copy_exclusive, paths, 0) == success && fs::file_size(target) == 0,
              "empty copy");
        blockedOutput(fixture);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
