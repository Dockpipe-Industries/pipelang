// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Model.hpp"

#include <pipelang/json/DocumentWriterAdapter.hpp>
#include <pipelang/json/ReaderAdapter.hpp>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/resource.h>

namespace {
namespace api = pipelang_json_tests::source::PipeLang::Json;
namespace dto = api::TypedCodecTests;
using Reader = pipelang::json::ReaderAdapter<api::JsonReader, api::JsonReadLimits, api::JsonNode, api::JsonKind>;
using Output = pipelang::json::DocumentValueOutputAdapter<api::JsonValueOutput, api::JsonNode>;
using Buffer = pipelang::model::ByteBuffer;
using Clock = std::chrono::steady_clock;

std::string fixture(std::size_t bytes) {
    constexpr std::string_view hello =
        R"({"role":"client","versions":[1],"extensions":[],"required_extensions":[]})";
    if (bytes == hello.size())
        return std::string(hello);
    constexpr std::string_view prefix = "{\"role\":\"";
    constexpr std::string_view suffix = R"(","versions":[1],"extensions":[],"required_extensions":[]})";
    if (bytes <= prefix.size() + suffix.size())
        throw std::runtime_error("illegal input size");
    auto text = std::string(prefix);
    text.append(bytes - prefix.size() - suffix.size(), 'a');
    text.append(suffix);
    return text;
}
}

int main(int argc, char** argv) {
    if (argc != 3)
        throw std::runtime_error("expected input bytes and repeats");
    const auto bytes = std::stoul(argv[1]);
    const auto repeats = std::stoul(argv[2]);
    const auto text = fixture(bytes);
    const Buffer input = Buffer::FromUtf8(text);
    auto reader = std::make_shared<Reader>();
    api::JsonReadLimits limits{};
    limits.inputBytes = bytes;
    limits.nodes = 12;
    limits.depth = 5;
    limits.retainedBytes = bytes < 100 ? 65536 : 8 * bytes;
    limits.unsignedDecimalIntegers = true;

    Clock::duration decode{};
    Clock::duration encode{};
    Clock::duration cleanup{};
    for (unsigned long iteration = 0; iteration < repeats; ++iteration) {
        auto output = std::make_shared<Output>(reader->nativeReader(), bytes);
        dto::HelloJsonCodec codec(reader, output);
        Clock::time_point cleanStart;
        const auto start = Clock::now();
        {
            const auto decoded = codec.Decode(input, limits, true, {});
            const auto decodedAt = Clock::now();
            if (!decoded.is_success())
                throw std::runtime_error(decoded.error());
            const auto encoded = codec.Encode(decoded.value(), true, {});
            const auto encodedAt = Clock::now();
            if (!encoded.is_success())
                throw std::runtime_error(encoded.error());
            if (encoded.value().decodeUtf8() != text)
                throw std::runtime_error("typed fixture round trip changed");
            decode += decodedAt - start;
            encode += encodedAt - decodedAt;
            cleanStart = Clock::now();
        }
        cleanup += Clock::now() - cleanStart;
    }
    Clock::duration parse{};
    for (unsigned long iteration = 0; iteration < repeats; ++iteration) {
        const auto started = reader->BeginDocument(limits);
        if (!started.is_success())
            throw std::runtime_error(started.error());
        const auto id = started.value();
        const auto appended = reader->AppendDocument(id, input);
        if (!appended.is_success())
            throw std::runtime_error(appended.error());
        const auto start = Clock::now();
        const auto completed = reader->CompleteDocument(id, {});
        parse += Clock::now() - start;
        if (!completed.is_success())
            throw std::runtime_error(completed.error());
        const auto closed = reader->CloseDocument(id);
        if (!closed.is_success())
            throw std::runtime_error(closed.error());
    }
    if (reader->nativeReader().liveDocuments() != 0 || pipelang::json::Reader::aggregateRetainedBytes() != 0)
        throw std::runtime_error("generated codec retained document storage");

    rusage usage{};
    if (::getrusage(RUSAGE_SELF, &usage) != 0)
        throw std::runtime_error("rusage unavailable");
    const auto avg = [&](Clock::duration time) {
        return std::chrono::duration<double, std::micro>(time).count() / repeats;
    };
    std::cout << "bytes=" << bytes << " repeats=" << repeats << " parse_us=" << avg(parse)
              << " decode_us=" << avg(decode) << " encode_us=" << avg(encode) << " cleanup_us=" << avg(cleanup)
              << " peak_rss_kib=" << usage.ru_maxrss << '\n';
}
