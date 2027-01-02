// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "compiler.hpp"
#include "XmlViewParser.hpp"
#include "ViewConversion.hpp"
#include "../lexer/lexer.hpp"
#include <algorithm>
#include <charconv>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace pipelang::model_view {
namespace {
using Token = pipelang::native::Token;
struct Failure {
    std::string message;
    std::size_t start;
    std::size_t end;
    std::string code = "PMV1001";
};
bool safeName(const std::string &name)
{
    static const std::set<std::string> reserved = {
        "alignas", "alignof", "and", "and_eq", "asm", "atomic_cancel", "atomic_commit",
        "atomic_noexcept", "auto", "bitand", "bitor", "bool", "break", "case", "catch",
        "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept", "const",
        "consteval", "constexpr", "constinit", "const_cast", "continue", "co_await", "co_return",
        "co_yield", "decltype", "default", "delete", "do", "double", "dynamic_cast", "else",
        "enum", "explicit", "export", "extern", "false", "float", "uint32", "for", "friend", "goto",
        "if", "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "not",
        "not_eq", "nullptr", "operator", "or", "or_eq", "private", "protected", "public",
        "reflexpr", "register", "reinterpret_cast", "requires", "return", "short", "signed",
        "sizeof", "static", "static_assert", "static_cast", "struct", "switch", "synchronized",
        "template", "this", "thread_local", "throw", "true", "try", "typedef", "typeid",
        "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "wchar_t",
        "while", "xor", "xor_eq", "State", "snapshot", "poll", "pending"};
    if (name.empty() || name.size() > 64 || name.front() == '_' || reserved.count(name)
        || name.find("__") != std::string::npos || name.rfind("pl_", 0) == 0)
        return false;
    for (std::size_t index = 0; index < name.size(); ++index) {
        const char character = name[index];
        const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        if (!letter && character != '_' && (index == 0 || character < '0' || character > '9'))
            return false;
    }
    return true;
}
bool safeNamespace(const std::string &name)
{
    std::size_t start = 0;
    while (true) {
        const auto end = name.find("::", start);
        if (!safeName(name.substr(start, end == std::string::npos ? end : end - start)))
            return false;
        if (end == std::string::npos)
            return true;
        start = end + 2;
    }
}
bool scalar(const std::string &type)
{
    return type == "bool" || type == "int" || type == "string";
}
void members(const Json &object, const std::set<std::string> &required, const std::set<std::string> &optional = {})
{
    if (!object.is_object())
        throw std::runtime_error("expected a JSON object");
    for (const auto &name : required) {
        if (!object.contains(name))
            throw std::runtime_error("missing JSON member: " + name);
    }
    for (const auto &[name, value] : object.items()) {
        (void)value;
        if (!required.count(name) && !optional.count(name))
            throw std::runtime_error("unknown JSON member: " + name);
    }
}
std::string text(const Json &object, const char *key)
{
    const auto &value = object.at(key);
    if (!value.is_string() || value.get_ref<const std::string &>().size() > 65536)
        throw std::runtime_error(std::string("invalid string member: ") + key);
    return value.get<std::string>();
}
void boundedArray(const Json &array)
{
    if (!array.is_array() || array.size() > 128)
        throw std::runtime_error("manifest array exceeds capacity or has wrong type");
}
class Parser {
public:
    Parser(std::vector<Token> tokens, const Json &manifest) : tokens_(std::move(tokens)), manifest_(manifest) {}
    static std::vector<Token> libraryTokens(const std::string &source, const std::string &format)
    {
        if (format != "pxml" && format != "pview")
            throw std::runtime_error("expected a .pxml or .pview component library");
        auto result = format == "pxml" ? XmlViewParser(source).library() : pipelang::native::lex(source);
        if (result.failure && format == "pxml")
            throw Failure{result.failure->message, result.failure->start, result.failure->end, result.failure->code};
        if (result.failure)
            throw Failure{result.failure->message, result.failure->start, result.failure->end};
        return std::move(result.tokens);
    }

