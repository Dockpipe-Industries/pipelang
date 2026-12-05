// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "HostedJsonReader.hpp"
#include "NativeJsonServices.hpp"
#include <pipelang/json/DocumentWriter.hpp>

#include <array>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <utility>

using namespace native_json;
using pipelang::json::DocumentWriter;
using pipelang::json::RenderLayout;
extern "C" const HostedModel proof_string_index;
extern "C" const HostedModel proof_render;
extern "C" const HostedModel proof_writer;
extern "C" const HostedModel proof_wire;
extern "C" const HostedModel proof_typed_codec;
extern "C" const HostedModel proof_typed_permission;
extern "C" const HostedModel proof_typed_envelope;

namespace {

bool cancelled(const HostedServiceValue& token)
{
    return std::get<CancellationToken>(token).is_cancelled();
}

auto outputTo(std::string& output)
{
    return [&](std::span<const std::uint8_t> bytes) {
        output.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    };
}

class Indexer final : public HostedService {
public:
    explicit Indexer(pipelang::json::Reader& reader) : reader_(reader) {}
    std::string_view interfaceName() const noexcept override { return "PipeLang.Json.JsonStringIndexer"; }

    Response invoke(std::string_view signature, std::span<const HostedServiceValue> arguments) override
    {
        try {
            if (signature == "BeginStringIndex(int,PipeLang.Json.JsonStringIndexLimits)") {
                const auto document = std::get<std::int64_t>(arguments[0]);
                const auto& limits = std::get<HostedValue>(arguments[1]);
                const auto index = reader_.beginStringIndex(document,
                    {limits.field("entries").integer(), limits.field("retainedBytes").integer()});
                return Response::Success(HostedValue::fromRecord("PipeLang.Json.JsonStringIndex", {
                    {"document", HostedValue::fromInteger(index.document)},
                    {"generation", HostedValue::fromInteger(index.generation)}
                }));
            }
            const auto& indexed = std::get<HostedValue>(arguments[0]);
            const pipelang::json::StringIndexHandle index{indexed.field("document").integer(),
                indexed.field("generation").integer()};
            if (signature == "CloseStringIndex(PipeLang.Json.JsonStringIndex)") {
                reader_.closeStringIndex(index);
                return Response::Success(HostedValue{});
            }
            const auto source = node(arguments[1]);
            const auto stop = [&] { return cancelled(arguments[2]); };
            if (signature == "AddString(PipeLang.Json.JsonStringIndex,PipeLang.Json.JsonNode,CancellationToken)")
                return Response::Success(reader_.addString(index, source, stop));
            if (signature == "ContainsString(PipeLang.Json.JsonStringIndex,PipeLang.Json.JsonNode,CancellationToken)")
                return Response::Success(reader_.containsString(index, source, stop));
            return Response::Failure("unexpected string-index signature");
        } catch (const pipelang::json::ReadFailure& error) {
            return jsonFailure(error);
        }
    }

private:
    pipelang::json::Reader& reader_;
};

class Renderer final : public HostedService {
public:
    Renderer(pipelang::json::Reader& reader, std::string& output)
        : reader_(reader), output_(output) {}

    std::string_view interfaceName() const noexcept override { return "PipeLang.Json.JsonValueRenderer"; }

