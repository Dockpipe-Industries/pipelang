// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/json/Reader.hpp>

#include <array>
#include <iostream>
#include <memory>
#include <vector>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {
void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

template<class Function>
void refusal(const std::string& code, Function&& function) {
    try {
        std::forward<Function>(function)();
    } catch (const pipelang::json::ReadFailure& failure) {
        if (failure.what() != code)
            throw std::runtime_error("expected native refusal " + code + ", received " + failure.what());
        return;
    }
    throw std::runtime_error("expected native refusal: " + code);
}

void append(pipelang::json::Reader& reader, std::int64_t document, const std::string& text) {
    reader.append(document, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

// Allocation failure must release tree storage and leave captured input
// readable if a document was opened before the failure.
void tinyArenaFailure(pipelang::json::Reader& reader, pipelang::json::ReadLimits limits) {
    limits.retainedBytes = 1;
    std::int64_t document = 0;
    refusal("json.memory_limit", [&] {
        document = reader.begin(limits);
        append(reader, document, "null");
        reader.complete(document);
    });
    if (document != 0) {
        require(reader.retainedCapacity(document) == static_cast<std::size_t>(limits.inputBytes),
                "tiny-arena failure retained tree storage");
        require(reader.inputLength(document) == 4, "tiny-arena failure discarded captured input");
        reader.close(document);
    }
    require(reader.liveDocuments() == 0, "tiny-arena failure leaked a document");
}

void allocationAndCleanup() {
    using namespace pipelang::json;
    Reader reader;
    ReadLimits limits;
    limits.inputBytes = 4096;
    limits.retainedBytes = 4096;
    for (int iteration = 0; iteration < 64; ++iteration) {
        const auto document = reader.begin(limits);
        // Retained DOM storage has no upstream fallback. Exhaustion is expected
        // and recoverable; failed parsing must still release its entire arena.
        require(reader.retainedCapacity(document) == 8192, "retained allocation cap changed");
        std::string input = "[";
        for (int index = 0; index < 1000; ++index)
            input += "0,";
        input += "0]";
        append(reader, document, input);
        refusal("json.memory_limit", [&] { reader.complete(document); });
        require(reader.retainedCapacity(document) == 4096, "failed parse retained its tree arena");
        refusal("json.not_complete", [&] { reader.kind({document, document * 2097152}); });
        reader.close(document);
        require(reader.liveDocuments() == 0, "failed document leaked its arena");
    }
    tinyArenaFailure(reader, limits);
    require(reader.liveDocuments() == 0, "failed begin retained a document");
}

void compactArrayTraversal() {
    using namespace pipelang::json;
    Reader reader;
    ReadLimits limits;
    limits.inputBytes = 512;
    limits.retainedBytes = 4096;
    const auto document = reader.begin(limits);
    std::string input = "[0";
    for (int value = 1; value <= 96; ++value) {
        input += ',';
        input += std::to_string(value);
    }
    input += ']';
    append(reader, document, input);
    const auto root = reader.complete(document);
    require(reader.count(root) == 97, "small arena truncated array");
    for (int index = 0; index <= 96; ++index)
        require(reader.integer(reader.at(root, index)) == index, "array index changed across node pages");
    require(reader.retainedCapacity(document) == 4608, "small arena reservation changed");
    reader.close(document);
    require(Reader::aggregateRetainedBytes() == 0, "node pages leaked an arena reservation");
}

void exactValueInput() {
    using namespace pipelang::json;
    Reader reader;
    const auto document = reader.begin({});
    const std::string object = R"({"escaped\"key" : ["a\\b", 1.20E+02, null, {}, false, "}"]})";
    const auto wire = " \t[ true, " + object + ", \"last\" ]\n";
    append(reader, document, wire);
    const auto root = reader.complete(document);
    const auto nested = reader.at(root, 1);
    const auto array = reader.at(nested, 0);
    const auto expect = [&](NodeHandle node, std::string_view expected) {
        const auto bytes = reader.valueInput(node);
        require(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == expected,
                "exact JSON value input changed");
    };
    expect(root, std::string_view(wire).substr(2, wire.size() - 3));
    expect(nested, object);
    expect(reader.at(array, 0), R"("a\\b")");
    expect(reader.at(array, 1), "1.20E+02");
    expect(reader.at(array, 2), "null");
    expect(reader.at(array, 3), "{}");
    expect(reader.at(array, 4), "false");
    expect(reader.at(array, 5), R"("}")");
    expect(reader.at(root, 2), R"("last")");
    refusal("json.cancelled", [&] { reader.valueInput(array, [] { return true; }); });
    reader.close(document);
    refusal("json.document", [&] { reader.valueInput(nested); });

    ReadLimits limits;
    limits.detectUnicodeEncoding = true;
    const auto wide = reader.begin(limits);
    append(reader, wide, std::string("\xff\xfe[\0]\0", 6));
    const auto value = reader.complete(wide);
    refusal("json.encoding", [&] { reader.valueInput(value); });
    reader.close(wide);

    const auto large = reader.begin({});
    append(reader, large, std::string(Reader::maximumFragmentBytes, ' '));
    append(reader, large, "0");
    const auto number = reader.complete(large);
    refusal("json.slice", [&] { reader.valueInput(number); });
    reader.close(large);
}

