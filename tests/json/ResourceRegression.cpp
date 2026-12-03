// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/json/Reader.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/resource.h>
#include <unistd.h>

namespace {
using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;
using namespace pipelang::json;

void requireBudget(std::string_view workload, double measured, double maximum, std::string_view unit) {
    std::cout << "Linux/x86_64 normal " << workload << " measured " << measured << ' ' << unit
              << ", maximum " << maximum << ' ' << unit << '\n';
    if (measured > maximum)
        throw std::runtime_error("JSON resource budget exceeded");
}

NodeHandle parse(Reader& reader, std::string_view text) {
    const auto document = reader.begin({});
    auto remaining = std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    while (!remaining.empty()) {
        const auto bytes = std::min(remaining.size(), Reader::maximumFragmentBytes);
        reader.append(document, remaining.first(bytes));
        remaining = remaining.subspan(bytes);
    }
    return reader.complete(document);
}

void smallDocuments(Reader& reader, const char* fixturePath) {
    std::ifstream fixture(fixturePath, std::ios::binary);
    const std::string input{std::istreambuf_iterator<char>(fixture), {}};
    if (input.size() != 8784)
        throw std::runtime_error("NET-201 resource fixture differs");

    const auto start = Clock::now();
    for (int iteration = 0; iteration < 100; ++iteration) {
        const auto root = parse(reader, input);
        if (!reader.find(root, "vectors"))
            throw std::runtime_error("NET-201 resource fixture missing vectors");
        reader.close(root.document);
    }
    requireBudget("100 NET-201 document lifetimes", Milliseconds(Clock::now() - start).count(), 300, "ms");
}

void maximumText(Reader& reader) {
    constexpr std::size_t inputBytes = 4 * 1024 * 1024;
    const std::string text = "\"" + std::string(inputBytes - 2, 'a') + "\"";
    const auto root = parse(reader, text);

    const auto start = Clock::now();
    for (int iteration = 0; iteration < 8; ++iteration) {
        std::size_t received = 0;
        const auto rendered = reader.render(root, {inputBytes}, [&](std::span<const std::uint8_t> fragment) {
            received += fragment.size();
        });
        if (rendered != inputBytes || received != inputBytes)
            throw std::runtime_error("maximal text render size differs");
    }
    requireBudget("eight 4 MiB string renders", Milliseconds(Clock::now() - start).count(), 125, "ms");
    reader.close(root.document);
}

void memory() {
    rusage usage{};
    if (::getrusage(RUSAGE_SELF, &usage) != 0)
        throw std::runtime_error("cannot read peak resident memory");
    requireBudget("JSON resource workloads peak RSS", usage.ru_maxrss, 48 * 1024, "KiB");

    std::ifstream statm("/proc/self/statm");
    long virtualPages = 0;
    long residentPages = 0;
    const auto pageBytes = ::sysconf(_SC_PAGESIZE);
    if (!(statm >> virtualPages >> residentPages) || pageBytes <= 0)
        throw std::runtime_error("cannot read retained resident memory");
    requireBudget("JSON resource workloads post-cleanup RSS", residentPages * pageBytes / 1024, 32 * 1024, "KiB");
    requireBudget("JSON reader post-cleanup reservations", Reader::aggregateRetainedBytes(), 0, "bytes");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 2)
            throw std::runtime_error("expected the pinned NET-201 fixture path");
        Reader reader;
        smallDocuments(reader, argv[1]);
        maximumText(reader);
        memory();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
