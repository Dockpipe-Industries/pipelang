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

std::int64_t appendFile(Reader& reader, const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot read chunked documentation artifact " + path.string());
    const auto opened = reader.BeginDocument({});
    if (!opened.is_success())
        throw std::runtime_error(opened.error());

    std::array<std::uint8_t, 65536> buffer{};
    while (file.read(reinterpret_cast<char*>(buffer.data()), buffer.size()) || file.gcount() != 0) {
        const auto appended = reader.AppendDocument(opened.value(),
            pipelang::model::ByteBuffer(std::vector<std::uint8_t>(buffer.begin(), buffer.begin() + file.gcount())));
        if (!appended.is_success())
            throw std::runtime_error(appended.error());
    }
    if (!file.eof())
        throw std::runtime_error("cannot finish chunked documentation artifact " + path.string());
    return opened.value();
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
        const auto document = appendFile(*reader, root / "large.json");
        const auto large = consumer.RunLarge(document, {});
        const auto closed = reader->CloseDocument(document);
        if (!closed.is_success())
            throw std::runtime_error(closed.error());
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
