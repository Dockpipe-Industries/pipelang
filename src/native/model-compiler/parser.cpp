// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../support/profiling/CompilerProfile.hpp"
#include "syntax.hpp"
#include "DocumentationTarget.hpp"
#include "CInteropSyntax.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <charconv>
#include <pipelang/model/collection.hpp>
#include <utility>

namespace pipelang::models {

std::string Type::text() const {
    if (!sourceName.empty())
        return sourceName;
    std::string result = name;
    if (!arguments.empty()) {
        result += '<';
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            if (index != 0)
                result += ',';
            result += arguments[index].text();
        }
        if (fixedExtent)
            result += ',' + std::to_string(*fixedExtent);
        result += '>';
    }
    return result;
}

namespace {

std::string nullableDisplayName(std::string identity) {
    auto start = identity.find("Optional<");
    while (start != std::string::npos && start != 0) {
        const auto previous = static_cast<unsigned char>(identity[start - 1]);
        if (!std::isalnum(previous) && previous != '_')
            break;
        start = identity.find("Optional<", start + 1);
    }
    if (start == std::string::npos)
        return identity;
    const auto opening = start + std::string("Optional").size();
    unsigned depth = 0;
    for (auto end = opening; end < identity.size(); ++end) {
        if (identity[end] == '<') {
            ++depth;
        } else if (identity[end] == '>' && --depth == 0) {
            const auto payload = nullableDisplayName(identity.substr(opening + 1, end - opening - 1));
            const auto remaining = nullableDisplayName(identity.substr(end + 1));
            return identity.substr(0, start) + payload + "?" + remaining;
        }
    }
    return identity;
}

} // namespace

std::string Type::displayText() const {
    if (name == "$null")
        return "null";
    if (name == "Optional" && arguments.size() == 1)
        return arguments[0].displayText() + "?";
    std::string result = nullableDisplayName(sourceName.empty() ? name : sourceName);
    if (!arguments.empty()) {
        result += '<';
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            if (index != 0)
                result += ',';
            result += arguments[index].displayText();
        }
        if (fixedExtent)
            result += ',' + std::to_string(*fixedExtent);
        result += '>';
    }
    return result;
}

namespace {

class Parser {
public:
    Parser(std::vector<native::Token> tokens, bool objectSyntax, std::size_t parameterLimit,
           bool projectSyntax = false, std::size_t memberLimit = authoredMemberLimit,
           unsigned typeNestingLimit = authoredTypeNestingLimit)
        : tokens_(std::move(tokens)), objectSyntax_(objectSyntax), parameterLimit_(parameterLimit),
          projectSyntax_(projectSyntax), memberLimit_(memberLimit), typeNestingLimit_(typeNestingLimit) {}
    std::string standaloneIdentifier() {
        const auto result = identifier();
        if (!atEnd())
            fail("expected one identifier");
        return result;
    }
    DocumentationTarget documentationTarget() {
        DocumentationTarget target;
        target.name = qualifiedName();
        target.typeParameters = typeParameters();
        if (take("(")) {
            target.parameters.emplace();
            if (!is(")")) {
                do {
                    if (target.parameters->size() == parameterLimit_)
                        fail("documentation reference parameter limit exceeded");
                    target.parameters->push_back(type());
                } while (take(","));
            }
            expect(")");
        }
        if (!atEnd())
            fail("unexpected token in documentation reference");
        return target;
    }
    Program moduleHeader() {
        Program result;
        result.tokenCount = tokens_.size();
        if (take("module")) {
            result.module = qualifiedName();
            expect(";");
        }
        while (take("import")) {
            result.importOffsets.push_back(current().start);
            result.imports.push_back(qualifiedName());
            expect(";");
        }
        if (projectSyntax_) {
            if (result.module.size() > 192)
                fail("project module identity exceeds 192 bytes");
            for (const auto& dependency : result.imports) {
                if (dependency.size() > 192)
                    fail("project import identity exceeds 192 bytes");
            }
        }
        return result;
    }
    CInteropSource cInterop() {
        cInteropSyntax_ = true;
        CInteropSource result;
        auto header = moduleHeader();
        if (header.module.empty() || !header.imports.empty())
            fail("C interop requires an explicit module without PipeLang imports");
        expect("extern");
        expect("C");
        expect("{");
        while (!take("}")) {
            if (take("include")) {
                if (current().kind != "text")
                    fail("expected a quoted C header path");
                result.headers.push_back(current().literal);
                advance();
            } else if (take("opaque")) {
                result.opaqueTypes.push_back(identifier());
            } else if (take("enum")) {
                result.enumTypes.push_back(identifier());
            } else if (take("layout")) {
                CInteropLayout layout{};
                layout.offset = current().start;
                layout.name = identifier();
                expect("(");
                layout.size = cInteropExtent(4096);
                expect(",");
                layout.alignment = cInteropExtent(64);
                expect(")");
                expect("{");
                while (!take("}")) {
                    CInteropField field{};
                    field.declaration.offset = current().start;
                    field.declaration.type = type();
                    field.declaration.name = memberIdentifier();
                    if (take("[")) {
                        field.arrayLength = cInteropExtent(4096);
                        if (!field.arrayLength)
                            fail("C array field requires a positive length");
                        expect("]");
                        field.arrayMember = field.declaration.name;
                        if (take("from")) {
                            field.arrayMember = memberIdentifier();
                            while (take(".")) {
                                field.arrayMember += "." + memberIdentifier();
                                if (field.arrayMember.size() > 192)
                                    fail("C array field path exceeds 192 bytes");
                            }
                        }
                    }
                    expect("=");
                    field.byteOffset = cInteropExtent(4096);
                    expect(";");
                    layout.fields.push_back(std::move(field));
                }
                result.layouts.push_back(std::move(layout));
                continue;
            } else if (take("constant")) {
                const auto offset = current().start;
                auto constantType = type();
                result.constants.push_back(Field{std::move(constantType), identifier(), true, offset});
            } else {
                CInteropImport import;
                if (take("acquire"))
                    import.release = identifier();
                else
                    import.releases = take("release");
                auto& method = import.declaration;
                method.offset = current().start;
                method.result = type();
                method.name = identifier();
                expect("(");
                if (!take(")")) {
                    do {
                        const auto offset = current().start;
                        auto parameterType = type();
                        method.parameters.push_back(Field{std::move(parameterType), identifier(), true, offset});
                        if (method.parameters.size() > parameterLimit_)
                            fail("C import parameter limit exceeded");
                    } while (take(","));
                    expect(")");
                }
                if (!import.release.empty() && method.result.name != "void") {
                    expect("succeeds");
                    if (!is("==") && !is("!="))
                        fail("C acquisition status requires == or !=");
                    import.successOperator = current().literal;
                    advance();
                    import.successValue = expression();
                } else if (import.releases && take("identifies")) {
                    expect("(");
                    import.resourceKey = identifier();
                    expect(")");
                }
                result.imports.push_back(std::move(import));
            }
            expect(";");
        }

        result.program = program();
        if (!result.program.module.empty() || !result.program.imports.empty())
            fail("C interop module and imports must precede the C declarations");
        result.program.module = std::move(header.module);
        return result;
    }

