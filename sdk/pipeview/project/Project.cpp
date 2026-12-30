// SDK host for compiled project and staging entries.
#include <pipelang/native_document.hpp>
#include "sha256_digest.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace fs = std::filesystem;
using pipelang::native::JsonDocument;

extern "C" int project_Build(unsigned long, JsonDocument*, int) noexcept;
extern "C" int project_Package(unsigned long, JsonDocument*, int, int, int) noexcept;

namespace {
class Project : public JsonDocument {
public:
    const nlohmann::json& result(int index) const {
        return values.at(index);
    }
};

unsigned long owner() {
#ifdef _WIN32
    return GetCurrentThreadId();
#elif defined(__APPLE__)
    return reinterpret_cast<unsigned long>(pthread_self());
#else
    return pthread_self();
#endif
}

std::string digest(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw std::runtime_error("Could not open package input");
    return pipelang::hash::sha256(stream, path);
}

fs::path relativeFile(const std::string& name) {
    const auto file = fs::u8path(name);
    if (name.empty() || file.has_root_path() || name.find_first_of(":\\") != std::string::npos ||
        name.find('\0') != std::string::npos)
        throw std::runtime_error("Invalid output name");
    for (const auto& part : file)
        if (part.empty() || part == "." || part == "..")
            throw std::runtime_error("Unexpected output component");
    return file;
}

void stage(const fs::path& program, const fs::path& destination) {
    if (!fs::is_regular_file(program) || fs::is_symlink(program))
        throw std::runtime_error("Expected a regular input executable");
    Project project;
    const int output = project.Object();
    const auto expected = digest(program);
    const int hash = project.put(expected);
    if (project_Package(owner(), &project, output, program.extension() == ".exe", hash))
        throw std::runtime_error("Package entry rejected the payload");
    const auto& plan = project.result(output);
    if (fs::exists(destination))
        throw std::runtime_error("Use a new staging directory");
    auto pending = destination;
    pending += ".pending";
    if (!fs::create_directory(pending))
        throw std::runtime_error("Another stage owns the destination");
    try {
        auto payload = pending / relativeFile(plan.at("payload").get<std::string>());
        fs::create_directories(payload.parent_path());
        fs::copy_file(program, payload);
        if (digest(payload) != expected)
            throw std::runtime_error("Executable changed during staging");
        for (const auto& [name, text] : plan.at("files").items()) {
            auto path = pending / relativeFile(name);
            if (fs::exists(path))
                throw std::runtime_error("Duplicate package path");
            fs::create_directories(path.parent_path());
            std::ofstream file(path, std::ios::binary);
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file << text.get_ref<const std::string&>();
            file.close();
        }
        fs::rename(pending, destination);
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(pending, ignored);
        throw;
    }
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try {
        if (argc == 1) {
            Project project;
            const int output = project.Object();
            if (project_Build(owner(), &project, output))
                throw std::runtime_error("Build entry rejected this project");
            std::cout << project.result(output).dump(2) << '\n';
            return 0;
        }
        if (argc != 3)
            throw std::runtime_error("Expected an executable and a fresh staging path");
        stage(argv[1], argv[2]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
