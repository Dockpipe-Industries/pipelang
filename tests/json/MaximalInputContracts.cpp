// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/json/Reader.hpp>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void largeArray() {
    constexpr std::size_t mebibyte = 1024 * 1024;
    constexpr std::size_t rows = 1024 * 1024;
    constexpr std::string_view row = "[1,2,3,4,5,6,7,8,9,10,11]";
    constexpr std::size_t rowsPerFragment = 4096;
    constexpr std::size_t inputBytes = 192 * mebibyte;
    pipelang::json::Reader reader;
    pipelang::json::ReadLimits limits;
    limits.largeDocument = true;
    limits.inputBytes = inputBytes;
    limits.nodes = rows * 12 + 1;
    limits.decodedBytes = inputBytes;
    limits.retainedBytes = 448 * mebibyte;

    const auto document = reader.begin(limits);
    if (reader.aggregateRetainedBytes() != reader.maximumAggregateRetainedBytes)
        throw std::runtime_error("large document omitted arena or input reservation");

    std::string fragment;
    for (std::size_t index = 0; index < rowsPerFragment; ++index) {
        fragment += ',';
        fragment += row;
    }
    const auto append = [&](std::string_view text) {
        reader.append(document, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
    };
    for (std::size_t offset = 0; offset < rows; offset += rowsPerFragment) {
        fragment.front() = offset == 0 ? '[' : ',';
        append(fragment);
    }
    const std::string padding(mebibyte, ' ');
    std::size_t remaining = inputBytes - fragment.size() * (rows / rowsPerFragment) - 1;
    while (remaining != 0) {
        const auto count = std::min(remaining, padding.size());
        append(std::string_view(padding).substr(0, count));
        remaining -= count;
    }
    append("]");
    const auto root = reader.complete(document);
    if (reader.count(root) != rows || reader.inputLength(document) != inputBytes)
        throw std::runtime_error("large array input or row count changed");
    for (const auto index : {std::size_t{0}, rows / 2, rows - 1}) {
        const auto child = reader.at(root, index);
        if (reader.count(child) != 11 || reader.integer(reader.at(child, 10)) != 11)
            throw std::runtime_error("large array traversal differs");
    }
    reader.close(document);
    if (reader.aggregateRetainedBytes() != 0)
        throw std::runtime_error("large array retained its reservation");
    std::cout << "192 MiB input and 12582913 nodes passed within the shared reservation.\n";
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--large") {
        largeArray();
        return 0;
    }
    constexpr std::size_t values = 2097151;
    std::string input;
    input.reserve(4194304);
    input += '[';
    for (std::size_t index = 0; index < values; ++index) {
        if (index != 0)
            input += ',';
        input += '0';
    }
    input += "] ";
    if (input.size() != 4194304)
        throw std::runtime_error("maximal fixture size differs");

    pipelang::json::Reader reader;
    pipelang::json::ReadLimits limits;
    limits.nodes = 2097152;
    limits.retainedBytes = 512 * 1024 * 1024;
    const auto document = reader.begin(limits);
    for (std::size_t offset = 0; offset < input.size(); offset += 65536) {
        const auto count = std::min<std::size_t>(65536, input.size() - offset);
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(input.data() + offset);
        reader.append(document, std::span<const std::uint8_t>(bytes, count));
    }

    const auto root = reader.complete(document);
    if (reader.count(root) != static_cast<std::int64_t>(values) ||
        reader.integer(reader.at(root, values - 1)) != 0)
        throw std::runtime_error("maximal flat array traversal differs");

    reader.close(document);
    if (reader.liveDocuments() != 0)
        throw std::runtime_error("maximal flat array retained its document");

    std::cout << "4194304 input bytes; 2097152 nodes; exact final value and cleanup passed\n";
}