    std::size_t cInteropExtent(std::size_t limit) {
        if (current().kind != "integer")
            fail("expected a C interop size, alignment or offset literal");
        std::size_t result = 0;
        const auto& literal = current().literal;
        const auto parsed = std::from_chars(literal.data(), literal.data() + literal.size(), result);
        if (parsed.ec != std::errc{} || parsed.ptr != literal.data() + literal.size() || result > limit)
            fail("C interop size, alignment or offset exceeds its limit");
        advance();
        return result;
    }

    Program program() {
        auto result = moduleHeader();
        while (!atEnd()) {
            const auto startOffset = current().start;
            expect("public");
            if (is("composition")) {
                if (!projectSyntax_)
                    fail("composition declarations require the project source profile");
                if (budgetExceeded(result.declarations.size(), result.compositions.size(),
                                   resourceBudget().declarations - 1))
                    fail("declaration resource budget exceeded; configure declarations");
                result.compositions.push_back(composition(result.module));
                continue;
            }
            Declaration declaration;
            declaration.startOffset = startOffset;
            declaration.offset = current().start;
            if (projectSyntax_ && take("json")) {
                expect("(");
                declaration.jsonNaming = identifier();
                if (declaration.jsonNaming != "identity" && declaration.jsonNaming != "snake_case")
                    fail("expected JSON naming policy identity or snake_case");
                expect(")");
                declaration.offset = current().start;
            }
            declaration.modelDeclared = projectSyntax_ && take("model");
            declaration.sourceInterface = take("source");
            declaration.kind = current().literal;
            if (declaration.kind != "Class" && declaration.kind != "Record" &&
                declaration.kind != "Enum" && declaration.kind != "Interface")
                fail("expected Class, Record, Enum or Interface");
            advance();
            if (!declaration.jsonNaming.empty() && declaration.kind != "Record")
                fail("json modifier requires Record");
            if (declaration.modelDeclared && declaration.kind != "Class")
                fail("model modifier requires Class");
            if (declaration.sourceInterface && declaration.kind != "Interface")
                fail("source modifier requires Interface");
            declaration.nameOffset = current().start;
            declaration.name = identifier();
            declaration.module = result.module;
            declaration.typeParameters = typeParameters();
            if (take(":")) {
                if (declaration.kind != "Class" && !declaration.sourceInterface)
                    fail("only Class or source Interface declarations accept source interface bases");
                do {
                    declaration.interfaces.push_back(type());
                } while (take(","));
            }
            expect("{");
            if (declaration.kind == "Enum") {
                do {
                    declaration.enumValueOffsets.push_back(current().start);
                    declaration.values.push_back(identifier());
                } while (take(",") && !is("}"));
            } else {
                while (!is("}")) {
                    member(declaration);
                    if (declaration.fields.size() + declaration.constants.size() +
                        declaration.methods.size() > memberLimit_)
                        fail("member limit exceeded");
                }
            }
            expect("}");
            declaration.endOffset = tokens_.at(position_ - 1).end;
            if (budgetExceeded(result.declarations.size(), result.compositions.size(),
                               resourceBudget().declarations - 1))
                fail("declaration resource budget exceeded; configure declarations");
            result.declarations.push_back(std::move(declaration));
        }
        result.expressionCount = expressionCount_;
        return result;
    }
private:
    CompositionDeclaration composition(const std::string& module) {
        CompositionDeclaration result;
        result.offset = current().start;
        result.module = module;
        expect("composition");
        result.name = identifier();
        expect("{");
        while (!take("}")) {
            const auto offset = current().start;
            if (take("include")) {
                result.includes.push_back({qualifiedName(), offset});
            } else if (take("export")) {
                result.exportOffsets.push_back(offset);
                result.exports.push_back(type());
            } else if (take("cleanup")) {
                result.cleanupContracts.push_back(compositionSelector(offset));
            } else {
                CompositionRegistration registration;
                registration.offset = offset;
                if (take("singleton")) {
                    registration.lifetime = ServiceLifetime::Singleton;
                } else if (take("scoped")) {
                    registration.lifetime = ServiceLifetime::Scoped;
                } else if (take("transient")) {
                    registration.lifetime = ServiceLifetime::Transient;
                } else {
                    fail("expected singleton, scoped, transient, include, export or cleanup");
                }
                registration.borrowed = take("input");
                if (registration.borrowed && registration.lifetime == ServiceLifetime::Transient)
                    throw Diagnostic("composition inputs require singleton or scoped lifetime guarantees", offset);
                registration.service = type();
                if (!registration.borrowed) {
                    expect("=");
                    if (take("factory"))
                        registration.factory = compositionSelector(offset);
                    else
                        registration.implementation = type();
                }
                result.registrations.push_back(std::move(registration));
            }
            expect(";");
        }
        return result;
    }

