// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CInteropCompiler.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <set>
#include <sstream>

namespace pipelang::models {
namespace {

const Type cInt{"cint", {}};
const Type cBool{"bool", {}};

[[noreturn]] void refuse(std::size_t offset, const std::string& detail)
{
    throw Diagnostic("C interop: " + detail, offset);
}

const std::map<std::string, std::string> scalarTypes{
    {"cint", "int"}, {"cuint", "unsigned int"}, {"culong", "unsigned long"},
    {"byte", "unsigned char"}, {"float", "double"}, {"bool", "bool"}
};

bool scalar(const Type& type)
{
    return type.arguments.empty() && scalarTypes.contains(type.name);
}

bool is(const Type& type, std::string_view name)
{
    return type.name == name && type.arguments.empty();
}

bool wraps(const Type& type, std::string_view name)
{
    return type.name == name && type.arguments.size() == 1;
}

std::string localName(std::string_view name)
{
    return "pl_local_" + std::string(name);
}

std::string_view storageRoot(std::string_view path)
{
    return path.substr(0, path.find('.'));
}

bool within(std::string_view path, std::string_view owner)
{
    return path == owner || path.starts_with(std::string(owner) + '.');
}

enum class ValueKind { Scalar, Handle, Storage, BorrowedRecord, Pointer, View, Address, LeaseStart, LeaseFrame, Void };
enum class CallUse { Ordinary, Acquire, Release };

struct Value {
    Type type;
    std::string code;
    ValueKind kind = ValueKind::Scalar;
    std::string path = {};
    bool writable = false;
};

using Locals = std::map<std::string, Value>;

struct ForeignCall {
    const CInteropImport* import;
    Value value;
    std::vector<std::string> owners;
    std::vector<std::string> storage;
};

class Compiler {
public:
    explicit Compiler(const CInteropSource& source) : source_(source) {}

    std::string generate(std::string_view entry, std::string_view symbol)
    {
        declareHeaders();
        declareTypes();
        declareSymbols();
        emitEntry(entry, symbol);
        return output_.str();
    }

private:
    const CInteropLayout* layout(const Type& type) const
    {
        if (!type.arguments.empty())
            return nullptr;
        const auto found = layouts_.find(type.name);
        return found == layouts_.end() ? nullptr : found->second;
    }

    bool opaque(const Type& type) const
    {
        return type.arguments.empty() && opaque_.contains(type.name);
    }

    const CInteropImport& leaseAcquisition(const Type& type, std::size_t offset) const
    {
        const auto& tag = type.arguments.front();
        const auto found = imports_.find(tag.name);
        if (!tag.arguments.empty() || found == imports_.end() || found->second->release.empty())
            refuse(offset, "native lease requires a declared C acquisition");

        const auto& acquire = *found->second;
        const auto& parameters = acquire.declaration.parameters;
        const auto& release = imports_.at(acquire.release)->declaration;
        const bool singleOwner = !parameters.empty() && wraps(parameters.front().type, "Ptr") &&
            std::ranges::all_of(parameters.begin() + 1, parameters.end(),
                [](const auto& parameter) { return scalar(parameter.type); });
        if (!singleOwner || release.parameters.empty() || release.parameters.front().type != parameters.front().type ||
            !std::ranges::all_of(release.parameters.begin() + 1, release.parameters.end(),
                [](const auto& parameter) { return scalar(parameter.type); }) ||
            (release.result != cInt && !is(release.result, "void")))
            refuse(offset, "native lease requires one opaque owner, scalar arguments, and a void or cint release");

        return acquire;
    }

    std::string cppType(const Type& type, std::size_t offset) const
    {
        if (scalar(type))
            return scalarTypes.at(type.name);
        if (is(type, "void"))
            return "void";
        if (layout(type) || opaque(type))
            return "::" + type.name;
        if (wraps(type, "ErasedPtr"))
            return "void*";
        if (wraps(type, "Ptr") || wraps(type, "Ref"))
            return cppType(type.arguments.front(), offset) + '*';
        if (wraps(type, "LeaseStart") || wraps(type, "Lease")) {
            const auto& acquire = leaseAcquisition(type, offset);
            const auto& owner = acquire.declaration.parameters.front().type.arguments.front();
            const auto context = type.name == "LeaseStart" ? "NativeLeaseStart" : "NativeLeaseFrame";
            return "pipelang::native::" + std::string(context) + '<' + cppType(owner, offset) +
                ", &::" + acquire.declaration.name + ", &::" + acquire.release + ">*";
        }
        refuse(offset, "unsupported type " + type.text());
    }

    bool abiArgument(const Type& type) const
    {
        return scalar(type) ||
            (wraps(type, "Ptr") && opaque(type.arguments.front())) ||
            (wraps(type, "Ref") && layout(type.arguments.front()));
    }

