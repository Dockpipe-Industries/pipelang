// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeLists.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
using namespace pipelang::native_app_v19;
constexpr OwnedShape integer{OwnedKind::Integer, 1, 0, nullptr, "int", 0, nullptr};
constexpr OwnedField fields[]{{0, &integer, "key"}, {1, &integer, "value"}};
constexpr OwnedShape dictionary{OwnedKind::Dictionary, 2, 2, fields, "Dictionary<int,int>", 0, nullptr};

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void add(NativeLists& lists, DictionaryView& view, std::int64_t key)
{
    lists.dictionaries().operate(lists, DictionaryOperation::Add, dictionary,
        view, &key, &key, nullptr, 0, nullptr);
}

bool contains(NativeLists& lists, DictionaryView view, std::int64_t key)
{
    std::uint64_t found = 0;
    lists.dictionaries().operate(lists, DictionaryOperation::Contains, dictionary,
        view, &key, nullptr, nullptr, 0, &found);
    return found != 0;
}

void rollback()
{
    NativeLists lists;
    DictionaryView original{};
    add(lists, original, 10);
    const auto cost = lists.dictionaries().ownership(original, dictionary);
    const auto outer = lists.constructionCheckpoint();
    auto extended = original;
    add(lists, extended, 20);
    const auto inner = lists.constructionCheckpoint();
    auto tail = extended;
    add(lists, tail, 30);
    auto branch = original;
    add(lists, branch, 30);
    add(lists, branch, 40);
    require(!contains(lists, original, 20) && !contains(lists, extended, 30),
        "a later insert was visible through a saved handle");
    const auto saved = lists.dictionaries().ownership(original, dictionary);
    require(saved.elements == cost.elements && saved.bytes == cost.bytes,
        "a later insert changed ownership accounting");

    lists.restoreConstruction(inner);
    add(lists, extended, 40);
    require(!contains(lists, extended, 30) && contains(lists, extended, 40),
        "discarded tail reappeared after reusing a version number");
    lists.restoreConstruction(outer);
    auto retry = original;
    add(lists, retry, 20);
    require(retry.count == 2 && !contains(lists, retry, 40),
        "rollback retained an inserted key or an unrelated branch");
    std::uint64_t pair[2]{};
    try {
        lists.dictionaries().copyEntry(original, dictionary, 1, pair);
        throw std::runtime_error("iteration exceeded the saved prefix");
    } catch (const pipelang::model::ExecutionFailure& failure) {
        require(std::string_view(failure.what()) == "collection index outside admitted range",
            "unexpected prefix iteration error");
    }
}

// Leave less than one replacement's cost in the version arena, then
// append a larger key that still fits the dictionary's own byte limit.
void rejectedPublication()
{
    constexpr OwnedShape text{OwnedKind::Text, 2, 0, nullptr, "string", 0, nullptr};
    const OwnedField entries[]{{0, &text, "key"}, {2, &integer, "value"}};
    const OwnedShape shape{OwnedKind::Dictionary, 2, 2, entries, "Dictionary<string,int>", 0, nullptr};
    const std::string original(256 * 1024, 'a');
    const std::string extra(320 * 1024, 'b');
    const TextView first{original.data(), original.size()};
    const TextView second{extra.data(), extra.size()};
    NativeLists lists;
    auto& arena = lists.dictionaries();
    DictionaryView view{};
    std::int64_t value = 123;
    bool exhausted = false;
    for (int attempt = 0; attempt < 128; ++attempt) {
        try {
            arena.operate(lists, DictionaryOperation::Set, shape, view, &first, &value, nullptr, 0, nullptr);
        } catch (const pipelang::model::ExecutionFailure& failure) {
            require(std::string_view(failure.what()) == "native Dictionary version storage limit exceeded",
                "unexpected replacement failure");
            exhausted = true;
            break;
        }
    }
    require(exhausted && view.count == 1, "version arena limit was not enforced");
    const auto checkpoint = arena.checkpoint();
    try {
        arena.operate(lists, DictionaryOperation::Add, shape, view, &second, &value, nullptr, 0, nullptr);
        throw std::runtime_error("oversized publication was accepted");
    } catch (const pipelang::model::ExecutionFailure& failure) {
        require(std::string_view(failure.what()) == "native Dictionary version storage limit exceeded",
            "unexpected append failure");
    }
    const auto after = arena.checkpoint();
    require(after.bytes == checkpoint.bytes && after.versions == checkpoint.versions,
        "rejected publication consumed arena capacity");
    const TextView small{"ok", 2};
    arena.operate(lists, DictionaryOperation::Add, shape, view, &small, &value, nullptr, 0, nullptr);
    std::uint64_t found = 0;
    arena.operate(lists, DictionaryOperation::Contains, shape, view, &second, nullptr, nullptr, 0, &found);
    require(view.count == 2 && !found, "a rejected key appeared in a later version");
}

void payloadWidths()
{
    const OwnedField components[]{{0, &integer, "x"}, {1, &integer, "y"}, {2, &integer, "z"}};
    for (std::uint64_t width : {2, 3}) {
        const OwnedShape record{OwnedKind::Record, width, width, components, "Point", 0, nullptr};
        const OwnedField entries[]{{0, &integer, "key"}, {1, &record, "value"}};
        const OwnedShape shape{OwnedKind::Dictionary, 2, 2, entries, "Dictionary<int,Point>", 0, nullptr};
        NativeLists lists;
        auto& arena = lists.dictionaries();
        DictionaryView view{};
        std::int64_t key = 17;
        std::array<std::uint64_t, 3> coordinates{13, 21, 34};
        arena.operate(lists, DictionaryOperation::Add, shape, view, &key, coordinates.data(), nullptr, 0, nullptr);
        auto original = view;
        coordinates.fill(55);
        arena.operate(lists, DictionaryOperation::Set, shape, view, &key, coordinates.data(), nullptr, 0, nullptr);
        coordinates.fill(0);

        std::array<std::uint64_t, 4> output{};
        arena.operate(lists, DictionaryOperation::TryGet, shape, original, &key, nullptr, nullptr, 0, output.data());
        require(output[0] == 1 && output[1] == 13 && output[2] == 21,
            "replacement mutated a saved record");
        require(output[3] == (width == 3 ? 34 : 0), "lookup copied the wrong number of words");
        arena.copyEntry(view, shape, 0, output.data());
        require(output[0] == 17 && output[1] == 55 && output[2] == 55,
            "iteration did not retain the replacement record");
        require(output[3] == (width == 3 ? 55 : 0), "iteration copied the wrong number of words");
        require(!arena.equal(original, view, shape), "record equality ignored replacement");
    }
}

void capacity()
{
    NativeLists lists;
    DictionaryView view{};
    for (std::int64_t key = 0; key < 4096; ++key)
        add(lists, view, key);
    const auto checkpoint = lists.dictionaries().checkpoint();
    require(checkpoint.versions == 4096 && checkpoint.bytes < 1024 * 1024,
        "consecutive inserts did not share prefix storage");
    try {
        add(lists, view, 4096);
        throw std::runtime_error("dictionary exceeded the collection limit");
    } catch (const pipelang::model::ExecutionFailure&) {
        const auto after = lists.dictionaries().checkpoint();
        require(after.bytes == checkpoint.bytes && after.versions == checkpoint.versions &&
                view.count == 4096 && contains(lists, view, 4095) && !contains(lists, view, 4096),
            "rejected insert changed a committed dictionary");
    }
}
}

int main()
{
    rollback();
    rejectedPublication();
    payloadWidths();
    capacity();
}