    Response invoke(std::string_view signature, std::span<const HostedServiceValue> arguments) override
    {
        if (signature != "WriteValue(PipeLang.Json.JsonNode,PipeLang.Json.JsonRenderOptions,CancellationToken)")
            return Response::Failure("unexpected value renderer signature");
        try {
            const auto& option = std::get<HostedValue>(arguments[1]);
            const auto layout = static_cast<RenderLayout>(option.field("layout").ordinal());
            const auto bytes = reader_.render(node(arguments[0]),
                {static_cast<std::size_t>(option.field("maximumBytes").integer()), layout, option.field("ascii").boolean(),
                    static_cast<std::size_t>(option.field("initialDepth").integer())},
                outputTo(output_), [&] { return cancelled(arguments[2]); });
            return Response::Success(static_cast<std::int64_t>(bytes));
        } catch (const pipelang::json::ReadFailure& error) {
            return jsonFailure(error);
        }
    }

private:
    pipelang::json::Reader& reader_;
    std::string& output_;
};

void require(bool condition, std::string_view error)
{
    if (!condition)
        throw std::runtime_error(std::string(error));
}

HostedInstance bind(const HostedModel& model, std::initializer_list<HostedConstructorArgument> arguments)
{
    auto bound = HostedInstance::bind(model, arguments);
    require(bound.is_success(), bound.is_success() ? "" : bound.error());
    return std::move(bound).value();
}

void requireClosed(HostedJsonReader& reader)
{
    require(reader.reader().liveDocuments() == 0 && pipelang::json::Reader::aggregateRetainedBytes() == 0,
            "source JSON suite leaked native reader storage");
}

HostedValue bytes(std::string_view input)
{
    const auto* data = reinterpret_cast<const std::uint8_t*>(input.data());
    return HostedValue::fromBytes(std::span(data, input.size()));
}

void stringIndex(const std::shared_ptr<HostedJsonReader>& reader)
{
    const auto indexer = std::make_shared<Indexer>(reader->reader());
    auto suite = bind(proof_string_index, {reader, indexer});
    pipelang::model::TaskScope scope;
    const auto checked = [](const HostedValueResult& result) {
        require(result.is_success(), result.is_success() ? "" : result.error());
    };
    const auto call = [&](std::string_view name, std::initializer_list<HostedCallArgument> args) {
        checked(suite.startMethod(scope, name, args).result());
    };
    std::string input = "[";
    for (std::int64_t element = 0; element < 4098; ++element) {
        if (element != 0)
            input += ',';
        input += "\"k" + std::to_string(element) + "\"";
    }
    input += ']';
    checked(suite.startWithValues(scope, std::array<HostedCallArgument, 3>{bytes(input), std::int64_t{4097}, CancellationToken{}}).result());
    pipelang::model::CancellationSource cancellation;
    cancellation.cancel();
    call("Cancelled", {std::int64_t{0}, cancellation.token()});
    for (std::int64_t element = 0; element < 4097; ++element)
        call("Insert", {element, HostedValue::fromBoolean(true), CancellationToken{}});
    call("Insert", {std::int64_t{4096}, HostedValue::fromBoolean(false), CancellationToken{}});
    call("AtCapacity", {std::int64_t{4097}, CancellationToken{}});
    call("Insert", {std::int64_t{0}, HostedValue::fromBoolean(false), CancellationToken{}});
    call("Close", {cancellation.token()});

    const auto encoded = bytes(R"(["a","\u0061","a\u0000b","a\u0000c","A","é","e\u0301"])");
    checked(suite.startWithValues(scope, std::array<HostedCallArgument, 3>{encoded, std::int64_t{6}, CancellationToken{}}).result());
    call("Insert", {std::int64_t{0}, HostedValue::fromBoolean(true), CancellationToken{}});
    call("Insert", {std::int64_t{1}, HostedValue::fromBoolean(false), CancellationToken{}});
    for (std::int64_t element = 2; element < 7; ++element)
        call("Insert", {element, HostedValue::fromBoolean(true), CancellationToken{}});
    call("Insert", {std::int64_t{1}, HostedValue::fromBoolean(false), CancellationToken{}});
    call("CrossDocumentLookup", {CancellationToken{}, cancellation.token()});
    call("Close", {CancellationToken{}});
    requireClosed(*reader);
    std::cout << "JSON generated optional string-index ABI/source contracts passed\n";
}

void valueRender(const std::shared_ptr<HostedJsonReader>& reader)
{
    std::string output;
    auto suite = bind(proof_render, {reader, std::make_shared<Renderer>(reader->reader(), output)});
    pipelang::model::TaskScope scope;
    pipelang::model::CancellationSource cancellation;
    cancellation.cancel();
    const std::array<HostedArgument, 2> args{CancellationToken{}, cancellation.token()};
    const auto result = suite.startValue(scope, args).result();
    require(result.is_success(), result.is_success() ? "" : result.error());
    require(output == R"({"a": "\u20ac", "z": []})", "rendered JSON bytes differ");
    requireClosed(*reader);
    std::cout << "Generated JSON value renderer Source contract passed\n";
}

void documentWriter(const std::shared_ptr<HostedJsonReader>& reader, const char* path)
{
    constexpr std::string_view expected = R"({
  "case": "demo",
  "count": 8,
  "data": {
    "a": "\u2028",
    "z": [
      null,
      false
    ]
  },
  "statuses": [
    true,
    null,
    0.9
  ]
}
)";
    std::ofstream file(path, std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    DocumentWriter writer(reader->reader(), {32768, RenderLayout::Indented, true},
        [&](std::span<const std::uint8_t> fragment) {
            file.write(reinterpret_cast<const char*>(fragment.data()), static_cast<std::streamsize>(fragment.size()));
        });
    auto suite = bind(proof_writer, {reader, std::make_shared<HostedDocumentOutput>(writer)});
    pipelang::model::TaskScope scope;
    const std::array<HostedArgument, 1> argument{CancellationToken{}};
    const auto result = suite.start(scope, argument).result();
    require(result.is_success(), result.is_success() ? "" : result.error());
    file.close();
    std::ifstream observed(path, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(observed), {}};
    require(contents == expected && result.value() == static_cast<std::int64_t>(expected.size()), "writer output differs");
    requireClosed(*reader);

    auto captured = DocumentWriter::capture(reader->reader(), {32768, RenderLayout::Indented, true, 1},
        [&](DocumentWriter& nested) {
            const auto model = bind(proof_writer, {reader, std::make_shared<HostedDocumentOutput>(nested)});
            const std::array<HostedCallArgument, 1> projectArgs{CancellationToken{}};
            const auto projected = model.startMethod(scope, "Project", projectArgs).result();
            require(projected.is_success(), projected.is_success() ? "" : projected.error());
        });
    requireClosed(*reader);
    std::string output;
    pipelang::json::Reader other;
    DocumentWriter envelope(other, {32768, RenderLayout::Indented, true}, outputTo(output));
    envelope.beginArray();
    envelope.captured(captured);
    envelope.endArray();
    (void)envelope.finish();
    std::string nestedExpected = "[\n";
    std::size_t offset = 0;
    while (offset < expected.size()) {
        const auto end = expected.find('\n', offset);
        nestedExpected += "  ";
        nestedExpected.append(expected.substr(offset, end + 1 - offset));
        offset = end + 1;
    }
    nestedExpected += "]\n";
    require(output == nestedExpected, "captured output differs");
    std::cout << "Structured JSON written by generated PipeLang Source to real output\n";
}

