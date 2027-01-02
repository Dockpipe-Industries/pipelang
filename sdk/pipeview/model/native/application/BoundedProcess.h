#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace native_app {
namespace fs = std::filesystem;
enum class Exit { success, failure, timeout };
struct Request {
    std::vector<std::string> argv;
    int seconds;
};
struct Completion {
    Exit state = Exit::failure;
    std::string message;
    std::string output;
};
Completion execute(const fs::path&, const Request&);
}
