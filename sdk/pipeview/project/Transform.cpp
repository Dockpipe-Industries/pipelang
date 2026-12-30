// SDK entry for read-only JSON and digest-checked, embedded snapshot data.
#include "Transform.h"
#include "InputName.h"
#include "sha256_digest.hpp"
#include <pipelang/native_document.hpp>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace fs = std::filesystem;
using pipelang::native::JsonDocument;
using Value = nlohmann::json;

struct Input : JsonDocument {
    const Value& readValue(int handle) const {
        return values.at(handle);
    }
};

int JsonBoolean(Input* input, int index) {
    const auto& value = input->readValue(index);
    if (!value.is_boolean())
        return -1;
    return value.get<bool>() ? 1 : 0;
}

int JsonFormat(Input* input, int index) {
    return input->put(input->readValue(index).dump(2, ' ', true));
}

extern "C" int project_Transform(unsigned long, Input*, JsonDocument*, int, int, int, int, int) noexcept;

namespace {
constexpr std::size_t maximum = 32 * 1024 * 1024;

std::string decode(std::string_view source) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (source.empty() || source.size() % 4)
        throw std::invalid_argument("Invalid encoded section length");
    std::string data;
    for (std::size_t i = 0; i < source.size(); i += 4) {
        std::uint32_t word = 0;
        int padding = 0;
        for (std::size_t j = 0; j < 4; ++j) {
            word <<= 6;
            char ch = source[i + j];
            if (ch == '=' && j >= 2 && i + 4 == source.size()) {
                ++padding;
                continue;
            }
            const auto index = alphabet.find(ch);
            if (padding || index == std::string_view::npos)
                throw std::invalid_argument("Invalid encoded section");
            word |= static_cast<std::uint32_t>(index);
        }
        data.push_back(static_cast<char>(word >> 16));
        if (padding < 2)
            data.push_back(static_cast<char>(word >> 8));
        if (!padding)
            data.push_back(static_cast<char>(word));
    }
    return data;
}

std::string section(std::string_view html, const std::string& name) {
    const std::string tag = "<script type=\"application/octet-stream\" id=\"" + name + "\">";
    const auto start = html.find(tag);
    if (start == html.npos || html.find(tag, start + tag.size()) != html.npos)
        throw std::invalid_argument("Expected a single " + name + " section");
    html.remove_prefix(start + tag.size());
    const auto end = html.find('<');
    if (end == html.npos || html.substr(end, 9) != "</script>")
        throw std::invalid_argument("Incomplete snapshot section");
    auto content = html.substr(0, end);
    const auto begin = content.find_first_not_of(" \t\r\n");
    if (begin == content.npos)
        throw std::invalid_argument("Empty snapshot section");
    return decode(content.substr(begin, content.find_last_not_of(" \t\r\n") - begin + 1));
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    const auto thread = GetCurrentThreadId();
#elif defined(__APPLE__)
int main(int argc, char** argv) {
    const auto thread = reinterpret_cast<unsigned long>(pthread_self());
#else
int main(int argc, char** argv) {
    const auto thread = pthread_self();
#endif
    try {
        if (argc != 2)
            throw std::invalid_argument("Expected a snapshot path");
        fs::path path(argv[1]);
        if (fs::is_directory(path))
            path /= defaultInputName;
        const auto size = fs::file_size(path);
        if (!fs::is_regular_file(path) || size > maximum)
            throw std::invalid_argument("Expected a regular file of at most 32 MiB");
        std::string raw(size, '\0');
        std::ifstream file(path, std::ios::binary);
        if (!file.read(raw.data(), raw.size()) || file.peek() != EOF)
            throw std::runtime_error("Input changed while reading");
        Value metadata = Value::object();
        if (path.extension() == ".html") {
            metadata = Value::parse(section(raw, "metadata"));
            raw = section(raw, "snapshot");
            if (metadata.at("digest") != pipelang::hash::sha256(raw))
                throw std::invalid_argument("Snapshot digest mismatch");
        }
        Input input;
        const auto matrix = input.put(Value::parse(raw));
        const auto context = input.put(std::move(metadata));
        const auto result = input.Object();
        const int progress = input.Object();
        int start = 0;
        for (int batch = 0; ; ++batch) {
            if (batch >= 256)
                throw std::length_error("Input exceeded the transform budget");
            const int status = project_Transform(thread, &input, &input, matrix, context, result, progress, start);
            if (status)
                throw std::invalid_argument("Rejected input document, validation code " + std::to_string(status));
            const int next = input.readValue(progress).at("next").get<int>();
            if (next == 0)
                break;
            if (next <= start)
                throw std::invalid_argument("Transform did not advance");
            start = next;
        }
        const auto output = input.readValue(result).dump();
        if (output.size() >= maximum)
            throw std::length_error("Output exceeds 32 MiB");
        std::cout << output << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