    static Json convertLibrary(const Json &request)
    {
        members(request, {"protocol", "source_kind", "source", "source_format", "convert_to"});
        if (text(request, "protocol") != "pipelang.native-model-view.v1" || text(request, "source_kind") != "library")
            throw std::runtime_error("unsupported component library request");
        const auto format = text(request, "source_format");
        const auto target = text(request, "convert_to");
        if (target == format || (target != "pxml" && target != "pview"))
            throw std::runtime_error("convert_to must select the other typed library format");
        const auto tokens = libraryTokens(text(request, "source"), format);
        const Json emptyModel = Json::object();
        Parser parser(tokens, emptyModel);
        parser.sheetReference();
        styles::parse(parser.tokens_, parser.index_);
        parser.definitions("Library");
        const auto converted = target == "pxml" ? conversion::XmlWriter(tokens).library()
                                                 : conversion::declarative(tokens);
        if (converted.size() > 65536)
            throw std::runtime_error("converted library exceeds 65536 bytes");
        const auto checked = libraryTokens(converted, target);
        if (!std::equal(tokens.begin(), tokens.end(), checked.begin(), checked.end(),
                [](const Token &left, const Token &right) {
                    return left.kind == right.kind && left.literal == right.literal;
                }))
            throw std::runtime_error("converted library changed component or style declarations");
        return {{"protocol", request.at("protocol")}, {"ok", true}, {"converted_source", converted}};
    }

    View parse(std::string nameSpace, std::string modelHeader, const Json &request)
    {
        imports(request);
        auto styleDeclarations = styles::parse(tokens_, index_);
        styleDeclarations.merge(importedStyles_);
        word("view");
        View view;
        view.name = identifier();
        view.nameSpace = std::move(nameSpace);
        view.modelHeader = std::move(modelHeader);
        take("lparen");
        word("model");
        take("colon");
        view.model = identifier();
        for (const auto *category : {"records", "enums", "interfaces", "classes"}) {
            for (const auto &item : manifest_.at(category)) {
                if (item.at("name") == view.name + "Adapter")
                    fail("view adapter name collides with a model declaration");
            }
        }
        take("rparen");
        view.style = styles::selection(styleDeclarations, tokens_, index_);
        if (peek().literal == "theme") {
            if (view.style)
                fail("a form theme cannot be combined with a local style");
            if (request.value("backend", "forgepipe") == "forgepipe")
                fail("ForgePipe requires a single style instead of a form theme");
            word("theme");
            take("lparen");
            auto light = palette("light", styleDeclarations);
            take("comma");
            auto dark = palette("dark", styleDeclarations);
            take("rparen");
            if (light.htmlRules != dark.htmlRules || light.actionFill != dark.actionFill ||
                light.actionText != dark.actionText)
                fail("both appearances must share the same form rules");
            view.theme = FormTheme{std::move(light), std::move(dark)};
        }
        for (const auto &item : manifest_.at("classes")) {
            if (item.at("name") == view.model)
                model_ = &item;
        }
        if (!model_)
            fail("view model must resolve a public model class");
        take("lbrace");
        view.root = element(1);
        // A single imported form palette is fixed across system light/dark
        // changes. ForgePipe retains its richer typed metrics and colors.
        if (view.style && view.style->name.find('.') != std::string::npos &&
            request.value("backend", "forgepipe") != "forgepipe") {
            checkPalette(*view.style);
            view.theme = FormTheme{*view.style, *view.style};
        }
        if (view.theme && view.root.kind != "Column" && view.root.kind != "Row")
            fail("a form theme requires a Column or Row");
        take("rbrace");
        take("eof");
        return view;
    }
private:
    std::vector<Token> tokens_;
    const Json &manifest_;
    const Json *model_ = nullptr;
    std::size_t index_ = 0;
    std::size_t nodes_ = 0;
    std::set<std::string> identities_;
    const Token &peek() const { return tokens_.at(index_); }
    [[noreturn]] void fail(const std::string &message) const
    {
        throw Failure{message, peek().start, peek().end};
    }
    Token take(const std::string &kind)
    {
        if (peek().kind != kind)
            fail("expected " + kind);
        auto result = peek();
        if (kind != "eof")
            ++index_;
        return result;
    }
    void word(const std::string &literal)
    {
        if (take("identifier").literal != literal)
            fail("expected " + literal);
    }
    std::string identifier()
    {
        const auto token = take("identifier");
        if (!safeName(token.literal))
            throw Failure{"unsafe code identifier", token.start, token.end};
        return token.literal;
    }
    const Json *method(const std::string &name) const
    {
        for (const auto &item : model_->at("methods")) {
            if (item.at("name") == name)
                return &item;
        }
        return nullptr;
    }
    const Json *record(const std::string &name) const
    {
        for (const auto &item : manifest_.at("records")) {
            if (item.at("name") == name)
                return &item;
        }
        return nullptr;
    }
    Binding read()
    {
        word("bind");
        word("model");
        take("dot");
        std::string name = identifier();
        Binding binding;
        if (peek().kind == "lparen") {
            take("lparen");
            take("rparen");
            const auto *getter = method(name);
            if (!getter || !getter->at("pure").get<bool>() || getter->at("async").get<bool>()
                || !getter->at("parameters").empty() || !scalar(getter->at("returnType").get<std::string>()))
                fail("binding requires a public pure zero-argument scalar getter");
            binding.sourceExpression = "instance." + name + "()";
            binding.expression = "model_." + name + "()";
            binding.type = getter->at("returnType");
        } else {
            const Json *owner = model_;
            binding.sourceExpression = "instance";
            binding.expression = "snapshot";
            std::size_t depth = 0;
            while (true) {
                if (++depth > 8)
                    fail("field path depth limit exceeded");
                const Json *field = nullptr;
                for (const auto &item : owner->at("fields")) {
                    if (item.at("name") == name)
                        field = &item;
                }
                if (!field)
                    fail("unknown public typed model field: " + name);
                binding.sourceExpression += "." + name;
                binding.expression += "." + name;
                binding.type = field->at("type");
                if (peek().kind != "dot")
                    break;
                take("dot");
                owner = record(binding.type);
                if (!owner)
                    fail("field path traverses a non-record value");
                name = identifier();
            }
            if (!scalar(binding.type))
                fail("view value binding must resolve a scalar");
        }
        if (binding.expression.rfind("snapshot.", 0) == 0)
            binding.identity = "model." + binding.expression.substr(9);
        else
            binding.identity = "getter." + binding.expression.substr(7, binding.expression.size() - 9);
        if (binding.identity.size() > 64)
            fail("resolved binding identity exceeds 64 bytes");
        return binding;
    }
    Action action()
    {
        word("model");
        take("dot");
        Action result;
        result.method = identifier();
        const auto *declaration = method(result.method);
        if (!declaration || declaration->at("pure").get<bool>())
            fail("event requires a public effect method");
        result.asynchronous = declaration->at("async").get<bool>();
        const auto returnType = declaration->at("returnType").get<std::string>();
        result.returnType = returnType;
        if (result.asynchronous && (returnType.rfind("Task<Result<", 0) != 0
            || returnType.size() < 21 || returnType.substr(returnType.size() - 9) != ",string>>"))
            fail("async event action must return Task<Result<T,string>>");
        if (!result.asynchronous && returnType.rfind("Task<", 0) == 0)
            fail("synchronous action cannot return a Task");
        std::size_t payloads = 0;
        for (const auto &parameter : declaration->at("parameters")) {
            const auto type = parameter.at("type").get<std::string>();
            if (type == "CancellationToken") {
                if (result.cancellation)
                    fail("action has multiple cancellation tokens");
                result.cancellation = true;
                result.cancellationParameters.push_back(true);
            } else {
                if (++payloads > 1 || !scalar(type))
                    fail("action requires at most one scalar event payload");
                result.payloadType = type;
                result.cancellationParameters.push_back(false);
            }
        }
        return result;
    }
    // A component exposes named arguments for a single typed primitive.
    // Values and actions are resolved against the consumer model at the call site.
    struct Component {
        Node defaults;
        std::map<std::string, std::string> arguments;
    };
    std::map<std::string, Component> components_;
    std::set<std::string> aliases_;
    styles::StyleSet importedStyles_;

