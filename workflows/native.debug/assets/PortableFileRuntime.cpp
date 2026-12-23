// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeFileInput.hpp"
#include "NativeFileOutput.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <array>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {

void check(bool condition, const char* step)
{
    if (!condition)
        throw std::runtime_error(step);
}

}

int main()
{
    using namespace pipelang;
    using namespace pipelang::native_app_v19;
    namespace fs = std::filesystem;
    try {
        check(fs::create_directory("file-contract"), "create fresh fixture");
        const std::string path = "file-contract/résumé.json";
        const std::array<std::uint8_t, 3> bytes{0, 255, 128};
        check(writeFileBytesAtomic(path, {}, 0, {}).is_success(), "create empty file");
        check(writeFileBytesAtomic(path, bytes, bytes.size(), {}).is_success(), "replace file");
        check(readFileBytes(path, 2, {}).error() == "file.input_limit", "read limit");
        check(writeFileBytesAtomic(path, bytes, 2, {}).error() == "file.output_limit", "write limit");
        model::CancellationSource cancelled;
        cancelled.cancel();
        check(writeFileBytesAtomic(path, {}, 0, cancelled.token()).is_cancelled(), "cancel write");
        check(readFileBytes(path, 3, cancelled.token()).is_cancelled(), "cancel read");
        const auto result = readFileBytes(path, 3, {});
        check(result.is_success() && result.value().length() == 3, "original file preserved");
        for (std::size_t index = 0; index < bytes.size(); ++index)
            check(result.value().at(index) == bytes[index], "binary round trip");
        check(fs::create_directory("file-contract/blocked"), "create directory");
        check(writeFileBytesAtomic("file-contract/blocked", bytes, 3, {}).is_failure(), "reject directory");
#ifdef _WIN32
        const auto native = fs::path(u8"file-contract/résumé.json");
        HANDLE held = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(held != INVALID_HANDLE_VALUE, "deny delete sharing");
        const auto failed = writeFileBytesAtomic(path, {}, 0, {});
        check(CloseHandle(held), "release destination");
        check(failed.is_failure() && failed.error() == "file.publish_failed", "blocked publication");
        const auto preserved = readFileBytes(path, 3, {});
        check(preserved.is_success() && preserved.value().length() == 3, "locked file preserved");
        for (std::size_t index = 0; index < bytes.size(); ++index)
            check(preserved.value().at(index) == bytes[index], "locked file bytes");

        check(readFileBytes(path + ":stream", 3, {}).error() == "file.invalid_path", "reject named stream");
        check(fs::remove(native), "release all file handles");
#endif
        for (const auto& entry : fs::directory_iterator("file-contract"))
            check(!entry.path().filename().u8string().starts_with(u8".pipelang-output-"), "staging cleanup");
        std::cout << "File contract passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
