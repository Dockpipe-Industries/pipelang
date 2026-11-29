// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Model.hpp"

#include <pipelang/json/DocumentWriterAdapter.hpp>
#include <pipelang/json/ReaderAdapter.hpp>

#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

namespace api = pipelang_json_tests::source::PipeLang::Json;
namespace dto = api::TypedCodecTests;
namespace binding = api::TypedCodecBinding;
using Reader = pipelang::json::ReaderAdapter<api::JsonReader, api::JsonReadLimits, api::JsonNode, api::JsonKind>;
using Output = pipelang::json::DocumentValueOutputAdapter<api::JsonValueOutput, api::JsonNode>;
using Buffer = pipelang::model::ByteBuffer;

constexpr std::string_view hello =
    R"({"role":"client","versions":[1],"extensions":[],"required_extensions":[]})";

void require(bool condition, std::string_view reason) {
    if (!condition)
        throw std::runtime_error(std::string(reason));
}

api::JsonReadLimits limits() {
    api::JsonReadLimits selected{};
    selected.inputBytes = 8192;
    selected.depth = 5;
    selected.retainedBytes = 65536;
    selected.unsignedDecimalIntegers = true;
    return selected;
}

Buffer input(std::string_view text) {
    return Buffer::FromUtf8(std::string(text));
}

void helloRoundTrip(const std::shared_ptr<Reader>& reader) {
    auto output = std::make_shared<Output>(reader->nativeReader(), 8192);
    dto::HelloJsonCodec codec(reader, output);
    const auto decoded = codec.Decode(input(hello), limits(), true, {});
    require(decoded.is_success(), decoded.is_failure() ? decoded.error() : "Hello decode");
    const auto& value = decoded.value();
    require(value.Role == "client" && value.Versions.at(0) == 1, "typed Hello fields changed");

    const auto encoded = codec.Encode(value, true, {});
    require(encoded.is_success(), encoded.is_failure() ? encoded.error() : "Hello encode");
    require(encoded.value().decodeUtf8() == hello, "pinned NET-201 Hello bytes changed");

    const auto again = codec.Decode(encoded.value(), limits(), true, {});
    require(again.is_success() && again.value() == value, "Hello typed round trip changed");
}

void helloRefusals(const std::shared_ptr<Reader>& reader) {
    auto output = std::make_shared<Output>(reader->nativeReader(), 8192);
    dto::HelloJsonCodec codec(reader, output);
    const auto reject = [&](std::string_view json, std::string_view expected) {
        const auto result = codec.Decode(input(json), limits(), true, {});
        require(result.is_failure() && result.error() == expected, expected);
        require(reader->nativeReader().liveDocuments() == 0, "failed codec leaked a document");
    };
    reject(R"({"role":"client","versions":[-0],"extensions":[],"required_extensions":[]})",
           "json.integer_syntax");
    reject(R"({"role":"client","versions":[1e0],"extensions":[],"required_extensions":[]})",
           "json.integer_syntax");
    reject(R"({"role":"client","versions":[01],"extensions":[],"required_extensions":[]})",
           "json.syntax");
    reject(R"({"role":"client","versions":[1],"extensions":[],"required_extensions":null})",
           "json.codec.kind:$.required_extensions");
    reject(R"({"role":"client","versions":[1],"extensions":[]})",
           "json.codec.missing:$.required_extensions");
    reject(R"({"Role":"client","versions":[1],"extensions":[],"required_extensions":[]})",
           "json.codec.unknown:$.Role");
    reject(R"({"role":"client","versions":["1"],"extensions":[],"required_extensions":[]})",
           "json.codec.kind:$.versions[0]");
    reject(R"({"role":"client","r\u006fle":"provider","versions":[1],"extensions":[],"required_extensions":[]})",
           "json.duplicate_key");

    const auto extra = R"({"role":"client","versions":[1],"extensions":[],"required_extensions":[],"new_field":0})";
    reject(extra, "json.codec.unknown:$.new_field");
    require(codec.Decode(input(extra), limits(), false, {}).is_success(), "skip policy rejected an extra field");
    const auto negative = R"({"role":"client","versions":[-0],"extensions":[],"required_extensions":[]})";
    auto relaxed = limits();
    relaxed.unsignedDecimalIntegers = false;
    const auto zero = codec.Decode(input(negative), relaxed, true, {});
    require(zero.is_success() && zero.value().Versions.at(0) == 0, "ordinary signed zero parsing changed");
}

void optionalAndDictionary(const std::shared_ptr<Reader>& reader) {
    auto output = std::make_shared<Output>(reader->nativeReader(), 8192);
    dto::OptionsJsonCodec codec(reader, output);
    const auto missing = codec.Decode(input(R"({"Principals":{"git-host":[1]}})"), limits(), true, {});
    require(missing.is_success() && !missing.value().ResourceOnline.has_value(),
            "optional omission changed");
    const auto explicitNull = codec.Decode(input(R"({"ResourceOnline":null,"Principals":{}})"),
                                          limits(), true, {});
    require(explicitNull.is_failure() && explicitNull.error() == "json.codec.kind:$.ResourceOnline",
            "strict codec admitted explicit null");
    const std::string_view presentFalse = R"({"ResourceOnline":false,"Principals":{"git-host":[1]}})";
    const auto present = codec.Decode(input(presentFalse), limits(), true, {});
    require(present.is_success() && present.value().ResourceOnline.has_value() &&
            !present.value().ResourceOnline.value(), "optional false changed");
    const auto encoded = codec.Encode(present.value(), true, {});
    require(encoded.is_success() && encoded.value().decodeUtf8() == presentFalse,
            "dictionary data key or optional presence changed");
}