    bool abiField(const Type& type) const
    {
        if (scalar(type) || layout(type))
            return true;
        if (wraps(type, "ErasedPtr"))
            return layout(type.arguments.front()) != nullptr;
        if (!wraps(type, "Ptr"))
            return false;
        const auto& pointee = type.arguments.front();
        return scalar(pointee) || layout(pointee) || opaque(pointee);
    }

    void declareHeaders()
    {
        output_ << R"CPP(#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <pthread.h>
#include <type_traits>
#include <utility>
)CPP";
        if (source_.headers.empty() || source_.headers.size() > 16)
            refuse(0, "expected one to sixteen C headers");

        std::set<std::string> included;
        for (const auto& header : source_.headers) {
            constexpr std::string_view allowed =
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_./-";
            if (header.empty() || header.size() > 192 || header.front() == '/' ||
                header.back() == '/' || header.starts_with(".") || header.find("/.") != std::string::npos ||
                header.find("//") != std::string::npos || header.find_first_not_of(allowed) != std::string::npos ||
                !included.insert(header).second)
                refuse(0, "expected a unique, portable C header path");
            output_ << "#include <" << header << ">\n";
        }
        output_ << R"CPP(
static_assert(sizeof(int) == 4 && sizeof(unsigned int) == 4 && std::numeric_limits<unsigned char>::digits == 8);
static_assert(sizeof(unsigned long) == 8 && sizeof(void*) == 8);
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

namespace {
struct pl_invalid_access {};
struct pl_step_limit {};
template<class T> struct pl_view {
    const T* data;
    int count;
    T at(int index) const {
        if (index < 0 || index >= count)
            throw pl_invalid_access{};
        return data[index];
    }
};
template<class T> pl_view<T> pl_make_view(const T* data, int count, int capacity) {
    if (count < 0 || count > capacity || (count != 0 && data == nullptr) ||
        reinterpret_cast<std::uintptr_t>(data) % alignof(T) != 0)
        throw pl_invalid_access{};
    return {data, count};
}
template<class T> const T& pl_read_record(const void* data) {
    if (data == nullptr || reinterpret_cast<std::uintptr_t>(data) % alignof(T) != 0)
        throw pl_invalid_access{};
    return *static_cast<const T*>(data);
}
template<class Cleanup> struct pl_cleanup {
    Cleanup cleanup;
    ~pl_cleanup() noexcept { cleanup(); }
};
template<class Cleanup> pl_cleanup(Cleanup) -> pl_cleanup<Cleanup>;

template<class Function> struct pl_c_signature {
    using type = Function;
};
template<class Return, class... Arguments> struct pl_c_signature<Return(Arguments...) noexcept> {
    using type = Return(Arguments...);
};
[[maybe_unused]] bool pl_overlapping_storage(
    const void* left, std::size_t left_size, const void* right, std::size_t right_size)
{
    const auto first = reinterpret_cast<std::uintptr_t>(left);
    const auto second = reinterpret_cast<std::uintptr_t>(right);
    return first <= second ? second - first < left_size : first - second < right_size;
}
[[maybe_unused]] int pl_add(int left, int right) {
    int result;
    if (__builtin_add_overflow(left, right, &result))
        throw pl_invalid_access{};
    return result;
}
}
)CPP";
    }

    void claim(const std::string& name, std::size_t offset)
    {
        if (scalarTypes.contains(name) || name == "Ptr" || name == "Ref" || name == "View" || name == "ErasedPtr" ||
            name == "LeaseStart" || name == "Lease" || name == "endLease" ||
            name == "addressOf" || name == "popCount" || name == "toInt" || !names_.insert(name).second)
            refuse(offset, "duplicate or reserved C declaration " + name);
    }

    void declareTypes()
    {
        for (const auto& name : source_.opaqueTypes) {
            claim(name, 0);
            opaque_.insert(name);
            output_ << "static_assert(std::is_class_v<::" << name << ">, \"expected opaque C type "
                    << name << "\");\n";
        }

        for (const auto& item : source_.layouts) {
            claim(item.name, item.offset);
            layouts_.emplace(item.name, &item);
        }
        for (const auto& item : source_.layouts) {
            output_ << "static_assert(std::is_standard_layout_v<::" << item.name << "> && sizeof(::"
                    << item.name << ") == " << item.size << " && alignof(::" << item.name << ") == "
                    << item.alignment << ", \"C layout mismatch for " << item.name << "\");\n";
            std::set<std::string> fields;
            for (const auto& field : item.fields) {
                const auto& declaration = field.declaration;
                if (!abiField(declaration.type) || !fields.insert(declaration.name).second)
                    refuse(declaration.offset, "invalid or duplicate C layout field " + declaration.name);
                output_ << "static_assert(std::is_same_v<decltype(::" << item.name << "::"
                        << declaration.name << "), " << cppType(declaration.type, declaration.offset)
                        << "> && offsetof(::" << item.name << ", " << declaration.name << ") == "
                        << field.byteOffset << ", \"C layout mismatch for " << item.name << '.'
                        << declaration.name << "\");\n";
            }
        }
    }