void whitespaceAndWireBytes() {
    using namespace pipelang::json;
    Reader reader;
    ReadLimits limits;
    limits.inputBytes = 4096;
    limits.retainedBytes = 4096;
    const std::string wire = " \t[\r\n" R"("a\"   b\\",  17)" "\t  ]  ";
    const auto document = reader.begin(limits);
    append(reader, document, wire);
    const auto root = reader.complete(document);
    const auto text = reader.at(root, 0);
    const auto decoded = reader.scalarSlice(text, 0, reader.scalarLength(text));
    require(std::string(decoded.begin(), decoded.end()) == "a\"   b\\", "quoted whitespace changed");
    require(reader.integer(reader.at(root, 1)) == 17, "separator after escaped backslash changed");
    const auto captured = reader.inputSlice(document, 0, reader.inputLength(document));
    require(std::string(captured.begin(), captured.end()) == wire, "original JSON padding changed");
    reader.close(document);

    for (const auto* invalid : {"[1  2]", "[t  rue]", "[1 \v  ]", "\"a \t b\""}) {
        const auto malformed = reader.begin(limits);
        append(reader, malformed, invalid);
        refusal("json.syntax", [&] { reader.complete(malformed); });
        reader.close(malformed);
    }
}

void cancellationAndFragments() {
    using namespace pipelang::json;
    Reader reader;
    ReadLimits limits;
    limits.inputBytes = 1048576 + 4;
    limits.retainedBytes = 4096;
    const auto document = reader.begin(limits);
    append(reader, document, "[0,1,2,3]");
    int checkpoints = 0;
    refusal("json.cancelled", [&] {
        reader.complete(document, [&] { return ++checkpoints == 4; });
    });
    require(checkpoints == 4, "parser cancellation checkpoint was skipped");
    reader.close(document);

    const auto captured = reader.begin(limits);
    std::string input(1048576, ' ');
    append(reader, captured, input);
    append(reader, captured, "null");
    const auto root = reader.complete(captured);
    require(reader.kind(root) == Kind::Null, "chunked root changed");
    require(reader.inputSlice(captured, 1048576, 4) ==
            std::vector<std::uint8_t>({'n', 'u', 'l', 'l'}), "exact captured tail changed");
    refusal("json.slice", [&] { reader.inputSlice(captured, 0, 1048577); });
    refusal("json.slice", [&] { reader.inputSlice(captured, -1, 1); });
    reader.close(captured);
}

