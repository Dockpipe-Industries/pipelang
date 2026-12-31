// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "NativeSize.hpp"
#include "NativeDictionaries.hpp"

#include "NativeCollectionKey.hpp"
#include "NativeLists.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <variant>
#include <vector>

namespace pipelang::native_app_v19 {

struct NativeDictionaryValue {
    using InlineWords = std::array<std::uint64_t, 2>;
    using SharedWords = std::shared_ptr<const std::vector<std::uint64_t>>;
    using Payload = std::variant<InlineWords, SharedWords>;

    const NativeLists* lists;
    const OwnedShape* shape;
    Payload payload;
    model::ListOwnership ownership;
    std::size_t pairBytes;
    // Entries copied into a branch are already visible in its first version.
    std::uint64_t visibleFrom = 0;

    // Scalar and two-word values fit inside the immutable entry. Wider
    // payloads stay shared when a dictionary forks or a lookup copies a value.
    static Payload store(std::span<const std::uint64_t> source)
    {
        InlineWords local{};
        if (source.size() > local.size())
            return std::make_shared<const std::vector<std::uint64_t>>(source.begin(), source.end());
        std::copy(source.begin(), source.end(), local.begin());
        return local;
    }

    std::span<const std::uint64_t> words() const
    {
        if (const auto* local = std::get_if<InlineWords>(&payload)) {
            if (shape->words > local->size())
                throw model::ExecutionFailure("invalid native Dictionary value");
            return {local->data(), static_cast<std::size_t>(shape->words)};
        }
        const auto& shared = std::get<SharedWords>(payload);
        if (!shared)
            throw model::ExecutionFailure("invalid native Dictionary value");
        return *shared;
    }

    bool operator==(const NativeDictionaryValue& other) const
    {
        return shape == other.shape && lists->equal(*shape, reinterpret_cast<const std::byte*>(words().data()),
                                                    reinterpret_cast<const std::byte*>(other.words().data()));
    }
};

// Dictionary's admission logic measures the reference representation rather
// than the native payload storage.
template<class Key>
std::size_t ownedBytes(const model::KeyValuePair<Key, NativeDictionaryValue>& pair)
{
    const auto bytes = model::addOwnedBytes(pair.value.pairBytes, model::ownedBytes(pair.key));
    return model::addOwnedBytes(bytes, pair.value.ownership.bytes);
}

template<class Key>
std::size_t ownedElements(const model::KeyValuePair<Key, NativeDictionaryValue>& pair)
{
    return pair.value.ownership.elements;
}

void validate(const NativeDictionaryValue& value)
{
    if (value.words().size() != value.shape->words)
        throw model::ExecutionFailure("invalid native Dictionary value");
}

class NativeDictionaries::Versions {
    template<class Key>
    using Dictionary = model::Dictionary<Key, NativeDictionaryValue>;

    using Storage = std::variant<Dictionary<std::int64_t>, Dictionary<bool>, Dictionary<std::string>,
                                 Dictionary<UnsignedCollectionKey>>;

    // Every handle names an immutable insertion prefix. Only the newest
    // prefix of a backing table may extend it. Replacement, removal and
    // writes through older handles start independent tables.
    struct Version {
        const OwnedShape* shape;
        std::shared_ptr<Storage> storage;
        std::size_t count;
        model::ListOwnership ownership;
        bool appended;
    };

    const Version* find(DictionaryView view, const OwnedShape& shape) const
    {
        if (view.version == 0 && view.count == 0)
            return nullptr;
        if (view.version == 0 || view.version > versions_.size())
            throw model::ExecutionFailure("invalid native Dictionary handle");
        const auto& version = versions_[view.version - 1];
        if (version.shape != &shape || version.count != view.count)
            throw model::ExecutionFailure("native Dictionary handle does not match its shape or count");
        return &version;
    }

    // The last entry is already validated. Removing it needs no allocation
    // or index repair, even for a text key.
    static void undoAppend(Storage& storage) noexcept
    {
        std::visit([](auto& dictionary) {
            dictionary.visitEntry(dictionary.count() - 1, [&](const auto& key, const auto&) {
                dictionary.remove(key);
            });
        }, storage);
    }