    styles::ResolvedStyle palette(const std::string &mode, const styles::StyleSet &available)
    {
        word(mode);
        take("colon");
        const auto alias = identifier();
        take("dot");
        const auto name = alias + "." + identifier();
        const auto found = available.find(name);
        if (found == available.end())
            fail("unknown imported form palette: " + name);
        checkPalette(found->second);
        return found->second;
    }

    /// Reject a form palette unless it provides exactly the six opaque color roles.
    void checkPalette(const styles::ResolvedStyle &style) const
    {
        const auto &properties = style.properties;
        if (properties.size() != std::size(styles::paletteBindings))
            fail("form palette requires exactly background, text, focus, control, field and border");
        for (const auto &binding : styles::paletteBindings) {
            const auto *role = binding.name;
            const auto entry = properties.find(role);
            if (entry == properties.end() || entry->second.kind != styles::ValueKind::Color ||
                entry->second.color.find_first_not_of("fF", 7) != std::string::npos)
                fail(std::string("expected an opaque form color for ") + role);
        }
    }

    void definitions(const std::string &alias)
    {
        static const std::map<std::string, std::set<std::string>> required{
            {"Button", {"label", "clicked"}},
            {"Link", {"label", "target"}},
            {"TextField", {"label", "value", "changed"}},
            {"Toggle", {"label", "value", "changed"}},
            {"Label", {"value"}}
        };
        if (peek().kind == "eof")
            fail("empty component library");
        while (peek().kind != "eof") {
            word("component");
            const auto name = alias + "." + identifier();
            take("colon");
            Component component;
            auto &kind = component.defaults.kind;
            kind = identifier();
            if (!required.contains(kind))
                fail("unsupported component primitive");
            auto missing = required.at(kind);
            std::set<std::string> properties;
            take("lparen");
            while (true) {
                const auto property = identifier();
                if (!properties.insert(property).second)
                    fail("duplicate component property");
                take("colon");
                if (kind == "Button" && property == "secondary") {
                    component.defaults.secondary = take("boolean").literal == "true";
                } else if (kind == "TextField" && property == "maxLength") {
                    const auto value = take("integer").literal;
                    int length = 0;
                    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), length);
                    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || length < 1 || length > 128)
                        fail("component maxLength must be between 1 and 128");
                    component.defaults.maxLength = length;
                } else {
                    if (!missing.erase(property) && !(kind == "TextField" && property == "describedBy"))
                        fail("unknown component property");
                    const auto parameter = identifier();
                    if (parameter == "id" || !component.arguments.emplace(parameter, property).second)
                        fail("duplicate or reserved component parameter");
                }
                if (peek().kind != "comma")
                    break;
                take("comma");
            }
            take("rparen");
            take("semicolon");
            if (!missing.empty())
                fail("missing primitive property: " + *missing.begin());
            if (components_.size() >= 128 || !components_.emplace(name, std::move(component)).second)
                fail("duplicate component or component limit exceeded");
        }
    }

    /// Consume an optional forwarding declaration and return its path token.
    /// Leave the cursor unchanged when absent. Malformed declarations abort parsing.
    /// Conversion preserves this reference without opening an external file.
    std::optional<Token> sheetReference()
    {
        if (peek().literal != "styles")
            return std::nullopt;
        word("styles");
        word("from");
        auto path = take("text");
        take("semicolon");
        if (!path.literal.ends_with(".pstyle"))
            throw Failure{"expected a .pstyle sheet", path.start, path.end};
        return path;
    }

    /// Resolve a nonempty set of styles from the supplied asset at the exact path key.
    /// Missing assets, invalid tokens and invalid declarations abort compilation.
    /// Sheets cannot import other assets or declare components. No files are opened.
    static styles::StyleSet sheet(const Json &request, const Token &path)
    {
        const auto &assets = request.at("components");
        if (!assets.contains(path.literal))
            throw Failure{"missing verified style sheet: " + path.literal, path.start, path.end};
        const auto source = text(assets, path.literal.c_str());
        const auto input = pipelang::native::lex(source);
        if (input.failure)
            throw Failure{path.literal + ": " + input.failure->message, input.failure->start,
                          input.failure->end, input.failure->code};
        std::size_t cursor = 0;
        try {
            auto result = styles::parseSheet(input.tokens, cursor);
            const auto &next = input.tokens.at(cursor);
            if (result.empty() || next.kind != "eof")
                throw styles::Failure{"expected only style declarations", next.start, next.end};
            return result;
        } catch (const styles::Failure &error) {
            throw styles::Failure{path.literal + ": " + error.message, error.start, error.end};
        }
    }

    /// Move the supplied styles into the import table under the library alias.
    /// The capacity check fails before insertion. A duplicate name can fail after
    /// earlier insertions, so discard the parser on failure instead of retrying.
    void expose(const std::string &alias, styles::StyleSet palettes)
    {
        if (importedStyles_.size() + palettes.size() > 32)
            fail("imported style limit exceeded");
        for (auto &[name, style] : palettes) {
            const auto qualified = alias + "." + name;
            if (!importedStyles_.emplace(qualified, std::move(style)).second)
                fail("duplicate imported style: " + qualified);
        }
    }

    /// Consume leading imports and populate the alias, style and component tables.
    /// Invalid or missing assets and duplicate or excessive imports abort parsing.
    /// The tables may be partially populated on failure.
    void imports(const Json &request)
    {
        while (peek().literal == "use") {
            word("use");
            const auto alias = identifier();
            word("from");
            const auto asset = take("text");
            const auto &path = asset.literal;
            take("semicolon");
            if (!aliases_.insert(alias).second || aliases_.size() > 32)
                fail("duplicate component alias or import limit exceeded");
            if (!request.contains("components") || !request.at("components").is_object() ||
                !request.at("components").contains(path))
                fail("missing verified component library: " + path);
            if (path.ends_with(".pstyle")) {
                expose(alias, sheet(request, asset));
                continue;
            }
            if (request.value("backend", "forgepipe") == "forgepipe")
                fail("packaged components require a native, Qt or HTML view");
            const auto extension = path.rfind('.');
            if (extension == std::string::npos)
                fail("component library requires an explicit format");
            Parser declarations(libraryTokens(text(request.at("components"), path.c_str()),
                path.substr(extension + 1)), manifest_);
            if (const auto reference = declarations.sheetReference()) {
                const auto owner = path.substr(0, path.find('/'));
                if (!reference->literal.starts_with(owner + "/"))
                    fail("a library can forward only its own style sheet");
                expose(alias, sheet(request, *reference));
            }
            expose(alias, styles::parse(declarations.tokens_, declarations.index_));
            declarations.definitions(alias);
            components_.merge(declarations.components_);
            if (components_.size() > 128)
                fail("component limit exceeded");
        }
    }

    Node element(std::size_t depth)
    {
        if (depth > 8 || ++nodes_ > 128)
            fail("view node or depth capacity exceeded");
        Node node;
        node.kind = identifier();
        const Component *component = nullptr;
        if (peek().kind == "dot") {
            take("dot");
            const auto name = node.kind + "." + identifier();
            if (!components_.contains(name) || depth < 2)
                fail("expected an imported component in a form");
            component = &components_.at(name);
            node = component->defaults;
        }
        static const std::set<std::string> kinds = {"Column", "Row", "Label", "Button", "Toggle", "TextField", "PercentStepper"};
        if (!component && !kinds.count(node.kind))
            fail("unsupported control kind");
        const bool container = node.kind == "Column" || node.kind == "Row";
        take("lparen");
        std::set<std::string> properties;
        std::string eventProperty;
        while (peek().kind != "rparen") {
            auto property = identifier();
            if (component && property != "id") {
                if (!component->arguments.contains(property))
                    fail("unknown component argument: " + property);
                property = component->arguments.at(property);
            }
            if (!properties.insert(property).second)
                fail("duplicate control property");
            take("colon");
            if (property == "id") {
                node.identity = take("text").literal;
                if (node.identity.empty() || node.identity.size() > 64)
                    fail("invalid control identity");
                for (char character : node.identity) {
                    if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
                        || (character >= '0' && character <= '9') || character == '_' || character == '-' || character == '.'))
                        fail("invalid control identity");
                }
            } else if (component && property == "target") {
                node.target = take("text").literal;
            } else if (component && property == "describedBy") {
                node.description = take("text").literal;
                if (node.description.empty())
                    fail("description requires a status ID");
            } else if (property == "label" || property == "text") {
                if (container || (!component && node.kind == "TextField"))
                    fail("text property is inactive for this control");
                if (properties.count(property == "label" ? "text" : "label"))
                    fail("duplicate label/text property");
                node.label = take("text").literal;
                if (node.label.size() > 4096)
                    fail("control text byte limit exceeded");
            } else if (property == "sensitive") {
                if (container)
                    fail("sensitive is inactive on layout containers");
                node.sensitive = take("boolean").literal == "true";
            } else if (property == "value") {
                if (container || node.kind == "Button")
                    fail("value property is inactive for this control");
                node.value = read();
            } else if (property == "enabled") {
                if (container)
                    fail("enabled is inactive on layout containers");
                if (peek().kind == "boolean") {
                    node.enabledExpression = take("boolean").literal;
                    node.enabledSource = node.enabledExpression;
                } else {
                    const auto enabled = read();
                    if (enabled.type != "bool")
                        fail("enabled binding requires bool");
                    node.enabledExpression = enabled.expression;
                    node.enabledSource = enabled.sourceExpression;
                }
            } else if (property == "changed" || property == "clicked") {
                const bool editControl = node.kind == "Toggle" || node.kind == "TextField" || node.kind == "PercentStepper";
                if ((property == "clicked" && node.kind != "Button") || (property == "changed" && !editControl))
                    fail("event property is inactive for this control");
                eventProperty = property;
                node.action = action();
            } else if (property == "width" || property == "height") {
                const auto literal = take("integer").literal;
                int number = 0;
                const auto parsed = std::from_chars(literal.data(), literal.data() + literal.size(), number);
                if (parsed.ec != std::errc{} || parsed.ptr != literal.data() + literal.size() || number < 0 || number > 8192)
                    fail("control dimension outside 0..8192");
                if (property == "width")
                    node.width = number;
                else
                    node.height = number;
            } else {
                fail("unknown control property: " + property);
            }
            if (peek().kind != "comma")
                break;
            take("comma");
            if (peek().kind == "rparen")
                fail("trailing property comma is unsupported");
        }
        take("rparen");
        if (component && properties.size() != component->arguments.size() + 1)
            fail("missing component argument");
        if (node.identity.empty() || !identities_.insert(node.identity).second)
            fail("control identities must be explicit and unique");
        const bool editable = node.kind == "Toggle" || node.kind == "TextField" || node.kind == "PercentStepper";
        const auto requiredType = node.kind == "Toggle" ? "bool" : node.kind == "TextField" ? "string" : "int";
        if (editable && (node.value.expression.empty() || node.value.type != requiredType))
            fail("editable control value binding has the wrong scalar type");
        if (node.kind == "Button") {
            if (eventProperty != "clicked" || !node.action.payloadType.empty())
                fail("button requires clicked action with no event payload");
        } else if (editable) {
            if (eventProperty != "changed" || node.action.payloadType != requiredType)
                fail("editable control requires a matching typed changed action");
        } else if (!node.action.method.empty()) {
            fail("control kind does not emit action events");
        }
        if (container) {
            take("lbrace");
            while (peek().kind != "rbrace")
                node.children.push_back(element(depth + 1));
            take("rbrace");
            if (peek().kind == "semicolon")
                take("semicolon");
        } else {
            take("semicolon");
        }
        return node;
    }
};
bool validType(const std::string &type, const std::set<std::string> &names, unsigned depth = 0)
{
    if (depth > 8 || type.size() > 256)
        return false;
    if (scalar(type) || type == "void" || type == "CancellationToken" || names.count(type))
        return true;
    if (type.rfind("Task<", 0) == 0 && type.back() == '>')
        return validType(type.substr(5, type.size() - 6), names, depth + 1);
    if (type.rfind("Result<", 0) == 0 && type.size() > 15 && type.substr(type.size() - 8) == ",string>")
        return validType(type.substr(7, type.size() - 15), names, depth + 1);
    return false;
}
void validateManifest(const Json &manifest)
{
    std::size_t visited = 0;
    const auto rejectUInt32 = [&](const auto& self, const Json& value, unsigned depth) -> void {
        if (depth > 24 || ++visited > 50000)
            throw std::runtime_error("model manifest capacity exceeded");
        if (value.is_object()) {
            for (const auto& [key, child] : value.items()) {
                if ((key == "type" || key == "returnType") && child.is_string()) {
                    const auto type = child.template get<std::string>();
                    std::size_t position = 0;
                    while ((position = type.find("uint32", position)) != std::string::npos) {
                        const auto end = position + 6;
                        const bool startsToken = position == 0 || type[position - 1] == '<' || type[position - 1] == ',';
                        const bool endsToken = end == type.size() || type[end] == '>' || type[end] == ',';
                        if (startsToken && endsToken)
                            throw std::runtime_error("view bindings do not support uint32 values");
                        position = end;
                    }
                }
                self(self, child, depth + 1);
            }
        } else if (value.is_array()) {
            for (const auto& child : value)
                self(self, child, depth + 1);
        }
    };
    rejectUInt32(rejectUInt32, manifest, 0);

    if (manifest.is_object() && manifest.contains("protocol") &&
        manifest.at("protocol") == "pipelang.native-model-manifest.v2")
        throw std::runtime_error("object and source-interface model view transport is not qualified");
    members(manifest, {"protocol", "namespace", "records", "enums", "interfaces", "classes"});
    if (text(manifest, "protocol") != "pipelang.native-model-manifest.v1" || !safeNamespace(text(manifest, "namespace")))
        throw std::runtime_error("unsupported or unsafe model manifest");
    std::set<std::string> types;
    for (const auto *category : {"records", "enums", "interfaces", "classes"}) {
        boundedArray(manifest.at(category));
        for (const auto &item : manifest.at(category)) {
            if (item.contains("constructorOverloads"))
                throw std::runtime_error("view bindings do not support overloaded model constructors");
            if (item.contains("sourceName"))
                throw std::runtime_error("view bindings do not support module or specialized generic declarations");
            if (item.contains("methods") && item.at("methods").is_array()) {
                std::set<std::string> methodNames;
                for (const auto &method : item.at("methods")) {
                    if (method.contains("sourceName"))
                        throw std::runtime_error("view bindings do not support specialized generic methods");
                    if (method.is_object() && method.contains("name") && method.at("name").is_string() &&
                        !methodNames.insert(method.at("name").get<std::string>()).second)
                        throw std::runtime_error("view bindings do not support overloaded model methods");
                }
            }
            const auto name = text(item, "name");
            if (!safeName(name) || !types.insert(name).second)
                throw std::runtime_error("unsafe or duplicate manifest type");
        }
    }
    for (const auto *category : {"records", "enums", "interfaces", "classes"}) {
        boundedArray(manifest.at(category));
        for (const auto &item : manifest.at(category)) {
            const std::string group(category);
            std::set<std::string> memberNames;
            if (group == "records" || group == "classes") {
                members(item, group == "records" ? std::set<std::string>{"name", "fields"}
                    : std::set<std::string>{"name", "fields", "methods", "constructor"});
                boundedArray(item.at("fields"));
                for (const auto &field : item.at("fields")) {
                    members(field, {"name", "type"});
                    if (!safeName(text(field, "name")) || !memberNames.insert(text(field, "name")).second)
                        throw std::runtime_error("unsafe or duplicate manifest field");
                    if (!validType(text(field, "type"), types))
                        throw std::runtime_error("unknown manifest field type");
                }
            }
            if (group == "classes") {
                const auto &constructor = item.at("constructor");
                members(constructor, {"parameters"});
                boundedArray(constructor.at("parameters"));
                std::set<std::string> parameters;
                for (const auto &parameter : constructor.at("parameters")) {
                    members(parameter, {"name", "type"});
                    if (!safeName(text(parameter, "name")) || !parameters.insert(text(parameter, "name")).second)
                        throw std::runtime_error("unsafe or duplicate manifest constructor parameter");
                    if (!validType(text(parameter, "type"), types) || text(parameter, "type") == "void")
                        throw std::runtime_error("unknown manifest constructor parameter type");
                }
            }
            if (group == "classes" || group == "interfaces") {
                if (group == "interfaces")
                    members(item, {"name", "methods"});
                boundedArray(item.at("methods"));
                for (const auto &method : item.at("methods")) {
                    members(method, {"name", "returnType", "parameters", "async", "pure"});
                    if (!safeName(text(method, "name")) || !memberNames.insert(text(method, "name")).second
                        || !method.at("async").is_boolean() || !method.at("pure").is_boolean())
                        throw std::runtime_error("unsafe, duplicate or malformed manifest method");
                    if (!validType(text(method, "returnType"), types))
                        throw std::runtime_error("unknown manifest return type");
                    boundedArray(method.at("parameters"));
                    std::set<std::string> parameters;
                    for (const auto &parameter : method.at("parameters")) {
                        members(parameter, {"name", "type"});
                        if (!safeName(text(parameter, "name")) || !parameters.insert(text(parameter, "name")).second)
                            throw std::runtime_error("unsafe or duplicate manifest parameter");
                        if (!validType(text(parameter, "type"), types) || text(parameter, "type") == "void")
                            throw std::runtime_error("unknown manifest parameter type");
                    }
                }
            }
            if (group == "enums") {
                members(item, {"name", "values"});
                boundedArray(item.at("values"));
                std::set<std::string> values;
                for (const auto &value : item.at("values")) {
                    if (!value.is_string() || !safeName(value.get<std::string>()) || !values.insert(value.get<std::string>()).second)
                        throw std::runtime_error("unsafe or duplicate enum value");
                }
            }
        }
    }
}
}
Json decode(const std::string &input)
{
    std::vector<std::set<std::string>> keys;
    std::size_t nodes = 0;
    return Json::parse(input, [&](int depth, Json::parse_event_t event, Json &value) {
        using Event = Json::parse_event_t;
        if (depth > 24 || ++nodes > 50000)
            throw std::runtime_error("request JSON capacity exceeded");
        if (event == Event::object_start)
            keys.emplace_back();
        if (event == Event::key && (keys.empty() || !keys.back().insert(value.get<std::string>()).second))
            throw std::runtime_error("duplicate JSON member");
        if (event == Event::object_end)
            keys.pop_back();
        return true;
    });
}
Json compile(const Json &request)
{
    try {
        if (request.contains("source_kind"))
            return Parser::convertLibrary(request);
        members(request, {"protocol", "source", "model_manifest", "model_header"}, {"namespace", "style_inspection", "source_format", "backend", "components", "convert_to"});
        const auto backend = request.contains("backend") ? text(request, "backend") : "forgepipe";
        if (backend != "forgepipe" && backend != "native" && backend != "qt" && backend != "html")
            throw std::runtime_error("unknown view backend");
        const bool inspectStyle = request.contains("style_inspection");
        if (inspectStyle && text(request, "style_inspection") != styleDescriptorProtocol)
            throw std::runtime_error("unsupported style inspection protocol");
        if (text(request, "protocol") != "pipelang.native-model-view.v1")
            throw std::runtime_error("unsupported model-view protocol");
        const auto source = text(request, "source");
        const auto sourceFormat = request.contains("source_format") ? text(request, "source_format") : "pview";
        if (sourceFormat != "pview" && sourceFormat != "pxml")
            throw std::runtime_error("source_format must be pview or pxml");
        validateManifest(request.at("model_manifest"));
        const auto nameSpace = request.contains("namespace") ? text(request, "namespace") : "pipelang_models";
        if (!safeNamespace(nameSpace) || nameSpace != text(request.at("model_manifest"), "namespace"))
            throw std::runtime_error("namespace must safely match model manifest");
        const auto header = text(request, "model_header");
        if (header.empty() || header.size() > 256 || header.front() == '/' || header.find("..") != std::string::npos)
            throw std::runtime_error("model_header must be a safe relative include");
        for (char character : header) {
            if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
                || (character >= '0' && character <= '9') || character == '_' || character == '-' || character == '.' || character == '/'))
                throw std::runtime_error("model_header contains unsafe characters");
        }
        const auto lexed = sourceFormat == "pxml" ? XmlViewParser(source).parse() : pipelang::native::lex(source);
        if (lexed.failure) {
            if (sourceFormat == "pxml") {
                return {{"protocol", "pipelang.native-model-view.v1"}, {"ok", false},
                    {"diagnostics", Json::array({{{"code", lexed.failure->code}, {"message", lexed.failure->message},
                        {"start", lexed.failure->start}, {"end", lexed.failure->end}}})}};
            }
            throw Failure{lexed.failure->message, lexed.failure->start, lexed.failure->end};
        }
        Parser parser(lexed.tokens, request.at("model_manifest"));
        const auto view = parser.parse(nameSpace, header, request);
        const auto adapter = backend == "forgepipe" ? emit(view) : emitButton(view, backend, request.at("model_manifest"));
        Json response = {{"protocol", "pipelang.native-model-view.v1"}, {"ok", true}, {"header", adapter},
            {"manifest", {{"protocol", "pipelang.native-model-view-manifest.v1"}, {"name", view.name},
                {"adapter", view.name + "Adapter"}, {"model", view.model}, {"namespace", nameSpace}}}};
        if (backend == "html")
            response["pipe_source"] = emitHtmlSource(view);
        if (inspectStyle)
            response["style_descriptor"] = styleDescriptor(view);
        if (request.contains("convert_to")) {
            const auto target = text(request, "convert_to");
            if (target == sourceFormat || (target != "pxml" && target != "pview"))
                throw std::runtime_error("convert_to must select the other typed view format");
            const auto converted = target == "pxml" ? conversion::XmlWriter(lexed.tokens).write()
                                                     : conversion::declarative(lexed.tokens);
            if (converted.size() > 65536)
                throw std::runtime_error("converted view exceeds 65536 bytes");
            auto check = request;
            check.erase("convert_to");
            check["source_format"] = target;
            check["source"] = converted;
            if (compile(check) != response)
                throw std::runtime_error("converted view did not reproduce the selected compiler outputs");
            response["converted_source"] = converted;
        }
        return response;
    } catch (const styles::Failure &failure) {
        return {{"protocol", "pipelang.native-model-view.v1"}, {"ok", false},
            {"diagnostics", Json::array({{{"code", "PMV2001"}, {"message", failure.message},
                {"start", failure.start}, {"end", failure.end}}})}};
    } catch (const Failure &failure) {
        return {{"protocol", "pipelang.native-model-view.v1"}, {"ok", false},
            {"diagnostics", Json::array({{{"code", failure.code}, {"message", failure.message},
                {"start", failure.start}, {"end", failure.end}}})}};
    }
}
}
