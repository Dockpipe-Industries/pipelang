// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "document_null_policy.hpp"
#include <algorithm>
#include <climits>
#include <deque>
#include <stdexcept>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace pipelang::native {

/// Request-local JSON values for synchronous native entries. Index zero is the
/// immutable missing value. By default a stored null has a nonzero index.
/// A presentation document can explicitly project null as missing instead.
/// The caller owns the arena and discards it on failure before publishing.
class JsonDocument {
    using Json = nlohmann::json;

public:
    using NullPolicy = DocumentNullPolicy;

    explicit JsonDocument(NullPolicy policy = NullPolicy::Preserve) : policy_(policy) {}

private:
    const NullPolicy policy_;
    static constexpr std::size_t textLimit = 1024 * 1024;

    std::string_view range(int index, int begin, int end) const
    {
        const std::string_view input = text(index);
        if (begin < 0 || end < begin || static_cast<std::size_t>(end) > input.size())
            throw std::out_of_range("invalid text range");
        if (static_cast<std::size_t>(end - begin) > textLimit)
            throw std::length_error("native slice exceeds text limit");
        return input.substr(begin, end - begin);
    }

    void append(int index, std::string_view part)
    {
        auto& output = target(index, Json::value_t::string).get_ref<std::string&>();
        if (output.size() > textLimit || part.size() > textLimit - output.size())
            throw std::length_error("native append exceeds text limit");
        output.append(part);
    }

    static int length(std::size_t size)
    {
        if (size > INT_MAX)
            throw std::length_error("document value too large");
        return static_cast<int>(size);
    }

    const Json& read(int index) const
    {
        return values.at(static_cast<std::size_t>(index));
    }

    Json& target(int index, Json::value_t expected)
    {
        auto& value = values.at(static_cast<std::size_t>(index));
        if (!index || value.type() != expected)
            throw std::invalid_argument("incorrect document destination");
        return value;
    }

    const std::string& text(int index) const
    {
        return read(index).get_ref<const std::string&>();
    }

protected:
    std::deque<Json> values{nullptr};

public:
    int put(Json value)
    {
        if (policy_ == NullPolicy::AsMissing && value.is_null())
            return 0;
        if (values.size() >= 1048576)
            throw std::length_error("document arena exhausted");
        values.push_back(std::move(value));
        return static_cast<int>(values.size() - 1);
    }

    int Array() { return put(Json::array()); }
    int Object() { return put(Json::object()); }
    int Clone(int index) { return put(read(index)); }
    int Literal(const char* value) { return put(value); }
    int IsObject(int index) const { return read(index).is_object(); }
    int Equal(int first, int second) const { return read(first) == read(second); }
    int Matches(int index, const char* value) const { return read(index) == value; }

    int Field(int parent, const char* name)
    {
        const auto& value = read(parent);
        return value.contains(name) ? put(value.at(name)) : 0;
    }

    int Get(int parent, int key)
    {
        return ByteLength(key) < 0 ? 0 : Field(parent, text(key).c_str());
    }

    int Size(int index) const
    {
        const auto& value = read(index);
        if (value.is_string())
            return length(text(index).size());
        return length(value.size());
    }

    int Find(int index, int item) const
    {
        const auto& list = read(index);
        if (!list.is_array())
            return -1;
        const auto found = std::find(list.begin(), list.end(), read(item));
        return found == list.end() ? -1 : length(found - list.begin());
    }

    int ItemOrMissing(int index, int position)
    {
        if (position < 0 || position >= Count(index))
            return 0;
        return Item(index, position);
    }

    int FieldItem(int index, const char* key, int position)
    {
        const auto& object = read(index);
        const auto list = object.find(key);
        if (list == object.end() || !list->is_array() || position < 0 ||
            static_cast<std::size_t>(position) >= list->size())
            return 0;
        return put(list->at(position));
    }

    void Append(int parent, int index)
    {
        Replace(parent, -1, index);
    }

    void RemoveAt(int parent, int position)
    {
        auto& array = target(parent, Json::value_t::array);
        if (position < 0 || static_cast<std::size_t>(position) >= array.size())
            throw std::out_of_range("invalid array index");
        array.erase(static_cast<std::size_t>(position));
    }

    int Number(int value) { return put(value); }
    int FormatInteger(int value) { return put(std::to_string(value)); }