    void declareSymbols()
    {
        for (const auto& constant : source_.constants) {
            claim(constant.name, constant.offset);
            if (!is(constant.type, "cint") && !is(constant.type, "cuint") && !is(constant.type, "culong"))
                refuse(constant.offset, "C constants require an admitted integer type");
            const auto cpp = cppType(constant.type, constant.offset);
            output_ << "static_assert(std::in_range<" << cpp << ">(" << constant.name
                    << "), \"C constant out of range: " << constant.name << "\");\n"
                    << "[[maybe_unused]] constexpr " << cpp << " pl_constant_" << constant.name << " = static_cast<"
                    << cpp << ">(" << constant.name << ");\n";
            constants_.emplace(constant.name, Value{constant.type, "pl_constant_" + constant.name});
        }
        for (const auto& import : source_.imports) {
            const auto& method = import.declaration;
            claim(method.name, method.offset);
            imports_.emplace(method.name, &import);
            if (!is(method.result, "void") && !scalar(method.result))
                refuse(method.offset, "C imports return only scalars or void");
            if (!import.release.empty() && !is(method.result, "cint"))
                refuse(method.offset, "C acquisition must return a cint status");
            output_ << "#if defined(" << method.name << ")\n#error C import names a macro: "
                    << method.name << "\n#endif\n";
            output_ << "using pl_signature_" << method.name << " = " << cppType(method.result, method.offset) << '(';
            std::set<std::string> names;
            for (std::size_t index = 0; index < method.parameters.size(); ++index) {
                const auto& parameter = method.parameters[index];
                if (!abiArgument(parameter.type) || !names.insert(parameter.name).second)
                    refuse(parameter.offset, "invalid or duplicate C parameter " + parameter.name);
                if (index != 0)
                    output_ << ", ";
                output_ << cppType(parameter.type, parameter.offset);
            }
            output_ << ");\nstatic_assert(std::is_same_v<pl_c_signature<decltype(" << method.name
                    << ")>::type, pl_signature_" << method.name << ">, \"C signature mismatch for "
                    << method.name << "\");\n"
                    << "extern \"C\" decltype(" << method.name << ") " << method.name << ";\n";
        }
        for (const auto& import : source_.imports) {
            if (import.release.empty())
                continue;
            const auto release = imports_.find(import.release);
            if (release == imports_.end() || !release->second->releases)
                refuse(import.declaration.offset, "acquisition requires a declared release symbol");
            if (!release->second->resourceKey.empty())
                validateResourceKey(import, *release->second);
            if (!statusConstant(import.successValue) || scalarValue(import.successValue, {}).type != cInt)
                refuse(import.successValue->offset, "C acquisition success requires a cint constant or literal");
        }
    }

    bool statusConstant(const Expr& node) const
    {
        return node->kind == "integer" || (node->kind == "name" && constants_.contains(node->text));
    }

    bool stableReleaseArgument(const Expr& node) const
    {
        if (statusConstant(node) || node->kind == "boolean" || node->kind == "float")
            return true;
        if (node->kind != "unary" || node->text != "-")
            return false;

        const auto& operand = node->children.front();
        return operand->kind == "integer" || operand->kind == "float";
    }

    std::size_t resourceKeyIndex(const CInteropImport& import, const std::string& name) const
    {
        const auto& parameters = import.declaration.parameters;
        const auto found = std::ranges::find(parameters, name, &Field::name);
        if (found == parameters.end() || !scalar(found->type) || is(found->type, "float"))
            refuse(import.declaration.offset, "resource key requires a matching integer or Boolean parameter: " + name);

        return static_cast<std::size_t>(found - parameters.begin());
    }

    void validateResourceKey(const CInteropImport& acquire, const CInteropImport& release) const
    {
        const auto& acquireParameters = acquire.declaration.parameters;
        const auto& releaseParameters = release.declaration.parameters;
        const auto ownerAndScalars = [](const auto& parameters) {
            return !parameters.empty() && wraps(parameters.front().type, "Ptr") &&
                std::ranges::all_of(parameters.begin() + 1, parameters.end(),
                    [](const auto& parameter) { return scalar(parameter.type); });
        };
        if (!ownerAndScalars(acquireParameters) || !ownerAndScalars(releaseParameters) ||
            acquireParameters.front().type != releaseParameters.front().type)
            refuse(acquire.declaration.offset, "keyed C resources require one opaque owner followed by scalars");

        const auto releaseKey = resourceKeyIndex(release, release.resourceKey);
        const auto acquireKey = resourceKeyIndex(acquire, release.resourceKey);
        if (acquireParameters[acquireKey].type != releaseParameters[releaseKey].type)
            refuse(acquire.declaration.offset, "acquisition and release resource keys must have the same C type");
    }

    void bind(Locals& locals, const std::string& name, Value value, std::size_t offset) const
    {
        if (names_.contains(name) || !locals.emplace(name, std::move(value)).second)
            refuse(offset, "C interop names cannot shadow a live binding: " + name);
    }

