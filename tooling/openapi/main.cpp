// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Export.hpp"

#include <iostream>
#include <stdexcept>

namespace {

using namespace pipelang::tools;
constexpr std::size_t maximumContractBytes = 256U << 10;
constexpr std::size_t maximumArtifactBytes = 4U << 20;

Json readJson(const fs::path& path, std::size_t maximum) {
    try {
        return parseJson(readFile(path, maximum), maximum);
    } catch (const std::exception& error) {
        throw std::runtime_error(path.string() + ": " + error.what());
    }
}

void generate(Arguments& options) {
    const fs::path contractPath = options.take("--contract");
    const fs::path artifact = options.take("--bindings");
    const fs::path documentationPath = options.take("--docs");
    options.finish();

    const auto receipt = readJson(artifact / "bindings.json", maximumArtifactBytes);
    const auto protocol = receipt.at("protocol");
    require(protocol == "pipelang.native-model-artifacts.v3" || protocol == "pipelang.native-model-artifacts.v4",
            "bindings.json: expected a checked project-mode artifact receipt");
    const auto& compilerProtocol = receipt.at("tools").at("model").at("protocol");
    require((protocol == "pipelang.native-model-artifacts.v3" && compilerProtocol == "pipelang.native-model-project.v1") ||
                (protocol == "pipelang.native-model-artifacts.v4" && compilerProtocol == "pipelang.native-model-project.v2"),
            "bindings.json: unsupported checked model compiler protocol");
    const auto modelBytes = readFile(artifact / "model.json", maximumArtifactBytes);
    require(sha256(modelBytes) == receipt.at("generated").at("model.json"),
            "model.json: checksum differs from bindings.json");
    const auto model = parseJson(modelBytes, maximumArtifactBytes);
    const auto contract = readJson(contractPath, maximumContractBytes);
    const auto graph = readJson(documentationPath, maximumArtifactBytes);
    const auto documentation = [&] {
        try {
            return pipelang::openapi::Documentation(graph, receipt);
        } catch (const std::exception& error) {
            throw std::runtime_error(documentationPath.string() + ": " + error.what());
        }
    }();
    std::string output;
    try {
        output = canonical(pipelang::openapi::exportDocument(contract, model, documentation));
        require(output.size() <= maximumArtifactBytes, "OpenAPI output exceeds its byte limit");
    } catch (const std::exception& error) {
        throw std::runtime_error(contractPath.string() + ": " + error.what());
    }
    std::cout << output << std::flush;
    require(std::cout.good(), "could not write OpenAPI document");
}

}

int main(int argc, char** argv) {
    try {
        pipelang::tools::Arguments options(argc, argv, 1);
        if (options.flag("--version")) {
            options.finish();
            std::cout << "pipelang-openapi " << PIPELANG_OPENAPI_VERSION
                      << " (OpenAPI " << pipelang::openapi::specificationVersion << ")\n";
            return 0;
        }
        generate(options);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "pipelang-openapi: " << error.what() << '\n';
        return 1;
    }
}
