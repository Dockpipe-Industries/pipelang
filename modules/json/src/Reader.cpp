// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "pipelang/json/Reader.hpp"
#include "ValueInput.hpp"
#include "ValueRenderer.hpp"
#include "UtfInput.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#if defined(__APPLE__) && __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ < 260000
#include <cerrno>
#include <xlocale.h>
#endif
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <memory_resource>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace pipelang::json {
namespace {
constexpr std::int64_t maximumInputBytes = 4 * 1024 * 1024;
constexpr std::int64_t defaultNodeCeiling = 2097152;
constexpr std::int64_t maximumNodes = 16 * 1024 * 1024;
constexpr std::int64_t maximumLargeInputBytes = 256 * 1024 * 1024;
constexpr std::int64_t maximumDepth = 64;
constexpr std::int64_t maximumRetainedBytes = 512 * 1024 * 1024;
std::atomic<std::int64_t> nextDocument{1};
std::atomic<std::int64_t> nextStringIndex{1};
std::atomic<std::size_t> aggregateRetainedBytes{0};

[[noreturn]] void refuse(const char* code) {
    throw ReadFailure(code);
}

void checkLimit(std::int64_t value, std::int64_t maximum) {
    if (value <= 0 || value > maximum)
        refuse("json.limits");
}

// This ledger is shared by all Reader instances in the linked SDK runtime.
// Credit is returned only after the corresponding storage has been released.
class Reservation {
public:
    explicit Reservation(std::size_t bytes) : bytes_(bytes) {
        auto retained = aggregateRetainedBytes.load();
        do {
            if (bytes > Reader::maximumAggregateRetainedBytes - retained)
                refuse("json.retained_limit");
        } while (!aggregateRetainedBytes.compare_exchange_weak(retained, retained + bytes));
    }

    ~Reservation() { release(bytes_); }
    Reservation(const Reservation&) = delete;
    Reservation& operator=(const Reservation&) = delete;

    void release(std::size_t bytes) noexcept {
        aggregateRetainedBytes.fetch_sub(bytes);
        bytes_ -= bytes;
    }

private:
    std::size_t bytes_;
};

// Each index owns a separately reclaimable, fixed arena. Entries borrow the
// immutable decoded document text; there is no second text allocation or copy.
class StringIndex {
    struct Entry {
        std::string_view text;
        Entry* left = nullptr;
        Entry* right = nullptr;
        int height = 1;
    };

public:
    const std::int64_t generation;

    StringIndex(std::int64_t id, StringIndexLimits limits)
        : generation(id), capacity_(static_cast<std::size_t>(limits.entries)),
          reservation_(static_cast<std::size_t>(limits.retainedBytes)),
          storage_(std::make_unique<std::byte[]>(static_cast<std::size_t>(limits.retainedBytes))),
          memory_(storage_.get(), static_cast<std::size_t>(limits.retainedBytes),
                  std::pmr::null_memory_resource()) {}

    bool contains(std::string_view text, const std::function<bool()>& cancelled) const {
        checkpoint(cancelled);
        const Entry* position = root_;
        std::size_t depth = 0;
        while (position) {
            if (depth == maximumPath)
                refuse("json.string_index_state");

            ++depth;
            const int order = compare(text, position->text, cancelled);
            if (order == 0)
                return true;

            position = order < 0 ? position->left : position->right;
        }

        checkpoint(cancelled);
        return false;
    }

    bool add(std::string_view text, const std::function<bool()>& cancelled) {
        checkpoint(cancelled);

        std::array<Entry**, maximumPath> path{};
        std::size_t depth = 0;
        Entry** position = &root_;
        while (*position) {
            const int order = compare(text, (*position)->text, cancelled);
            if (order == 0)
                return false;

            if (depth == path.size())
                refuse("json.string_index_state");

            path[depth++] = position;
            position = order < 0 ? &(*position)->left : &(*position)->right;
        }

        // Equality is checked before capacity so duplicates remain observable
        // even in a full index. Neither cancellation nor allocation failure has
        // changed a link, height, count or prior entry at this point.
        checkpoint(cancelled);
        if (size_ == capacity_)
            refuse("json.string_index_entry_limit");

        void* allocation = memory_.allocate(sizeof(Entry), alignof(Entry));
        auto* entry = std::construct_at(static_cast<Entry*>(allocation), Entry{text});
        *position = entry;
        ++size_;

        // Insertion commits above. Rebalancing cannot fail, allocate, invoke a
        // caller callback or report cancellation after the committed effect.
        while (depth != 0) {
            Entry** ancestor = path[--depth];
            *ancestor = balance(*ancestor);
        }

        return true;
    }

private:
    // An AVL's minimum node count grows at least twofold every two levels.
    static constexpr auto maximumPath = 2 * std::bit_width(static_cast<std::uint64_t>(maximumNodes)) + 1;

    std::size_t capacity_;
    Reservation reservation_;
    std::unique_ptr<std::byte[]> storage_;
    std::pmr::monotonic_buffer_resource memory_;
    Entry* root_ = nullptr;
    std::size_t size_ = 0;

    static void checkpoint(const std::function<bool()>& cancelled) {
        if (cancelled && cancelled())
            refuse("json.cancelled");
    }

    static int compare(std::string_view left, std::string_view right,
                       const std::function<bool()>& cancelled) {
        constexpr std::size_t chunkBytes = 4096;
        const auto common = std::min(left.size(), right.size());
        for (std::size_t offset = 0; offset < common; offset += chunkBytes) {
            checkpoint(cancelled);
            const auto count = std::min(chunkBytes, common - offset);
            const int order = std::memcmp(left.data() + offset, right.data() + offset, count);
            if (order != 0)
                return order;
        }

        checkpoint(cancelled);
        if (left.size() < right.size())
            return -1;

        if (left.size() > right.size())
            return 1;

        return 0;
    }

    static int height(const Entry* entry) noexcept {
        return entry ? entry->height : 0;
    }

    static void update(Entry* entry) noexcept {
        entry->height = 1 + std::max(height(entry->left), height(entry->right));
    }

    static Entry* rotateLeft(Entry* entry) noexcept {
        Entry* replacement = entry->right;
        entry->right = replacement->left;
        replacement->left = entry;
        update(entry);
        update(replacement);
        return replacement;
    }

    static Entry* rotateRight(Entry* entry) noexcept {
        Entry* replacement = entry->left;
        entry->left = replacement->right;
        replacement->right = entry;
        update(entry);
        update(replacement);
        return replacement;
    }

    static Entry* balance(Entry* entry) noexcept {
        update(entry);
        const int difference = height(entry->left) - height(entry->right);
        if (difference > 1) {
            if (height(entry->left->left) < height(entry->left->right))
                entry->left = rotateLeft(entry->left);

            return rotateRight(entry);
        }

        if (difference < -1) {
            if (height(entry->right->right) < height(entry->right->left))
                entry->right = rotateRight(entry->right);

            return rotateLeft(entry);
        }

        return entry;
    }
};

// All offsets refer to the document's fixed arena. Scalars store their
// decoded text once. Containers store immediate children in input order
// and objects also carry a sorted index for lookup and rendering.
struct Node {
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
    std::uint32_t nameOffset = 0;
    std::uint8_t kindCode;
    bool boolean = false;
    bool named = false;
    std::uint8_t containerDepth = 0;

    explicit Node(Kind inputKind) : kindCode(static_cast<std::uint8_t>(inputKind)) {}

    Kind kind() const {
        return static_cast<Kind>(kindCode);
    }
};

struct NodeView {
    Kind kind;
    bool boolean;
    bool named;
    std::uint8_t containerDepth;
    std::string_view name;
    std::string_view text;
    std::span<const std::uint32_t> children;
    std::span<const std::uint32_t> members;
};

struct Tree {
    std::unique_ptr<std::byte[]> storage;
    std::pmr::monotonic_buffer_resource memory;

    // A library deque can request an entire 4 KiB block plus its index for
    // the first node. Keep the index and fixed-size pages in the same arena.
    // Growing the index must never invalidate a node referenced by the parser.
    static constexpr std::size_t nodesPerPage = 32;
    static_assert(std::is_trivially_destructible_v<Node>);
    std::pmr::vector<Node*> pages;
    std::size_t nodeCount = 0;

    explicit Tree(std::size_t retainedBytes)
        : storage(std::make_unique_for_overwrite<std::byte[]>(retainedBytes)),
          memory(storage.get(), retainedBytes, std::pmr::null_memory_resource()), pages(&memory) {}

    Node& appendNode(Kind kind) {
        const auto slot = nodeCount % nodesPerPage;
        if (slot == 0) {
            std::pmr::polymorphic_allocator<Node> allocator(&memory);
            pages.push_back(allocator.allocate(nodesPerPage));
        }
        auto* node = std::construct_at(pages.back() + slot, kind);
        ++nodeCount;
        return *node;
    }

    Node& nodeAt(std::size_t index) {
        return pages[index / nodesPerPage][index % nodesPerPage];
    }

    const Node& nodeAt(std::size_t index) const {
        return pages[index / nodesPerPage][index % nodesPerPage];
    }

    std::uint32_t store(std::string_view text, bool prefixLength) {
        const auto prefix = prefixLength ? sizeof(std::uint32_t) : 0;
        if (text.empty() && !prefixLength)
            return 0;

        auto* bytes = static_cast<std::byte*>(memory.allocate(prefix + text.size(), 1));
        if (prefixLength) {
            const auto length = static_cast<std::uint32_t>(text.size());
            std::memcpy(bytes, &length, sizeof(length));
        }
        if (!text.empty())
            std::memcpy(bytes + prefix, text.data(), text.size());
        return static_cast<std::uint32_t>(bytes - storage.get());
    }

    std::string_view name(std::size_t index) const {
        const auto& node = nodeAt(index);
        if (!node.named)
            return {};

        const auto* bytes = storage.get() + node.nameOffset;
        std::uint32_t length;
        std::memcpy(&length, bytes, sizeof(length));
        return {reinterpret_cast<const char*>(bytes + sizeof(length)), length};
    }

    NodeView operator[](std::size_t index) const {
        const auto& node = nodeAt(index);
        NodeView view{node.kind(), node.boolean, node.named, node.containerDepth, name(index), {}, {}, {}};
        if (node.containerDepth != 0) {
            const auto* table = reinterpret_cast<const std::uint32_t*>(storage.get() + node.offset);
            view.children = {table + 1, node.length};
            if (node.kind() == Kind::Object)
                view.members = {table + 1 + node.length, node.length};
        } else if (node.length != 0) {
            view.text = {reinterpret_cast<const char*>(storage.get() + node.offset), node.length};
        }
        return view;
    }

    // Nodes arrive in preorder. A completed container's first word
    // skips its whole subtree when indexing the enclosing container.
    void finish(std::size_t index, const std::function<bool()>& cancelled) {
        auto& node = nodeAt(index);
        const auto count = node.length;
        const auto words = 1 + count * (node.kind() == Kind::Object ? 2 : 1);
        auto* table = std::pmr::polymorphic_allocator<std::uint32_t>(&memory).allocate(words);
        node.offset = static_cast<std::uint32_t>(reinterpret_cast<std::byte*>(table) - storage.get());
        table[0] = static_cast<std::uint32_t>(nodeCount);
        auto next = static_cast<std::uint32_t>(index + 1);
        for (std::uint32_t child = 0; child < count; ++child) {
            if (child != 0 && child % 4096 == 0 && cancelled && cancelled())
                refuse("json.cancelled");
            table[child + 1] = next;
            const auto& value = nodeAt(next);
            if (value.containerDepth == 0)
                ++next;
            else
                next = *reinterpret_cast<const std::uint32_t*>(storage.get() + value.offset);
        }

        if (node.kind() != Kind::Object)
            return;

        auto* sorted = table + 1 + count;
        std::copy_n(table + 1, count, sorted);
        std::size_t comparisons = 0;
        std::sort(sorted, sorted + count, [&](auto left, auto right) {
            if (++comparisons % 4096 == 0 && cancelled && cancelled())
                refuse("json.cancelled");
            return name(left) < name(right);
        });
        for (std::uint32_t member = 1; member < count; ++member) {
            if (member % 4096 == 0 && cancelled && cancelled())
                refuse("json.cancelled");
            if (name(sorted[member - 1]) == name(sorted[member]))
                refuse("json.duplicate_key");
        }
    }
};

struct Document {
    std::int64_t generation;
    ReadLimits limits;
    Reservation reservation;
    std::vector<std::uint8_t> input;
    std::unique_ptr<Tree> tree;
    // Destruction order releases the index before the borrowed tree text.
    std::unique_ptr<StringIndex> stringIndex;
    std::int64_t closedStringIndex = 0;
    bool complete = false;
    bool failed = false;
    std::size_t decoded = 0;

    Document(std::int64_t id, ReadLimits bounds)
        : generation(id), limits(bounds),
          reservation(static_cast<std::size_t>(bounds.retainedBytes + bounds.inputBytes)),
          tree(std::make_unique<Tree>(static_cast<std::size_t>(bounds.retainedBytes))) {
        input.reserve(static_cast<std::size_t>(limits.inputBytes));
        if (input.capacity() > static_cast<std::size_t>(limits.inputBytes))
            refuse("json.memory_limit");
    }

    void poison() noexcept {
        failed = true;
        if (tree) {
            tree.reset();
            reservation.release(static_cast<std::size_t>(limits.retainedBytes));
        }
    }

    void charge(std::size_t bytes) {
        if (bytes > static_cast<std::size_t>(limits.decodedBytes) - decoded)
            refuse("json.decoded_limit");
        decoded += bytes;
    }
};

// The SAX lexer retains intervening whitespace in its diagnostic token.
// Present one separator per run so padding cannot grow that buffer with the
// input. Captured wire bytes, quoted content and token boundaries stay intact.
class JsonInputIterator {
public:
    using value_type = std::uint8_t;
    using reference = const value_type&;
    using pointer = const value_type*;
    using difference_type = std::ptrdiff_t;
    using iterator_category = std::input_iterator_tag;

    explicit JsonInputIterator(std::span<const value_type> bytes = {}) : remaining_(bytes) {}

    reference operator*() const { return remaining_.front(); }

    JsonInputIterator& operator++() {
        const auto byte = remaining_.front();
        remaining_ = remaining_.subspan(1);
        if (escaped_) {
            escaped_ = false;
        } else if (quoted_ && byte == '\\') {
            escaped_ = true;
        } else if (byte == '"') {
            quoted_ = !quoted_;
        } else if (!quoted_ && whitespace(byte)) {
            while (!remaining_.empty() && whitespace(remaining_.front()))
                remaining_ = remaining_.subspan(1);
        }
        return *this;
    }

    JsonInputIterator operator++(int) {
        const auto previous = *this;
        ++*this;
        return previous;
    }

    bool operator==(const JsonInputIterator& other) const {
        if (remaining_.empty() && other.remaining_.empty())
            return true;
        return remaining_.data() == other.remaining_.data() && remaining_.size() == other.remaining_.size();
    }

private:
    static bool whitespace(value_type byte) {
        return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
    }

    std::span<const value_type> remaining_;
    bool quoted_ = false;
    bool escaped_ = false;
};

class Builder final : public nlohmann::json_sax<nlohmann::json> {
public:
    Builder(Document& document, const std::function<bool()>& cancelled)
        : document_(document), cancelled_(cancelled) {}

    bool null() override {
        add(Kind::Null);
        return true;
    }
    bool boolean(bool value) override {
        add(Kind::Boolean).boolean = value;
        return true;
    }
    bool number_integer(number_integer_t value) override {
        // The lexer classifies signed tokens (including -0) before conversion.
        if (document_.limits.unsignedDecimalIntegers)
            refuse("json.integer_syntax");
        number(std::to_string(value));
        return true;
    }
    bool number_unsigned(number_unsigned_t value) override {
        number(std::to_string(value));
        return true;
    }
    bool number_float(number_float_t value, const string_t& text) override {
        if (document_.limits.unsignedDecimalIntegers)
            refuse("json.integer_syntax");
        if (!std::isfinite(value))
            refuse("json.number_range");
        number(text);
        return true;
    }
    bool string(string_t& value) override {
        document_.charge(value.size());
        scalar(Kind::String, value);
        return true;
    }
    bool binary(binary_t&) override {
        refuse("json.syntax");
    }
    bool start_object(std::size_t) override {
        return start(Kind::Object);
    }
    bool start_array(std::size_t) override {
        return start(Kind::Array);
    }
    bool end_object() override {
        return end();
    }
    bool end_array() override {
        return end();
    }
    bool key(string_t& value) override {
        checkpoint();
        if (value.size() > static_cast<std::size_t>(document_.limits.nameBytes))
            refuse("json.name_limit");
        document_.charge(value.size());
        pendingName_ = document_.tree->store(value, true);
        return true;
    }
    bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override {
        refuse("json.syntax");
    }

private:
    Document& document_;
    const std::function<bool()>& cancelled_;
    std::array<std::size_t, maximumDepth> stack_{};
    std::size_t depth_ = 0;
    std::uint32_t pendingName_ = 0;

    void checkpoint() const {
        if (cancelled_ && cancelled_())
            refuse("json.cancelled");
    }

    Node& add(Kind kind) {
        checkpoint();
        if (document_.tree->nodeCount >= static_cast<std::size_t>(document_.limits.nodes))
            refuse("json.node_limit");
        auto& node = document_.tree->appendNode(kind);
        if (depth_ > 0) {
            auto& parent = document_.tree->nodeAt(stack_[depth_ - 1]);
            ++parent.length;
            if (parent.kind() == Kind::Object) {
                node.named = true;
                node.nameOffset = pendingName_;
            }
        }
        return node;
    }

    void number(const std::string& text) {
        document_.charge(text.size());
        scalar(Kind::Number, text);
    }

    void scalar(Kind kind, std::string_view text) {
        auto& node = add(kind);
        node.offset = document_.tree->store(text, false);
        node.length = static_cast<std::uint32_t>(text.size());
    }

    bool start(Kind kind) {
        if (depth_ >= static_cast<std::size_t>(document_.limits.depth))
            refuse("json.depth_limit");
        add(kind).containerDepth = 1;
        stack_[depth_++] = document_.tree->nodeCount - 1;
        return true;
    }

    bool end() {
        checkpoint();
        --depth_;
        document_.tree->finish(stack_[depth_], cancelled_);
        if (depth_ != 0) {
            const auto& child = document_.tree->nodeAt(stack_[depth_]);
            auto& parent = document_.tree->nodeAt(stack_[depth_ - 1]);
            const auto childDepth = static_cast<std::uint8_t>(child.containerDepth + 1);
            parent.containerDepth = std::max(parent.containerDepth, childDepth);
        }
        return true;
    }
};

std::span<const std::uint8_t> byteView(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

std::span<const std::uint8_t> slice(std::span<const std::uint8_t> bytes, std::int64_t start, std::int64_t count) {
    if (start < 0 || count < 0 || static_cast<std::uint64_t>(start) > bytes.size() ||
        static_cast<std::uint64_t>(count) > bytes.size() - static_cast<std::size_t>(start) ||
        count > static_cast<std::int64_t>(Reader::maximumFragmentBytes))
        refuse("json.slice");
    return bytes.subspan(static_cast<std::size_t>(start), static_cast<std::size_t>(count));
}

std::vector<std::uint8_t> copySlice(std::span<const std::uint8_t> fragment) {
    if (fragment.empty())
        return {};
    return {fragment.begin(), fragment.end()};
}
} // namespace

struct Reader::State {
    std::size_t capacity;
    std::array<std::unique_ptr<Document>, maximumDocuments> documents;
    std::int64_t renderingDocument = 0;

    explicit State(std::size_t documents) : capacity(documents) {}
    // One tombstone per slot makes immediately repeated close idempotent without
    // retaining an unbounded history of closed document identities.
    std::array<std::int64_t, maximumDocuments> closed{};

    Document& get(std::int64_t id) const {
        for (const auto& document : documents) {
            if (document && document->generation == id)
                return *document;
        }
        refuse("json.document");
    }

    NodeView node(NodeHandle handle) const {
        const auto& document = get(handle.document);
        if (!document.complete || document.failed)
            refuse("json.not_complete");
        if (handle.node < document.generation * maximumNodes ||
            static_cast<std::uint64_t>(handle.node - document.generation * maximumNodes) >= document.tree->nodeCount)
            refuse("json.node");
        return (*document.tree)[static_cast<std::size_t>(handle.node - document.generation * maximumNodes)];
    }

    std::string_view scalarText(NodeHandle handle) const {
        const auto& value = node(handle);
        if (value.kind != Kind::String && value.kind != Kind::Number)
            refuse("json.kind");
        return value.text;
    }

    std::string_view memberName(NodeHandle handle) const {
        const auto& value = node(handle);
        if (!value.named)
            refuse("json.no_name");
        return value.name;
    }
};

Reader::Reader(ReaderOptions options) {
    if (options.documents == 0 || options.documents > maximumDocuments)
        refuse("json.limits");
    state_ = std::make_unique<State>(options.documents);
}
Reader::~Reader() = default;

std::int64_t Reader::begin(ReadLimits limits) {
    const auto byteCeiling = limits.largeDocument ? maximumLargeInputBytes : maximumInputBytes;
    checkLimit(limits.inputBytes, byteCeiling);
    checkLimit(limits.nodes, limits.largeDocument ? maximumNodes : defaultNodeCeiling);
    checkLimit(limits.depth, maximumDepth);
    checkLimit(limits.decodedBytes, byteCeiling);
    checkLimit(limits.nameBytes, maximumFragmentBytes);
    checkLimit(limits.retainedBytes, maximumRetainedBytes);
    for (std::size_t index = 0; index < state_->capacity; ++index) {
        if (state_->documents[index])
            continue;
        // Saturate before signed wrap; IDs are never reused in this process.
        auto generation = nextDocument.load();
        do {
            if (generation >= std::numeric_limits<std::int64_t>::max() / maximumNodes)
                refuse("json.generation_limit");
        } while (!nextDocument.compare_exchange_weak(generation, generation + 1));
        try {
            state_->documents[index] = std::make_unique<Document>(generation, limits);
        } catch (const std::bad_alloc&) {
            refuse("json.memory_limit");
        }
        state_->closed[index] = 0;
        return generation;
    }
    refuse("json.document_limit");
}

void Reader::append(std::int64_t id, std::span<const std::uint8_t> bytes) {
    auto& document = state_->get(id);
    if (document.complete || document.failed)
        refuse("json.read_state");
    if (bytes.size() > maximumFragmentBytes ||
        bytes.size() > static_cast<std::size_t>(document.limits.inputBytes) - document.input.size()) {
        document.poison();
        refuse("json.input_limit");
    }
    document.input.insert(document.input.end(), bytes.begin(), bytes.end());
}

NodeHandle Reader::complete(std::int64_t id, const std::function<bool()>& cancelled) {
    auto& document = state_->get(id);
    if (document.complete || document.failed)
        refuse("json.read_state");
    try {
        if (cancelled && cancelled())
            refuse("json.cancelled");
        Builder builder(document, cancelled);
        const auto parse = [&](std::span<const std::uint8_t> bytes) {
            // Disallow a second BOM after stripping one wire prefix.
            if (detail::hasUtf8Bom(bytes))
                refuse("json.encoding");

            // The lexer treats raw NUL as end of input. Refuse it before
            // parsing so no following bytes can hide behind a false marker.
            if (std::find(bytes.begin(), bytes.end(), 0) != bytes.end() ||
                !nlohmann::json::sax_parse(JsonInputIterator(bytes), JsonInputIterator(), &builder))
                refuse("json.syntax");
        };

        auto input = std::span<const std::uint8_t>(document.input);
        const auto encoding = document.limits.detectUnicodeEncoding
            ? detail::detectInputEncoding(input) : detail::InputEncoding{};
        input = input.subspan(encoding.prefixBytes);
        if (encoding.unitBytes == 1) {
            parse(input);
        } else {
            // UTF-16 produces at most 3 UTF-8 bytes per code unit; UTF-32
            // produces at most 4. Charge the transient decode arena to the
            // existing aggregate reader ledger and release it after parsing.
            const auto capacity = encoding.unitBytes == 2 ? (input.size() / 2) * 3 : input.size();
            Reservation decoded(capacity);
            auto storage = std::make_unique<std::uint8_t[]>(capacity);
            const auto bytes = std::span(storage.get(), capacity);
            const auto size = detail::decodeWideInput(input, encoding, bytes, cancelled);
            parse(bytes.first(size));
        }
        if (cancelled && cancelled())
            refuse("json.cancelled");
        document.complete = true;
        return {id, id * maximumNodes};
    } catch (const std::bad_alloc&) {
        document.poison();
        refuse("json.memory_limit");
    } catch (...) {
        document.poison();
        throw;
    }
}

void Reader::close(std::int64_t id) {
    if (state_->renderingDocument != 0 && id == state_->renderingDocument)
        refuse("json.render.in_use");

    for (std::size_t index = 0; index < maximumDocuments; ++index) {
        if (state_->documents[index] && state_->documents[index]->generation == id) {
            state_->documents[index].reset();
            state_->closed[index] = id;
            return;
        }
        if (id > 0 && state_->closed[index] == id)
            return;
    }
    refuse("json.document");
}

std::size_t Reader::aggregateRetainedBytes() noexcept {
    return pipelang::json::aggregateRetainedBytes.load();
}

std::size_t Reader::liveDocuments() const noexcept {
    std::size_t result = 0;
    for (const auto& document : state_->documents) {
        if (document)
            ++result;
    }
    return result;
}

StringIndexHandle Reader::beginStringIndex(std::int64_t id, StringIndexLimits limits) {
    auto& document = state_->get(id);
    if (!document.complete || document.failed)
        refuse("json.not_complete");

    if (document.stringIndex)
        refuse("json.string_index_limit");

    checkLimit(limits.entries, document.limits.nodes);
    checkLimit(limits.retainedBytes, static_cast<std::int64_t>(maximumAggregateRetainedBytes));
    auto generation = nextStringIndex.load();
    do {
        if (generation == std::numeric_limits<std::int64_t>::max())
            refuse("json.generation_limit");
    } while (!nextStringIndex.compare_exchange_weak(generation, generation + 1));

    try {
        document.stringIndex = std::make_unique<StringIndex>(generation, limits);
    } catch (const std::bad_alloc&) {
        refuse("json.memory_limit");
    }

    document.closedStringIndex = 0;
    return {id, generation};
}

bool Reader::addString(StringIndexHandle handle, NodeHandle node,
                       const std::function<bool()>& cancelled) {
    auto& document = state_->get(handle.document);
    if (!document.stringIndex || document.stringIndex->generation != handle.generation)
        refuse("json.string_index");

    if (node.document != handle.document)
        refuse("json.node");

    const auto& value = state_->node(node);
    if (value.kind != Kind::String)
        refuse("json.kind");

    try {
        return document.stringIndex->add(value.text, cancelled);
    } catch (const std::bad_alloc&) {
        refuse("json.memory_limit");
    }
}

bool Reader::containsString(StringIndexHandle handle, NodeHandle node,
                            const std::function<bool()>& cancelled) const {
    const auto& document = state_->get(handle.document);
    if (!document.stringIndex || document.stringIndex->generation != handle.generation)
        refuse("json.string_index");

    const auto& value = state_->node(node);
    if (value.kind != Kind::String)
        refuse("json.kind");

    return document.stringIndex->contains(value.text, cancelled);
}

void Reader::closeStringIndex(StringIndexHandle handle) {
    auto& document = state_->get(handle.document);
    if (document.stringIndex && document.stringIndex->generation == handle.generation) {
        document.stringIndex.reset();
        document.closedStringIndex = handle.generation;
        return;
    }

    if (handle.generation > 0 && document.closedStringIndex == handle.generation)
        return;

    refuse("json.string_index");
}

std::size_t Reader::containerDepth(NodeHandle source) const {
    return state_->node(source).containerDepth;
}

std::size_t Reader::render(NodeHandle source, RenderOptions options, const JsonByteSink& sink,
                           const std::function<bool()>& cancelled) const {
    if (!sink || options.maximumBytes == 0 || options.maximumBytes > maximumRenderBytes ||
        options.initialDepth > maximumRenderInitialDepth ||
        (options.layout != RenderLayout::Compact && options.layout != RenderLayout::Spaced &&
         options.layout != RenderLayout::Indented))
        refuse("json.render.options");
    if (state_->renderingDocument != 0)
        refuse("json.render.in_use");

    const auto& node = state_->node(source);
    const auto& nodes = *state_->get(source.document).tree;
    state_->renderingDocument = source.document;
    struct RenderGuard {
        std::int64_t& document;
        ~RenderGuard() { document = 0; }
    } guard{state_->renderingDocument};

    detail::ValueRenderer renderer(options, sink, cancelled);
    renderer.write(nodes, node, options.initialDepth);
    return renderer.finish();
}

std::vector<std::uint8_t> Reader::renderOwned(NodeHandle source, RenderOptions options,
    const std::function<bool()>& cancelled) const {
    if (options.maximumBytes > maximumFragmentBytes)
        refuse("json.render.options");
    std::vector<std::uint8_t> rendered;
    render(source, options, [&](std::span<const std::uint8_t> part) {
        rendered.insert(rendered.end(), part.begin(), part.end());
    }, cancelled);
    return rendered;
}

Kind Reader::kind(NodeHandle node) const {
    return state_->node(node).kind;
}

std::int64_t Reader::count(NodeHandle node) const {
    const auto& value = state_->node(node);
    if (value.kind != Kind::Object && value.kind != Kind::Array)
        refuse("json.kind");
    return static_cast<std::int64_t>(value.children.size());
}

NodeHandle Reader::at(NodeHandle node, std::int64_t index) const {
    const auto& value = state_->node(node);
    if (value.kind != Kind::Object && value.kind != Kind::Array)
        refuse("json.kind");
    if (index < 0 || static_cast<std::uint64_t>(index) >= value.children.size())
        refuse("json.index");
    return {node.document, node.document * maximumNodes + value.children[static_cast<std::size_t>(index)]};
}

std::optional<NodeHandle> Reader::find(NodeHandle node, const std::string& name) const {
    const auto& value = state_->node(node);
    if (value.kind != Kind::Object)
        refuse("json.kind");
    const auto& tree = *state_->get(node.document).tree;
    const auto member = std::lower_bound(value.members.begin(), value.members.end(), name,
        [&](auto index, std::string_view target) { return tree.name(index) < target; });
    if (member == value.members.end() || tree.name(*member) != name)
        return std::nullopt;
    return NodeHandle{node.document, node.document * maximumNodes + *member};
}

bool Reader::boolean(NodeHandle node) const {
    const auto& value = state_->node(node);
    if (value.kind != Kind::Boolean)
        refuse("json.kind");
    return value.boolean;
}

std::int64_t Reader::integer(NodeHandle node) const {
    const auto& value = state_->node(node);
    if (value.kind != Kind::Number)
        refuse("json.kind");
    std::int64_t result = 0;
    const auto parsed = std::from_chars(value.text.data(), value.text.data() + value.text.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.text.data() + value.text.size())
        refuse("json.integer_range");
    return result;
}

double Reader::finiteFloat(NodeHandle node) const {
    const auto& value = state_->node(node);
    if (value.kind != Kind::Number)
        refuse("json.kind");
#if defined(__APPLE__) && __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ < 260000
    // Apple libc++ only provides floating-point from_chars from macOS 26.
    // The reader has already checked JSON syntax. Keep conversion independent
    // of the process locale and reject overflow and underflow to zero.
    const std::string text(value.text);
    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", nullptr);
    if (!locale)
        refuse("json.number_range");
    char* end = nullptr;
    errno = 0;
    const double result = strtod_l(text.c_str(), &end, locale);
    const int error = errno;
    freelocale(locale);
    if (end != text.data() + text.size() || !std::isfinite(result) || (error == ERANGE && result == 0))
        refuse("json.number_range");
#else
    double result = 0;
    const auto parsed = std::from_chars(value.text.data(), value.text.data() + value.text.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.text.data() + value.text.size() || !std::isfinite(result))
        refuse("json.number_range");
#endif
    return result;
}

std::int64_t Reader::scalarLength(NodeHandle node) const {
    return static_cast<std::int64_t>(state_->scalarText(node).size());
}

std::vector<std::uint8_t> Reader::scalarSlice(NodeHandle node, std::int64_t start, std::int64_t count) const {
    return copySlice(scalarSliceView(node, start, count));
}

std::span<const std::uint8_t> Reader::scalarSliceView(NodeHandle node, std::int64_t start, std::int64_t count) const {
    return slice(byteView(state_->scalarText(node)), start, count);
}

std::int64_t Reader::nameLength(NodeHandle node) const {
    return static_cast<std::int64_t>(state_->memberName(node).size());
}

std::vector<std::uint8_t> Reader::nameSlice(NodeHandle node, std::int64_t start, std::int64_t count) const {
    return copySlice(nameSliceView(node, start, count));
}

std::span<const std::uint8_t> Reader::nameSliceView(NodeHandle node, std::int64_t start, std::int64_t count) const {
    return slice(byteView(state_->memberName(node)), start, count);
}

std::int64_t Reader::inputLength(std::int64_t id) const {
    return static_cast<std::int64_t>(state_->get(id).input.size());
}

std::vector<std::uint8_t> Reader::inputSlice(std::int64_t id, std::int64_t start, std::int64_t count) const {
    return copySlice(inputSliceView(id, start, count));
}

std::span<const std::uint8_t> Reader::inputSliceView(std::int64_t id, std::int64_t start, std::int64_t count) const {
    return slice(state_->get(id).input, start, count);
}

std::vector<std::uint8_t> Reader::valueInput(NodeHandle handle, const std::function<bool()>& cancelled) const {
    state_->node(handle);
    const auto& document = state_->get(handle.document);
    if (document.input.size() > maximumFragmentBytes)
        refuse("json.slice");

    auto input = std::span<const std::uint8_t>(document.input);
    if (document.limits.detectUnicodeEncoding) {
        const auto encoding = detail::detectInputEncoding(input);
        if (encoding.unitBytes != 1)
            refuse("json.encoding");
        input = input.subspan(encoding.prefixBytes);
    }

    const auto ordinal = static_cast<std::size_t>(handle.node - handle.document * maximumNodes);
    detail::ValueInput locator(input, cancelled);
    return copySlice(locator.locate(ordinal));
}

std::size_t Reader::retainedCapacity(std::int64_t id) const {
    const auto& document = state_->get(id);
    return (document.tree ? static_cast<std::size_t>(document.limits.retainedBytes) : 0) +
           document.input.capacity();
}
} // namespace pipelang::json