    CompositionMethodSelector compositionSelector(std::size_t offset) {
        const auto name = qualifiedName();
        const auto separator = name.rfind('.');
        if (separator == std::string::npos)
            throw Diagnostic("composition method selector requires Type.Method", offset);
        return {Type{name.substr(0, separator), {}}, name.substr(separator + 1), offset};
    }

    const native::Token& current() const { return tokens_.at(position_); }
    bool atEnd() const { return current().kind == "eof"; }
    bool is(const std::string& value) const {
        return !current().isTextSegment() && current().literal == value;
    }
    void advance() {
        if (atEnd())
            fail("unexpected end of source");
        ++position_;
    }
    bool take(const std::string& value) {
        if (!is(value))
            return false;
        advance();
        return true;
    }
    void expect(const std::string& value) {
        if (!take(value))
            fail("expected '" + value + "'");
    }
    [[noreturn]] void fail(const std::string& message) const {
        throw Diagnostic(message, current().start);
    }
    std::string memberIdentifier() {
        // C fields can share names with PipeLang directives and numeric types.
        // Ordinary declarations and C++ keywords still use the strict path.
        if (cInteropSyntax_ && current().kind == "identifier" &&
            (is("module") || is("import") || is("float32") || is("uint32"))) {
            const auto name = current().literal;
            advance();
            return name;
        }
        return identifier();
    }