void wireInput(const std::shared_ptr<HostedJsonReader>& reader)
{
    const auto suite = bind(proof_wire, {reader});
    const std::array<std::uint8_t, 6> wire{0xff, 0xfe, '4', 0, '2', 0};
    const std::array<HostedCallArgument, 2> args{HostedValue::fromBytes(wire), CancellationToken{}};
    pipelang::model::TaskScope scope;
    const auto invoked = suite.startWithValues(scope, args).result();
    require(invoked.is_success(), invoked.is_success() ? "" : invoked.error());
    requireClosed(*reader);
    std::cout << "Generated Source opted into UTF-16 while preserving actual input bytes\n";
}

HostedValue codecLimits(std::int64_t inputBytes, std::int64_t depth)
{
    return HostedValue::fromRecord("PipeLang.Json.JsonReadLimits", {
        {"inputBytes", HostedValue::fromInteger(inputBytes)},
        {"nodes", HostedValue::fromInteger(4096)},
        {"depth", HostedValue::fromInteger(depth)},
        {"decodedBytes", HostedValue::fromInteger(inputBytes)},
        {"nameBytes", HostedValue::fromInteger(8192)},
        {"retainedBytes", HostedValue::fromInteger(262144)},
        {"detectUnicodeEncoding", HostedValue::fromBoolean(false)},
        {"unsignedDecimalIntegers", HostedValue::fromBoolean(true)}
    });
}

void typedCodec(const std::shared_ptr<HostedJsonReader>& reader)
{
    constexpr std::string_view hello =
        R"({"role":"client","versions":[1],"extensions":[],"required_extensions":[]})";
    auto codec = bind(proof_typed_codec, {reader, std::make_shared<HostedDocumentValueOutput>(reader, 8192)});
    const auto limits = codecLimits(8192, 5);
    pipelang::model::TaskScope scope;
    const auto strict = HostedValue::fromBoolean(true);
    const std::array<HostedCallArgument, 4> decode{bytes(hello), limits, strict, CancellationToken{}};
    const auto decoded = codec.startWithValues(scope, decode).result();
    require(decoded.is_success(), decoded.is_success() ? "" : decoded.error());
    require(decoded.value().field("Role").text() == "client" &&
            decoded.value().field("Versions").at(0).integer() == 1,
            "native typed Hello changed its source values");
    const std::array<HostedCallArgument, 3> encode{decoded.value(), strict, CancellationToken{}};
    const auto encoded = codec.startMethod(scope, "Encode", encode).result();
    require(encoded.is_success(), encoded.is_success() ? "" : encoded.error());
    const auto outputBytes = encoded.value().bytes();
    require(std::string_view(reinterpret_cast<const char*>(outputBytes.data()), outputBytes.size()) == hello,
            "native typed Hello output differed");

    constexpr std::string_view signedZero =
        R"({"role":"client","versions":[-0],"extensions":[],"required_extensions":[]})";
    const std::array<HostedCallArgument, 4> invalid{bytes(signedZero), limits, strict, CancellationToken{}};
    const auto rejected = codec.startWithValues(scope, invalid).result();
    require(rejected.is_failure() && rejected.error() == "json.integer_syntax",
            "native typed JSON admitted a signed zero");
    requireClosed(*reader);
    std::cout << "Generated typed Hello JSON native codec passed\n";
}

