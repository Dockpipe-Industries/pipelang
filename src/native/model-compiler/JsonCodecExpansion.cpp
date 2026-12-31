// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "JsonCodecExpansion.hpp"

#include <map>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace pipelang::models {
namespace {

constexpr std::string_view jsonNodeType = "PipeLang.Json.JsonNode";

bool upper(char value) {
    return value >= 'A' && value <= 'Z';
}

bool lowerOrDigit(char value) {
    return (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9');
}

std::string snakeCase(std::string_view name) {
    std::string key;
    for (std::size_t index = 0; index < name.size(); ++index) {
        const char value = name[index];
        if (upper(value)) {
            if (index != 0 && (lowerOrDigit(name[index - 1]) ||
                (upper(name[index - 1]) && index + 1 < name.size() &&
                 name[index + 1] >= 'a' && name[index + 1] <= 'z')))
                key += '_';
            key += static_cast<char>(value - 'A' + 'a');
        } else {
            key += value;
        }
    }
    return key;
}

std::string sourceLiteral(std::string_view value) {
    std::string literal = "\"";
    for (std::size_t index = 0; index < value.size(); ++index) {
        const char character = value[index];
        if (character == '$' && index + 1 < value.size() && value[index + 1] == '{')
            literal += '\\';

        switch (character) {
        case '"': literal += "\\\""; break;
        case '\\': literal += "\\\\"; break;
        case '\a': literal += "\\a"; break;
        case '\b': literal += "\\b"; break;
        case '\f': literal += "\\f"; break;
        case '\n': literal += "\\n"; break;
        case '\r': literal += "\\r"; break;
        case '\t': literal += "\\t"; break;
        case '\v': literal += "\\v"; break;
        default: literal += character; break;
        }
    }
    return literal + '"';
}

std::string resultOf(std::string_view type) {
    return "Result<" + std::string(type) + ",string>";
}

struct RecordMember {
    const Field* field;
    std::string key;
    std::size_t shape;
};

struct CodecShape {
    Type type;
    std::optional<std::vector<RecordMember>> record;
};

class CodecSource {
public:
    CodecSource(const Declaration& record, const JsonRecordResolver& resolveRecord, JsonCodecSupport* support)
        : record_(record), resolveRecord_(resolveRecord), support_(support) {
        rootShape_ = addRecord(record);
        if (shapes_.size() > jsonCodecShapeLimit)
            fail(record, record.offset, "generated JSON codec shape limit exceeded");
    }

    std::vector<std::string> imports() const { return {imports_.begin(), imports_.end()}; }

    std::string emit(bool standalone) const {
        std::ostringstream source;
        const auto& name = record_.name;
        source << "public model Class " << name << "JsonCodec {\n"
            << "    private PipeLang.Json.JsonReader reader;\n"
            << "    private PipeLang.Json.JsonValueOutput output;\n";
        if (support_)
            source << "    private " << support_->name << " operations;\n";
        source << "    public " << name << "JsonCodec(PipeLang.Json.JsonReader reader, "
            << "PipeLang.Json.JsonValueOutput output) {\n"
            << "        this.reader = reader;\n        this.output = output;\n";
        if (support_)
            source << "        this.operations = new " << support_->name << "(reader, output);\n";
        source << "    }\n";
        emitDecode(source);
        emitEncode(source);
        if (standalone && !borrowsDocument_)
            emitOwnedOperations(source);
        for (std::size_t index = 0; index < shapes_.size(); ++index) {
            if (support_ && shareShape(index))
                continue;
            emitReadShape(source, index);
            emitWriteShape(source, index);
        }
        source << "}\n";
        return source.str();
    }

private:
    const Declaration& record_;
    const JsonRecordResolver& resolveRecord_;
    JsonCodecSupport* support_;
    std::vector<CodecShape> shapes_;
    std::map<std::string, std::size_t> shapeIndices_;
    std::set<std::string> imports_{"PipeLang.Json"};
    std::set<std::string> activeRecords_;
    std::size_t rootShape_ = 0;
    bool borrowsDocument_ = false;

    [[noreturn]] static void fail(const Declaration& owner, std::size_t offset, std::string message) {
        Diagnostic diagnostic(std::move(message), offset);
        diagnostic.module = owner.module;
        diagnostic.path = owner.originPath;
        throw diagnostic;
    }

    std::size_t addRecord(const Declaration& record) {
        const auto name = record.module + '.' + record.name;
        if (const auto known = shapeIndices_.find(name); known != shapeIndices_.end())
            return known->second;
        if (!record.typeParameters.empty())
            fail(record, record.offset, "JSON codec requires a closed nongeneric record");
        if (!activeRecords_.insert(name).second)
            fail(record, record.offset, "recursive record '" + name + "' is not a finite JSON codec shape");
        if (record.module != record_.module)
            imports_.insert(record.module);

        const auto& naming = record.jsonNaming.empty() ? record_.jsonNaming : record.jsonNaming;
        std::vector<RecordMember> members;
        std::set<std::string> keys;
        for (const auto& field : record.fields) {
            if (!field.visible)
                fail(record, field.offset, "JSON codec members must be public record fields");
            auto key = field.jsonWireName.value_or(naming == "identity" ? field.name : snakeCase(field.name));
            if (!keys.insert(key).second)
                fail(record, field.offset, "duplicate JSON wire name '" + key + "'");
            members.push_back({&field, std::move(key), addShape(record, field.type, field.offset)});
        }
        activeRecords_.erase(name);
        const auto index = shapes_.size();
        shapeIndices_.emplace(name, index);
        shapes_.push_back({Type{name, {}}, std::move(members)});
        return index;
    }

    std::size_t addShape(const Declaration& owner, Type type, std::size_t offset) {
        if (type.name == "Optional" || type.name == "List") {
            if (type.arguments.size() != 1)
                fail(owner, offset, "JSON Optional and List each require one element type");
            const auto element = addShape(owner, type.arguments.front(), offset);
            type.arguments.front() = shapes_[element].type;
        } else if (type.name == "Dictionary") {
            if (type.arguments.size() != 2 || type.arguments.front().name != "string" ||
                !type.arguments.front().arguments.empty())
                fail(owner, offset, "JSON dictionaries require string keys");
            const auto element = addShape(owner, type.arguments.back(), offset);
            type.arguments.back() = shapes_[element].type;
        } else {
            if (!type.arguments.empty())
                fail(owner, offset, "unsupported typed JSON field type '" + type.text() + "'");
            if (type.name != "string" && type.name != "bool" && type.name != "int") {
                const auto& record = resolveRecord_(owner, type, offset);
                if (record.module != "PipeLang.Json" || record.name != "JsonNode")
                    return addRecord(record);

                type.name = jsonNodeType;
                borrowsDocument_ = true;
            }
        }
        const auto [found, inserted] = shapeIndices_.emplace(type.text(), shapes_.size());
        if (inserted)
            shapes_.push_back({std::move(type), std::nullopt});
        return found->second;
    }

    // Shapes are interned children first. A collection can be shared only
    // when its element is also independent of any record declaration.
    bool shareShape(std::size_t index) const {
        const auto& shape = shapes_[index];
        if (shape.record)
            return false;
        if (!shape.type.arguments.empty() && !support_->indices.contains(shape.type.arguments.back().text()))
            return false;
        const auto key = shape.type.text();
        if (support_->indices.contains(key))
            return true;
        if (support_->indices.size() == jsonCodecShapeLimit)
            return false;

        const auto ordinal = support_->indices.size();
        support_->indices.emplace(key, ordinal);
        std::ostringstream methods;
        emitReadShape(methods, index, ordinal);
        emitWriteShape(methods, index, ordinal);
        support_->methods += methods.str();
        return true;
    }

    std::string readCall(std::size_t index, bool local = false) const {
        const auto key = shapes_[index].type.text();
        if (support_ && support_->indices.contains(key))
            return std::string(local ? "ReadValue" : "operations.ReadValue") + std::to_string(support_->indices.at(key)) + "(";
        return "ReadValue" + std::to_string(index) + "(";
    }

    std::string writeCall(std::size_t index, bool local = false) const {
        const auto key = shapes_[index].type.text();
        if (support_ && support_->indices.contains(key))
            return std::string(local ? "WriteValue" : "operations.WriteValue") + std::to_string(support_->indices.at(key)) + "(";
        return "WriteValue" + std::to_string(index) + "(";
    }

    static bool optional(const Type& type) {
        return type.name == "Optional";
    }

    static void checkpoint(std::ostream& source, std::string_view result, std::string_view indent) {
        source << indent << "if (token.IsCancellationRequested)\n" << indent
               << "    return " << result << ".Cancelled(\"json.cancelled\");\n";
    }

    static void kind(std::ostream& source, std::string_view expected, std::string_view result,
                     std::string_view path, std::string_view node = "node") {
        source << "        if (try reader.Kind(" << node << ") != PipeLang.Json.JsonKind."
               << expected << ")\n"
               << "            return " << result << ".Failure(\"json.codec.kind:\" + " << path << ");\n";
    }

    void emitDecode(std::ostream& source) const {
        const auto result = resultOf(record_.name);
        if (borrowsDocument_) {
            source << "    public " << result << " DecodeNode(PipeLang.Json.JsonNode root, "
                   << "bool rejectUnknown, CancellationToken token) {\n"
                   << "        return ReadValue" << rootShape_ << "(root, \"$\", rejectUnknown, token);\n"
                   << "    }\n";
            return;
        }
        source << "    public " << result << " Decode(ByteBuffer json, PipeLang.Json.JsonReadLimits limits, "
               << "bool rejectUnknown, CancellationToken token) {\n";
        checkpoint(source, result, "        ");
        source << "        int document = try reader.BeginDocument(limits);\n"
               << "        try {\n"
               << "            try reader.AppendDocument(document, json);\n"
               << "            PipeLang.Json.JsonNode root = try reader.CompleteDocument(document, token);\n"
               << "            return ReadValue" << rootShape_ << "(root, \"$\", rejectUnknown, token);\n"
               << "        } finally {\n"
               << "            Result<void,string> closed = reader.CloseDocument(document);\n"
               << "            if (!closed.IsSuccess)\n                throw Error(closed.Error);\n"
               << "        }\n    }\n";
    }

    void emitEncode(std::ostream& source) const {
        source << "    public Result<ByteBuffer,string> Encode(" << record_.name
               << " value, bool unsignedDecimalIntegers, CancellationToken token) {\n"
               << "        try WriteValue" << rootShape_ << "(value, \"$\", unsignedDecimalIntegers, token);\n"
               << "        return output.Finish(token);\n    }\n";
    }

    void emitOwnedOperations(std::ostream& source) const {
        const auto result = resultOf(record_.name);
        source << "    public static " << result << " DecodeOwned(ByteBuffer json, "
               << "PipeLang.Json.JsonReadLimits limits, bool rejectUnknown, CancellationToken token) {\n";
        checkpoint(source, result, "        ");
        // Decode uses only the reader. The existing codec constructor requires an
        // output binding, whose staging buffer stays empty throughout the call.
        emitOwnedCall(source, "1", "Decode(json, limits, rejectUnknown, token)");
        source << "    }\n";

        source << "    public static Result<ByteBuffer,string> EncodeOwned(" << record_.name
               << " value, int maximumBytes, bool unsignedDecimalIntegers, CancellationToken token) {\n";
        checkpoint(source, "Result<ByteBuffer,string>", "        ");
        emitOwnedCall(source, "maximumBytes", "Encode(value, unsignedDecimalIntegers, token)");
        source << "    }\n";
    }

    void emitOwnedCall(std::ostream& source, std::string_view maximumBytes, std::string_view operation) const {
        const auto codecType = record_.name + "JsonCodec";
        source << "        PipeLang.Json.JsonReader ownedReader = Json.CreateReader();\n"
               << "        try {\n"
               << "            PipeLang.Json.JsonValueOutput ownedOutput = Json.CreateValueOutput(ownedReader, "
               << maximumBytes << ");\n"
               << "            try {\n"
               << "                " << codecType << " codec = new " << codecType << "(ownedReader, ownedOutput);\n"
               << "                return codec." << operation << ";\n"
               << "            } finally {\n"
               << "                Json.ReleaseValueOutput(ownedOutput);\n"
               << "            }\n"
               << "        } finally {\n"
               << "            Json.ReleaseReader(ownedReader);\n"
               << "        }\n";
    }

    static void emitInlineKeys(std::ostream& source, const std::vector<RecordMember>& members,
                               std::string_view result) {
        source << "        if (rejectUnknown) {\n"
               << "            int count = try reader.Count(node);\n"
               << "            for (int index = 0; index < count; index = index + 1) {\n";
        checkpoint(source, result, "                ");
        source << "                PipeLang.Json.JsonNode child = try reader.At(node, index);\n"
               << "                int length = try reader.NameLength(child);\n"
               << "                ByteBuffer nameBytes = try reader.NameSlice(child, 0, length);\n"
               << "                string key = nameBytes.DecodeUtf8();\n"
               << "                if (";
        if (members.empty())
            source << "true";
        for (std::size_t index = 0; index < members.size(); ++index) {
            if (index)
                source << " && ";
            source << "key != " << sourceLiteral(members[index].key);
        }
        source << ")\n                    return " << result << ".Failure(\"json.codec.unknown:\" + path + \".\" + key);\n"
               << "            }\n        }\n";
    }

    void emitKnownKeys(std::ostream& source, const std::vector<RecordMember>& members) const {
        source << "        if (rejectUnknown)\n"
               << "            try operations.CheckKeys(node, path, [";
        for (std::size_t index = 0; index < members.size(); ++index) {
            if (index)
                source << ", ";
            source << sourceLiteral(members[index].key);
        }
        source << "], token);\n";
    }

    void emitRecordRead(std::ostream& source, const CodecShape& shape, std::string_view result) const {
        const auto& members = *shape.record;
        kind(source, "Object", result, "path");
        if (support_)
            emitKnownKeys(source, members);
        else
            emitInlineKeys(source, members, result);
        source << "        " << shape.type.text() << " value = new " << shape.type.text() << " {};\n";
        for (std::size_t index = 0; index < members.size(); ++index) {
            const auto& member = members[index];
            const auto key = sourceLiteral(member.key);
            const auto path = "path + " + sourceLiteral("." + member.key);
            if (support_ && !optional(member.field->type)) {
                source << "        value." << member.field->name << " = try " << readCall(member.shape)
                       << "try operations.Required(node, " << key << ", path), "
                       << path << ", rejectUnknown, token);\n";
                continue;
            }
            source << "        PipeLang.Json.JsonNode? field" << index << " = try reader.FindMember(node, "
                   << key << ");\n";
            if (optional(member.field->type)) {
                source << "        value." << member.field->name << " = null;\n"
                       << "        if (field" << index << ".HasValue)\n    ";
            } else {
                source << "        if (!field" << index << ".HasValue)\n"
                       << "            return " << result << ".Failure(\"json.codec.missing:\" + " << path << ");\n";
            }
            source << "        value." << member.field->name << " = try " << readCall(member.shape)
                   << "field" << index << ".Value, " << path << ", rejectUnknown, token);\n";
        }
        checkpoint(source, result, "        ");
        source << "        return " << result << ".Success(value);\n";
    }

    void emitRecordWrite(std::ostream& source, const std::vector<RecordMember>& members) const {
        source << "        try output.BeginObject();\n";
        for (const auto& member : members) {
            const auto selection = "value." + member.field->name;
            const bool omitAbsent = optional(member.field->type);
            const std::string indent = omitAbsent ? "            " : "        ";
            if (omitAbsent)
                source << "        if (" << selection << ".HasValue) {\n";
            source << indent << "try output.Name(" << sourceLiteral(member.key) << ");\n"
                   << indent << "try " << writeCall(member.shape) << selection << ", path + "
                   << sourceLiteral("." + member.key) << ", unsignedDecimalIntegers, token);\n";
            if (omitAbsent)
                source << "        }\n";
        }
        source << "        return output.EndObject();\n";
    }

    void emitReadShape(std::ostream& source, std::size_t index,
                       std::optional<std::size_t> shared = std::nullopt) const {
        const auto& shape = shapes_[index].type;
        const auto type = shape.displayText();
        const auto result = resultOf(type);
        if (shared)
            source << "    public " << result << " ReadValue" << *shared << "(";
        else
            source << "    private " << result << " ReadValue" << index << "(";
        source << "PipeLang.Json.JsonNode node, string path, bool rejectUnknown, CancellationToken token) {\n";
        checkpoint(source, result, "        ");
        if (shapes_[index].record) {
            emitRecordRead(source, shapes_[index], result);
        } else if (shape.name == "int" || shape.name == "bool") {
            const bool isInteger = shape.name == "int";
            kind(source, isInteger ? "Number" : "Boolean", result, "path");
            source << "        " << result << " scalar = reader."
                   << (isInteger ? "Int64Value" : "BoolValue") << "(node);\n"
                   << "        if (scalar.IsFailure)\n"
                   << "            return " << result << ".Failure(scalar.Error + \":\" + path);\n"
                   << "        return scalar;\n";
        } else if (shape.name == "string") {
            kind(source, "String", result, "path");
            source << "        int length = try reader.ScalarLength(node);\n"
                   << "        ByteBuffer bytes = try reader.ScalarSlice(node, 0, length);\n"
                   << "        return " << result << ".Success(bytes.DecodeUtf8());\n";
        } else if (shape.name == jsonNodeType) {
            source << "        return " << result << ".Success(node);\n";
        } else {
            const auto inner = shapeIndices_.at(shape.arguments.back().text());
            if (optional(shape)) {
                source << "        " << type << " value = try " << readCall(inner, shared.has_value()) << "node, path, rejectUnknown, token);\n"
                       << "        return " << result << ".Success(value);\n";
            } else {
                const bool dictionary = shape.name == "Dictionary";
                kind(source, dictionary ? "Object" : "Array", result, "path");
                source << "        " << type << " values = " << type << ".Empty();\n"
                       << "        int count = try reader.Count(node);\n"
                       << "        for (int index = 0; index < count; index = index + 1) {\n"
                       << "            PipeLang.Json.JsonNode item = try reader.At(node, index);\n";
                if (dictionary) {
                    source << "            int length = try reader.NameLength(item);\n"
                           << "            ByteBuffer nameBytes = try reader.NameSlice(item, 0, length);\n"
                           << "            string key = nameBytes.DecodeUtf8();\n"
                           << "            values.Set(key, try " << readCall(inner, shared.has_value())
                           << "item, path + \"[\" + key + \"]\", rejectUnknown, token));\n";
                } else {
                    source << "            values.Add(try " << readCall(inner, shared.has_value())
                           << "item, path + \"[\" + string.FromInt(index) + \"]\", rejectUnknown, token));\n";
                }
                source << "        }\n        return " << result << ".Success(values);\n";
            }
        }
        source << "    }\n";
    }

    void emitWriteShape(std::ostream& source, std::size_t index,
                        std::optional<std::size_t> shared = std::nullopt) const {
        const auto& shape = shapes_[index].type;
        if (shared)
            source << "    public Result<void,string> WriteValue" << *shared << "(";
        else
            source << "    private Result<void,string> WriteValue" << index << "(";
        source << shape.displayText()
               << " value, string path, bool unsignedDecimalIntegers, CancellationToken token) {\n";
        checkpoint(source, "Result<void,string>", "        ");
        if (const auto& members = shapes_[index].record) {
            emitRecordWrite(source, *members);
        } else if (shape.name == "int") {
            source << "        if (unsignedDecimalIntegers && value < 0)\n"
                   << "            return Result<void,string>.Failure(\"json.integer_syntax:\" + path);\n"
                   << "        return output.WriteInteger(value);\n";
        } else if (shape.name == "bool" || shape.name == "string") {
            source << "        return output." << (shape.name == "bool" ? "WriteBoolean" : "WriteText")
                   << "(value);\n";
        } else if (shape.name == jsonNodeType) {
            source << "        return output.WriteValue(value, token);\n";
        } else {
            const auto inner = shapeIndices_.at(shape.arguments.back().text());
            if (optional(shape)) {
                source << "        if (!value.HasValue)\n"
                       << "            return Result<void,string>.Failure(\"json.codec.kind:\" + path);\n"
                       << "        return " << writeCall(inner, shared.has_value()) << "value.Value, path, unsignedDecimalIntegers, token);\n";
            } else if (shape.name == "Dictionary") {
                source << "        try output.BeginObject();\n"
                       << "        foreach (KeyValuePair<string," << shape.arguments.back().displayText()
                       << "> entry in value) {\n"
                       << "            try output.Name(entry.Key);\n"
                       << "            try " << writeCall(inner, shared.has_value())
                       << "entry.Value, path + \"[\" + entry.Key + \"]\", unsignedDecimalIntegers, token);\n"
                       << "        }\n        return output.EndObject();\n";
            } else {
                source << "        try output.BeginArray();\n"
                       << "        for (int index = 0; index < value.Count; index = index + 1) {\n"
                       << "            try " << writeCall(inner, shared.has_value())
                       << "value.At(index), path + \"[\" + string.FromInt(index) + \"]\", unsignedDecimalIntegers, token);\n"
                       << "        }\n        return output.EndArray();\n";
            }
        }
        source << "    }\n";
    }
};

}

static Program parseExpansion(const Declaration& record, const std::string& source,
                              std::size_t& sourceBytes, std::vector<std::string> imports) {
    if (budgetExceeded(sourceBytes, source.size(), resourceBudget().inputBytes)) {
        Diagnostic diagnostic("input_bytes resource budget exceeded while generating JSON codec", record.offset);
        diagnostic.module = record.module;
        diagnostic.path = record.originPath;
        throw diagnostic;
    }
    sourceBytes += source.size();
    auto result = parseGeneratedJsonCodec(source);
    auto& codec = result.declarations.front();
    codec.offset = record.offset;
    codec.module = record.module;
    codec.originPath = record.originPath;
    codec.generatedJsonImports = std::move(imports);
    return result;
}

Program expandJsonSupport(const JsonCodecSupport& support, const Declaration& owner,
                          std::size_t& sourceBytes) {
    constexpr std::string_view fields = R"pipe(
    public Result<PipeLang.Json.JsonNode,string> Required(
        PipeLang.Json.JsonNode node, string key, string path) {
        PipeLang.Json.JsonNode? field = try reader.FindMember(node, key);
        if (!field.HasValue)
            return Result<PipeLang.Json.JsonNode,string>.Failure("json.codec.missing:" + path + "." + key);
        return Result<PipeLang.Json.JsonNode,string>.Success(field.Value);
    }

    public Result<void,string> CheckKeys(PipeLang.Json.JsonNode node,
        string path, Array<string> keys, CancellationToken token) {
        int count = try reader.Count(node);
        for (int index = 0; index < count; index = index + 1) {
            if (token.IsCancellationRequested)
                return Result<void,string>.Cancelled("json.cancelled");
            PipeLang.Json.JsonNode child = try reader.At(node, index);
            int length = try reader.NameLength(child);
            ByteBuffer nameBytes = try reader.NameSlice(child, 0, length);
            string key = nameBytes.DecodeUtf8();
            bool known = false;
            for (int position = 0; position < keys.Count; position = position + 1) {
                if (keys.At(position) == key) {
                    known = true;
                    break;
                }
            }
            if (!known)
                return Result<void,string>.Failure("json.codec.unknown:" + path + "." + key);
        }
        return Result<void,string>.Success();
    }
)pipe";
    std::ostringstream source;
    source << "public Class " << support.name << " {\n"
           << "    private PipeLang.Json.JsonReader reader;\n"
           << "    private PipeLang.Json.JsonValueOutput output;\n"
           << "    public " << support.name << "(PipeLang.Json.JsonReader reader, PipeLang.Json.JsonValueOutput output) {\n"
           << "        this.reader = reader;\n"
           << "        this.output = output;\n"
           << "    }\n"
           << fields << support.methods << "}\n";
    return parseExpansion(owner, source.str(), sourceBytes, {"PipeLang.Json"});
}

Program expandJsonCodec(const Declaration& record, const JsonRecordResolver& resolveRecord,
                       std::size_t& sourceBytes, bool standalone, JsonCodecSupport* support) {
    if (record.name.size() > 96 - std::string_view("JsonCodec").size()) {
        Diagnostic diagnostic("JSON codec companion name exceeds the identifier limit", record.offset);
        diagnostic.module = record.module;
        diagnostic.path = record.originPath;
        throw diagnostic;
    }

    const CodecSource generated(record, resolveRecord, support);
    return parseExpansion(record, generated.emit(standalone), sourceBytes, generated.imports());
}

}