    std::string identifier() {
        if (current().kind != "identifier")
            fail("expected identifier");
        std::string value = current().literal;
        static const std::set<std::string> reserved = {
            "alignas", "alignof", "and", "asm", "auto", "bitand", "bitor", "bool",
            "break", "case", "catch", "char", "class", "compl", "concept", "const",
            "consteval", "constexpr", "constinit", "const_cast", "continue", "co_await",
            "co_return", "co_yield", "decltype", "default", "delete", "do", "double",
            "dynamic_cast", "else", "enum", "explicit", "export", "extern", "false",
            "float", "float32", "uint32", "for", "friend", "goto", "if", "inline", "int", "long", "mutable",
            "namespace", "new", "noexcept", "not", "null", "nullptr", "operator", "or", "private",
            "protected", "public", "register", "reinterpret_cast", "requires", "return",
            "short", "signed", "sizeof", "static", "static_assert", "static_cast", "struct",
            "string", "switch", "template", "this", "thread_local", "throw", "true", "try", "typedef",
            "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile",
            "wchar_t", "while", "xor", "not_eq", "and_eq", "or_eq", "xor_eq",
            "char8_t", "char16_t", "char32_t", "std", "pipelang",
            "State", "snapshot", "poll", "pending", "foreach", "in", "finally", "parallel", "module", "import", "lock"
        };
        if (value.size() > 96 || (value.starts_with('_') || value.starts_with("pl_")) || value.find("__") != std::string::npos ||
            reserved.contains(value) || (objectSyntax_ && (value == "base" || value == "override")))
            fail("identifier is reserved or exceeds the identifier limit");
        advance();
        return value;
    }
    std::string qualifiedName() {
        std::string result = identifier();
        while (take("."))
            result += "." + identifier();
        return result;
    }
    std::vector<std::string> typeParameters() {
        std::vector<std::string> result;
        if (!take("<"))
            return result;
        do {
            result.push_back(identifier());
            if (result.size() > 12)
                fail("generic parameter limit exceeded");
        } while (take(","));
        expect(">");
        return result;
    }
    unsigned typeNesting(const Type& value) const {
        unsigned nesting = 0;
        for (const auto& argument : value.arguments) {
            const auto child = 1 + typeNesting(argument);
            if (child > nesting)
                nesting = child;
        }
        return nesting;
    }
    Type type(unsigned depth = 0) {
        if (depth > typeNestingLimit_)
            fail("type nesting limit exceeded");
        if (current().kind != "identifier")
            fail("expected type");
        if (is("Optional"))
            fail("Optional<T> source syntax has been replaced by T?");
        Type result{current().literal, {}};
        advance();
        while (result.name != "string" && result.name != "ByteBuffer" && result.name != "CancellationToken" && result.name != "uint32" && result.name != "int" && result.name != "float" && result.name != "float32" && !isSynchronizationHandle(result.name) && result.name != "ContextOwner" && result.name != "CancellationCallback" && result.name != "CapturedException" && take("."))
            result.name += "." + identifier();
        if (take("<")) {
            if (result.name == "FixedArray") {
                result.arguments.push_back(type(depth + 1));
                expect(",");
                if (current().kind != "integer")
                    fail("FixedArray extent requires an integer literal between 0 and 4096");
                std::size_t extent = 0;
                const auto& literal = current().literal;
                const auto parsed = std::from_chars(literal.data(), literal.data() + literal.size(), extent);
                if (parsed.ec != std::errc{} || parsed.ptr != literal.data() + literal.size() ||
                    extent > pipelang::model::maximumListElements)
                    fail("FixedArray extent requires an integer literal between 0 and 4096");
                result.fixedExtent = extent;
                advance();
            } else {
                do {
                    result.arguments.push_back(type(depth + 1));
                } while (take(","));
            }
            expect(">");
        }
        unsigned nullableDepth = depth;
        while (take("?")) {
            if (++nullableDepth > typeNestingLimit_)
                fail("type nesting limit exceeded");
            result = Type{"Optional", {std::move(result)}};
            if (depth + typeNesting(result) > typeNestingLimit_)
                fail("type nesting limit exceeded");
        }
        return result;
    }
    void member(Declaration& declaration) {
        const auto offset = current().start;
        bool visible = true;
        const bool protectedMember = objectSyntax_ && take("protected");
        if (protectedMember || take("private"))
            visible = false;
        else if (declaration.kind != "Interface")
            expect("public");
        else
            take("public");
        if (take("const")) {
            if (declaration.kind != "Class" || !declaration.typeParameters.empty())
                fail("const declarations require a nongeneric class");
            auto constantType = type();
            const auto nameOffset = current().start;
            const auto name = identifier();
            expect("=");
            auto initializer = expression();
            expect(";");
            declaration.constants.push_back({std::move(constantType), name, visible, offset,
                std::move(initializer), protectedMember, declaration.name});
            declaration.constants.back().nameOffset = nameOffset;
            declaration.constants.back().endOffset = tokens_.at(position_ - 1).end;
            return;
        }
        const bool staticMethod = take("static");
        const bool virtualMethod = objectSyntax_ && take("virtual");
        const bool overrideMethod = objectSyntax_ && take("override");
        const bool pure = take("pure");
        const bool asynchronous = take("async");
        Method method;
        method.visible = visible;
        method.staticMethod = staticMethod;
        method.protectedMember = protectedMember;
        method.virtualMethod = virtualMethod;
        method.overrideMethod = overrideMethod;
        method.pure = pure;
        method.asynchronous = asynchronous;
        method.offset = offset;
        if (is(declaration.name) && tokens_.at(position_ + 1).literal == "(") {
            method.nameOffset = current().start;
            method.name = identifier();
            method.constructor = true;
            method.result = {"void", {}};
        } else {
            method.result = type();
            method.nameOffset = current().start;
            method.name = identifier();
        }
        method.typeParameters = typeParameters();
        if (!take("(")) {
            if (!method.typeParameters.empty())
                fail("generic fields are not supported");
            if (staticMethod || pure || asynchronous || virtualMethod || overrideMethod || method.constructor || declaration.kind == "Interface")
                fail("invalid field declaration");
            std::optional<std::string> jsonWireName;
            if (!declaration.jsonNaming.empty() && take("json")) {
                expect("(");
                if (current().kind != "text")
                    fail("expected a JSON wire-name string");
                jsonWireName = current().literal;
                advance();
                expect(")");
            }
            Expr initializer;
            if (take("="))
                initializer = expression();
            expect(";");
            declaration.fields.push_back({method.result, method.name, visible, offset, initializer, protectedMember, {}});
            declaration.fields.back().jsonWireName = std::move(jsonWireName);
            declaration.fields.back().nameOffset = method.nameOffset;
            declaration.fields.back().endOffset = tokens_.at(position_ - 1).end;
            return;
        }
        if (!is(")")) {
            do {
                auto parameterType = type();
                const auto parameterOffset = current().start;
                auto name = identifier();
                method.parameters.push_back({std::move(parameterType), std::move(name), true, parameterOffset});
                if (method.parameters.size() > parameterLimit_)
                    fail("parameter limit exceeded");
            } while (take(","));
        }
        expect(")");
        std::set<std::string> constrained;
        while (take("where")) {
            const auto parameter = identifier();
            if (std::find(method.typeParameters.begin(), method.typeParameters.end(), parameter) ==
                method.typeParameters.end())
                fail("where requires a method type parameter");
            if (!constrained.insert(parameter).second)
                fail("duplicate where clause");
            expect(":");
            do {
                if (method.constraints.size() >= parameterLimit_)
                    fail("method constraint limit exceeded");
                const auto offset = current().start;
                method.constraints.push_back({Type{parameter, {}}, type(), offset});
            } while (take(","));
        }
        if (objectSyntax_ && take(":")) {
            if (!method.constructor)
                fail("only constructors accept a base initializer");
            expect("base");
            expect("(");
            std::vector<Expr> arguments{make("name", "base", offset)};
            if (!is(")")) {
                do {
                    arguments.push_back(expression());
                } while (take(","));
            }
            expect(")");
            method.baseConstructor = make("call", "", offset, std::move(arguments));
        }
        method.bodyOffset = current().start;
        if (declaration.kind == "Interface") {
            if (take("intrinsic")) {
                if (!declaration.sourceInterface || declaration.typeParameters.size() != 1 ||
                    !method.pure || method.staticMethod || method.asynchronous ||
                    method.result != Type{"bool", {}} || method.parameters.size() != 1 ||
                    method.parameters.front().type != Type{declaration.typeParameters.front(), {}})
                    fail("intrinsic comparison requires a pure bool source method with one type parameter operand");
                if (!is("==") && !is("!="))
                    fail("unsupported intrinsic comparison operator");
                method.primitiveOperator = current().literal;
                advance();
            }
            expect(";");
            method.asynchronous = method.result.name == "Task";
        } else if (take("=>")) {
            Statement statement;
            statement.kind = "return";
            statement.offset = current().start;
            statement.expression = expression();
            expect(";");
            method.body.push_back(std::move(statement));
        } else {
            method.body = block();
        }
        method.endOffset = tokens_.at(position_ - 1).end;
        declaration.methods.push_back(std::move(method));
    }
    std::vector<Statement> block() {
        if (++blockDepth_ > 48)
            fail("block nesting limit exceeded");
        expect("{");
        std::vector<Statement> result;
        while (!is("}"))
            result.push_back(statement());
        expect("}");
        --blockDepth_;
        return result;
    }
    Statement statement() {
        auto result = parsedStatement();
        result.endOffset = tokens_.at(position_ - 1).end;
        return result;
    }