    int IntegerField(int parent, const char* key) const
    {
        const auto& object = read(parent);
        const auto item = object.find(key);
        if (item == object.end())
            return 0;
        if (item->is_number_unsigned()) {
            const auto number = item->get<Json::number_unsigned_t>();
            if (number > INT_MAX)
                throw std::invalid_argument("unsigned value exceeds signed integer range");
            return static_cast<int>(number);
        }
        if (!item->is_number_integer() || *item < INT_MIN || *item > INT_MAX)
            throw std::invalid_argument("expected a signed integer");
        return item->get<int>();
    }

    void SetInteger(int parent, const char* key, int value)
    {
        target(parent, Json::value_t::object)[key] = value;
    }

    int Count(int index) const
    {
        const auto& value = read(index);
        return value.is_array() ? length(value.size()) : -1;
    }

    int Item(int parent, int position)
    {
        return put(read(parent).at(static_cast<std::size_t>(position)));
    }

    int Integer(int index) const
    {
        const auto& value = read(index);
        if (!value.is_number_integer() || value < 0 || value > INT_MAX)
            return -1;
        return value.get<int>();
    }

    int ByteLength(int index) const
    {
        if (!read(index).is_string() || text(index).find('\0') != std::string::npos)
            return -1;
        return length(text(index).size());
    }

    int Parse(int index)
    {
        if (ByteLength(index) < 0)
            return 0;
        const auto& input = text(index);
        if (input.size() > textLimit)
            throw std::length_error("JSON input exceeds native text limit");
        auto parsed = Json::parse(input, nullptr, false);
        if (parsed.is_discarded())
            return 0;
        return put(std::move(parsed));
    }

    int ByteAt(int index, int offset) const
    {
        return static_cast<unsigned char>(text(index).at(static_cast<std::size_t>(offset)));
    }

    int FindAny(int index, int offset, const char* bytes) const
    {
        const auto& input = text(index);
        if (offset < 0 || static_cast<std::size_t>(offset) > input.size())
            throw std::out_of_range("invalid text offset");
        const auto found = input.find_first_of(bytes, static_cast<std::size_t>(offset));
        return found == std::string::npos ? -1 : length(found);
    }

    int Slice(int index, int begin, int end)
    {
        return put(std::string(range(index, begin, end)));
    }

    void AppendRange(int destination, int source, int begin, int end)
    {
        if (destination == source)
            throw std::invalid_argument("aliased text append");
        append(destination, range(source, begin, end));
    }

    void AppendText(int destination, const char* literal)
    {
        append(destination, literal);
    }

    int Contains(int index, const char* part) const
    {
        return ByteLength(index) >= 0 && text(index).find(part) != std::string::npos;
    }

    int StartsWith(int index, const char* prefix) const
    {
        return ByteLength(index) >= 0 && text(index).rfind(prefix, 0) == 0;
    }

    int Join(int first, const char* separator, int second)
    {
        if ((first && ByteLength(first) < 0) || (second && ByteLength(second) < 0))
            return 0;
        std::string result;
        if (first)
            result = text(first);
        result += separator;
        if (second)
            result += text(second);
        return put(std::move(result));
    }

    int Decimal(int index)
    {
        const int value = Integer(index);
        return value < 0 ? 0 : put(std::to_string(value));
    }

    int CountText(int index)
    {
        const int size = Count(index);
        return size < 0 ? 0 : put(std::to_string(size));
    }

    void SetField(int parent, const char* name, int index)
    {
        if (parent == index)
            throw std::invalid_argument("recursive document assignment");
        target(parent, Json::value_t::object)[name] = read(index);
    }

    void Assign(int parent, int key, int index)
    {
        if (ByteLength(key) < 0)
            throw std::invalid_argument("expected a text key");
        SetField(parent, text(key).c_str(), index);
    }

    void Push(int parent, const char* value)
    {
        target(parent, Json::value_t::array).push_back(value);
    }

    void Replace(int parent, int position, int index)
    {
        if (parent == index)
            throw std::invalid_argument("recursive array assignment");
        auto& array = target(parent, Json::value_t::array);
        if (position == -1)
            array.push_back(read(index));
        else
            array.at(static_cast<std::size_t>(position)) = read(index);
    }

    int Keys(int index)
    {
        if (!IsObject(index))
            return 0;
        Json result = Json::array();
        const auto& object = read(index);
        for (auto it = object.begin(); it != object.end(); ++it)
            result.push_back(it.key());
        return put(std::move(result));
    }

    int Values(int index)
    {
        Json result = Json::array();
        for (const auto& value : read(index))
            result.push_back(value);
        return put(std::move(result));
    }
};
}
