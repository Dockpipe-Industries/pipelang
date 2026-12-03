// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/json/DocumentWriter.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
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
using pipelang::json::DocumentWriter;
using pipelang::json::Reader;

long residentKiB() {
    std::FILE* file = std::fopen("/proc/self/statm", "r");
    long virtualPages = 0;
    long residentPages = 0;
    if (!file || std::fscanf(file, "%ld %ld", &virtualPages, &residentPages) != 2)
        throw std::runtime_error("statm unavailable");
    std::fclose(file);
    return residentPages * ::sysconf(_SC_PAGESIZE) / 1024;
}


std::span<const std::uint8_t> asBytes(std::string_view bytes) {
    return {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
}

void repeat(std::string_view mode, const std::string& input, std::size_t values,
            pipelang::json::ReadLimits limits, int iterations) {
    using Duration = Clock::duration;
    Duration setup{};
    Duration parse{};
    Duration render{};
    Duration writer{};
    Duration cleanup{};
    std::size_t totalBytes = 0;
    std::size_t retained = 0;
    long residentAfterParse = 0;
    Reader reader;
    const auto sink = [&](std::span<const std::uint8_t> bytes) {
        totalBytes += bytes.size();
    };
    constexpr std::string_view sample = "sample text \\ with unicode café and a newline\n";
    for (int iteration = 0; iteration < iterations; ++iteration) {
        const auto start = Clock::now();
        const auto document = reader.begin(limits);
        for (std::size_t offset = 0; offset < input.size(); offset += 65536)
            reader.append(document, asBytes(std::string_view(input).substr(offset, 65536)));

        const auto beforeParse = Clock::now();
        const auto root = reader.complete(document);
        const auto beforeRender = Clock::now();
        const auto startingBytes = totalBytes;
        const auto rendered = reader.render(root, {Reader::maximumRenderBytes}, sink);
        if (rendered != totalBytes - startingBytes)
            throw std::runtime_error("render byte count");
        const auto beforeWriter = Clock::now();
        DocumentWriter output(reader, {Reader::maximumRenderBytes}, sink);
        const auto earlierBytes = totalBytes;
        output.beginArray();
        if (mode == "text") {
            const auto text = std::string_view(input).substr(1, input.size() - 2);
            for (std::size_t offset = 0; offset < text.size(); offset += Reader::maximumFragmentBytes)
                output.text(text.substr(offset, Reader::maximumFragmentBytes));
        } else {
            for (std::size_t item = 0; item < values; ++item)
                output.text(sample);
        }
        output.endArray();
        if (output.finish() != totalBytes - earlierBytes)
            throw std::runtime_error("writer byte count");
        const auto beforeCleanup = Clock::now();
        if (iteration == iterations - 1) {
            retained = reader.retainedCapacity(document);
            residentAfterParse = residentKiB();
        }
        const auto cleanupStart = Clock::now();
        reader.close(document);
        const auto end = Clock::now();
        setup += beforeParse - start;
        parse += beforeRender - beforeParse;
        render += beforeWriter - beforeRender;
        writer += beforeCleanup - beforeWriter;
        cleanup += end - cleanupStart;
    }
    if (reader.liveDocuments() != 0 || Reader::aggregateRetainedBytes() != 0)
        throw std::runtime_error("leaked documents");

    const auto average = [&](Duration duration) {
        return std::chrono::duration<double, std::micro>(duration).count() / iterations;
    };
    rusage usage{};
    if (::getrusage(RUSAGE_SELF, &usage) != 0)
        throw std::runtime_error("rusage unavailable");

    std::cout << mode << " bytes=" << input.size() << " iterations=" << iterations
              << " setup_us=" << average(setup) << " parse_us=" << average(parse)
              << " render_us=" << average(render) << " writer_us=" << average(writer)
              << " cleanup_us=" << average(cleanup) << " reserved_bytes=" << retained
              << " active_rss_kib=" << residentAfterParse << " peak_rss_kib=" << usage.ru_maxrss
              << " post_cleanup_rss_kib=" << residentKiB() << " sink_bytes=" << totalBytes << '\n';
}
}

int main(int argc, char** argv) {
    if (argc != 3)
        throw std::runtime_error("expected mode and pinned fixture path");
    const std::string_view mode = argv[1];
    pipelang::json::ReadLimits limits;
    if (mode == "small") {
        std::ifstream file(argv[2], std::ios::binary);
        const std::string fixture{std::istreambuf_iterator<char>(file), {}};
        if (fixture.size() != 8784)
            throw std::runtime_error("unexpected NET-201 fixture size");
        repeat(mode, fixture, 19, limits, 100);
    } else if (mode == "text") {
        const std::string input = "\"" + std::string(4194302, 'a') + "\"";
        repeat(mode, input, 1, limits, 8);
    } else if (mode == "large" || mode == "boundary") {
        const std::size_t values = mode == "large" ? 100000 : 2097151;
        std::string input;
        input.reserve(2 * values + 2);
        input += '[';
        for (std::size_t index = 0; index < values; ++index) {
            if (index != 0)
                input += ',';
            input += '0';
        }
        input += "] ";
        if (mode == "boundary") {
            limits.nodes = 2097152;
            limits.retainedBytes = 512 * 1024 * 1024;
        }
        repeat(mode, input, std::min<std::size_t>(values, 100000), limits, mode == "large" ? 12 : 3);
    } else {
        throw std::runtime_error("unknown mode");
    }
}