    Statement switchArm(const std::string& subject) {
        Statement arm;
        arm.offset = current().start;
        const auto property = [&](const std::string& name) {
            return make("member", name, arm.offset, {make("name", subject, arm.offset)});
        };

        if (take("null")) {
            arm.kind = "null";
        } else {
            const auto tag = identifier();
            if (is(".")) {
                arm.kind = "enum_case";
                auto label = make("name", tag, arm.offset);
                unsigned depth = 0;
                while (take(".")) {
                    if (++depth > 96)
                        fail("enum pattern nesting limit exceeded");
                    const auto offset = current().start;
                    label = make("member", identifier(), offset, {label});
                }
                arm.expression = make("binary", "==", arm.offset, {make("name", subject, arm.offset), label});
            } else {
                if (tag != "some" && tag != "Success" && tag != "Failure" && tag != "Cancelled")
                    fail("expected a nullable pattern, Result case or qualified enum member");
                arm.kind = tag;
                arm.expression = property(tag == "some" ? "HasValue" : "Is" + tag);
                if (tag == "some" || is("(")) {
                    expect("(");
                    Statement payload;
                    payload.kind = "local";
                    payload.patternLocal = PatternLocal::Payload;
                    payload.offset = arm.offset;
                    payload.nameOffset = current().start;
                    payload.name = identifier();
                    expect(")");
                    payload.endOffset = current().start;
                    payload.expression = property(tag == "some" || tag == "Success" ? "Value" : "Error");
                    arm.body.push_back(std::move(payload));
                }
            }
        }
        expect(":");
        while (!is("case") && !is("}"))
            arm.body.push_back(statement());
        arm.endOffset = current().start;
        return arm;
    }

    Statement switchStatement(std::size_t offset) {
        // The reserved name cannot collide with a source identifier. Capture
        // once before testing any tag, including for effectful expressions.
        Statement subject;
        subject.kind = "local";
        subject.patternLocal = PatternLocal::Subject;
        subject.name = "pl_match_" + std::to_string(offset);
        expect("(");
        subject.offset = current().start;
        subject.expression = expression();
        expect(")");
        subject.endOffset = current().start;

        Statement cases;
        cases.kind = "switch";
        cases.name = subject.name;
        cases.offset = offset;
        expect("{");
        while (!is("}")) {
            expect("case");
            cases.body.push_back(switchArm(subject.name));
        }
        cases.endOffset = current().end;
        expect("}");

        Statement scope;
        scope.kind = "block";
        scope.offset = offset;
        scope.body.push_back(std::move(subject));
        scope.body.push_back(std::move(cases));
        return scope;
    }