    DictionaryView publish(Version version, std::size_t cost)
    {
        constexpr auto maximumArenaBytes = 32 * model::maximumListBytes;
        if (cost > maximumArenaBytes - bytes_)
            throw model::ExecutionFailure("native Dictionary version storage limit exceeded");
        versions_.push_back(std::move(version));
        bytes_ += cost;
        return {versions_.size(), versions_.back().count};
    }

public:
    void markByteRoots(NativeBytes& bytes) const
    {
        for (const auto& version : versions_) {
            std::visit([&](const auto& dictionary) {
                // The last prefix covers every value in this table.
                if (version.count != static_cast<std::size_t>(dictionary.count()))
                    return;
                for (std::int64_t index = 0; index < dictionary.count(); ++index) {
                    dictionary.visitEntry(index, [&](const auto&, const NativeDictionaryValue& value) {
                        bytes.mark(value.words());
                    });
                }
            }, *version.storage);
        }
    }

    Checkpoint checkpoint() const noexcept { return {versions_.size(), bytes_}; }

    void restore(Checkpoint checkpoint) noexcept
    {
        while (versions_.size() > checkpoint.versions) {
            const auto& last = versions_.back();
            if (last.appended)
                undoAppend(*last.storage);
            versions_.pop_back();
        }
        bytes_ = checkpoint.bytes;
    }

    template<class Visitor>
    static decltype(auto) visit(const Versions* arena,
        DictionaryView view,
        const OwnedShape& shape,
        const Visitor& operation)
    {
        if (!arena && (view.version != 0 || view.count != 0))
            throw model::ExecutionFailure("invalid native Dictionary handle");
        const auto* version = arena ? arena->find(view, shape) : nullptr;
        return visitCollectionKey(*shape.fields[0].shape, "Dictionary", [&]<class Key>() -> decltype(auto) {
            static const auto empty = Dictionary<Key>::Empty();
            const auto& dictionary = version ? std::get<Dictionary<Key>>(*version->storage) : empty;
            return operation.template operator()<Key>(dictionary);
        });
    }

    model::ListOwnership ownership(DictionaryView view, const OwnedShape& shape) const
    {
        return find(view, shape)->ownership;
    }

    template<class Key>
    static auto lookup(const Dictionary<Key>& dictionary, DictionaryView view, const Key& key)
    {
        auto found = dictionary.tryGet(key);
        if (found.has_value() && found.value().visibleFrom > view.version)
            return decltype(found)::None();
        return found;
    }

    template<class Key>
    static Dictionary<Key> copyPrefix(const Dictionary<Key>& dictionary, DictionaryView view)
    {
        if (view.count == static_cast<std::uint64_t>(dictionary.count()))
            return dictionary;
        Dictionary<Key> copy;
        for (std::int64_t index = 0; index < static_cast<std::int64_t>(view.count); ++index) {
            dictionary.visitEntry(index, [&](const auto& key, const auto& value) {
                copy.add(key, value);
            });
        }
        return copy;
    }

    template<class Key>
    DictionaryView append(DictionaryView view, Key key, NativeDictionaryValue value)
    {
        const auto& previous = versions_[view.version - 1];
        const auto storage = previous.storage;
        auto& dictionary = std::get<Dictionary<Key>>(*storage);
        const auto payload = value.words().size() * sizeof(std::uint64_t);
        value.visibleFrom = versions_.size() + 1;
        dictionary.add(std::move(key), std::move(value));
        try {
            const model::ListOwnership ownership{dictionary.ownedByteCost(), dictionary.ownedElementCost()};
            const auto added = ownership.bytes - previous.ownership.bytes;
            const auto cost = sizeof(Version) + added + payload + sizeof(std::shared_ptr<const typename Dictionary<Key>::Entry>);
            return publish({previous.shape, storage, previous.count + 1, ownership, true}, cost);
        } catch (...) {
            undoAppend(*storage);
            throw;
        }
    }

    template<class Key>
    DictionaryView save(const OwnedShape& shape, Dictionary<Key> dictionary, std::size_t newPayloadBytes)
    {
        const auto count = static_cast<std::size_t>(dictionary.count());
        if (count == 0)
            return {};
        const model::ListOwnership ownership{dictionary.ownedByteCost(), dictionary.ownedElementCost()};
        const auto cost = sizeof(Version) + sizeof(Storage) + ownership.bytes + newPayloadBytes +
            count * sizeof(std::shared_ptr<const typename Dictionary<Key>::Entry>);
        auto storage = std::make_shared<Storage>(std::move(dictionary));
        return publish({&shape, std::move(storage), count, ownership, false}, cost);
    }

