#include "Document.h"
#include <filesystem>
#include <iostream>

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 3 && argc != 4)
        return 2;
    try {
        auto text = [&](int i) { return std::filesystem::path(argv[i]).u8string(); };
        const auto result = native_app::invoke(text(argc - 1), text(1), argc == 4 ? text(2) : "", true);
        if (!result.second.empty())
            std::cout << result.second << '\n';
        return result.first;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