    Statement parsedStatement() {
        struct DepthGuard {
            unsigned& depth;
            ~DepthGuard() { --depth; }
        };
        if (++statementDepth_ > 48)
            fail("statement nesting limit exceeded");
        DepthGuard depthGuard{statementDepth_};
        Statement result;
        result.offset = current().start;
        if (cInteropSyntax_ && take("using")) {
            const bool lease = take("lease");
            result.kind = lease ? "native_lease" : "native_using";
            expect("(");
            if (lease) {
                result.name = identifier();
                expect(",");
            }
            result.initialization.push_back(simpleStatement(")", true));
            result.body = block();
            expect("finally");
            result.cleanup = block();
            return result;
        }
        if (cInteropSyntax_ && take("borrow")) {
            result.kind = "native_borrow";
            expect("(");
            result.type = type();
            result.name = identifier();
            expect("=");
            result.expression = expression();
            if (result.type.name == "View") {
                expect(",");
                result.target = expression();
                expect(",");
                result.type.fixedExtent = cInteropExtent(4096);
            } else if (take("when")) {
                result.target = expression();
            }
            expect(")");
            result.body = block();
            return result;
        }
        if (take("lock")) {
            result.kind = "lock";
            expect("(");
            result.expression = expression();
            expect(")");
            result.body = is("{") ? block() : std::vector<Statement>{statement()};
            return result;
        }
        if (is("try") && position_ + 1 < tokens_.size() && tokens_[position_ + 1].literal == "{") {
            advance();
            result.kind = "try";
            result.body = block();
            if (take("catch")) {
                expect("(");
                result.type = type();
                result.nameOffset = current().start;
                result.name = identifier();
                expect(")");
                result.alternative = block();
            }
            if (take("finally")) {
                result.hasFinally = true;
                result.cleanup = block();
            }
            if (result.name.empty() && !result.hasFinally)
                fail("try requires catch or finally");
            return result;
        }
        if (take("throw")) {
            result.kind = "throw";
            if (!is(";"))
                result.expression = expression();
            expect(";");
            return result;
        }
        if (is("break") || is("continue")) {
            result.kind = current().literal;
            advance();
            expect(";");
            return result;
        }
        if (take("while")) {
            result.kind = "while";
            expect("(");
            result.expression = expression();
            expect(")");
            result.body = is("{") ? block() : std::vector<Statement>{statement()};
            return result;
        }
        if (take("for")) {
            result.kind = "for";
            expect("(");
            if (!take(";"))
                result.initialization.push_back(simpleStatement(";", true));
            result.expression = is(";") ? make("boolean", "true", current().start) : expression();
            expect(";");
            if (!take(")"))
                result.iteration.push_back(simpleStatement(")", false));
            result.body = is("{") ? block() : std::vector<Statement>{statement()};
            return result;
        }
        const bool parallel = take("parallel");
        if (parallel && !is("foreach"))
            fail("parallel requires foreach");
        if (take("foreach")) {
            result.kind = parallel ? "parallel_foreach" : "foreach";
            expect("(");
            if (!take("var"))
                result.type = type();
            result.nameOffset = current().start;
            result.name = identifier();
            expect("in");
            result.expression = expression();
            expect(")");
            result.body = is("{") ? block() : std::vector<Statement>{statement()};
            return result;
        }
        if (is("{")) {
            result.kind = "block";
            result.body = block();
            return result;
        }
        if (take("switch"))
            return switchStatement(result.offset);
        if (take("if")) {
            result.kind = "if";
            expect("(");
            result.expression = expression();
            expect(")");
            result.body = is("{") ? block() : std::vector<Statement>{statement()};
            if (take("else")) {
                if (is("if"))
                    result.alternative.push_back(statement());
                else
                    result.alternative = is("{") ? block() : std::vector<Statement>{statement()};
            }
            return result;
        }
        if (take("return")) {
            result.kind = "return";
            if (!is(";"))
                result.expression = expression();
            expect(";");
            return result;
        }
        return simpleStatement(";", true);
    }
    Statement simpleStatement(const std::string& delimiter, bool allowLocal) {
        Statement result;
        result.offset = current().start;
        if (is("var") && tokens_.at(position_ + 1).kind == "identifier") {
            advance();
            if (!allowLocal)
                fail("var declarations are not allowed in this statement context");

            result.kind = "local";
            result.nameOffset = current().start;
            result.name = identifier();
            if (!take("="))
                fail("var local declarations require an initializer");

            result.expression = expression();
            expect(delimiter);
            return result;
        }

        const auto savedPosition = position_;
        if (allowLocal && current().kind == "identifier" && current().literal != "await") {
            // Type declarations are syntactically distinguished by a following
            // identifier. A speculative read never changes the expression AST.
            try {
                Type possibleType = type();
                if (current().kind == "identifier") {
                    Statement local;
                    local.offset = result.offset;
                    local.kind = "local";
                    local.type = std::move(possibleType);
                    local.nameOffset = current().start;
                    local.name = identifier();
                    expect("=");
                    local.expression = expression();
                    expect(delimiter);
                    return local;
                }
            } catch (const Diagnostic&) {
                // Reparse as an expression for the owning diagnostic.
            }
            position_ = savedPosition;
        }
        result.target = expression();
        if (take(delimiter)) {
            result.kind = "expression";
            result.expression = result.target;
            result.target.reset();
            return result;
        }
        expect("=");
        result.kind = "assign";
        result.expression = expression();
        expect(delimiter);
        return result;
    }
    static int precedence(const std::string& value) {
        if (value == "||") return 1;
        if (value == "&&") return 2;
        if (value == "|") return 3;
        if (value == "^") return 4;
        if (value == "&") return 5;
        if (value == "is") return 6;
        if (value == "==" || value == "!=") return 6;
        if (value == "<" || value == ">" || value == "<=" || value == ">=") return 7;
        if (value == "<<" || value == ">>") return 8;
        if (value == "+" || value == "-") return 9;
        if (value == "*" || value == "/" || value == "%") return 10;
        return 0;
    }
    Expr make(std::string kind, std::string value, std::size_t offset, std::vector<Expr> children = {}) {
        if (expressionCount_ == resourceBudget().expressions)
            fail("expression node resource budget exceeded; configure expressions");
        ++expressionCount_;
        return std::make_shared<Expression>(Expression{std::move(kind), std::move(value), offset,
                                                      std::move(children), {}, {}});
    }
    std::string binaryOperator() const {
        // Keep angle tokens separate for nested generic type closings. Only
        // expression parsing joins adjacent, contiguous glyphs into a shift.
        if ((is("<") || is(">")) && position_ + 1 < tokens_.size()) {
            const auto& next = tokens_[position_ + 1];
            if (next.literal == current().literal && current().end == next.start)
                return current().literal + next.literal;
        }
        return current().literal;
    }
    Expr constantPattern(Expr subject, std::size_t offset) {
        const bool negated = take("not");
        expect("(");
        std::vector<Expr> children{std::move(subject)};
        do {
            const auto token = current();
            if (token.kind != "text" && token.kind != "integer" && token.kind != "boolean")
                fail("expected a string, nonnegative int or bool literal in constant pattern");
            advance();
            children.push_back(make(token.kind, token.literal, token.start));
        } while (take("or"));
        expect(")");
        return make("constant_pattern", negated ? "not" : "is", offset, std::move(children));
    }
    Expr expression(int minimum = 1) {
        if (++expressionDepth_ > 96)
            fail("expression nesting limit exceeded");
        auto left = unary();
        for (;;) {
            if (current().isTextSegment())
                break;
            const auto operationText = binaryOperator();
            const auto priority = precedence(operationText);
            if (priority < minimum)
                break;
            auto operation = current();
            operation.literal = operationText;
            advance();
            if (operationText == "<<" || operationText == ">>")
                advance();
            if (operationText == "is") {
                left = constantPattern(left, operation.start);
                continue;
            }
            auto right = expression(priority + 1);
            left = make("binary", operation.literal, operation.start, {left, right});
        }
        if (minimum == 1 && is("?")) {
            const auto offset = current().start;
            advance();
            auto consequent = expression();
            expect(":");
            auto alternative = expression();
            left = make("conditional", "", offset, {left, consequent, alternative});
        }
        --expressionDepth_;
        return left;
    }
    Expr interpolatedString() {
        const auto start = current().start;
        std::vector<Expr> parts;
        std::size_t fields = 0;
        for (;;) {
            const auto segment = current();
            if (segment.kind != "text_head" && segment.kind != "text_middle" && segment.kind != "text_tail")
                fail("expected '}' after interpolation expression");
            advance();
            if (!segment.literal.empty())
                parts.push_back(make("text", segment.literal, segment.start));
            if (segment.kind == "text_tail")
                break;
            if (current().kind == "text_middle" || current().kind == "text_tail")
                fail("expected an expression inside interpolation");
            if (++fields > 64)
                fail("string interpolation exceeds 64 fields");
            parts.push_back(expression());
        }
        return make("interpolation", "", start, std::move(parts));
    }