void permissionRoundTrip(const std::shared_ptr<Reader>& reader) {
    constexpr std::string_view expected =
        R"({"principal":"alice","binding":{"resource":"repo-a","provider":"git-host","incarnation":"install-1","instance":"root-a"},"operation":"git.status","grant_revision":1})";
    auto output = std::make_shared<Output>(reader->nativeReader(), 8192);
    binding::PermissionJsonCodec codec(reader, output);
    const auto decoded = codec.Decode(input(expected), limits(), true, {});
    require(decoded.is_success() && decoded.value().Binding.Provider == "git-host" &&
            decoded.value().ContractRevision == 1, "typed nested Permission changed");
    const auto encoded = codec.Encode(decoded.value(), true, {});
    require(encoded.is_success() && encoded.value().decodeUtf8() == expected,
            "Permission wire key override or nested output changed");

    const auto extra = R"({"principal":"alice","binding":{"resource":"repo-a","provider":"git-host","incarnation":"install-1","instance":"root-a","extra":true},"operation":"git.status","grant_revision":1})";
    const auto rejected = codec.Decode(input(extra), limits(), true, {});
    require(rejected.is_failure() && rejected.error() == "json.codec.unknown:$.binding.extra",
            "strict unknown-member policy lost the nested path");
    require(codec.Decode(input(extra), limits(), false, {}).is_success(),
            "skip mode rejected a nested unknown member");
}

void envelopeRoundTrip(const std::shared_ptr<Reader>& reader) {
    std::ifstream fixture(PIPELANG_NET201_FIXTURE, std::ios::binary);
    require(fixture.is_open(), "cannot open pinned NET-201 fixture");
    const std::string text{std::istreambuf_iterator<char>(fixture), {}};
    require(text.size() == 8784, "pinned NET-201 fixture size changed");
    auto selected = limits();
    selected.inputBytes = 16384;
    selected.depth = 16;
    selected.retainedBytes = 262144;
    auto output = std::make_shared<Output>(reader->nativeReader(), 16384);
    dto::ControlFixtureJsonCodec codec(reader, output);
    const auto decoded = codec.Decode(input(text), selected, true, {});
    require(decoded.is_success(), decoded.is_failure() ? decoded.error() : "fixture decode");
    const auto& value = decoded.value();
    require(value.FixtureVersion == 1 && value.Vectors.count() == 19 &&
            value.Setup.Binding.Provider == "git-host" &&
            value.Setup.Principals.at("git-host") == "provider", "fixture envelope shape changed");
    require(!value.Vectors.at(0).ResourceOnline.has_value() &&
            value.Vectors.at(16).ResourceOnline.has_value() &&
            !value.Vectors.at(16).ResourceOnline.value(), "fixture optional absence and false changed");
    require(value.Vectors.at(6).Input.Payload.find("\"role\":\"client\",\"role\":\"provider\"") !=
            std::string::npos, "fixture payload bytes were reinterpreted");
    require(value.Vectors.at(18).Offer.has_value() &&
            value.Vectors.at(18).Offer.value().MandatoryExtensions.count() == 0,
            "optional nested Hello lost its own wire key mapping");

    const auto encoded = codec.Encode(value, true, {});
    require(encoded.is_success(), encoded.is_failure() ? encoded.error() : "fixture encode");
    const auto bytes = encoded.value().decodeUtf8();
    require(bytes.starts_with("{\"fixture_version\":1,\"frame_encoding\":") &&
            bytes.find("\"git-host\":\"provider\"") != std::string::npos &&
            bytes.ends_with('}'), "independent fixture key or compact output changed");
    const auto again = codec.Decode(encoded.value(), selected, true, {});
    require(again.is_success() && again.value() == value, "fixture envelope round trip changed");
}

void boundedOutput(const std::shared_ptr<Reader>& reader) {
    auto output = std::make_shared<Output>(reader->nativeReader(), 16);
    dto::HelloJsonCodec codec(reader, output);
    const auto decoded = codec.Decode(input(hello), limits(), true, {});
    require(decoded.is_success(), "bounded writer fixture could not decode Hello");
    const auto encoded = codec.Encode(decoded.value(), true, {});
    require(encoded.is_failure() && encoded.error() == "json.writer.byte_limit",
            "bounded writer published a partial value");
    const auto repeated = codec.Encode(decoded.value(), true, {});
    require(repeated.is_failure() && repeated.error() == "json.writer.state",
            "failed writer admitted a second document");

    pipelang::model::CancellationSource source;
    source.cancel();
    const auto cancelled = codec.Decode(input(hello), limits(), true, source.token());
    require(cancelled.is_cancelled(), "codec ignored cancellation");
}

}

int main() {
    try {
        auto reader = std::make_shared<Reader>();
        helloRoundTrip(reader);
        helloRefusals(reader);
        optionalAndDictionary(reader);
        permissionRoundTrip(reader);
        envelopeRoundTrip(reader);
        boundedOutput(reader);
        require(reader->nativeReader().liveDocuments() == 0, "typed JSON codec leaked a document");
        std::cout << "Generated typed JSON codec contracts passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