void nestedTypedCodecs(const std::shared_ptr<HostedJsonReader>& reader, const char* fixturePath)
{
    const auto roundTrip = [&](const HostedModel& model, std::string_view input,
                               std::int64_t maximumBytes, std::int64_t depth) {
        const auto output = std::make_shared<HostedDocumentValueOutput>(reader, static_cast<std::size_t>(maximumBytes));
        const auto codec = bind(model, {reader, output});
        pipelang::model::TaskScope scope;
        const auto limits = codecLimits(maximumBytes, depth);
        const auto strict = HostedValue::fromBoolean(true);
        const std::array<HostedCallArgument, 4> args{bytes(input), limits, strict, CancellationToken{}};
        auto decoded = codec.startWithValues(scope, args).result();
        require(decoded.is_success(), decoded.is_success() ? "" : decoded.error());
        const std::array<HostedCallArgument, 3> encode{decoded.value(), strict, CancellationToken{}};
        const auto encoded = codec.startMethod(scope, "Encode", encode).result();
        require(encoded.is_success(), encoded.is_success() ? "" : encoded.error());
        const auto encodedBytes = encoded.value().bytes();
        const std::array<HostedCallArgument, 4> again{encoded.value(), limits, strict, CancellationToken{}};
        const auto redecoded = codec.startWithValues(scope, again).result();
        require(redecoded.is_success(), redecoded.is_success() ? "" : redecoded.error());
        requireClosed(*reader);
        return std::pair{std::move(decoded).value(),
            std::string(reinterpret_cast<const char*>(encodedBytes.data()), encodedBytes.size())};
    };

    constexpr std::string_view permission =
        R"({"principal":"alice","binding":{"resource":"repo-a","provider":"git-host","incarnation":"install-1","instance":"root-a"},"operation":"git.status","grant_revision":1})";
    const auto [claim, wire] = roundTrip(proof_typed_permission, permission, 8192, 5);
    require(claim.field("Binding").field("Provider").text() == "git-host" &&
            claim.field("ContractRevision").integer() == 1 && wire == permission,
            "native typed Permission changed its field mapping");

    std::ifstream fixture(fixturePath, std::ios::binary);
    require(fixture.is_open(), "cannot open pinned NET-201 fixture");
    const std::string fixtureBytes{std::istreambuf_iterator<char>(fixture), {}};
    const auto [envelope, compact] = roundTrip(proof_typed_envelope, fixtureBytes, 16384, 16);
    const auto vectors = envelope.field("Vectors");
    require(envelope.field("FixtureVersion").integer() == 1 && vectors.size() == 19 &&
            !vectors.at(0).field("ResourceOnline").hasValue() &&
            !vectors.at(16).field("ResourceOnline").value().boolean() &&
            compact.starts_with("{\"fixture_version\":1,\"frame_encoding\":") &&
            compact.find("\"git-host\":\"provider\"") != std::string::npos && compact.ends_with('}'),
            "native typed NET-201 fixture changed required keys or optional presence");
    std::cout << "Generated typed Permission and NET-201 fixture native codecs passed\n";
}

void hostedOutputLifetimeAndLimits()
{
    constexpr std::size_t maximumBytes = pipelang::model::maximumByteBufferBytes;
    auto reader = std::make_shared<HostedJsonReader>();
    const std::weak_ptr<HostedJsonReader> lifetime = reader;
    bool rejected = false;
    try {
        HostedDocumentValueOutput oversized(reader, maximumBytes + 1);
    } catch (const pipelang::json::ReadFailure& error) {
        rejected = std::string_view(error.what()) == "json.writer.options";
    }
    require(rejected, "hosted value output accepted a limit larger than ByteBuffer");

    {
        HostedDocumentValueOutput exact(reader, maximumBytes);
        HostedDocumentValueOutput overflow(reader, maximumBytes);
        reader.reset();
        require(!lifetime.expired(), "hosted value output did not retain its reader");

        std::array<HostedServiceValue, 1> text{std::string(maximumBytes - 2, 'x')};
        const std::array<HostedServiceValue, 1> finishArgs{CancellationToken{}};
        require(exact.invoke("WriteText(string)", text).is_success(), "hosted writer rejected the exact limit");
        const auto result = exact.invoke("Finish(CancellationToken)", finishArgs);
        require(result.is_success() && std::get<HostedValue>(result.value()).bytes().size() == maximumBytes,
                "hosted writer changed the byte count at the exact limit");

        std::get<std::string>(text[0]).push_back('x');
        const auto exceeded = overflow.invoke("WriteText(string)", text);
        require(exceeded.is_failure() && exceeded.error() == "json.writer.byte_limit",
                "hosted writer did not enforce the byte limit during the write");
        require(overflow.invoke("Finish(CancellationToken)", finishArgs).is_failure(),
                "hosted writer published a partial value after a limit failure");
    }
    require(lifetime.expired(), "hosted value output did not release its reader");
}