void allHardCeilings() {
    using namespace pipelang::json;
    Reader reader;
    const std::array<std::int64_t, 6> ceilings = {4194304, 2097152, 64, 4194304, 1048576, 536870912};
    for (int field = 0; field < 6; ++field) {
        ReadLimits limits;
        std::array<std::int64_t*, 6> values = {&limits.inputBytes, &limits.nodes,
            &limits.depth, &limits.decodedBytes, &limits.nameBytes, &limits.retainedBytes};
        *values[field] = ceilings[field] + 1;
        refusal("json.limits", [&] { reader.begin(limits); });
        *values[field] = -1;
        refusal("json.limits", [&] { reader.begin(limits); });
    }
    ReadLimits documentLimits;
    documentLimits.inputBytes = 64;
    documentLimits.retainedBytes = 4096;
    std::vector<std::int64_t> documents;
    for (int index = 0; index < 8; ++index)
        documents.push_back(reader.begin(documentLimits));
    refusal("json.document_limit", [&] { reader.begin(documentLimits); });
    for (auto document : documents)
        reader.close(document);
    require(reader.liveDocuments() == 0, "live-document cap cleanup changed");
}

void aggregateReservations() {
    using namespace pipelang::json;
    require(Reader::aggregateRetainedBytes() == 0, "prior fixture leaked a reservation");
    ReadLimits limits;
    limits.retainedBytes = 4096;
    // Input reservations are intentionally not populated: this proves the
    // process ledger across Readers without a 640MiB resident-memory campaign.
    std::vector<std::unique_ptr<Reader>> readers;
    std::size_t admitted = 0;
    bool refused = false;
    for (int owner = 0; owner < 10; ++owner) {
        readers.push_back(std::make_unique<Reader>(ReaderOptions{16}));
        for (int slot = 0; slot < 16; ++slot) {
            try {
                readers.back()->begin(limits);
                ++admitted;
            } catch (const ReadFailure& error) {
                require(std::string(error.what()) == "json.retained_limit", "aggregate refusal code changed");
                refused = true;
                break;
            }
        }
        if (refused)
            break;
    }
    const std::size_t perDocument = 4194304 + 4096;
    require(refused && admitted == Reader::maximumAggregateRetainedBytes / perDocument,
            "aggregate reservation ceiling is not exact");
    require(Reader::aggregateRetainedBytes() == admitted * perDocument,
            "failed begin consumed a reservation");
    readers.clear();
    require(Reader::aggregateRetainedBytes() == 0, "Reader destruction leaked reservations");
}

void reservationCleanup() {
    using namespace pipelang::json;
    Reader reader;
    ReadLimits limits;
    limits.inputBytes = 64;
    limits.retainedBytes = 4096;
    const auto document = reader.begin(limits);
    append(reader, document, "[");
    refusal("json.syntax", [&] { reader.complete(document); });
    require(Reader::aggregateRetainedBytes() == 64, "parse failure did not release its arena reservation");
    require(reader.inputLength(document) == 1, "parse failure discarded captured input");
    reader.close(document);
    require(Reader::aggregateRetainedBytes() == 0, "close leaked input reservation");
    tinyArenaFailure(reader, limits);
    require(Reader::aggregateRetainedBytes() == 0, "allocation failure leaked a reservation");
    refusal("json.limits", [] { Reader invalid(ReaderOptions{0}); });
    refusal("json.limits", [] { Reader invalid(ReaderOptions{17}); });
}
} // namespace

int main(int argc, char** argv) {
    try {
        const std::string_view selection = argc == 2 ? argv[1] : "all";
        require(argc == 1 || (argc == 2 && (selection == "operations" || selection == "aggregate")),
                "expected no argument, operations, or aggregate");
        if (selection != "aggregate") {
            allocationAndCleanup();
            compactArrayTraversal();
            exactValueInput();
            whitespaceAndWireBytes();
            cancellationAndFragments();
            allHardCeilings();
            reservationCleanup();
        }
        if (selection != "operations")
            aggregateReservations();
        std::cout << "JSON native allocation, cancellation, fragment and ceiling contracts passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
