// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeDependencyResources.hpp"
#include "NativeFileOutput.hpp"

#include <array>
#include <filesystem>
#include <iostream>
#include <stdexcept>

extern "C" {
pipelang_dependency_function_v1 pipelang_dependency_v1_create_output;
pipelang_dependency_function_v1 pipelang_dependency_v1_write_output;
pipelang_dependency_function_v1 pipelang_dependency_v1_finish_output;
pipelang_dependency_function_v1 pipelang_dependency_v1_exclusive_lock;
pipelang_dependency_function_v1 pipelang_dependency_v1_release_lock;
pipelang_dependency_function_v1 pipelang_dependency_v1_read_range;
pipelang_dependency_function_v1 pipelang_dependency_v1_sync_replacement;
pipelang_dependency_function_v1 pipelang_dependency_v1_file_present;
pipelang_dependency_function_v1 pipelang_dependency_v1_utc_basic;
}

namespace {
using namespace pipelang::native_app_v19;
namespace fs = std::filesystem;

void check(bool condition, const char* step)
{
    if (!condition)
        throw std::runtime_error(step);
}

void exercise()
{
    NativeDependencyResources resources;
    std::array<std::uint8_t, 16> buffer{};
    const auto call = [&](pipelang_dependency_function_v1* invoke, std::string_view path, std::int64_t scalar = 0) {
        pipelang_dependency_request_v1 request{};
        pipelang_dependency_reply_v1 reply{};
        request.request_size = sizeof(request);
        request.reply_size = sizeof(reply);
        request.bytes = reinterpret_cast<const std::uint8_t*>(path.data());
        request.size = path.size();
        request.scalar = scalar;
        request.cancelled = [](const void*) -> int32_t { return 0; };
        request.output = buffer.data();
        request.output_capacity = buffer.size();
        NativeDependencyResources::Call operation(resources, request);
        invoke(&request, &reply);
        if (reply.outcome == PIPELANG_DEPENDENCY_SUCCESS_V1)
            operation.commit(reply.scalar);
        return reply;
    };
    constexpr auto success = PIPELANG_DEPENDENCY_SUCCESS_V1;
    constexpr auto failure = PIPELANG_DEPENDENCY_FAILURE_V1;
    const auto root = fs::canonical(fs::current_path()) / "range-proof";
    check(fs::create_directory(root), "fresh directory");
    const auto state = (root / "receipt.json").string();
    const auto lock = state + ".lock";
    const auto download = (root / "release.partial").string();
    const auto output = call(pipelang_dependency_v1_create_output, download);
    check(output.outcome == success && output.scalar > 0, "exclusive new output");
    check(call(pipelang_dependency_v1_create_output, download).outcome == failure, "refuse existing output");
    check(call(pipelang_dependency_v1_write_output, "part", output.scalar).outcome == success, "first chunk");
    check(call(pipelang_dependency_v1_write_output, "two", output.scalar).outcome == success, "second chunk");
    check(call(pipelang_dependency_v1_finish_output, "", output.scalar).outcome == success, "sync and close");
    check(call(pipelang_dependency_v1_write_output, "extra", output.scalar).outcome == failure, "closed output");
    const auto saved = call(pipelang_dependency_v1_read_range, download);
    check(saved.outcome == success && saved.size == 7 &&
          std::string_view(reinterpret_cast<const char*>(buffer.data()), saved.size) == "parttwo",
          "ordered output");
    const auto absent = call(pipelang_dependency_v1_file_present, state);
    check(absent.outcome == success && !absent.scalar, "absent receipt");
    const auto lease = call(pipelang_dependency_v1_exclusive_lock, lock);
    check(lease.outcome == success && lease.scalar > 0, "initial lease");
    check(call(pipelang_dependency_v1_exclusive_lock, lock).outcome == failure, "competing lease");
    const std::array<std::uint8_t, 4> bytes{0, 128, 255, 42};
    check(writeFileBytesAtomic(state, bytes, 4, {}).is_success(), "replace receipt");
    check(call(pipelang_dependency_v1_sync_replacement, state).outcome == success, "sync replacement");
    const auto present = call(pipelang_dependency_v1_file_present, state);
    check(present.outcome == success && present.scalar == 1, "published receipt");
    const auto read = call(pipelang_dependency_v1_read_range, state, 2);
    check(read.outcome == success && read.size == 2 && buffer[0] == 255 && buffer[1] == 42, "read range");
    check(call(pipelang_dependency_v1_release_lock, "", lease.scalar).outcome == success, "release lease");
    check(call(pipelang_dependency_v1_release_lock, "", lease.scalar).outcome == failure, "stale lease");
    check(call(pipelang_dependency_v1_exclusive_lock, lock).outcome == success, "reopen lease");
    check(call(pipelang_dependency_v1_utc_basic, "").size == 16, "timestamp");
#ifndef _WIN32
    fs::create_directory_symlink(root, root / "alias");
    const auto alias = (root / "alias" / "receipt.json").string();
    check(call(pipelang_dependency_v1_read_range, alias).outcome == failure, "reject symlinked parent");
#endif
}
}

int main()
{
    try {
        exercise();
        std::cout << "Range, sync and lease contract passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