    void emitEntry(std::string_view entry, std::string_view symbol)
    {
        const auto& program = source_.program;
        if (program.declarations.size() != 1 || !program.compositions.empty())
            refuse(0, "expected one C interop entry class");
        const auto& declaration = program.declarations.front();
        if (declaration.kind != "Class" || !declaration.fields.empty() || !declaration.constants.empty() ||
            !declaration.typeParameters.empty() || !declaration.interfaces.empty() || !declaration.baseClass.empty() ||
            declaration.methods.size() != 1)
            refuse(declaration.offset, "C interop entry class must contain one static method and no state");
        const auto& method = declaration.methods.front();
        if (!method.visible || !method.staticMethod || method.asynchronous || method.pure ||
            !method.typeParameters.empty() || method.virtualMethod || method.overrideMethod ||
            method.constructor || !is(method.result, "cint"))
            refuse(method.offset, "C interop entry must be a public static synchronous cint method");
        if (entry != program.module + '.' + declaration.name + '.' + method.name)
            refuse(method.offset, "C interop entry does not match the selected method");
        if (names_.contains(std::string(symbol)))
            refuse(method.offset, "entry symbol conflicts with a C declaration");

        if (!method.parameters.empty()) {
            const auto& context = method.parameters.front().type;
            if (wraps(context, "LeaseStart") || wraps(context, "Lease"))
                output_ << "#include <pipelang/native_lease.hpp>\n";
        }
        Locals locals;
        output_ << "extern \"C\" int " << symbol << "(pthread_t pl_owner";
        for (const auto& parameter : method.parameters) {
            const bool startsLease = wraps(parameter.type, "LeaseStart");
            const bool usesLease = wraps(parameter.type, "Lease");
            if ((startsLease || usesLease) && &parameter != &method.parameters.front())
                refuse(parameter.offset, "native lease context must be the first entry parameter");
            if (!startsLease && !usesLease && !abiArgument(parameter.type))
                refuse(parameter.offset, "unsupported C entry parameter " + parameter.type.text());
            auto name = localName(parameter.name);
            output_ << ", " << cppType(parameter.type, parameter.offset) << ' ' << name;
            Value value{parameter.type, name, ValueKind::Scalar, parameter.name};
            if (startsLease || usesLease) {
                value.kind = startsLease ? ValueKind::LeaseStart : ValueKind::LeaseFrame;
                entryLease_ = &leaseAcquisition(parameter.type, parameter.offset);
                leaseContext_ = name;
            } else if (wraps(parameter.type, "Ptr")) {
                value.kind = ValueKind::Handle;
            } else if (wraps(parameter.type, "Ref")) {
                value.kind = ValueKind::Storage;
                value.type = parameter.type.arguments.front();
                value.code = "(*" + name + ')';
                value.writable = true;
            }
            bind(locals, parameter.name, std::move(value), parameter.offset);
        }
        output_ << R"CPP() noexcept {
    if (!pthread_equal(pl_owner, pthread_self()))
        return -1;
)CPP";
        for (const auto& parameter : method.parameters) {
            if (wraps(parameter.type, "Ptr") || wraps(parameter.type, "Ref") ||
                wraps(parameter.type, "LeaseStart") || wraps(parameter.type, "Lease"))
                output_ << "    if (" << localName(parameter.name) << " == nullptr) return -2;\n";
            if (wraps(parameter.type, "Ref"))
                output_ << "    if (reinterpret_cast<std::uintptr_t>(" << localName(parameter.name)
                        << ") % alignof(" << cppType(parameter.type.arguments.front(), parameter.offset)
                        << ") != 0) return -2;\n";
        }
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            const auto& first = method.parameters[index];
            if (!wraps(first.type, "Ref"))
                continue;
            for (std::size_t other = index + 1; other < method.parameters.size(); ++other) {
                const auto& second = method.parameters[other];
                if (!wraps(second.type, "Ref"))
                    continue;
                const auto firstName = localName(first.name);
                const auto secondName = localName(second.name);
                output_ << "    if (pl_overlapping_storage(" << firstName << ", sizeof(*" << firstName
                        << "), " << secondName << ", sizeof(*" << secondName << "))) return -2;\n";
            }
        }
        output_ << R"CPP(    int pl_steps = 65536;
    const auto pl_tick = [&] {
        if (--pl_steps < 0)
            throw pl_step_limit{};
    };
    try {
)CPP";
        emitBlock(method.body, locals);
        output_ << R"CPP(    } catch (const pl_invalid_access&) {
        return -2;
    } catch (const pl_step_limit&) {
        return -3;
    }
}
)CPP";
    }

    bool storageProtected(std::string_view path) const
    {
        return std::ranges::any_of(storage_, [&](const auto& owner) {
            return storageRoot(owner) == storageRoot(path);
        });
    }

    bool borrowedFromAcquisition(std::string_view path) const
    {
        return std::ranges::any_of(storage_, [&](const auto& owner) { return within(path, owner); });
    }

    Value scalarValue(const Expr& node, const Locals& locals)
    {
        auto value = expression(node, locals);
        if (value.kind != ValueKind::Scalar)
            refuse(node->offset, "native references and borrows cannot escape as values");
        return value;
    }

    Value member(const Expr& node, const Locals& locals)
    {
        auto receiver = expression(node->children.front(), locals);
        if (receiver.kind == ValueKind::LeaseFrame && node->text == "Owner") {
            const auto& acquire = leaseAcquisition(receiver.type, node->offset);
            return Value{acquire.declaration.parameters.front().type, receiver.code + "->owner()",
                         ValueKind::Handle, receiver.path + ".Owner"};
        }
        if (receiver.kind == ValueKind::View && node->text == "Length")
            return Value{cInt, receiver.code + ".count"};
        if (receiver.kind != ValueKind::Storage && receiver.kind != ValueKind::BorrowedRecord)
            refuse(node->offset, "C field access requires declared native storage");
        const auto& fields = layout(receiver.type)->fields;
        const auto found = std::ranges::find_if(fields, [&](const auto& field) {
            return field.declaration.name == node->text;
        });
        if (found == fields.end())
            refuse(node->offset, "C field has no checked layout declaration: " + node->text);
        const auto& type = found->declaration.type;
        const auto kind = scalar(type) ? ValueKind::Scalar :
            ((wraps(type, "Ptr") || wraps(type, "ErasedPtr")) ? ValueKind::Pointer : receiver.kind);
        return Value{type, receiver.code + '.' + node->text, kind, receiver.path + '.' + node->text,
                     receiver.writable};
    }

    Value expression(const Expr& node, const Locals& locals)
    {
        if (node->kind == "name") {
            if (const auto found = locals.find(node->text); found != locals.end())
                return found->second;
            if (const auto found = constants_.find(node->text); found != constants_.end())
                return found->second;
            refuse(node->offset, "unknown or expired C interop name " + node->text);
        }
        if (node->kind == "integer") {
            int value = 0;
            const auto& literal = node->text;
            const auto parsed = std::from_chars(literal.data(), literal.data() + literal.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != literal.data() + literal.size())
                refuse(node->offset, "C interop integer literal must fit in cint");
            return Value{cInt, std::to_string(value)};
        }
        if (node->kind == "float")
            return Value{Type{"float", {}}, node->text};
        if (node->kind == "boolean")
            return Value{cBool, node->text};
        if (node->kind == "member")
            return member(node, locals);
        if (node->kind == "binary")
            return binary(node, locals);
        if (node->kind == "unary" && (node->text == "-" || node->text == "!")) {
            const auto operand = scalarValue(node->children.front(), locals);
            if (node->text == "!" && operand.type == cBool)
                return Value{cBool, "(!" + operand.code + ')'};
            if (node->text == "-" && (node->children.front()->kind == "integer" || operand.type.name == "float"))
                return Value{operand.type, "(-" + operand.code + ')'};
            refuse(node->offset, "unsupported C interop unary operand");
        }
        if (node->kind == "call")
            return callExpression(node, locals);
        if (node->kind == "await")
            refuse(node->offset, "C interop is synchronous and cannot suspend");
        refuse(node->offset, "expression is outside the synchronous C interop profile");
    }

    Value binary(const Expr& node, const Locals& locals)
    {
        const auto left = expression(node->children[0], locals);
        const auto right = expression(node->children[1], locals);
        if (left.type != right.type)
            refuse(node->offset, "C interop operands must have the same type");
        const auto& op = node->text;
        const auto ordinary = '(' + left.code + ' ' + op + ' ' + right.code + ')';
        const auto opaqueHandle = [&](const Value& value) {
            return (value.kind == ValueKind::Handle || value.kind == ValueKind::Pointer) &&
                wraps(value.type, "Ptr") && opaque(value.type.arguments.front());
        };
        if ((op == "==" || op == "!=") && opaqueHandle(left) && opaqueHandle(right))
            return Value{cBool, ordinary};
        if (left.kind != ValueKind::Scalar || right.kind != ValueKind::Scalar)
            refuse(node->offset, "C interop operators require owned scalars or matching opaque handle identity");
        if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=")
            return Value{cBool, ordinary};
        if ((op == "&&" || op == "||") && left.type == cBool)
            return Value{cBool, ordinary};
        if ((op == "&" || op == "|" || op == "^") && left.type == cInt)
            return Value{cInt, ordinary};
        if (op == "+" && left.type == cInt)
            return Value{cInt, "pl_add(" + left.code + ", " + right.code + ')'};
        refuse(node->offset, "unsupported C interop binary operation");
    }

    Value callExpression(const Expr& node, const Locals& locals)
    {
        const auto& callee = node->children.front();
        if (callee->kind == "member" && callee->text == "At" && node->children.size() == 2) {
            const auto view = expression(callee->children.front(), locals);
            const auto index = scalarValue(node->children[1], locals);
            if (view.kind != ValueKind::View || index.type != cInt)
                refuse(node->offset, "At requires a live native view and cint index");
            return Value{view.type.arguments.front(), view.code + ".at(" + index.code + ')'};
        }
        if (callee->kind == "name" && node->children.size() == 2) {
            if (callee->text == "addressOf") {
                auto value = expression(node->children[1], locals);
                if (value.kind != ValueKind::Storage || !value.writable)
                    refuse(node->offset, "addressOf requires mutable native record storage");
                return Value{Type{"Ref", {value.type}}, "&(" + value.code + ')', ValueKind::Address, value.path};
            }
            if (callee->text == "popCount" || callee->text == "toInt") {
                const auto value = scalarValue(node->children[1], locals);
                if (callee->text == "toInt" && is(value.type, "byte"))
                    return Value{cInt, "static_cast<int>(" + value.code + ')'};
                if (callee->text == "popCount" && value.type == cInt)
                    return Value{cInt, "std::popcount(static_cast<unsigned int>(" + value.code + "))"};
                refuse(node->offset, "invalid C interop builtin argument");
            }
        }
        refuse(node->offset, "C calls require a separate statement or scalar initializer");
    }

    ForeignCall foreignCall(const Expr& node, const Locals& locals, CallUse use)
    {
        if (node->kind != "call" || node->children.front()->kind != "name")
            refuse(node->offset, "expected a declared C function call");
        const auto& name = node->children.front()->text;
        const auto found = imports_.find(name);
        if (found == imports_.end())
            refuse(node->offset, "no declared C import named " + name);
        const auto& import = *found->second;
        const auto& method = import.declaration;
        if ((use == CallUse::Acquire) != !import.release.empty() ||
            (use == CallUse::Release) != import.releases)
            refuse(node->offset, "acquisition and release calls require their using and finally clauses");
        if (borrowDepth_ != 0)
            refuse(node->offset, "C calls are forbidden during a native borrow");
        if (node->children.size() - 1 != method.parameters.size())
            refuse(node->offset, "C argument count mismatch for " + name);
        ForeignCall result{&import, Value{method.result, "::" + name + '('}, {}, {}};
        if (is(method.result, "void"))
            result.value.kind = ValueKind::Void;
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            const auto argument = expression(node->children[index + 1], locals);
            if (argument.type != method.parameters[index].type ||
                (argument.kind != ValueKind::Scalar && argument.kind != ValueKind::Handle &&
                 argument.kind != ValueKind::Address))
                refuse(node->children[index + 1]->offset, "C argument type mismatch for " + name);
            if (argument.kind == ValueKind::Handle)
                result.owners.push_back(argument.path);
            if (argument.kind == ValueKind::Address) {
                if (use != CallUse::Release && storageProtected(argument.path))
                    refuse(node->offset, "mutable C argument overlaps an acquired resource");
                if (std::ranges::any_of(result.storage, [&](const auto& existing) {
                    return storageRoot(existing) == storageRoot(argument.path);
                }))
                    refuse(node->offset, "multiple mutable C arguments require distinct input records");
                result.storage.push_back(argument.path);
            }
            if (index != 0)
                result.value.code += ", ";
            result.value.code += argument.code;
        }
        result.value.code += ')';
        return result;
    }

    void emitBlock(const std::vector<Statement>& statements, Locals locals)
    {
        for (const auto& statement : statements) {
            output_ << "pl_tick();\n";
            emitStatement(statement, locals);
        }
    }

    void assign(const Statement& statement, const Locals& locals, const Value& value)
    {
        const auto target = expression(statement.target, locals);
        if (target.kind != ValueKind::Scalar || !target.writable || storageProtected(target.path))
            refuse(statement.offset, "assignment requires writable scalar storage outside an acquired resource");
        if (target.type != value.type || value.kind != ValueKind::Scalar)
            refuse(statement.offset, "assignment cannot convert a C type or store a borrow");
        output_ << target.code << " = " << value.code << ";\n";
    }

    Value statementValue(const Expr& node, const Locals& locals)
    {
        if (node->kind == "call" && node->children.front()->kind == "name" &&
            node->children.front()->text == "endLease") {
            if (node->children.size() != 2 || borrowDepth_ != 0)
                refuse(node->offset, "endLease requires a live frame lease outside a native borrow");
            const auto lease = expression(node->children[1], locals);
            if (lease.kind != ValueKind::LeaseFrame)
                refuse(node->offset, "endLease requires a live frame lease outside a native borrow");
            return Value{Type{"void", {}}, lease.code + "->end()", ValueKind::Void};
        }
        if (node->kind == "call" && node->children.front()->kind == "name" &&
            imports_.contains(node->children.front()->text))
            return foreignCall(node, locals, CallUse::Ordinary).value;
        return expression(node, locals);
    }

    void emitStatement(const Statement& statement, Locals& locals)
    {
        if (statement.kind == "local") {
            const auto value = statementValue(statement.expression, locals);
            if (value.kind != ValueKind::Scalar || statement.type != value.type)
                refuse(statement.offset, "C local requires its exact scalar type");
            const auto name = localName(statement.name);
            bind(locals, statement.name, Value{value.type, name, ValueKind::Scalar, statement.name, true}, statement.offset);
            output_ << cppType(value.type, statement.offset) << ' ' << name << " = " << value.code << ";\n";
        } else if (statement.kind == "assign") {
            assign(statement, locals, statementValue(statement.expression, locals));
        } else if (statement.kind == "return" && statement.expression) {
            const auto value = scalarValue(statement.expression, locals);
            if (value.type != cInt)
                refuse(statement.offset, "C entry returns a cint outcome");
            output_ << "return " << value.code << ";\n";
        } else if (statement.kind == "block") {
            output_ << "{\n";
            emitBlock(statement.body, locals);
            output_ << "}\n";
        } else if (statement.kind == "if" || statement.kind == "while") {
            const auto test = scalarValue(statement.expression, locals);
            if (test.type != cBool)
                refuse(statement.offset, "expected a Boolean C interop condition");
            output_ << statement.kind << " (static_cast<bool>(" << test.code << ")) {\n";
            if (statement.kind == "while")
                output_ << "pl_tick();\n";
            emitBlock(statement.body, locals);
            if (!statement.alternative.empty()) {
                output_ << "} else {\n";
                emitBlock(statement.alternative, locals);
            }
            output_ << "}\n";
        } else if (statement.kind == "native_using" || statement.kind == "native_lease") {
            emitUsing(statement, locals);
        } else if (statement.kind == "native_borrow") {
            emitBorrow(statement, locals);
        } else if (statement.kind == "expression") {
            const auto value = statementValue(statement.expression, locals);
            if (value.kind != ValueKind::Void)
                refuse(statement.offset, "C interop expression statements must return void");
            output_ << value.code << ";\n";
        } else {
            refuse(statement.offset, "statement is outside the synchronous C interop profile");
        }
    }

    void emitUsing(const Statement& statement, const Locals& locals)
    {
        const auto& acquisition = statement.initialization.front();
        if (acquisition.kind != "assign" || acquisition.target->kind != "name")
            refuse(statement.offset, "using acquisition must assign a local status");
        const auto acquire = foreignCall(acquisition.expression, locals, CallUse::Acquire);
        if (statement.cleanup.size() != 1)
            refuse(statement.offset, "finally must contain exactly one C release call");
        const auto& cleanup = statement.cleanup.front();
        if ((cleanup.kind != "assign" && cleanup.kind != "expression") || !cleanup.expression)
            refuse(cleanup.offset, "finally must call the matching C release");
        const auto release = foreignCall(cleanup.expression, locals, CallUse::Release);
        if (release.import->declaration.name != acquire.import->release ||
            (acquire.owners.empty() && acquire.storage.empty()) ||
            acquire.owners != release.owners || acquire.storage != release.storage)
            refuse(cleanup.offset, "finally must release the same native owner and storage as acquisition");
        // Cleanup arguments may only depend on stable storage, handles, constants and literals.
        for (std::size_t index = 1; index < cleanup.expression->children.size(); ++index) {
            const auto& argument = cleanup.expression->children[index];
            const auto value = expression(argument, locals);
            if (value.kind == ValueKind::Scalar && !stableReleaseArgument(argument))
                refuse(argument->offset, "C release scalar arguments must be literals or C constants");
        }

        if (std::ranges::any_of(acquisitions_, [&](const ForeignCall& active) {
            return active.import == acquire.import && active.owners == acquire.owners &&
                   active.storage == acquire.storage;
        }))
            refuse(acquisition.offset, "the same native resource is already acquired");

        const bool isLease = statement.kind == "native_lease";
        const bool sharesRelease = !isLease && entryLease_ && acquire.import->release == entryLease_->release;
        if (sharesRelease && release.import->resourceKey.empty())
            refuse(statement.offset, "a lease entry cannot acquire its leased resource lexically");

        const Value* lease = nullptr;
        if (isLease) {
            const auto found = locals.find(statement.name);
            if (found == locals.end() || found->second.kind != ValueKind::LeaseStart ||
                &leaseAcquisition(found->second.type, statement.offset) != acquire.import)
                refuse(statement.offset, "using lease requires a matching LeaseStart context");
            if (leaseSite_ || !acquisitions_.empty())
                refuse(statement.offset, "using lease requires one acquisition site outside native resource scopes");
            if (cleanup.kind != "expression")
                refuse(cleanup.offset, "native lease cleanup status is returned separately by the SDK");

            leaseSite_ = true;
            lease = &found->second;
            output_ << "if (!" << lease->code << "->canAcquire()) throw pl_invalid_access{};\n";
        }

        std::string resourceKey = "{}";
        if (!release.import->resourceKey.empty()) {
            const auto& name = release.import->resourceKey;
            const auto acquireIndex = resourceKeyIndex(*acquire.import, name) + 1;
            const auto releaseIndex = resourceKeyIndex(*release.import, name) + 1;
            const auto acquireKey = scalarValue(acquisition.expression->children[acquireIndex], locals);
            const auto releaseKey = scalarValue(cleanup.expression->children[releaseIndex], locals);
            output_ << "if (" << acquireKey.code << " != " << releaseKey.code << ") throw pl_invalid_access{};\n";
            resourceKey = '{' + std::to_string(releaseIndex) + ", static_cast<std::uint64_t>(" + releaseKey.code + ")}";
            if (sharesRelease) {
                const auto owner = expression(cleanup.expression->children[1], locals);
                output_ << "if (" << leaseContext_ << "->conflicts(" << owner.code << ", " << resourceKey
                        << ")) throw pl_invalid_access{};\n";
            }
        }
        assign(acquisition, locals, acquire.value);
        const auto status = scalarValue(acquisition.target, locals);
        const auto success = scalarValue(acquire.import->successValue, {});
        output_ << "if (" << status.code << ' ' << acquire.import->successOperator << ' ' << success.code << ") {\n";
        if (lease) {
            const auto& owner = locals.at(acquire.owners.front());
            output_ << lease->code << "->arm(" << owner.code << ", +[]("
                    << cppType(owner.type, statement.offset) << ' ' << owner.code
                    << ") noexcept -> pipelang::native::lease_detail::ReleaseStatus {\n";
            if (release.value.kind == ValueKind::Void)
                output_ << release.value.code << ";\nreturn {false, 0};\n";
            else
                output_ << "return {true, " << release.value.code << "};\n";
            output_ << "}, " << resourceKey << ");\n";
        } else {
            output_ << "const pl_cleanup pl_release_guard{[&]() noexcept {\n";
            emitLexicalRelease(cleanup, locals, release);
            output_ << "}};\n";
        }
        const auto previousSize = storage_.size();
        storage_.insert(storage_.end(), acquire.storage.begin(), acquire.storage.end());
        acquisitions_.push_back(acquire);
        emitBlock(statement.body, locals);
        acquisitions_.pop_back();
        storage_.resize(previousSize);
        if (lease)
            output_ << lease->code << "->publish();\n";
        output_ << "}\n";
    }

    void emitLexicalRelease(const Statement& cleanup, const Locals& locals, const ForeignCall& release)
    {
        if (cleanup.kind == "assign") {
            if (cleanup.target->kind != "name")
                refuse(cleanup.offset, "release status must be stored in a local");
            assign(cleanup, locals, release.value);
        } else {
            if (release.value.kind != ValueKind::Void)
                refuse(cleanup.offset, "C release status must be captured");
            output_ << release.value.code << ";\n";
        }
    }

    void emitBorrow(const Statement& statement, Locals locals)
    {
        const auto pointer = expression(statement.expression, locals);
        if (pointer.kind != ValueKind::Pointer || !borrowedFromAcquisition(pointer.path))
            refuse(statement.offset, "borrow must come from a live acquired record");
        const auto& pointee = pointer.type.arguments.front();
        const auto name = localName(statement.name);
        output_ << "{\n";
        if (wraps(statement.type, "View")) {
            const auto count = scalarValue(statement.target, locals);
            const auto& element = statement.type.arguments.front();
            if (count.type != cInt || !wraps(pointer.type, "Ptr") || element != pointee ||
                !scalar(element) || !statement.type.fixedExtent)
                refuse(statement.offset, "view requires the declared scalar pointer type and a bounded cint length");
            bind(locals, statement.name, Value{statement.type, name, ValueKind::View, pointer.path}, statement.offset);
            output_ << "const auto " << name << " = pl_make_view(" << pointer.code << ", " << count.code
                    << ", " << *statement.type.fixedExtent << ");\n";
        } else {
            if (!layout(statement.type) || pointee != statement.type)
                refuse(statement.offset, "borrowed record must match a declared C layout");
            bind(locals, statement.name, Value{statement.type, name, ValueKind::BorrowedRecord, pointer.path},
                 statement.offset);
            output_ << "const auto& " << name << " = pl_read_record<" << cppType(statement.type, statement.offset)
                    << ">(" << pointer.code << ");\n";
        }
        ++borrowDepth_;
        emitBlock(statement.body, locals);
        --borrowDepth_;
        output_ << "}\n";
    }

    const CInteropSource& source_;
    std::ostringstream output_;
    std::set<std::string> opaque_;
    std::set<std::string> names_;
    std::map<std::string, const CInteropLayout*> layouts_;
    std::map<std::string, Value> constants_;
    std::map<std::string, const CInteropImport*> imports_;
    std::vector<std::string> storage_;
    std::vector<ForeignCall> acquisitions_;
    const CInteropImport* entryLease_ = nullptr;
    std::string leaseContext_;
    unsigned borrowDepth_ = 0;
    bool leaseSite_ = false;
};

}

std::string generateCInterop(const CInteropSource& source, std::string_view entry, std::string_view symbol)
{
    return Compiler(source).generate(entry, symbol);
}

}