void standaloneServiceGenerationsStayLocal()
{
    using pipelang::model::ExecutionFailure;
    using pipelang::native_app_v19::NativeJsonServices;

    NativeJsonServices exhausted;
    const auto released = exhausted.createReader();
    exhausted.release(released, true);
    constexpr std::uint32_t maximumAllocations = 1'048'575;
    for (std::uint32_t allocation = 1; allocation < maximumAllocations; ++allocation) {
        const auto handle = exhausted.createReader();
        require(std::as_const(exhausted).find(released) == nullptr, "service slot reuse admitted a stale handle");
        exhausted.release(handle, true);
    }

    bool refused = false;
    try {
        (void)exhausted.createReader();
    } catch (const ExecutionFailure& failure) {
        refused = std::string_view(failure.what()) == "json.service.generation_limit";
    }
    require(refused, "exhausted invocation admitted another allocation");

    NativeJsonServices fresh;
    const auto reader = fresh.createReader();
    require(std::as_const(fresh).find(reader) != nullptr, "an exhausted invocation blocked another invocation");
    require(std::as_const(fresh).find(released) == nullptr && std::as_const(exhausted).find(reader) == nullptr,
            "another invocation could resolve a JSON service handle");
    fresh.release(reader, true);
}

void hostedSlicesOwnTheirBytes(HostedJsonReader& hostedReader)
{
    constexpr std::string_view input = R"({"key":"value"})";
    auto& reader = hostedReader.reader();
    const auto document = reader.begin({});
    reader.append(document, {reinterpret_cast<const std::uint8_t*>(input.data()), input.size()});
    const auto root = reader.complete(document);
    const auto child = reader.at(root, 0);

    const std::array<HostedServiceValue, 3> inputArgs{document, std::int64_t{0}, static_cast<std::int64_t>(input.size())};
    const std::array<HostedServiceValue, 3> scalarArgs{pack(child), std::int64_t{0}, std::int64_t{5}};
    const std::array<HostedServiceValue, 3> nameArgs{pack(child), std::int64_t{0}, std::int64_t{3}};
    const auto inputResult = hostedReader.invoke("InputSlice(int,int,int)", inputArgs);
    const auto scalarResult = hostedReader.invoke("ScalarSlice(PipeLang.Json.JsonNode,int,int)", scalarArgs);
    const auto nameResult = hostedReader.invoke("NameSlice(PipeLang.Json.JsonNode,int,int)", nameArgs);
    auto invalidArgs = nameArgs;
    invalidArgs[1] = std::int64_t{4};
    const auto invalid = hostedReader.invoke("NameSlice(PipeLang.Json.JsonNode,int,int)", invalidArgs);
    reader.close(document);

    const auto checkBytes = [](const Response& result, std::string_view expected) {
        require(result.is_success(), "hosted reader rejected a valid slice");
        const auto bytes = std::get<HostedValue>(result.value()).bytes();
        const std::string_view actual(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        require(actual == expected, "hosted slice did not retain its bytes after document close");
    };
    checkBytes(inputResult, input);
    checkBytes(scalarResult, "value");
    checkBytes(nameResult, "key");
    require(invalid.is_failure() && invalid.error() == "json.slice", "hosted reader accepted an invalid slice");
    requireClosed(hostedReader);
}

}

int main(int argc, char** argv)
{
    try {
        require(argc == 3, "select a JSON output file and the pinned NET-201 fixture");
        const auto reader = std::make_shared<HostedJsonReader>();
        stringIndex(reader);
        valueRender(reader);
        documentWriter(reader, argv[1]);
        wireInput(reader);
        hostedOutputLifetimeAndLimits();
        standaloneServiceGenerationsStayLocal();
        hostedSlicesOwnTheirBytes(*reader);
        typedCodec(reader);
        nestedTypedCodecs(reader, argv[2]);
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