    Expr unary() {
        if (is("try")) {
            const auto operation = current();
            advance();
            return make("propagate", "try", operation.start, {expression(precedence("*") + 1)});
        }
        if (is("!") || is("~") || is("-") || is("await")) {
            const auto operation = current();
            advance();
            return make(operation.literal == "await" ? "await" : "unary", operation.literal,
                        operation.start, {expression(precedence("*") + 1)});
        }
        Expr result;
        const auto token = current();
        if (take("new")) {
            const auto recordType = type();
            const auto name = recordType.name;
            if (take("(")) {
                std::vector<Expr> arguments{make("name", name, token.start)};
                if (!is(")")) {
                    do {
                        arguments.push_back(expression());
                    } while (take(","));
                }
                expect(")");
                result = make("new_construct", name, token.start, std::move(arguments));
            } else {
                expect("{");
                std::vector<Expr> fields;
                if (!is("}")) {
                    do {
                        const auto offset = current().start;
                        const auto fieldName = identifier();
                        expect("=");
                        fields.push_back(make("named_field", fieldName, offset, {expression()}));
                    } while (take(",") && !is("}"));
                }
                expect("}");
                result = make("named_construct", name, token.start, std::move(fields));
            }
            result->type = recordType;
        } else if (objectSyntax_ && take("base")) {
            auto receiver = make("base", "base", token.start);
            expect(".");
            result = make("member", identifier(), token.start, {std::move(receiver)});
        } else if (take("null")) {
            result = make("null", "null", token.start);
        } else if (take("this")) {
            result = make("this", "this", token.start);
        } else if (take("[")) {
            std::vector<Expr> elements;
            if (!is("]")) {
                do {
                    elements.push_back(expression());
                } while (take(",") && !is("]"));
            }
            expect("]");
            result = make("collection_literal", "", token.start, std::move(elements));
        } else if (take("(")) {
            result = expression();
            expect(")");
        } else if (token.kind == "text_head") {
            result = interpolatedString();
        } else if (token.kind == "text" || token.kind == "integer" || token.kind == "uint32" || token.kind == "float" || token.kind == "float32" || token.kind == "boolean") {
            advance();
            result = make(token.kind, token.literal, token.start);
        } else if (is("Result") || is("Optional") || is("List") || is("Atomic") || is("Array") || is("FixedArray") ||
                   is("Dictionary") || is("HashSet") || is("Queue") || is("Stack") ||
                   is("KeyValuePair") || is("string") || is("ByteBuffer") || is("CancellationToken") || is("uint32") || is("int") || is("float") || is("float32") || is("Lock") || is("SemaphoreSlim") || is("ContextOwner") || is("CancellationCallback") || is("CapturedException") ||
                   isConcurrentCollection(token.literal)) {
            const auto resultType = type();
            result = make("type", resultType.text(), token.start);
            result->type = resultType;
        } else {
            result = make("name", identifier(), token.start);
        }
        for (;;) {
            if (is("<") && (result->kind == "name" || result->kind == "member")) {
                const auto saved = position_;
                try {
                    advance();
                    std::vector<Type> arguments;
                    do {
                        arguments.push_back(type());
                    } while (take(","));
                    expect(">");
                    if (is("(")) {
                        result->kind = result->kind == "name" ? "generic_name" : "generic_member";
                        result->typeArguments = std::move(arguments);
                        continue;
                    }
                } catch (const Diagnostic&) {
                    // The enclosing expression parser owns the refusal.
                }
                position_ = saved;
            }
            if (take(".")) {
                const auto offset = current().start;
                result = make("member", memberIdentifier(), offset, {result});
            } else if (take("(")) {
                std::vector<Expr> arguments{result};
                if (!is(")")) {
                    do {
                        arguments.push_back(expression());
                    } while (take(","));
                }
                expect(")");
                result = make("call", "", token.start, std::move(arguments));
            } else {
                break;
            }
        }
        return result;
    }
    std::vector<native::Token> tokens_;
    bool objectSyntax_ = false;
    bool cInteropSyntax_ = false;
    std::size_t parameterLimit_ = 32;
    bool projectSyntax_ = false;
    std::size_t memberLimit_ = authoredMemberLimit;
    unsigned typeNestingLimit_ = authoredTypeNestingLimit;
    std::size_t position_ = 0;
    std::size_t expressionCount_ = 0;
    unsigned blockDepth_ = 0;
    unsigned statementDepth_ = 0;
    unsigned expressionDepth_ = 0;
};

Program parseWithLimits(const std::string& source, bool objectSyntax, std::size_t parameterLimit,
                        bool projectSyntax, std::size_t memberLimit, unsigned typeNestingLimit) {
    const profiling::Span phase(profiling::Phase::Parsing);
    if (parameterLimit != 32 && parameterLimit != 64)
        throw Diagnostic("unrecognized parser parameter bound", 0);
    if (source.size() > resourceBudget().inputBytes)
        throw Diagnostic("input_bytes resource budget exceeded; configure input_bytes", 0);
    auto lexed = native::lexModel(source, resourceBudget().tokens);
    if (lexed.failure)
        throw Diagnostic(lexed.failure->message, lexed.failure->start);
    if (lexed.tokens.size() > resourceBudget().tokens)
        throw Diagnostic("token resource budget exceeded; configure tokens", 0);
    return Parser(std::move(lexed.tokens), objectSyntax, parameterLimit, projectSyntax,
                  memberLimit, typeNestingLimit).program();
}

}