    static bool equal(const Versions* arena,
        DictionaryView left,
        DictionaryView right,
        const OwnedShape& shape)
    {
        return visit(arena, left, shape, [&]<class Key>(const Dictionary<Key>& first) {
            if (!arena)
                return right.version == 0 && right.count == 0;
            const auto* second = arena->find(right, shape);
            if (left.count != right.count)
                return false;
            if (!second)
                return true;
            const auto& dictionary = std::get<Dictionary<Key>>(*second->storage);
            for (std::int64_t index = 0; index < static_cast<std::int64_t>(left.count); ++index) {
                bool matches = false;
                first.visitEntry(index, [&](const auto& key, const auto& value) {
                    const auto found = lookup(dictionary, right, key);
                    matches = found.has_value() && value == found.value();
                });
                if (!matches)
                    return false;
            }
            return true;
        });
    }

private:
    std::vector<Version> versions_;
    std::size_t bytes_ = 0;
};

NativeDictionaries::NativeDictionaries() = default;
NativeDictionaries::~NativeDictionaries() = default;

NativeDictionaries::Checkpoint NativeDictionaries::checkpoint() const noexcept
{
    return versions_ ? versions_->checkpoint() : Checkpoint{};
}

void NativeDictionaries::restore(Checkpoint checkpoint) noexcept
{
    if (versions_)
        versions_->restore(checkpoint);
}

void NativeDictionaries::markByteRoots(NativeBytes& bytes) const
{
    if (versions_)
        versions_->markByteRoots(bytes);
}

bool NativeDictionaries::equal(DictionaryView left, DictionaryView right, const OwnedShape& shape) const
{
    return Versions::equal(versions_.get(), left, right, shape);
}

model::ListOwnership NativeDictionaries::ownership(DictionaryView view, const OwnedShape& shape) const
{
    if (versions_ && view.version != 0)
        return versions_->ownership(view, shape);
    return Versions::visit(versions_.get(), view, shape, []<class Key>(const auto& dictionary) {
        return model::ListOwnership{dictionary.ownedByteCost(), dictionary.ownedElementCost()};
    });
}

static void copyPair(const void* key, std::size_t keyWords, const NativeDictionaryValue& value, void* target)
{
    auto* output = static_cast<std::uint64_t*>(target);
    std::memcpy(output, key, keyWords * sizeof(std::uint64_t));
    const auto words = value.words();
    std::copy(words.begin(), words.end(), output + keyWords);
}

NativeDictionaryValue NativeDictionaries::capture(NativeLists& lists, const OwnedShape& shape, const void* value)
{
    const auto& key = *shape.fields[0].shape;
    const auto& mapped = *shape.fields[1].shape;
    const auto* words = static_cast<const std::uint64_t*>(value);
    NativeLists::ObjectLayout pair{0, 1};
    pair.append(NativeLists::referenceLayout(key));
    pair.append(NativeLists::referenceLayout(mapped));
    return {&lists, &mapped, NativeDictionaryValue::store({words, nativeSize(mapped.words)}),
            lists.cost(mapped, reinterpret_cast<const std::byte*>(words)), pair.finish().size};
}

DictionaryView NativeDictionaries::import(NativeLists& lists, const OwnedShape& shape, std::size_t count,
    const std::function<void(std::size_t, std::span<std::uint64_t>)>& read)
{
    if (count == 0)
        return {};
    const auto& key = *shape.fields[0].shape;
    const auto valueWords = shape.fields[1].shape->words;
    return visitCollectionKey(key, "Dictionary", [&]<class Key>() {
        model::Dictionary<Key, NativeDictionaryValue> dictionary;
        std::vector<std::uint64_t> words(key.words + valueWords);
        for (std::size_t index = 0; index < count; ++index) {
            std::fill(words.begin(), words.end(), 0);
            read(index, words);
            dictionary.add(loadCollectionKey<Key>(key, words.data(), "Dictionary"),
                           capture(lists, shape, words.data() + key.words));
        }
        if (!versions_)
            versions_ = std::make_unique<Versions>();
        return versions_->save(shape, std::move(dictionary), count * valueWords * sizeof(std::uint64_t));
    });
}

void NativeDictionaries::copyEntry(DictionaryView view, const OwnedShape& shape, std::int64_t index,
                                   void* output) const
{
    Versions::visit(versions_.get(), view, shape, [&]<class Key>(const auto& dictionary) {
        if (index < 0 || static_cast<std::uint64_t>(index) >= view.count)
            throw model::ExecutionFailure("collection index outside admitted range");
        dictionary.visitEntry(index, [&](const Key& key, const NativeDictionaryValue& value) {
            visitCollectionKeyWords(key, [&](const void* words) {
                copyPair(words, shape.fields[0].shape->words, value, output);
            });
        });
    });
}

void NativeDictionaries::operate(NativeLists& lists, DictionaryOperation operation, const OwnedShape& shape,
                                 DictionaryView& view, const void* key, const void* value, const OwnedShape* projection,
                                 std::int64_t index, void* output)
{
    const auto& keyShape = *shape.fields[0].shape;
    const auto& valueShape = *shape.fields[1].shape;
    if (operation == DictionaryOperation::Iterate) {
        copyEntry(view, shape, index, output);
        return;
    }
    Versions::visit(versions_.get(), view, shape, [&]<class Key>(const auto& current) {
        if (projection) {
            ListView result{};
            std::vector<std::uint64_t> entry;
            if (operation == DictionaryOperation::Entries)
                entry.resize(projection->words);
            for (std::int64_t item = 0; item < static_cast<std::int64_t>(view.count); ++item) {
                current.visitEntry(item, [&](const Key& entryKey, const NativeDictionaryValue& mapped) {
                    if (operation == DictionaryOperation::Values) {
                        result = lists.append(result, *projection, mapped.words().data());
                        return;
                    }
                    visitCollectionKeyWords(entryKey, [&](const void* words) {
                        if (operation == DictionaryOperation::Keys) {
                            result = lists.append(result, *projection, words);
                        } else {
                            copyPair(words, keyShape.words, mapped, entry.data());
                            result = lists.append(result, *projection, entry.data());
                        }
                    });
                });
            }
            std::memcpy(output, &result, sizeof(result));
            return;
        }

        auto decoded = loadCollectionKey<Key>(keyShape, key, "Dictionary");
        auto* result = static_cast<std::uint64_t*>(output);
        switch (operation) {
        case DictionaryOperation::At: {
            const auto found = Versions::lookup(current, view, decoded);
            if (!found.has_value())
                throw model::ExecutionFailure("dictionary key was not found");
            const auto words = found.value().words();
            std::copy(words.begin(), words.end(), result);
            return;
        }
        case DictionaryOperation::TryGet: {
            const auto found = Versions::lookup(current, view, decoded);
            std::fill_n(result, valueShape.words + 1, 0);
            if (found.has_value()) {
                result[0] = 1;
                const auto& mapped = found.value();
                const auto words = mapped.words();
                std::copy(words.begin(), words.end(), result + 1);
            }
            return;
        }
        case DictionaryOperation::Contains:
            *result = Versions::lookup(current, view, decoded).has_value();
            return;
        case DictionaryOperation::Remove: {
            *result = Versions::lookup(current, view, decoded).has_value();
            if (*result == 0)
                return;
            auto updated = Versions::copyPrefix(current, view);
            updated.remove(decoded);
            view = versions_->save(shape, std::move(updated), 0);
            return;
        }
        case DictionaryOperation::Add:
        case DictionaryOperation::Set: {
            auto mapped = capture(lists, shape, value);
            if (view.version != 0 && view.count == static_cast<std::uint64_t>(current.count())
                && (operation == DictionaryOperation::Add || !current.containsKey(decoded))) {
                view = versions_->append(view, std::move(decoded), std::move(mapped));
                return;
            }
            auto updated = Versions::copyPrefix(current, view);
            if (operation == DictionaryOperation::Add)
                updated.add(std::move(decoded), std::move(mapped));
            else
                updated.set(std::move(decoded), std::move(mapped));
            if (!versions_)
                versions_ = std::make_unique<Versions>();
            view = versions_->save(shape, std::move(updated), valueShape.words * sizeof(std::uint64_t));
            return;
        }
        default:
            throw model::ExecutionFailure("invalid native Dictionary operation");
        }
    });
}

}
