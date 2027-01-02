// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Direct object entries borrow host storage for one synchronous call.
    static std::string nativeStorage(const Type& type)
    {
        if (is(type, "string"))
            return "const std::string";
        if (wraps(type, "Ref") && is(type.arguments.front(), "string"))
            return "std::string";
        if (wraps(type, "List") && type.arguments.front() == cInt)
            return "const std::vector<int>";
        if (is(type, "JsonDocument"))
            return "pipelang::native::JsonDocument";
        return {};
    }

    Value nativeCall(const Expr& node, const Value& receiver, const Locals& locals)
    {
        const auto& member = node->children.front()->text;
        const auto& storage = receiver.code;
        const auto count = node->children.size() - 1;
        const auto argument = [&](std::size_t index) {
            const auto value = scalarValue(node->children.at(index + 1), locals);
            if (value.type != cInt)
                refuse(node->offset, "native value operation requires cint");
            return value.code;
        };
        const Type nothing{"void", {}};
        if (is(receiver.type, "JsonDocument")) {
            // Only named SDK operations are callable. No source spelling is emitted unchecked.
            static const std::map<std::string, std::string> signatures{
                {"Field", "is"}, {"Get", "ii"}, {"Array", ""}, {"Object", ""},
                {"Count", "i"}, {"Item", "ii"}, {"Literal", "s"}, {"Matches", "is"},
                {"Equal", "ii"}, {"Integer", "i"}, {"ByteLength", "i"}, {"IsObject", "i"},
                {"Values", "i"}, {"Keys", "i"}, {"Clone", "i"}, {"Contains", "is"},
                {"StartsWith", "is"}, {"Join", "isi"}, {"Decimal", "i"}, {"CountText", "i"},
                {"Size", "i"}, {"Find", "ii"}, {"ItemOrMissing", "ii"}, {"FieldItem", "isi"},
                {"Parse", "i"}, {"FindAny", "iis"}, {"ByteAt", "ii"}, {"Slice", "iii"},
                {"AppendRange", "!iiii"}, {"AppendText", "!is"},
                {"Append", "!ii"}, {"RemoveAt", "!ii"}, {"Number", "i"}, {"FormatInteger", "i"},
                {"IntegerField", "is"}, {"SetInteger", "!isi"},
                {"SetField", "!isi"}, {"Assign", "!iii"}, {"Replace", "!iii"}, {"Push", "!is"}
            };
            const auto found = signatures.find(member);
            if (found == signatures.end())
                refuse(node->offset, "unknown JsonDocument operation");
            std::string_view signature = found->second;
            const bool mutation = signature.starts_with('!');
            if (mutation)
                signature.remove_prefix(1);
            if (count != signature.size())
                refuse(node->offset, "incorrect JsonDocument argument count");
            std::string code = storage + "->" + found->first + "(";
            for (std::size_t i = 0; i < count; ++i) {
                if (i)
                    code += ", ";
                const auto& input = node->children[i + 1];
                if (signature[i] == 's') {
                    if (input->kind != "text")
                        refuse(input->offset, "expected a text literal");
                    code += stringArgument(input);
                } else {
                    code += argument(i);
                }
            }
            return Value{mutation ? nothing : cInt, code + ")", mutation ? ValueKind::Void : ValueKind::Scalar};
        }

        const bool list = wraps(receiver.type, "List");
        if (count == 0 && member == (list ? "Count" : "ByteLength"))
            return Value{cInt, "static_cast<int>(" + storage + "->size())"};
        if (count == 1 && member == (list ? "At" : "ByteAt")) {
            std::string access = storage + "->at(static_cast<std::size_t>(" + argument(0) + "))";
            if (!list)
                access = "static_cast<unsigned char>(" + access + ")";
            return Value{cInt, access};
        }
        if (wraps(receiver.type, "Ref") && count == 1) {
            if (member == "Truncate")
                return Value{nothing, storage + "->erase(static_cast<std::size_t>(" + argument(0) + "))", ValueKind::Void};
            if (member == "Append") {
                const auto input = expression(node->children[1], locals);
                if (input.kind != ValueKind::NativeValue || !is(input.type, "string"))
                    refuse(node->offset, "Append requires a borrowed string");
                const auto code = "if (" + input.code + "->size() > 1048576 - " + storage +
                    "->size()) { throw pl_invalid_access{}; }\n" + storage + "->append(*" + input.code + ")";
                return Value{nothing, code, ValueKind::Void};
            }
        }
        refuse(node->offset, "unsupported native value operation or read-only receiver");
    }