Program parse(const std::string& source, bool objectSyntax, std::size_t parameterLimit, bool projectSyntax) {
    return parseWithLimits(source, objectSyntax, parameterLimit, projectSyntax, authoredMemberLimit,
                        authoredTypeNestingLimit);
}

Program parseGeneratedJsonCodec(const std::string& source) {
    return parseWithLimits(source, true, 32, true, jsonCodecMemberLimit, jsonCodecTypeNestingLimit);
}

DocumentationTarget parseDocumentationTarget(const std::string& spelling) {
    auto lexical = native::lex(spelling, native::NumericSyntax::Binary64, 512);
    if (lexical.failure)
        throw Diagnostic(lexical.failure->message, lexical.failure->start);
    if (spelling.find("//") != std::string::npos)
        throw Diagnostic("comments are not allowed in documentation references", 0);
    return Parser(std::move(lexical.tokens), true, 32, true).documentationTarget();
}

CInteropSource parseCInterop(const std::string& source) {
    const profiling::Span phase(profiling::Phase::Parsing);
    constexpr std::size_t maximumTokens = 8192;
    auto lexed = native::lex(source, native::NumericSyntax::Binary64, maximumTokens);
    if (lexed.failure)
        throw Diagnostic(lexed.failure->message, lexed.failure->start);
    return Parser(std::move(lexed.tokens), true, 32, false).cInterop();
}

std::string moduleIdentityFromStem(const std::string& stem) {
    try {
        auto lexed = native::lex(stem, native::NumericSyntax::Binary64);
        if (lexed.failure)
            throw Diagnostic(lexed.failure->message, lexed.failure->start);
        const auto identity = Parser(std::move(lexed.tokens), true, 32, true).standaloneIdentifier();
        if (identity != stem)
            throw Diagnostic("filename stem must exactly match one identifier", 0);
        return identity;
    } catch (const Diagnostic& diagnostic) {
        throw Diagnostic("filename stem cannot be an implicit module; declare an explicit module: " +
                         std::string(diagnostic.what()), 0);
    }
}

Program parseModuleHeader(const std::string& source, native::LexicalExtent extent) {
    const profiling::Span phase(profiling::Phase::Parsing);
    if (source.size() > resourceBudget().inputBytes)
        throw Diagnostic("indexed source input_bytes resource budget exceeded; configure input_bytes", 0);
    auto lexed = native::lexModel(source, resourceBudget().tokens, false, extent);
    if (lexed.failure)
        throw Diagnostic(lexed.failure->message, lexed.failure->start);
    if (lexed.tokens.size() > resourceBudget().tokens)
        throw Diagnostic("token resource budget exceeded while indexing project; configure tokens", 0);
    return Parser(std::move(lexed.tokens), true, 32, true).moduleHeader();
}

}
