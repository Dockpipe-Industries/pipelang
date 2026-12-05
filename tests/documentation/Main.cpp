// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Model.hpp"
#include <pipelang/json/ReaderAdapter.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>

namespace {
namespace json = documentation_consumer::source::PipeLang::Json;
using Reader = pipelang::json::ReaderAdapter<json::JsonReader, json::JsonReadLimits, json::JsonNode, json::JsonKind>;

pipelang::model::ByteBuffer artifact(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot read documentation artifact " + path.string());
    const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    return pipelang::model::ByteBuffer::FromUtf8(bytes);
}

pipelang::model::List<pipelang::model::ByteBuffer> chunks(const std::filesystem::path& path)
{
    using Buffer = pipelang::model::ByteBuffer;
    pipelang::model::List<Buffer> result;
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot read chunked documentation artifact " + path.string());
    std::array<std::uint8_t, 65536> buffer{};
    while (file.read(reinterpret_cast<char*>(buffer.data()), buffer.size()) || file.gcount() != 0)
        result.add(Buffer(std::vector<std::uint8_t>(buffer.begin(), buffer.begin() + file.gcount())));
    if (!file.eof())
        throw std::runtime_error("cannot finish chunked documentation artifact " + path.string());
    return result;
}
}

int main(int count, char** arguments)
{
    try {
        if (count != 2)
            throw std::runtime_error("documentation consumer requires the artifact directory");
        const std::filesystem::path root = arguments[1];
        if (std::filesystem::exists(root / "incremental-project") ||
            std::filesystem::exists(root / "clean-project") ||
            std::filesystem::exists(root / "dependency"))
            throw std::runtime_error("authored documentation inputs must be absent before consuming");

        const auto reader = std::make_shared<Reader>();
        documentation_consumer::source::Consumer::Probe consumer(reader);
        const auto result = consumer.Run(artifact(root / "graph.json"), artifact(root / "incomplete.json"),
                                         artifact(root / "incompatible.json"), {});
        if (!result.is_success())
            throw std::runtime_error(result.error());
        const auto large = consumer.RunLarge(chunks(root / "large.json"), {});
        if (!large.is_success())
            throw std::runtime_error(large.error());
        if (reader->nativeReader().liveDocuments() != 0)
            throw std::runtime_error("query retained a JSON document");
        std::cout << "Installed PipeLang queried selected documentation with authored sources absent\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
