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
    {"cchar", "char"}, {"cshort", "short"}, {"cushort", "unsigned short"}, {"cint", "int"}, {"cuint", "unsigned int"}, {"clong", "long"}, {"culong", "unsigned long"},
    {"byte", "unsigned char"}, {"float", "double"}, {"float32", "float"}, {"bool", "bool"}
};

bool scalar(const Type& type)
{
    return type.arguments.empty() && scalarTypes.contains(type.name);
}

bool is(const Type& type, std::string_view name)
{
    return type.name == name && type.arguments.empty();
}

bool elementInteger(const Type& type)
{
    return is(type, "cshort") || is(type, "cushort") || is(type, "cint") ||
        is(type, "cuint") || is(type, "clong") || is(type, "culong");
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

enum class ValueKind {
    NativeValue, ByteView, CStringTable, Buffer, RecordTable, HandleTable, HandleElement, HandleReference,
    BorrowedOwner, BorrowedOutput, BorrowedHandle, RetainedSlots, Table, EnumTable, CallTable, Scalar,
    Dictionary, Handle, Storage, OwnedOutput, BorrowedRecord, Pointer, View, Address,
    LeaseStart, LeaseFrame, LeaseView, BorrowedPair, Void
};
enum class CallUse { Ordinary, Acquire, Release, RetainedRelease };

struct Value {
    Type type;
    std::string code;
    ValueKind kind = ValueKind::Scalar;
    std::string path = {};
    bool writable = false;
    std::string countRecord = {};
    std::string countField = {};
    bool staged = false;
};

using Locals = std::map<std::string, Value>;

struct ForeignCall {
    const CInteropImport* import;
    Value value;
    std::vector<std::string> owners;
    std::vector<std::string> storage;
    std::string ownedOutput = {};
    std::string borrowedOutput = {};
    std::string enumeratedSource = {};
};

class Compiler {
public:
    explicit Compiler(const CInteropSource& source) : source_(source) {}

    std::string generate(std::string_view entry,
        std::string_view symbol,
        std::string_view operation,
        std::string_view module,
        const std::set<std::string>& requiredSymbols,
        bool hostedOwner,
        BorrowedIdentifierAbi borrowed)
    {
        declareHeaders();
        declareTypes();
        declareSymbols();
        operation_ = !operation.empty();
        if (operation_)
            output_ << "#include <pipelang/checked_operation.hpp>\n";
        if (!module.empty()) {
            if (!operation_)
                refuse(0, "an optional module requires a checked operation");
            declareModule(module, requiredSymbols);
        }
        if (borrowed.outputWords) {
            if (!borrowed.enabled || borrowed.outputWords > 16384 / 4)
                refuse(0, "borrowed integer reply exceeds the local storage budget");
            outputWords_ = borrowed.outputWords;
            localArrayBytes_ += outputWords_ * 4;
        }
        if (borrowed.outputBytes) {
            if (!borrowed.enabled || borrowed.outputWords || borrowed.outputBytes > 16384)
                refuse(0, "invalid borrowed byte reply or local storage budget exceeded");
            outputBytes_ = borrowed.outputBytes;
            localArrayBytes_ += outputBytes_;
        }
        emitEntry(entry, symbol, borrowed.enabled);
        if (!operation.empty())
            emitOperation(symbol, operation, hostedOwner);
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

    bool enumeration(const Type& type) const
    {
        return type.arguments.empty() && enums_.contains(type.name);
    }

    bool independentIdentifier(const CInteropImport& acquire) const
    {
        return numericHandle(acquire) &&
            imports_.at(acquire.release)->declaration.parameters.size() == 1;
    }

    bool signedHandle(const CInteropImport& acquire) const
    {
        if (acquire.declaration.result != cInt || acquire.release.empty())
            return false;
        const auto& cleanup = *imports_.at(acquire.release);
        return cleanup.resourceKey.empty() && acquire.resourceKey.empty() &&
            cleanup.declaration.parameters.size() == 1 &&
            cleanup.declaration.parameters.front().type == cInt;
    }

    bool numericHandle(const CInteropImport& acquire) const
    {
        return unsignedHandle(acquire.declaration.result) || signedHandle(acquire);
    }

    // Some C APIs count references by a scalar key and return only a status.
    // The cleanup function must name that key explicitly. Never infer ownership
    // from an arbitrary pair of scalar calls.
    static bool keyedReference(const CInteropImport& acquire, const CInteropImport& release)
    {
        const auto& inputs = acquire.declaration.parameters;
        const auto& cleanup = release.declaration.parameters;
        return acquire.declaration.result == cInt && inputs.size() == 1 && cleanup.size() == 1 &&
            !release.resourceKey.empty() && scalar(inputs.front().type) && scalar(cleanup.front().type);
    }

    bool keyedReference(const CInteropImport& acquire) const
    {
        return keyedReference(acquire, *imports_.at(acquire.release));
    }

    bool ownerlessLease(const CInteropImport& acquire) const
    {
        return independentIdentifier(acquire) || keyedReference(acquire);
    }

    bool parentOwnedIdentifier() const
    {
        return entryLease_ && unsignedHandle(entryLease_->declaration.result) &&
            !independentIdentifier(*entryLease_);
    }

    bool pairedOperation() const
    {
        // Direct entries can receive a borrowed parent from the caller.
        // Arm both releases only when the entry acquires that parent itself.
        return parentOwnedIdentifier() && (operation_ || pairedSite_);
    }

    // A factory can consume an enumerated handle synchronously and return
    // an independent owner. Its release accepts only the new handle and
    // (when present) the same default allocator as the factory.
    bool createsFromElement(const CInteropImport& acquire) const
    {
        if (!createsHandle(acquire))
            return false;
        const auto& inputs = acquire.declaration.parameters;
        if (!wraps(inputs.front().type, "Ptr") || !opaque(inputs.front().type.arguments.front()))
            return false;
        const auto& cleanup = imports_.at(acquire.release)->declaration.parameters;
        const bool context = inputs.size() >= 2 && nullableConstContext(inputs[inputs.size() - 2].type);
        return cleanup.size() == (context ? 2U : 1U) &&
            cleanup.front().type == inputs.back().type.arguments.front();
    }

    bool createsChild(const CInteropImport& acquire) const
    {
        return createsHandle(acquire) && wraps(acquire.declaration.parameters.front().type, "Ptr") &&
            !createsFromElement(acquire);
    }

    bool consumesCreationInputs(const CInteropImport& acquire) const
    {
        const auto& parameters = acquire.declaration.parameters;
        const auto first = parameters.begin() + (createsChild(acquire) || createsFromElement(acquire) ? 1 : 0);
        return std::ranges::all_of(first, parameters.end() - 1, [&](const auto& parameter) {
            const auto& input = parameter.type;
            return scalar(input) || is(input, "CString") || nullableConstContext(input) || nullableOpaque(input) ||
                (wraps(input, "ConstRef") && layout(input.arguments.front()));
        });
    }

    const Type& leaseOwnerType(const CInteropImport& acquire) const
    {
        if (createsChild(acquire))
            return acquire.declaration.parameters.front().type;
        if (createsHandle(acquire))
            return acquire.declaration.parameters.back().type.arguments.front();
        if (wraps(acquire.declaration.result, "Ptr") || independentIdentifier(acquire))
            return acquire.declaration.result;
        return acquire.declaration.parameters.front().type;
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
        if (createsHandle(acquire)) {
            // An opaque parent is admitted only as a second acquisition
            // owned by the same start context. Other inputs are call-scoped.
            if (!consumesCreationInputs(acquire) || release.parameters.empty() || release.parameters.front().type != leaseOwnerType(acquire))
                refuse(offset, "output lease requires a standalone handle without a borrowed parent");
            return acquire;
        }
        const bool returnedOwner = wraps(acquire.declaration.result, "Ptr") &&
            std::ranges::all_of(parameters, [](const auto& parameter) {
                return scalar(parameter.type) || is(parameter.type, "CString");
            });
        const bool suppliedOwner = acquire.declaration.result == cInt &&
            !parameters.empty() && wraps(parameters.front().type, "Ptr") &&
            std::ranges::all_of(parameters.begin() + 1, parameters.end(),
                [](const auto& parameter) { return scalar(parameter.type); });
        const bool numericResource = unsignedHandle(acquire.declaration.result) &&
            !parameters.empty() && wraps(parameters.front().type, "Ptr") &&
            opaque(parameters.front().type.arguments.front()) &&
            release.parameters.size() == 2 && release.parameters.back().type == acquire.declaration.result;
        const bool independent = independentIdentifier(acquire) &&
            std::ranges::all_of(parameters, [&](const auto& parameter) {
                const auto& type = parameter.type;
                return scalar(type) || is(type, "CString") ||
                    (signedHandle(acquire) && wraps(type, "Ref") && is(type.arguments.front(), "cchar")) ||
                    ((wraps(type, "ConstRef") || wraps(type, "Ref")) && layout(type.arguments.front()));
            });
        if ((!returnedOwner && !suppliedOwner && !numericResource && !independent && !keyedReference(acquire)) || release.parameters.empty() ||
            release.parameters.front().type != leaseOwnerType(acquire) ||
            !std::ranges::all_of(release.parameters.begin() + 1, release.parameters.end(),
                [](const auto& parameter) { return scalar(parameter.type); }) ||
            (release.result != cInt && !is(release.result, "void")))
            refuse(offset, "native lease requires one opaque owner, scalar arguments, and a void or cint release");

        return acquire;
    }

    static bool dictionaryInput(const Type& type)
    {
        if (type.name != "Dictionary" || type.arguments.size() != 2)
            return false;

        const auto& key = type.arguments.front();
        if (!scalar(key) || is(key, "float") || is(key, "float32") || is(key, "bool"))
            return false;

        const auto& value = type.arguments.back();
        return scalar(value) || (wraps(value, "FixedArray") &&
            value.fixedExtent.value_or(0) > 0 && scalar(value.arguments.front()));
    }

    static bool directOutput(const Type& type)
    {
        if (!wraps(type, "Out"))
            return false;
        const auto& value = type.arguments.front();
        return scalar(value) || (wraps(value, "FixedArray") && value.fixedExtent.value_or(0) > 0 &&
            is(value.arguments.front(), "cchar"));
    }

    bool nullableConstContext(const Type& type) const
    {
        if (!wraps(type, "Optional"))
            return false;
        const auto& pointer = type.arguments.front();
        return wraps(pointer, "ConstRef") && opaque(pointer.arguments.front());
    }

    bool optionalInputArray(const Type& type) const
    {
        if (!wraps(type, "Optional") || !wraps(type.arguments.front(), "ConstRef"))
            return false;
        const auto& element = type.arguments.front().arguments.front();
        return scalar(element) || layout(element);
    }

    static bool explicitZeroCount(const Expr& count)
    {
        if (count->kind == "integer")
            return count->text == "0";
        return count->kind == "call" && count->children.size() == 2 &&
            count->children.front()->kind == "name" && count->children.front()->text == "toCUInt" &&
            count->children[1]->kind == "integer" && count->children[1]->text == "0";
    }

    bool handleOutput(const Type& type) const
    {
        if (!wraps(type, "OwnedOut"))
            return false;
        const auto& pointer = type.arguments.front();
        return wraps(pointer, "Ptr") && opaque(pointer.arguments.front());
    }

    bool borrowedOutput(const Type& type) const
    {
        return wraps(type, "BorrowedOut") && wraps(type.arguments.front(), "Ptr") &&
            opaque(type.arguments.front().arguments.front());
    }

    bool lendsHandle(const CInteropImport& import) const
    {
        const auto& method = import.declaration;
        const auto& parameters = method.parameters;
        if (!import.release.empty() || import.releases || parameters.size() < 2 ||
            !wraps(parameters.front().type, "Ptr") || !opaque(parameters.front().type.arguments.front()) ||
            !borrowedOutput(parameters.back().type))
            return false;
        if (is(method.result, "void"))
            return std::ranges::all_of(parameters.begin() + 1, parameters.end() - 1,
                [](const Field& parameter) { return scalar(parameter.type); });

        return (method.result == cInt || enumeration(method.result)) && parameters.size() == 3 &&
            wraps(parameters[1].type, "ConstRef") && layout(parameters[1].type.arguments.front());
    }

    bool retainedOutput(const Type& type) const
    {
        if (!wraps(type, "RetainedOut") || !wraps(type.arguments.front(), "FixedArray"))
            return false;
        const auto& array = type.arguments.front();
        return array.fixedExtent.value_or(0) >= 1 && array.fixedExtent.value_or(0) <= 64 &&
            wraps(array.arguments.front(), "Ptr") && opaque(array.arguments.front().arguments.front());
    }

    static bool mappedOutput(const Type& type)
    {
        return wraps(type, "MappedOut") && is(type.arguments.front(), "byte");
    }

    bool mapsBytes(const CInteropImport& import) const
    {
        const auto& method = import.declaration;
        const auto& parameters = method.parameters;
        if (import.release.empty() || import.releases || parameters.size() != 6 ||
            (method.result != cInt && !enumeration(method.result)))
            return false;
        const auto opaquePointer = [&](const Type& type) {
            return wraps(type, "Ptr") && opaque(type.arguments.front());
        };
        return opaquePointer(parameters[0].type) && opaquePointer(parameters[1].type) &&
            is(parameters[2].type, "culong") && is(parameters[3].type, "culong") &&
            is(parameters[4].type, "cuint") && mappedOutput(parameters[5].type);
    }

    bool fillsRetainedSlots(const CInteropImport& import) const
    {
        const auto& method = import.declaration;
        const auto& parameters = method.parameters;
        if (!import.release.empty() || import.releases || (method.result != cInt && !enumeration(method.result)) ||
            parameters.empty() || !wraps(parameters.front().type, "Ptr") ||
            !opaque(parameters.front().type.arguments.front()) || !retainedOutput(parameters.back().type))
            return false;
        if (parameters.size() == 3)
            return wraps(parameters[1].type, "ConstRef") && layout(parameters[1].type.arguments.front());
        return parameters.size() == 4 && wraps(parameters[1].type, "Ptr") &&
            opaque(parameters[1].type.arguments.front()) && wraps(parameters[2].type, "Ref") &&
            is(parameters[2].type.arguments.front(), "cuint");
    }

    bool createsHandle(const CInteropImport& import) const
    {
        const auto& method = import.declaration;
        return !import.release.empty() && !method.parameters.empty() &&
            (enumeration(method.result) || method.result == cInt) &&
            handleOutput(method.parameters.back().type);
    }

    bool nullableOpaque(const Type& type) const
    {
        if (!wraps(type, "Optional"))
            return false;
        const auto& pointer = type.arguments.front();
        return wraps(pointer, "Ptr") && opaque(pointer.arguments.front());
    }

    bool nullableRecordArray(const Type& type) const
    {
        if (!wraps(type, "Optional"))
            return false;
        const auto& pointer = type.arguments.front();
        return wraps(pointer, "Ptr") && layout(pointer.arguments.front());
    }

    bool nullableHandleArray(const Type& type) const
    {
        if (!wraps(type, "Optional"))
            return false;
        const auto& table = type.arguments.front();
        if (!wraps(table, "Ptr"))
            return false;
        const auto& handle = table.arguments.front();
        return wraps(handle, "Ptr") && opaque(handle.arguments.front());
    }

    static bool dictionaryOutput(const Type& type)
    {
        return wraps(type, "Out") && dictionaryInput(type.arguments.front());
    }

    static bool dictionaryParameter(const Type& type)
    {
        return dictionaryInput(type) || dictionaryOutput(type);
    }

    static const Type& dictionaryPayload(const Type& type)
    {
        return dictionaryOutput(type) ? type.arguments.front() : type;
    }

    std::string dictionaryType(const Type& type, std::size_t offset) const
    {
        const auto& value = type.arguments.back();
        std::string mapped;
        if (wraps(value, "FixedArray")) {
            mapped = "std::array<" + cppType(value.arguments.front(), offset) + ", " +
                std::to_string(*value.fixedExtent) + ">";
        } else {
            mapped = cppType(value, offset);
        }
        return "pipelang::native::NativeDictionary<" + cppType(type.arguments.front(), offset) +
            ", " + mapped + ">";
    }

    std::string cppType(const Type& type, std::size_t offset) const
    {
        if (scalar(type))
            return scalarTypes.at(type.name);
        if (is(type, "void"))
            return "void";
        if (is(type, "CStringList"))
            return "const char* const*";
        if (is(type, "CString"))
            return "const char*";
        if (handleOutput(type) || borrowedOutput(type))
            return cppType(type.arguments.front(), offset) + '*';
        if (retainedOutput(type))
            return cppType(type.arguments.front().arguments.front(), offset) + '*';
        if (mappedOutput(type))
            return "void**";
        if (ownedOutput(type))
            return "unsigned char**";
        if (wraps(type, "ConstElements"))
            return "const unsigned char*";
        if (is(type, "ConstByteData"))
            return "const unsigned char*";
        if (is(type, "ConstBytes"))
            return "const void*";
        if (wraps(type, "ConstRef")) {
            if (wraps(type.arguments.front(), "Ptr") && opaque(type.arguments.front().arguments.front()))
                return cppType(type.arguments.front(), offset) + " const*";
            return "const " + cppType(type.arguments.front(), offset) + '*';
        }
        if (nullableOpaque(type) || nullableRecordArray(type) || nullableHandleArray(type) ||
            nullableConstContext(type) || optionalInputArray(type))
            return cppType(type.arguments.front(), offset);
        if (layout(type) || opaque(type) || enumeration(type))
            return "::" + type.name;
        if (wraps(type, "ErasedPtr"))
            return "void*";
        if (wraps(type, "Ptr") || wraps(type, "Ref"))
            return cppType(type.arguments.front(), offset) + '*';
        const bool readOnlyView = wraps(type, "LeaseView") || wraps(type, "CallView");
        if (wraps(type, "LeaseStart") || wraps(type, "Lease") || readOnlyView) {
            const auto& acquire = leaseAcquisition(type, offset);
            const auto owner = ownerlessLease(acquire) ? "void" :
                cppType(leaseOwnerType(acquire).arguments.front(), offset);
            const auto context = type.name == "LeaseStart" ? "NativeLeaseStart" : "NativeLeaseFrame";
            const std::string qualifier = readOnlyView ? "const " : "";
            return qualifier + "pipelang::native::" + std::string(context) + '<' + owner +
                ", &" + functionName(acquire.declaration.name) + ", &" + functionName(acquire.release) + ">*";
        }
        refuse(offset, "unsupported type " + type.text());
    }

    // The first parameter is the actual C allocation element. The second
    // declares the logical representation the API promises on success.
    static bool ownedOutput(const Type& type)
    {
        return type.name == "OwnedOut" && type.arguments.size() == 2 &&
            is(type.arguments.front(), "byte") && scalar(type.arguments.back()) &&
            !is(type.arguments.back(), "bool");
    }

    static bool allocatesOutput(const CInteropImport& import)
    {
        const auto& method = import.declaration;
        return !import.release.empty() && method.result == cInt &&
            !method.parameters.empty() && ownedOutput(method.parameters.back().type);
    }

    bool abiArgument(const Type& type) const
    {
        return scalar(type) || enumeration(type) ||
            (wraps(type, "Ptr") && opaque(type.arguments.front())) ||
            (wraps(type, "Ref") && layout(type.arguments.front()));
    }

    bool abiField(const Type& type) const
    {
        if (scalar(type) || enumeration(type) || layout(type))
            return true;
        if (is(type, "CString"))
            return true;
        if (wraps(type, "ConstRef"))
            return layout(type.arguments.front()) || scalar(type.arguments.front()) || enumeration(type.arguments.front()) ||
                (wraps(type.arguments.front(), "Ptr") && opaque(type.arguments.front().arguments.front()));
        if (wraps(type, "ErasedPtr"))
            return layout(type.arguments.front()) != nullptr;
        if (!wraps(type, "Ptr"))
            return false;
        const auto& pointee = type.arguments.front();
        return scalar(pointee) || layout(pointee) || opaque(pointee) ||
            (wraps(pointee, "Ptr") && layout(pointee.arguments.front()));
    }

    bool fixedRecordElement(const Type& type) const
    {
        const auto* record = layout(type);
        if (!record || record->fields.empty())
            return false;

        return std::ranges::all_of(record->fields, [&](const auto& field) {
            return !field.arrayLength &&
                (scalar(field.declaration.type) || enumeration(field.declaration.type));
        });
    }

    void declareHeaders()
    {
        output_ << R"CPP(#include <bit>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <limits>
#if defined(_WIN32) && defined(PIPELANG_C_INTEROP_ULONG_OWNER)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif
#include <type_traits>
#include <utility>
#include <variant>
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
static_assert(sizeof(short) == 2 && sizeof(int) == 4 && sizeof(unsigned int) == 4 && std::numeric_limits<unsigned char>::digits == 8);
static_assert(sizeof(void*) == 8);
#ifdef _WIN32
#if !defined(__MINGW64__) && !defined(PIPELANG_C_INTEROP_ULONG_OWNER)
#error Checked Windows C interop requires a 64-bit MinGW compiler
#endif
static_assert(sizeof(long) == 4 && sizeof(unsigned long) == 4);
#else
static_assert(sizeof(long) == 8 && sizeof(unsigned long) == 8);
#endif
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);

namespace {
struct pl_invalid_access {};

// Portable exports pass an unsigned long. Ordinary object callers use pthread_t.
#ifdef PIPELANG_C_INTEROP_ULONG_OWNER
using pl_thread_id = unsigned long;
#else
using pl_thread_id = pthread_t;
#endif

[[maybe_unused]] double pl_finite(double value)
{
    if (!std::isfinite(value))
        throw pl_invalid_access{};
    return value;
}

template<class T>
T* pl_required_handle(T* handle)
{
    if (!handle)
        throw pl_invalid_access{};
    return handle;
}

template<class View>
View pl_byte_slice(const View& source, int offset, int length)
{
    if (offset < 0 || length < 0 || static_cast<unsigned>(offset) > source.length ||
        static_cast<unsigned>(length) > source.length - static_cast<unsigned>(offset))
        throw pl_invalid_access{};
    if (length == 0)
        return {nullptr, 0};
    if (!source.data)
        throw pl_invalid_access{};
    const auto* bytes = static_cast<const unsigned char*>(source.data);
    return {bytes + offset, static_cast<unsigned>(length)};
}

template<class Handle>
Handle* pl_checked_borrow(Handle* handle)
{
    if (!handle)
        throw pl_invalid_access{};
    return handle;
}

template<class Lease, class Enum>
void pl_remember_enum(Lease* lease, Enum value)
{
    if (!lease->rememberEnum(value))
        throw pl_invalid_access{};
}

template<class Enum, class Lease>
Enum pl_read_enum(const Lease* lease)
{
    const auto value = lease->template readEnum<Enum>();
    if (!value)
        throw pl_invalid_access{};
    return *value;
}

template<class Scalar, class View>
Scalar pl_read_scalar(const View& view, int offset)
{
    if (offset < 0 || view.length < sizeof(Scalar) ||
        static_cast<unsigned int>(offset) > view.length - sizeof(Scalar))
        throw pl_invalid_access{};
    Scalar value;
    const auto* bytes = static_cast<const unsigned char*>(view.data);
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

template<class Row, std::size_t Count>
const Row* pl_checked_table(const Row (&rows)[Count], unsigned int count)
{
    if (count != Count)
        throw pl_invalid_access{};
    return rows;
}

template<class Scalar> struct pl_scalar_reference {
    Scalar value;

    const Scalar* address() const { return &value; }
};

template<class Handle> struct pl_handle_reference {
    Handle value;

    template<class Count> const Handle* checked(Count count) const
    {
        if (!value || count != 1)
            throw pl_invalid_access{};
        return &value;
    }
};

template<class Handle, std::size_t Size> struct pl_handle_array {
    Handle values[Size];

    const Handle* checked(unsigned int count) const
    {
        if (count != Size)
            throw pl_invalid_access{};
        for (const auto value : values) {
            if (!value)
                throw pl_invalid_access{};
        }
        return values;
    }
};

template<class Value, class Error>
Value pl_checked_slot_value(const std::variant<Value, Error>& result)
{
    const auto* value = std::get_if<Value>(&result);
    if (!value)
        throw pl_invalid_access{};
    return *value;
}

template<class Storage, class Provider>
int pl_map_range(Storage* storage, unsigned long offset, unsigned long length, unsigned int flags,
                 Provider provider)
{
    if (!length || length > std::numeric_limits<unsigned long>::max() - offset)
        throw pl_invalid_access{};
    return pl_checked_slot_value(storage->map(length, [&](void** destination) {
        return provider(offset, length, flags, destination);
    }));
}

template<class Handle, std::size_t Extent, class Lease>
auto& pl_retained_slots(Lease* lease)
{
    return *pl_checked_slot_value(lease->template retainedSlots<Handle, Extent>());
}

template<class Slots, class Count, class Provider>
auto pl_fill_retained_slots(Slots& slots, Count count, Provider provider)
{
    if (!std::in_range<std::size_t>(count))
        throw pl_invalid_access{};
    return pl_checked_slot_value(slots.fill(static_cast<std::size_t>(count), std::move(provider)));
}

template<class Slots>
auto pl_retained_slot(const Slots& slots, int index)
{
    if (index < 0)
        throw pl_invalid_access{};
    return pl_checked_slot_value(slots.at(static_cast<std::size_t>(index)));
}

template<class Table>
int pl_string_index(Table table, int index)
{
    if (!table.entries || index < 0 || index >= table.count)
        throw pl_invalid_access{};
    return index;
}

// A count query never grants ownership. Only a successful fill publishes
// non-null entries from the prefix reported by the provider.
template<class Row, std::size_t Capacity>
struct pl_output_table {
    using RowType = Row;
    Row rows[Capacity]{};
    unsigned int available = 0;

    template<class Query>
    auto fill(unsigned int& count, Query query)
    {
        available = 0;
        const unsigned int requested = count;
        if (requested > Capacity)
            throw pl_invalid_access{};
        for (auto& row : rows)
            row = Row{};
        if constexpr (std::is_void_v<decltype(query(rows))>) {
            query(rows);
            publish(count, requested);
        } else {
            const auto status = query(rows);
            if (status == decltype(status){})
                publish(count, requested);
            return status;
        }
    }

    void publish(unsigned int count, unsigned int requested)
    {
        if (count > requested)
            throw pl_invalid_access{};
        if constexpr (std::is_pointer_v<Row>) {
            for (unsigned int index = 0; index < count; ++index) {
                if (!rows[index])
                    throw pl_invalid_access{};
            }
        }
        available = count;
    }

    const Row& at(int index) const
    {
        if (index < 0 || static_cast<unsigned int>(index) >= Capacity ||
            static_cast<unsigned int>(index) >= available)
            throw pl_invalid_access{};
        return rows[index];
    }
};
template<class T, class U> T pl_narrow(U value)
{
    if (!std::in_range<T>(value))
        throw pl_invalid_access{};
    return static_cast<T>(value);
}
[[maybe_unused]] float pl_float32(double value)
{
    if (!std::isfinite(value) || value > std::numeric_limits<float>::max() ||
        value < -std::numeric_limits<float>::max())
        throw pl_invalid_access{};
    return static_cast<float>(value);
}
template<class T, std::size_t N> T& pl_field_at(T (&field)[N], int index)
{
    if (index < 0 || static_cast<std::size_t>(index) >= N)
        throw pl_invalid_access{};
    return field[index];
}
template<class T, std::size_t N> void pl_set_field(T (&field)[N], int index, T value)
{
    pl_field_at(field, index) = value;
}

// The identifier only lives in this argument copy through the foreign call.
// The source record cannot observe it or mutations made by the callee.
template<class T> struct pl_argument_copy {
    T value;

    template<class Bind> T* bind(Bind assign)
    {
        assign(value);
        return &value;
    }

    template<class Bind, class... References> T* bindReferences(Bind assign, References*... references)
    {
        assign(value, references...);
        return &value;
    }
};
struct pl_step_limit {};
template<std::size_t N> void pl_set_bit(unsigned char (&buffer)[N], int bit)
{
    if (bit < 0 || static_cast<std::size_t>(bit) >= N * 8)
        throw pl_invalid_access{};
    buffer[bit / 8] |= static_cast<unsigned char>(1u << (bit % 8));
}
template<class T> struct pl_view {
    const T* data;
    int count;
    const T& at(int index) const {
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
// Copy from byte storage without imposing C++ object alignment or aliasing.
template<class T> struct pl_output_view {
    const unsigned char* data;
    int count;

    pl_output_view(const unsigned char* source, int length, int limit) : data(source), count(length)
    {
        if (length < 0 || length > limit || (length != 0 && !source))
            throw pl_invalid_access{};
    }

    T at(int index) const
    {
        if (index < 0 || index >= count)
            throw pl_invalid_access{};
        T value;
        std::memcpy(&value, data + sizeof(T) * static_cast<std::size_t>(index), sizeof(T));
        return value;
    }
};
template<class T> const T& pl_read_record(const void* data) {
    if (data == nullptr || reinterpret_cast<std::uintptr_t>(data) % alignof(T) != 0)
        throw pl_invalid_access{};
    return *static_cast<const T*>(data);
}
// Read only the common tag until the external contract selects the wider record.
[[maybe_unused]] int pl_record_tag(const void* data) {
    if (!data || reinterpret_cast<std::uintptr_t>(data) % alignof(int) != 0)
        throw pl_invalid_access{};
    int tag;
    std::memcpy(&tag, data, sizeof(tag));
    return tag;
}
template<class Cleanup> struct pl_cleanup {
    Cleanup cleanup;
    ~pl_cleanup() noexcept { cleanup(); }
};
template<class Cleanup> pl_cleanup(Cleanup) -> pl_cleanup<Cleanup>;

[[maybe_unused]] const char* pl_buffer_text(const char* data, std::size_t capacity) {
    if (!std::memchr(data, 0, capacity))
        throw pl_invalid_access{};
    return data;
}
template<class Frame> std::uint64_t pl_live_identifier(Frame* frame) {
    if (!frame->handleActive())
        throw pl_invalid_access{};
    return frame->identifier();
}
template<class Frame> const char* pl_retained_text(Frame* frame) {
    if (!frame->storageActive() || !frame->retainedText() ||
        frame->retainedCapacity() == 0 || frame->retainedCapacity() > 16384)
        throw pl_invalid_access{};
    return pl_buffer_text(frame->retainedText(), frame->retainedCapacity());
}
template<class PlReleaseStatus> int pl_release_status(PlReleaseStatus status) {
    if (!status || !status->reported)
        throw pl_invalid_access{};
    return status->value;
}
template<class Frame> void pl_commit_storage(Frame* frame) {
    if (!frame->commitStorage())
        throw pl_invalid_access{};
}

// Check against the authored function pointer type. Passing the actual
// function by address preserves its declaration attributes and accepts the
// standard noexcept conversion without instantiating an attributed type.
template<class Function> constexpr bool pl_c_signature(Function*) {
    return true;
}
template<class Function> constexpr bool pl_c_signature(...) {
    return false;
}
[[maybe_unused]] bool pl_overlapping_storage(
    const void* left, std::size_t left_size, const void* right, std::size_t right_size)
{
    const auto first = reinterpret_cast<std::uintptr_t>(left);
    const auto second = reinterpret_cast<std::uintptr_t>(right);
    return first <= second ? second - first < left_size : first - second < right_size;
}
[[maybe_unused]] const char* pl_checked_text(const void* data, unsigned int size) {
    const auto* text = static_cast<const char*>(data);
    if (!text || size == 0 || text[size - 1] != 0 || std::memchr(text, 0, size - 1))
        throw pl_invalid_access{};
    return text;
}
[[maybe_unused]] int pl_checked_int(unsigned int value) {
    if (!std::in_range<int>(value))
        throw pl_invalid_access{};
    return static_cast<int>(value);
}
template<class Enum>
int pl_enum_status(Enum value) {
    using Storage = std::underlying_type_t<Enum>;
    const auto status = static_cast<Storage>(value);
    if constexpr (std::numeric_limits<Storage>::digits > std::numeric_limits<int>::digits) {
        if (status > static_cast<Storage>(std::numeric_limits<int>::max()))
            throw pl_invalid_access{};
        if constexpr (std::is_signed_v<Storage>) {
            if (status < static_cast<Storage>(std::numeric_limits<int>::min()))
                throw pl_invalid_access{};
        }
    }
    return static_cast<int>(status);
}
[[maybe_unused]] bool pl_has_text(const char* value) {
    return value && *value;
}
[[maybe_unused]] int pl_multiply(int left, int right) {
    const auto result = static_cast<std::int64_t>(left) * right;
    if (result < std::numeric_limits<int>::min() || result > std::numeric_limits<int>::max())
        throw pl_invalid_access{};
    return static_cast<int>(result);
}
[[maybe_unused]] unsigned int pl_shift_count(unsigned int count) {
    if (count >= std::numeric_limits<unsigned int>::digits)
        throw pl_invalid_access{};
    return count;
}
[[maybe_unused]] int pl_add(int left, int right) {
    const auto result = static_cast<std::int64_t>(left) + right;
    if (result < std::numeric_limits<int>::min() || result > std::numeric_limits<int>::max())
        throw pl_invalid_access{};
    return static_cast<int>(result);
}
}
)CPP";
    }

    void claim(const std::string& name, std::size_t offset)
    {
        if (scalarTypes.contains(name) || name == "Ptr" || name == "Ref" || name == "View" || name == "ErasedPtr" ||
            name == "rememberEnum" || name == "readEnum" ||
            name == "LeaseStart" || name == "Lease" || name == "LeaseView" || name == "CallView" ||
            name == "scalarRef" || name == "endLease" ||
            name == "endLeaseAfterChildLoss" || name == "retainParentAfterChildLoss" ||
            name == "endLeaseWithCleanupStatus" ||
            name == "closeLeaseHandle" || name == "removeLeaseStorage" || name == "commitLeaseStorage" ||
            name == "hasLeaseHandle" || name == "hasLeaseStorage" || name == "leaseCString" ||
            name == "addressWithRecord" || name == "addressWithLease" || name == "addressWithHandle" || name == "addressWithIdentifier" || name == "handleRef" ||
            name == "handleArrayRef" || name == "tableRef" || name == "wordRef" ||
            name == "ConstElements" || name == "ConstRef" || name == "ByteView" || name == "ConstBytes" || name == "ConstByteData" ||
            name == "toCUInt" || name == "toByte" || name == "toCShort" || name == "toCUShort" || name == "toFloat" ||
            name == "toFloat32" || name == "writeCUInt" ||
            name == "CStringList" || name == "CStringTable" || name == "CString" || name == "asCString" || name == "copyCString" || name == "writeCString" || name == "writeCInt" ||
            name == "MappedOut" || name == "mapBytes" || name == "copyMappedBytes" || name == "unmapBytes" ||
            name == "toCLong" || name == "OwnedOut" || name == "BorrowedOut" || name == "RetainedOut" ||
            name == "retainedSlots" || name == "stagedSlot" || name == "toCULong" || name == "hasCString" ||
            name == "matchesHandle" || name == "matchesSource" ||
            name == "writeCULong" || name == "writeCLong" || name == "writeFloat32" || name == "writeFloat" ||
            name == "readErrno" || name == "operationCancelled" || name == "isNull" || name == "packetScratch" ||
            name == "zeroed" || name == "bitMask" || name == "constantView" || name == "addressOf" || name == "popCount" || name == "toInt" || !names_.insert(name).second)
            refuse(offset, "duplicate or reserved C declaration " + name);
    }

    void declareTypes()
    {
        for (const auto& name : source_.enumTypes) {
            claim(name, 0);
            enums_.insert(name);
            output_ << "static_assert(std::is_enum_v<::" << name << ">, \"expected C enum "
                    << name << "\");\n";
        }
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
                const bool strings = is(declaration.type, "CStringList");
                if (strings) {
                    if (fields.empty() || field.arrayLength)
                        refuse(declaration.offset, "CStringList requires a preceding cuint count");
                    const auto& count = item.fields[fields.size() - 1];
                    if (count.arrayLength || !is(count.declaration.type, "cuint"))
                        refuse(declaration.offset, "CStringList requires a preceding cuint count");
                }
                if ((!strings && !abiField(declaration.type)) || !fields.insert(declaration.name).second)
                    refuse(declaration.offset, "invalid or duplicate C layout field " + declaration.name);
                const auto& member = field.arrayLength ? field.arrayMember : declaration.name;
                auto expected = cppType(declaration.type, declaration.offset);
                if (field.arrayLength) {
                    if (!scalar(declaration.type) && !fixedRecordElement(declaration.type))
                        refuse(declaration.offset, "C array field requires scalar elements or scalar-only record elements");
                    expected += "[" + std::to_string(field.arrayLength) + "]";
                }
                output_ << "static_assert(std::is_same_v<decltype(::" << item.name << "::"
                        << member << "), " << expected
                        << "> && offsetof(::" << item.name << ", " << member << ") == "
                        << field.byteOffset << ", \"C layout mismatch for " << item.name << '.'
                        << declaration.name << "\");\n";
            }
        }
    }

    static bool unsignedHandle(const Type& type)
    {
        return is(type, "cuint") || is(type, "culong");
    }

    // Existing pointer-first calls always consume the next argument. Only
    // a final ConstBytes can use its preceding count, leaving offsets alone.
    static std::size_t byteCountIndex(std::size_t index, std::size_t arity)
    {
        if (index + 1 < arity)
            return index + 1;
        if (index > 0)
            return index - 1;
        return arity;
    }

    void declareSymbols()
    {
        for (const auto& constant : source_.constants) {
            claim(constant.name, constant.offset);
            if (enumeration(constant.type)) {
                const auto cpp = cppType(constant.type, constant.offset);
                output_ << "static_assert(std::is_same_v<decltype(" << constant.name << "), " << cpp
                        << ">, \"C enum constant type mismatch: " << constant.name << "\");\n"
                        << "[[maybe_unused]] constexpr " << cpp << " pl_constant_" << constant.name
                        << " = " << constant.name << ";\n";
                constants_.emplace(constant.name, Value{constant.type, "pl_constant_" + constant.name});
                continue;
            }
            if (!is(constant.type, "cint") && !is(constant.type, "cuint") &&
                !is(constant.type, "cushort") && !is(constant.type, "clong") && !is(constant.type, "culong"))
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
            const bool returnsHandle = wraps(method.result, "Ptr") &&
                opaque(method.result.arguments.front());
            const bool borrowedResult = import.release.empty() && !import.releases &&
                (is(method.result, "CString") || returnsHandle);
            const bool returnsRecords = wraps(method.result, "Ptr") &&
                layout(method.result.arguments.front()) && !import.release.empty();
            const bool acquiresHandle = (!import.release.empty() && returnsHandle) || returnsRecords;
            if (!acquiresHandle && !borrowedResult && !is(method.result, "void") &&
                !scalar(method.result) && !enumeration(method.result))
                refuse(method.offset, "C imports return only scalars or void");
            if (!acquiresHandle && !createsHandle(import) && !mapsBytes(import) && !import.release.empty() && !unsignedHandle(method.result) &&
                !is(method.result, "void") && !is(method.result, "cint"))
                refuse(method.offset, "C acquisition must return a cint status");
            output_ << "#if defined(" << method.name << ")\n#error C import names a macro: "
                    << method.name << "\n#endif\n";
            output_ << "using pl_signature_" << method.name << " = " << cppType(method.result, method.offset) << '(';
            std::set<std::string> names;
            for (std::size_t index = 0; index < method.parameters.size(); ++index) {
                const auto& parameter = method.parameters[index];
                const bool readOnlyRecord = wraps(parameter.type, "ConstRef") &&
                    layout(parameter.type.arguments.front()) && !import.releases;
                const bool readOnlyHandle = wraps(parameter.type, "ConstRef") &&
                    wraps(parameter.type.arguments.front(), "Ptr") &&
                    opaque(parameter.type.arguments.front().arguments.front()) && !import.releases;
                const bool pairedScalar = !import.releases && import.release.empty() && index >= 2 &&
                    wraps(parameter.type, "ConstRef") && elementInteger(parameter.type.arguments.front()) &&
                    wraps(method.parameters[index - 1].type, "ConstRef") &&
                    wraps(method.parameters[index - 1].type.arguments.front(), "Ptr") &&
                    (method.parameters[index - 2].type == cInt || is(method.parameters[index - 2].type, "cuint"));
                const bool elementInput = wraps(parameter.type, "ConstElements") &&
                    elementInteger(parameter.type.arguments.front()) && import.release.empty() && !import.releases &&
                    index + 1 < method.parameters.size() && method.parameters[index + 1].type == cInt;
                const auto byteCount = byteCountIndex(index, method.parameters.size());
                const bool signedByteInput = is(parameter.type, "ConstByteData") && !import.releases &&
                    import.release.empty() && index + 1 < method.parameters.size() &&
                    method.parameters[index + 1].type == cInt;
                const bool byteInput = is(parameter.type, "ConstBytes") && !import.releases &&
                    import.release.empty() && byteCount < method.parameters.size() &&
                    (is(method.parameters[byteCount].type, "cuint") || is(method.parameters[byteCount].type, "culong"));
                const bool textInput = is(parameter.type, "CString");
                const bool localReference = wraps(parameter.type, "Ref") &&
                    scalar(parameter.type.arguments.front()) &&
                    (import.release.empty() || returnsRecords || allocatesOutput(import) || method.result == cInt) &&
                    !import.releases;
                // Only a returned record handle can supply this parameter.
                // Borrowed rows and local layouts never become handles.
                const bool recordHandle = wraps(parameter.type, "Ptr") && layout(parameter.type.arguments.front()) &&
                    (import.releases || returnsRecords || import.release.empty());
                const bool defaultHandle = createsHandle(import) && index > 0 && nullableOpaque(parameter.type);
                const bool optionalPointer = defaultHandle || (!import.releases && import.release.empty() &&
                    (nullableOpaque(parameter.type) || nullableRecordArray(parameter.type) ||
                     nullableHandleArray(parameter.type)));
                const bool output = (allocatesOutput(import) || createsHandle(import) || mapsBytes(import)) &&
                    index + 1 == method.parameters.size();
                const bool borrowed = lendsHandle(import) && index + 1 == method.parameters.size();
                const bool retained = fillsRetainedSlots(import) && index + 1 == method.parameters.size();
                // Each nullable input has its own immediately preceding count.
                // The call checks that exact operand before emitting nullptr.
                const bool countedInput = optionalInputArray(parameter.type) && index > 0 &&
                    import.release.empty() && !import.releases &&
                    (method.parameters[index - 1].type == cInt || is(method.parameters[index - 1].type, "cuint"));
                const bool defaultContext = nullableConstContext(parameter.type) &&
                    ((createsHandle(import) && index + 2 == method.parameters.size()) ||
                     (import.releases && index + 1 == method.parameters.size() &&
                      (index == 1 || index == 2)));
                const bool wordOutput = !import.releases && import.release.empty() &&
                    wraps(parameter.type, "ErasedPtr") && is(parameter.type.arguments.front(), "culong") &&
                    index > 0 && is(method.parameters[index - 1].type, "culong");
                const bool freeOutput = import.releases && method.parameters.size() == 1 &&
                    wraps(parameter.type, "ErasedPtr") && is(parameter.type.arguments.front(), "byte");
                if ((!abiArgument(parameter.type) && !readOnlyRecord && !readOnlyHandle && !elementInput && !signedByteInput && !byteInput && !output && !borrowed && !retained && !freeOutput &&
                     !wordOutput && !optionalPointer && !defaultContext && !textInput && !localReference &&
                     !recordHandle && !countedInput && !pairedScalar) ||
                    !names.insert(parameter.name).second)
                    refuse(parameter.offset, "invalid or duplicate C parameter " + parameter.name);
                if (index != 0)
                    output_ << ", ";
                output_ << cppType(parameter.type, parameter.offset);
            }
            output_ << ");\nstatic_assert(pl_c_signature<pl_signature_" << method.name
                    << ">(&::" << method.name << "), \"C signature mismatch for "
                    << method.name << "\");\n"
                    << "extern \"C\" decltype(" << method.name << ") " << method.name << ";\n";
        }
        for (const auto& import : source_.imports) {
            if (import.release.empty())
                continue;
            const auto release = imports_.find(import.release);
            if (release == imports_.end() || !release->second->releases)
                refuse(import.declaration.offset, "acquisition requires a declared release symbol");
            if (is(import.declaration.result, "void")) {
                const auto& cleanup = release->second->declaration;
                if (!import.declaration.parameters.empty() || !cleanup.parameters.empty() ||
                    !is(cleanup.result, "void") || !release->second->resourceKey.empty())
                    refuse(import.declaration.offset, "unconditional acquisition requires parameterless void calls");
                continue;
            }
            if (unsignedHandle(import.declaration.result)) {
                const auto& cleanup = release->second->declaration;
                if (import.successOperator != "!=" || import.successValue->kind != "integer" ||
                    import.successValue->text != "0")
                    refuse(import.declaration.offset, "unsigned handle acquisition requires succeeds != 0");
                if (!release->second->resourceKey.empty() || !import.resourceKey.empty() ||
                    cleanup.parameters.empty() || cleanup.parameters.back().type != import.declaration.result)
                    refuse(cleanup.offset, "release must end with the acquired unsigned handle");
                for (std::size_t index = 0; index + 1 < cleanup.parameters.size(); ++index) {
                    if (!wraps(cleanup.parameters[index].type, "Ptr"))
                        refuse(cleanup.offset, "unsigned handle release accepts only preceding opaque owners");
                }
                continue;
            }
            if (signedHandle(import)) {
                if (import.successOperator != "!=" || !statusConstant(import.successValue) ||
                    scalarValue(import.successValue, {}).type != cInt)
                    refuse(import.declaration.offset, "signed handle acquisition requires succeeds != a negative cint constant");
                output_ << "static_assert(" << scalarValue(import.successValue, {}).code
                        << " < 0, \"signed handle failure sentinel must be negative\");\n";
                continue;
            }
            if (wraps(import.declaration.result, "Ptr")) {
                const auto& cleanup = release->second->declaration;
                if (import.successOperator != "!=" || import.successValue->kind != "null")
                    refuse(import.declaration.offset, "opaque acquisition requires succeeds != null");
                if (!release->second->resourceKey.empty() || cleanup.parameters.size() != 1 ||
                    cleanup.parameters.front().type != import.declaration.result)
                    refuse(cleanup.offset, "opaque release must take only the returned handle");
                continue;
            }
            if (createsHandle(import)) {
                const auto& parameters = import.declaration.parameters;
                const auto& cleanup = release->second->declaration;
                const bool context = parameters.size() >= 2 &&
                    nullableConstContext(parameters[parameters.size() - 2].type);
                const auto& first = parameters.front().type;
                const bool parent = createsChild(import);
                const std::size_t childIndex = parent ? 1 : 0;
                if (cleanup.parameters.size() != childIndex + (context ? 2U : 1U) ||
                    (parent && cleanup.parameters.front().type != first) ||
                    cleanup.parameters[childIndex].type != parameters.back().type.arguments.front() ||
                    (context && cleanup.parameters.back().type != parameters[parameters.size() - 2].type) ||
                    (cleanup.result != cInt && !is(cleanup.result, "void")) ||
                    !release->second->resourceKey.empty() || !import.resourceKey.empty())
                    refuse(cleanup.offset, "owned handle requires a matching release and context");
                if (import.successOperator != "==" || !statusConstant(import.successValue) ||
                    scalarValue(import.successValue, {}).type != import.declaration.result)
                    refuse(import.declaration.offset, "owned handle requires an exact success status");
                continue;
            }
            if (mapsBytes(import)) {
                const auto& cleanup = release->second->declaration;
                const auto& parameters = import.declaration.parameters;
                if (!is(cleanup.result, "void") || cleanup.parameters.size() != 2 ||
                    cleanup.parameters[0].type != parameters[0].type ||
                    cleanup.parameters[1].type != parameters[1].type ||
                    !import.resourceKey.empty() || !release->second->resourceKey.empty())
                    refuse(cleanup.offset, "mapped output requires a release on the exact owning pair");
                if (import.successOperator != "==" || !statusConstant(import.successValue))
                    refuse(import.declaration.offset, "mapped output requires zero success");
                const auto success = scalarValue(import.successValue, {});
                if (success.type != import.declaration.result)
                    refuse(import.declaration.offset, "mapped output requires the provider status type");
                output_ << "static_assert(static_cast<unsigned long long>(" << success.code
                        << ") == 0, \"mapped output requires zero success\");\n";
                continue;
            }
            if (allocatesOutput(import)) {
                const auto& cleanup = release->second->declaration;
                if (cleanup.parameters.size() != 1 || !wraps(cleanup.parameters.front().type, "ErasedPtr") ||
                    !is(cleanup.parameters.front().type.arguments.front(), "byte") ||
                    (cleanup.result != cInt && !is(cleanup.result, "void")) || !release->second->resourceKey.empty())
                    refuse(cleanup.offset, "owned output requires a matching byte allocation release");
            }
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
        if (found == parameters.end() || !scalar(found->type) || is(found->type, "float") || is(found->type, "float32"))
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
        const bool owned = ownerAndScalars(acquireParameters) && ownerAndScalars(releaseParameters) &&
            acquireParameters.front().type == releaseParameters.front().type;
        if (!owned && !keyedReference(acquire, release))
            refuse(acquire.declaration.offset, "keyed C resources require one opaque owner followed by scalars or one scalar key");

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

    std::string functionName(const std::string& name) const
    {
        return dynamic_ ? "pl_import_" + name + "::call" : "::" + name;
    }

    void declareModule(std::string_view module, const std::set<std::string>& requiredSymbols)
    {
        constexpr auto allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-";
        if (!module.starts_with("lib") || module.size() > 128 ||
            module.find("..") != std::string_view::npos || module.find_first_not_of(allowed) != std::string_view::npos)
            refuse(0, "expected a versioned shared library soname");

#if defined(_WIN32) || defined(__APPLE__)
#ifdef _WIN32
        constexpr std::string_view suffix = ".dll";
        constexpr char separator = '-';
#else
        constexpr std::string_view suffix = ".dylib";
        constexpr char separator = '.';
#endif
        if (!module.ends_with(suffix))
            refuse(0, "expected a versioned shared library soname");
        const auto stem = module.substr(0, module.size() - suffix.size());
        const auto position = stem.rfind(separator);
        if (position == std::string_view::npos || position <= 3 || position + 1 == stem.size() ||
            stem.find_first_not_of("0123456789", position + 1) != std::string_view::npos)
            refuse(0, "expected a versioned shared library soname");
#else
        if (module.find(".so.") == std::string_view::npos || module.back() < '0' || module.back() > '9')
            refuse(0, "expected a versioned shared library soname");
#endif
        if (imports_.empty())
            refuse(0, "an optional module requires C imports");

        dynamic_ = true;
        output_ << "#include <pipelang/checked_module.hpp>\nnamespace {\n";
        for (const auto& [name, declaration] : imports_) {
            output_ << "using pl_import_" << name << " = pipelang::native::checked::ModuleFunction<\""
                    << module << "\", \"" << name << "\", pl_signature_" << name << ">;\n";
        }
        output_ << "bool pl_prepare_module(const pipelang_dependency_request_v1* request, "
                << "pipelang_dependency_reply_v1* reply) noexcept {\n"
                << "static unsigned char key;\n"
                << "if (pipelang_dependency_pin_v1(request, &key, nullptr, nullptr) == 2) return true;\n"
                << "pipelang::native::checked::ModuleReference library(\"" << module << "\");\n"
                << "if (!library.loaded()) return library.missing(reply);\n";
        for (const auto& [name, declaration] : imports_)
            output_ << "if (!pl_import_" << name << "::resolve(library)) return library.incomplete(reply);\n";
        for (const auto& name : requiredSymbols) {
            if (name.empty() || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")
                    != std::string::npos)
                refuse(0, "invalid module preflight symbol");
            if (!imports_.contains(name))
                output_ << "if (!library.lookup(\"" << name << "\")) return library.incomplete(reply);\n";
        }
        output_ << "return library.retain(request, reply, &key);\n}\n}\n";
    }

    void emitEntry(std::string_view entry, std::string_view symbol, bool borrowIdentifier)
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

        const bool directBytes = !operation_ && method.parameters.size() == 2 &&
            wraps(method.parameters.front().type, "Lease") && is(method.parameters.back().type, "ByteView");
        if (borrowIdentifier) {
            if (!directBytes && (operation_ || method.parameters.empty() || !wraps(method.parameters.front().type, "Lease") ||
                method.parameters.size() > 5 ||
                !std::ranges::all_of(method.parameters.begin() + 1, method.parameters.end(),
                    [](const Field& field) { return elementInteger(field.type); })))
                refuse(method.offset, "borrowed identifier requires a direct frame with up to four integer inputs or one ByteView");
        } else if (!method.parameters.empty()) {
            const auto& context = method.parameters.front().type;
            if (wraps(context, "LeaseStart") || wraps(context, "Lease"))
                output_ << "#include <pipelang/native_lease.hpp>\n";
        }
        const bool hasDictionary = std::ranges::any_of(method.parameters, [](const Field& parameter) {
            return dictionaryParameter(parameter.type);
        });
        if (hasDictionary) {
            if (operation_)
                refuse(method.offset, "native dictionary inputs require a direct object entry");
            output_ << R"CPP(#include <pipelang/native_dictionary.hpp>
namespace {
template<class Map> const auto& pl_dictionary_at(const Map* dictionary, typename Map::key_type key)
{
    const auto found = dictionary->find(key);
    if (found == dictionary->end())
        throw pl_invalid_access{};
    return found->second;
}
template<class T, std::size_t Size> pl_view<T> pl_array_view(const std::array<T, Size>& values)
{
    return {values.data(), static_cast<int>(Size)};
}
}
)CPP";
        }
        std::vector<std::string> pendingText;
        const bool nativeValues = std::ranges::any_of(method.parameters, [](const Field& field) {
            return !nativeStorage(field.type).empty();
        });
        if (nativeValues) {
            if (operation_ || borrowIdentifier)
                refuse(method.offset, "native values require direct entries");
            output_ << "#include <vector>\n#include <string>\n#include <stdexcept>\n";
            for (const auto& parameter : method.parameters)
                if (is(parameter.type, "JsonDocument"))
                    output_ << "#include <pipelang/native_document.hpp>\n";
        }
        std::vector<std::string> pendingMaps;
        std::vector<std::string> pendingOutputs;
        Locals locals;
        if (method.parameters.size() >= 3 && wraps(method.parameters.front().type, "Lease") &&
            wraps(method.parameters[1].type, "LeaseView")) {
            const auto views = std::ranges::count_if(method.parameters, [](const Field& parameter) {
                return wraps(parameter.type, "LeaseView");
            });
            if (!operation_ || views < 1 || views > 3 ||
                method.parameters.size() != static_cast<std::size_t>(views) + 2 ||
                (method.parameters.back().type != cInt && !is(method.parameters.back().type, "ByteView")) ||
                !std::ranges::all_of(method.parameters.begin() + 1, method.parameters.end() - 1,
                    [](const Field& parameter) { return wraps(parameter.type, "LeaseView"); }))
                refuse(method.offset, "joined frame requires checked entry, one through three sibling views and a cint or ByteView");
            joinedFrame_ = true;
        }
        output_ << (dynamic_ ? "static int " : "extern \"C\" int ") << symbol << "(pl_thread_id pl_owner";
        for (const auto& parameter : method.parameters) {
            if (borrowIdentifier && &parameter == &method.parameters.front()) {
                const auto& acquire = leaseAcquisition(parameter.type, parameter.offset);
                if (!unsignedHandle(acquire.declaration.result) || independentIdentifier(acquire))
                    refuse(parameter.offset, "borrowed identifier requires a parent-owned unsigned resource");

                output_ << ", " << cppType(leaseOwnerType(acquire), parameter.offset) << " pl_parent, "
                        << cppType(acquire.declaration.result, parameter.offset) << " pl_identifier";
                bind(locals, parameter.name,
                    Value{parameter.type, "pl_parent", ValueKind::BorrowedPair, parameter.name}, parameter.offset);
                continue;
            }
            const bool startsLease = wraps(parameter.type, "LeaseStart");
            const bool usesLease = wraps(parameter.type, "Lease");
            const bool callOnly = wraps(parameter.type, "CallView");
            if (callOnly && (dependentView_.empty() || linkedViews_.empty()))
                refuse(parameter.offset, "CallView requires a linked start with a retained sibling");
            const bool readsLease = wraps(parameter.type, "LeaseView") || callOnly;
            if (readsLease) {
                if (joinedFrame_) {
                    const auto& viewed = leaseAcquisition(parameter.type, parameter.offset);
                    if (!entryLease_ || !createsChild(*entryLease_) || !createsChild(viewed) ||
                        leaseOwnerType(viewed) != leaseOwnerType(*entryLease_))
                        refuse(parameter.offset, "joined views require paired siblings with the same owner type");
                    frameViews_.push_back(&viewed);
                    frameViewNames_.insert(parameter.name + ".Child");
                } else if (!dependentView_.empty()) {
                    const auto& dependency = leaseAcquisition(parameter.type, parameter.offset);
                    const auto count = method.parameters.size();
                    if (count < 4 || count > 7 || !is(method.parameters.back().type, "ByteView") ||
                        &parameter != &method.parameters[2 + linkedViews_.size()] ||
                        !std::ranges::all_of(method.parameters.begin() + 2, method.parameters.end() - 1,
                            [](const Field& field) {
                                return wraps(field.type, "LeaseView") || wraps(field.type, "CallView");
                            }) || !createsChild(dependency))
                        refuse(parameter.offset, "linked starts require one through four paired resources and ByteView payload");
                    if (count > 4 && leaseOwnerType(dependency) != leaseOwnerType(*entryLease_))
                        refuse(parameter.offset, "linked views must share the acquisition owner type");
                    if (callOnly) {
                        if (++callViewCount_ > 2)
                            refuse(parameter.offset, "linked starts support at most two CallView parameters");
                    } else if (callViewCount_ != 0) {
                        refuse(parameter.offset, "retained siblings must precede CallView parameters");
                    }
                    linkedViews_.push_back(parameter.name);
                } else {
                    if (!entryLease_ || &parameter != &method.parameters[1] ||
                        !wraps(method.parameters.front().type, "LeaseStart") ||
                        (!createsChild(*entryLease_) && !createsFromElement(*entryLease_)))
                        refuse(parameter.offset, "a lease view must follow a paired or enumerated output start");
                    const auto& viewed = leaseAcquisition(parameter.type, parameter.offset);
                    if (createsFromElement(*entryLease_)) {
                        if (!createsChild(viewed))
                            refuse(parameter.offset, "enumerated start must borrow a paired handle lease");
                    } else if (createsHandle(viewed) && !createsChild(viewed)) {
                        if (!operation_ || leaseOwnerType(viewed) != leaseOwnerType(*entryLease_))
                            refuse(parameter.offset, "dependent output requires a matching checked parent operation");
                        dependentView_ = parameter.name;
                    } else if (!unsignedHandle(viewed.declaration.result) || independentIdentifier(viewed))
                        refuse(parameter.offset, "a lease view requires a parent-owned unsigned identifier");
                }
            }
            if ((startsLease || usesLease) && &parameter != &method.parameters.front())
                refuse(parameter.offset, "native lease context must be the first entry parameter");
            if (directOutput(parameter.type)) {
                if (operation_)
                    refuse(parameter.offset, "scalar and array outputs require a direct entry");
                const auto name = localName(parameter.name);
                const auto& value = parameter.type.arguments.front();
                const bool buffer = wraps(value, "FixedArray");
                if (buffer) {
                    const auto extent = *value.fixedExtent;
                    if (extent > 16384 - localArrayBytes_)
                        refuse(parameter.offset, "native output buffers exceed the local storage budget");
                    localArrayBytes_ += extent;
                    output_ << ", char (*" << name << ")[" << extent << ']';
                } else {
                    output_ << ", " << cppType(value, parameter.offset) << "* " << name;
                }
                const auto kind = buffer ? ValueKind::Buffer : ValueKind::Scalar;
                bind(locals, parameter.name, Value{value, "pl_pending_" + name, kind, parameter.name, true},
                     parameter.offset);
                pendingOutputs.push_back(name);
                continue;
            }
            if (const auto storage = nativeStorage(parameter.type); !storage.empty()) {
                const auto name = localName(parameter.name);
                output_ << ", " << storage << "* " << name;
                const bool staged = wraps(parameter.type, "Ref");
                if (staged)
                    pendingText.push_back(name);
                bind(locals, parameter.name, Value{parameter.type, staged ? "(&pl_pending_" + name + ")" : name,
                    ValueKind::NativeValue, parameter.name}, parameter.offset);
                continue;
            }
            if (dictionaryParameter(parameter.type)) {
                const auto name = localName(parameter.name);
                const auto& payload = dictionaryPayload(parameter.type);
                const bool staged = dictionaryOutput(parameter.type);
                output_ << ", ";
                if (!staged)
                    output_ << "const ";
                output_ << dictionaryType(payload, parameter.offset) << "* " << name;
                if (staged)
                    pendingMaps.push_back(name);
                const auto storage = staged ? "(&pl_pending_" + name + ")" : name;
                bind(locals, parameter.name,
                    Value{payload, storage, ValueKind::Dictionary, parameter.name, staged}, parameter.offset);
                continue;
            }
            const bool viewedPayload = method.parameters.size() >= 3 && method.parameters.size() <= 7 &&
                wraps(method.parameters[1].type, "LeaseView") && &parameter == &method.parameters.back() &&
                (method.parameters.size() == 3 || joinedFrame_ || !linkedViews_.empty() || is(parameter.type, "CStringTable"));
            if (operation_ && is(parameter.type, "CStringTable") && entryLease_ &&
                wraps(method.parameters.front().type, "LeaseStart") &&
                (method.parameters.size() == 2 || viewedPayload)) {
                const auto name = localName(parameter.name);
                output_ << ", pipelang::native::checked::CStringTable " << name;
                bind(locals, parameter.name, Value{parameter.type, name, ValueKind::CStringTable, parameter.name},
                    parameter.offset);
                continue;
            }
            if (directBytes && &parameter == &method.parameters.back()) {
                output_ << ", const void* pl_data, unsigned int pl_size";
                bind(locals, parameter.name, Value{parameter.type, "pl_input", ValueKind::ByteView, parameter.name},
                    parameter.offset);
                continue;
            }
            if (operation_ && is(parameter.type, "ByteView") && entryLease_ &&
                (method.parameters.size() == 2 || viewedPayload)) {
                byteStart_ = wraps(method.parameters.front().type, "LeaseStart");
                const auto name = localName(parameter.name);
                output_ << ", pipelang::native::checked::ByteView " << name;
                bind(locals, parameter.name, Value{parameter.type, name, ValueKind::ByteView, parameter.name},
                    parameter.offset);
                continue;
            }
            if (!startsLease && !usesLease && !readsLease && !abiArgument(parameter.type))
                refuse(parameter.offset, "unsupported C entry parameter " + parameter.type.text());
            auto name = localName(parameter.name);
            output_ << ", " << cppType(parameter.type, parameter.offset) << ' ' << name;
            Value value{parameter.type, name, ValueKind::Scalar, parameter.name};
            if (startsLease || usesLease) {
                value.kind = startsLease ? ValueKind::LeaseStart : ValueKind::LeaseFrame;
                entryLease_ = &leaseAcquisition(parameter.type, parameter.offset);
                leaseContext_ = name;
            } else if (readsLease) {
                value.kind = ValueKind::LeaseView;
            } else if (wraps(parameter.type, "Ptr")) {
                value.kind = ValueKind::Handle;
                entryOwners_.insert(parameter.name);
            } else if (wraps(parameter.type, "Ref")) {
                value.kind = ValueKind::Storage;
                value.type = parameter.type.arguments.front();
                value.code = "(*" + name + ')';
                value.writable = true;
            }
            bind(locals, parameter.name, std::move(value), parameter.offset);
        }
        if (outputWords_)
            output_ << ", int (*pl_reply)[" << outputWords_ << "]";
        if (outputBytes_)
            output_ << ", unsigned char (*pl_reply)[" << outputBytes_ << "], std::size_t* pl_length";
        output_ << R"CPP() noexcept {
#if defined(PIPELANG_C_INTEROP_ULONG_OWNER) && defined(_WIN32)
    if (pl_owner != GetCurrentThreadId())
#elif defined(PIPELANG_C_INTEROP_ULONG_OWNER) && defined(__APPLE__)
    if (pl_owner != reinterpret_cast<unsigned long>(pthread_self()))
#else
    if (!pthread_equal(pl_owner, pthread_self()))
#endif
        return -1;
)CPP";
        if (outputWords_)
            output_ << "    if (!pl_reply || reinterpret_cast<std::uintptr_t>(pl_reply) % alignof(int) != 0) return -2;\n";
        if (outputBytes_) {
            output_ << R"CPP(    if (!pl_reply || !pl_length ||
        reinterpret_cast<std::uintptr_t>(pl_length) % alignof(std::size_t) != 0 ||
        pl_overlapping_storage(pl_reply, sizeof(*pl_reply), pl_length, sizeof(*pl_length)))
        return -2;
)CPP";
        }
        for (const auto& parameter : method.parameters) {
            if (borrowIdentifier && &parameter == &method.parameters.front()) {
                output_ << "    if (!pl_parent || !pl_identifier) return -2;\n";
                continue;
            }
            if (!nativeStorage(parameter.type).empty()) {
                const auto name = localName(parameter.name);
                output_ << "    if (!" << name << " || reinterpret_cast<std::uintptr_t>(" << name
                        << ") % alignof(std::remove_pointer_t<decltype(" << name << ")>)) return -2;\n";
                if (!is(parameter.type, "JsonDocument")) {
                    const auto limit = wraps(parameter.type, "List") ? 4096 : 1048576;
                    output_ << "    if (" << name << "->size() > " << limit << ") return -2;\n";
                }
                continue;
            }
            if (dictionaryParameter(parameter.type)) {
                const auto name = localName(parameter.name);
                output_ << "    if (!" << name << " || reinterpret_cast<std::uintptr_t>(" << name
                        << ") % alignof(" << dictionaryType(dictionaryPayload(parameter.type), parameter.offset)
                        << ") != 0) return -2;\n";
            }
            if (directOutput(parameter.type) || wraps(parameter.type, "Ptr") || wraps(parameter.type, "Ref") ||
                wraps(parameter.type, "LeaseStart") || wraps(parameter.type, "Lease") ||
                wraps(parameter.type, "LeaseView") || wraps(parameter.type, "CallView"))
                output_ << "    if (" << localName(parameter.name) << " == nullptr) return -2;\n";
            if (wraps(parameter.type, "Ref") || directOutput(parameter.type)) {
                const auto name = localName(parameter.name);
                output_ << "    if (reinterpret_cast<std::uintptr_t>(" << name
                        << ") % alignof(std::remove_pointer_t<decltype(" << name << ")>) != 0) return -2;\n";
            }
        }
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            const auto& first = method.parameters[index];
            if (nativeStorage(first.type).empty() && !wraps(first.type, "Ref") && !dictionaryParameter(first.type) && !directOutput(first.type))
                continue;
            for (std::size_t other = index + 1; other < method.parameters.size(); ++other) {
                const auto& second = method.parameters[other];
                if (nativeStorage(second.type).empty() && !wraps(second.type, "Ref") && !dictionaryParameter(second.type) && !directOutput(second.type))
                    continue;
                const auto firstName = localName(first.name);
                const auto secondName = localName(second.name);
                output_ << "    if (pl_overlapping_storage(" << firstName << ", sizeof(*" << firstName
                        << "), " << secondName << ", sizeof(*" << secondName << "))) return -2;\n";
            }
        }
        if (directBytes) {
            output_ << R"CPP(    if ((!pl_data && pl_size != 0) || pl_size > 1048576)
        return -2;
    struct pl_direct_view {
        const void* data;
        unsigned int length;
    };
    [[maybe_unused]] const pl_direct_view pl_input{pl_data, pl_size};
)CPP";
            if (outputWords_ || outputBytes_)
                output_ << "    if (pl_size && pl_overlapping_storage(pl_data, pl_size, pl_reply, sizeof(*pl_reply))) return -2;\n";
            if (outputBytes_)
                output_ << "    if (pl_size && pl_overlapping_storage(pl_data, pl_size, pl_length, sizeof(*pl_length))) return -2;\n";
        }
        output_ << R"CPP(    int pl_steps = 65536;
    const auto pl_tick = [&] {
        if (--pl_steps < 0)
            throw pl_step_limit{};
    };
    try {
)CPP";
        // Publish only after all lexical releases and the entry itself have completed.
        const bool staged = !pendingText.empty() || outputWords_ || outputBytes_ || !pendingMaps.empty() || !pendingOutputs.empty();
        if (outputWords_) {
            output_ << "int pl_words[" << outputWords_ << "]{};\n"
                    << R"CPP(std::size_t pl_written = 0;
const auto pl_write_word = [&](int value) {
    if (pl_written == sizeof(pl_words) / sizeof(int))
        throw pl_invalid_access{};
    pl_words[pl_written++] = value;
};
)CPP";
        }
        if (outputBytes_) {
            output_ << "unsigned char pl_bytes[" << outputBytes_ << "];\n"
                    << R"CPP(std::size_t pl_written = 0;
auto pl_write_scalar = [&](auto value) {
    if (sizeof(value) > sizeof(pl_bytes) - pl_written)
        throw pl_invalid_access{};
    std::memcpy(pl_bytes + pl_written, &value, sizeof(value));
    pl_written += sizeof(value);
};
)CPP";
        }
        if (staged) {
            for (const auto& name : pendingText)
                output_ << "std::string pl_pending_" << name << " = *" << name << ";\n";
            for (const auto& name : pendingMaps)
                output_ << "std::remove_pointer_t<decltype(" << name << ")> pl_pending_" << name << ";\n";
            for (const auto& name : pendingOutputs)
                output_ << "std::remove_pointer_t<decltype(" << name << ")> pl_pending_" << name << "{};\n";
            output_ << "const int pl_outcome = [&]() -> int {\n";
        }
        if (!dependentView_.empty())
            output_ << "auto* const pl_dependent_parent = " << locals.at(dependentView_).code << "->owner();\n";
        emitBlock(method.body, locals);
        if (usesWordInput_ && retainsInputString_)
            refuse(method.offset, "wordRef cannot share a transient ByteView with a retained string");
        if (entryLease_ && createsChild(*entryLease_) && wraps(method.parameters.front().type, "LeaseStart") &&
            !pairedSite_ && (dependentView_.empty() || !leaseSite_))
            refuse(method.offset, "output lease requires a standalone handle without a borrowed parent or an owned pair");
        if (staged) {
            output_ << "}();\nif (pl_outcome == 0) {\n";
            if (outputWords_) {
                if (!writesPacket_)
                    refuse(method.offset, "borrowed integer reply requires writeCInt");
                output_ << "if (pl_written != " << outputWords_ << ") return -2;\n"
                        << "std::memcpy(pl_reply, pl_words, sizeof(pl_words));\n";
            }
            if (outputBytes_) {
                if (!writesPacket_)
                    refuse(method.offset, "borrowed byte reply requires scalar writes");
                output_ << "std::memcpy(pl_reply, pl_bytes, pl_written);\n"
                        << "*pl_length = pl_written;\n";
            }
            for (const auto& name : pendingText)
                output_ << name << "->swap(pl_pending_" << name << ");\n";
            for (const auto& name : pendingMaps)
                output_ << name << "->swap(pl_pending_" << name << ");\n";
            for (const auto& name : pendingOutputs)
                output_ << "std::memcpy(" << name << ", &pl_pending_" << name << ", sizeof(*" << name << "));\n";
            output_ << "}\nreturn pl_outcome;\n";
        }
        if (nativeValues)
            output_ << "    } catch (const std::exception&) {\n";
        else
            output_ << "    } catch (const std::bad_alloc&) {\n";
        output_ << R"CPP(        return -2;
    } catch (const pl_invalid_access&) {
        return -2;
    } catch (const pl_step_limit&) {
        return -3;
    }
}
)CPP";
    }

    // Only complete integer records can be copied into a packet. A checked
    // partial C layout may contain padding, pointers or undeclared fields.
    void validatePacketRecord(const Type& type, std::size_t offset) const
    {
        const auto* record = layout(type);
        if (!record || record->fields.empty() || record->size != record->fields.size() * 4)
            refuse(offset, "packet output requires a complete contiguous cint layout");
        std::size_t position = 0;
        for (const auto& field : record->fields) {
            if (field.arrayLength || field.declaration.type != cInt || field.byteOffset != position)
                refuse(offset, "packet output requires a complete contiguous cint layout");
            position += 4;
        }
    }

    void emitOperation(std::string_view symbol, std::string_view operation, bool hostedOwner)
    {
        const auto& method = source_.program.declarations.front().methods.front();
        const auto& parameters = method.parameters;
        output_ << "PIPELANG_DEFINE_DEPENDENCY_V1(" << operation << ") {\n"
                << "namespace checked = pipelang::native::checked;\n"
                << "checked::OperationScope pl_operation(request, reply"
                << (dynamic_ ? ", pl_prepare_module" : ", nullptr")
                << (hostedOwner ? ", pipelang_dependency_hosted_owner_v1" : "") << ");\n";
        if (!entryLease_) {
            if (parameters.size() > 1 || (!parameters.empty() && parameters.front().type != cInt))
                refuse(method.offset, "checked operation requires zero parameters or one cint");
            output_ << "if (!checked::admit(request, reply, 0, 0)) return;\n";
            if (parameters.empty())
                output_ << "if (request->scalar != 0) return;\n";
            else
                output_ << "if (!checked::fitsInt(request->scalar)) return;\n";
            output_ << "*reply = checked::status(::" << symbol << "(pthread_self()";
            if (!parameters.empty())
                output_ << ", static_cast<int>(request->scalar)";
            output_ << "));\n}\n";
            return;
        }

        const auto& acquire = entryLease_->declaration;
        const auto& release = imports_.at(entryLease_->release)->declaration;
        const bool viewedStart = parameters.size() >= 2 && wraps(parameters.front().type, "LeaseStart") &&
            wraps(parameters[1].type, "LeaseView");
        const bool indexedStrings = viewedStart && parameters.size() >= 4 && parameters.size() <= 6 &&
            is(parameters.back().type, "CStringTable") &&
            std::ranges::all_of(parameters.begin() + 2, parameters.end() - 1,
                [](const auto& field) { return field.type == cInt; });
        if (viewedStart && linkedViews_.empty() && !indexedStrings && (parameters.size() > 3 || (parameters.size() == 3 &&
            parameters.back().type != cInt && !is(parameters.back().type, "ByteView") &&
            !is(parameters.back().type, "CStringTable"))))
            refuse(method.offset, "checked lease view start supports one optional cint, ByteView or CStringTable with up to three leading cint arguments");
        const bool scalarStart = wraps(parameters.front().type, "LeaseStart") &&
            parameters.size() >= 2 && parameters.size() <= 4 &&
            std::ranges::all_of(parameters.begin() + 1, parameters.end(),
                [](const auto& field) { return field.type == cInt; });
        const bool scalarFrame = wraps(parameters.front().type, "Lease") &&
            parameters.size() >= 2 && parameters.size() <= 5 &&
            std::ranges::all_of(parameters.begin() + 1, parameters.end(),
                [](const auto& field) {
                    return field.type == cInt || is(field.type, "cuint") ||
                        is(field.type, "clong") || is(field.type, "culong");
                });
        const bool independent = ownerlessLease(*entryLease_);
        const bool supportedRelease = is(release.result, "void") || release.result == cInt;
        if ((!wraps(acquire.result, "Ptr") && !createsHandle(*entryLease_) && !independent &&
             !pairedOperation()) || !supportedRelease ||
            (parameters.size() != 2 && !scalarStart && !scalarFrame && !viewedStart && !joinedFrame_))
            refuse(method.offset, "checked lease operation requires a returned handle, void or cint release and a supported payload");

        output_ << "using Owner = pipelang::native::NativeLeaseOwner<"
                << (independent ? "void" : cppType(leaseOwnerType(*entryLease_).arguments.front(), method.offset))
                << ", &" << functionName(acquire.name) << ", &" << functionName(release.name) << ">;\n"
                << "checked::OperationLease<Owner>::";
        const auto& payload = parameters.back();
        if (joinedFrame_) {
            output_ << "frameWithViews<";
            for (std::size_t index = 0; index < frameViews_.size(); ++index) {
                if (index)
                    output_ << ", ";
                const auto& view = *frameViews_[index];
                output_ << "pipelang::native::NativeLeaseOwner<"
                        << cppType(leaseOwnerType(view).arguments.front(), method.offset)
                        << ", &" << functionName(view.declaration.name) << ", &" << functionName(view.release) << ">";
            }
            output_ << ">";
        } else if (viewedStart) {
            const auto& view = leaseAcquisition(parameters[1].type, parameters[1].offset);
            if (usesWordInput_)
                output_ << "startFromWords<";
            else if (linkedViews_.empty())
                output_ << "startFrom<";
            else if (callViewCount_ != 0)
                output_ << "startWithViews<" << linkedViews_.size() - callViewCount_ << ", ";
            else
                output_ << "startLinked<";
            output_ << "pipelang::native::NativeLeaseOwner<"
                    << cppType(leaseOwnerType(view).arguments.front(), method.offset)
                    << ", &" << functionName(view.declaration.name) << ", &" << functionName(view.release) << ">";
            for (std::size_t index = 0; index < linkedViews_.size(); ++index) {
                const auto& parameter = parameters[index + 2];
                const auto& link = leaseAcquisition(parameter.type, parameter.offset);
                output_ << ", pipelang::native::NativeLeaseOwner<"
                        << cppType(leaseOwnerType(link).arguments.front(), method.offset)
                        << ", &" << functionName(link.declaration.name) << ", &" << functionName(link.release) << ">";
            }
            if (!usesWordInput_ && linkedViews_.empty() && !dependentView_.empty()) {
                output_ << ", true";
            }
            output_ << ">";
        } else if (wraps(parameters.front().type, "LeaseStart")) {
            if ((!scalarStart && !is(payload.type, "ByteView") && !is(payload.type, "CStringTable")) || !leaseSite_)
                refuse(payload.offset, "checked start operation requires integer inputs, a ByteView or a CStringTable and a lease acquisition");
            output_ << "start";
        } else if (is(payload.type, "ByteView")) {
            output_ << "bytes";
        } else if (scalarFrame) {
            output_ << "frame";
        } else if (wraps(payload.type, "Ref")) {
            const auto& record = payload.type.arguments.front();
            if (writesPacket_)
                refuse(payload.offset, "record output cannot be mixed with packet writes");
            validatePacketRecord(record, payload.offset);
            output_ << "sample<" << cppType(record, payload.offset) << ">";
        } else {
            refuse(payload.offset, "checked frame operation requires integer fields, a ByteView or a record output");
        }
        const bool reportsRetirement = usesMappedBytes_ || usesRetainedSlots_ || usesHandleReference_ || joinedFrame_;
        output_ << "(request, reply, &::" << symbol;
        if ((pairedOperation() && (endsLease_ || reportsChildLoss_)) || reportsRetainedCleanup_) {
            if (!scalarFrame || parameters[1].type != cInt || (endsLease_ && writesPacket_))
                refuse(payload.offset, "paired retirement requires a cint command and exclusive cleanup output");
            output_ << ", true";
            if (pairedOperation() && endsLease_ && !reportsChildLoss_ && !readsFrameResource_)
                output_ << ", " << (reportsRetirement ? "true" : "false") << ", true";
            else if (reportsRetirement)
                output_ << ", true";
        } else if (reportsRetirement && (scalarFrame || joinedFrame_)) {
            output_ << ", false, true";
        } else if (usesMappedBytes_ && is(payload.type, "ByteView")) {
            output_ << ", true";
        } else if (usesMappedBytes_ || usesRetainedSlots_) {
            refuse(payload.offset, "retained slots require a checked scalar frame");
        } else if (usesHandleReference_ && wraps(parameters.front().type, "Lease")) {
            output_ << ", true";
        }
        output_ << ");\n}\n";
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
        if (receiver.kind == ValueKind::LeaseFrame)
            readsFrameResource_ = true;
        if (receiver.kind == ValueKind::RetainedSlots) {
            if (node->text == "IsPublished")
                return Value{cBool, receiver.code + ".isPublished()"};
            if (node->text == "Length")
                return Value{cInt, std::to_string(*receiver.type.arguments.front().fixedExtent)};
            if (node->text == "Count")
                return Value{cInt, "static_cast<int>(" + receiver.code + ".count())"};
            refuse(node->offset, "retained slots expose only IsPublished, Count, Length and bounded At");
        }
        if (receiver.kind == ValueKind::BorrowedPair) {
            const auto& acquire = leaseAcquisition(receiver.type, node->offset);
            if (node->text == "Owner")
                return Value{leaseOwnerType(acquire), receiver.code, ValueKind::Handle, receiver.path + ".Owner"};
            if (node->text == "Identifier")
                return Value{acquire.declaration.result, "pl_identifier", ValueKind::Handle, receiver.path + ".Identifier"};
            refuse(node->offset, "borrowed pair exposes only Owner and Identifier");
        }
        if (receiver.kind == ValueKind::LeaseFrame && node->text == "Identifier") {
            const auto& acquire = leaseAcquisition(receiver.type, node->offset);
            const auto& type = acquire.declaration.result;
            if (!unsignedHandle(type) || independentIdentifier(acquire))
                refuse(node->offset, "lease identifier requires a parent-owned unsigned resource");
            return Value{type, "static_cast<" + cppType(type, node->offset) + ">(" +
                "pl_live_identifier(" + receiver.code + "))", ValueKind::Handle, receiver.path + ".Identifier"};
        }
        if ((receiver.kind == ValueKind::LeaseFrame || receiver.kind == ValueKind::LeaseView) &&
            node->text == "Child") {
            const auto& acquire = leaseAcquisition(receiver.type, node->offset);
            if (!createsChild(acquire))
                refuse(node->offset, "lease child requires a paired output handle");
            const auto& child = acquire.declaration.parameters.back().type.arguments.front();
            const auto kind = receiver.kind == ValueKind::LeaseView ? ValueKind::HandleElement : ValueKind::Handle;
            return Value{child, "static_cast<" + cppType(child, node->offset) + ">(" +
                receiver.code + "->child())", kind, receiver.path + ".Child"};
        }
        if (receiver.kind == ValueKind::LeaseView && node->text == "Owner") {
            const auto& source = leaseAcquisition(receiver.type, node->offset);
            if (!dependentView_.empty() && receiver.path == dependentView_)
                return Value{leaseOwnerType(source), "pl_dependent_parent",
                             ValueKind::BorrowedOwner, receiver.path + ".Owner"};
            if (!createsChild(source))
                refuse(node->offset, "borrowed owner requires a paired handle lease");
            return Value{leaseOwnerType(source), receiver.code + "->owner()",
                         ValueKind::BorrowedOwner, receiver.path + ".Owner"};
        }
        if (receiver.kind == ValueKind::LeaseFrame && node->text == "Owner") {
            const auto& acquire = leaseAcquisition(receiver.type, node->offset);
            if (keyedReference(acquire))
                refuse(node->offset, "a keyed reference lease has no owner handle");
            if (independentIdentifier(acquire)) {
                const auto& type = acquire.declaration.result;
                return Value{type, "static_cast<" + cppType(type, node->offset) + ">(" +
                    "pl_live_identifier(" + receiver.code + "))", ValueKind::Handle, receiver.path + ".Owner"};
            }
            return Value{leaseOwnerType(acquire), receiver.code + "->owner()",
                         ValueKind::Handle, receiver.path + ".Owner"};
        }
        if (receiver.kind == ValueKind::CStringTable && node->text == "Length")
            return Value{cInt, receiver.code + ".count"};
        if (receiver.kind == ValueKind::ByteView && node->text == "Length")
            return Value{Type{"cuint", {}}, receiver.code + ".length"};
        if ((receiver.kind == ValueKind::Table || receiver.kind == ValueKind::EnumTable ||
             receiver.kind == ValueKind::CallTable ||
             receiver.kind == ValueKind::Buffer ||
             receiver.kind == ValueKind::RecordTable || receiver.kind == ValueKind::HandleTable) && node->text == "Length")
            return Value{cInt, std::to_string(*receiver.type.fixedExtent)};
        if (receiver.kind == ValueKind::Buffer && receiver.writable &&
            is(receiver.type.arguments.front(), "culong") && node->text == "ByteLength")
            return Value{Type{"culong", {}}, "static_cast<unsigned long>(sizeof(" + receiver.code + "))"};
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
        if (is(type, "CString") || wraps(type, "ConstRef"))
            refuse(node->offset, "read-only pointer fields require SetString or addressWithRecord");
        if (is(type, "CStringList") ||
            (found + 1 != fields.end() && is((found + 1)->declaration.type, "CStringList")))
            refuse(node->offset, "string table and count are accessible only through SetStrings");
        if (found->arrayLength) {
            const auto count = std::to_string(found->arrayLength);
            const auto data = receiver.code + '.' + found->arrayMember;
            return Value{Type{"View", {type}}, "pl_make_view(" + data + ", " + count + ", " +
                         count + ')', ValueKind::View, receiver.path + '.' + node->text};
        }
        const auto kind = (scalar(type) || enumeration(type)) ? ValueKind::Scalar :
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
        if (node->kind == "call" && node->children.front()->kind == "name" &&
            (node->children.front()->text == "hasLeaseHandle" || node->children.front()->text == "hasLeaseStorage")) {
            const auto lease = retainedFrame(node, locals, false);
            const auto method = node->children.front()->text == "hasLeaseHandle" ? "handleActive" : "storageActive";
            return Value{cBool, lease.code + "->" + method + "()"};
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
        // A native record can name the leased resource. Permit comparison
        // with that identity without turning the handle into a copyable value.
        if ((op == "==" || op == "!=") && unsignedHandle(left.type) &&
            ((left.kind == ValueKind::Handle && right.kind == ValueKind::Scalar) ||
             (right.kind == ValueKind::Handle && left.kind == ValueKind::Scalar)))
            return Value{cBool, ordinary};
        if (left.kind != ValueKind::Scalar || right.kind != ValueKind::Scalar)
            refuse(node->offset, "C interop operators require owned scalars or matching opaque handle identity");
        if (enumeration(left.type) && op != "==" && op != "!=")
            refuse(node->offset, "C enum values support only equality and inequality");
        if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=")
            return Value{cBool, ordinary};
        if ((op == "&&" || op == "||") && left.type == cBool)
            return Value{cBool, ordinary};
        if ((op == "&" || op == "|" || op == "^") &&
            (left.type == cInt || is(left.type, "cuint") || is(left.type, "clong") || is(left.type, "culong")))
            return Value{left.type, ordinary};
        if (is(left.type, "float") && (op == "+" || op == "-" || op == "*"))
            return Value{left.type, "pl_finite(" + ordinary + ')'};
        if (op == "+" && left.type == cInt)
            return Value{cInt, "pl_add(" + left.code + ", " + right.code + ')'};
        if (op == "*" && left.type == cInt)
            return Value{cInt, "pl_multiply(" + left.code + ", " + right.code + ')'};
        if ((op == "<<" || op == ">>") && is(left.type, "cuint"))
            return Value{left.type, "(" + left.code + " " + op + " pl_shift_count(" + right.code + "))"};
        refuse(node->offset, "unsupported C interop binary operation");
    }

    Value callExpression(const Expr& node, const Locals& locals)
    {
        const auto& callee = node->children.front();
        if (callee->kind == "name" && callee->text == "matchesSource") {
            if (node->children.size() != 3)
                refuse(node->offset, "matchesSource requires a lease view and an enumerated handle");
            const auto view = expression(node->children[1], locals);
            const auto candidate = expression(node->children[2], locals);
            if (view.kind != ValueKind::LeaseView || candidate.kind != ValueKind::HandleElement)
                refuse(node->offset, "matchesSource requires a lease view and an enumerated handle");
            const auto& factory = leaseAcquisition(view.type, node->offset);
            if (!createsFromElement(factory) || factory.declaration.parameters.front().type != candidate.type)
                refuse(node->offset, "matchesSource requires the factory's enumerated handle type");
            return Value{cBool, view.code + "->matchesSource(" + candidate.code + ')'};
        }
        if (callee->kind == "name" && callee->text == "readEnum") {
            if (node->children.size() != 3 || node->children[2]->kind != "name" ||
                !constants_.contains(node->children[2]->text))
                refuse(node->offset, "readEnum requires a paired view and an imported enum constant");
            const auto view = expression(node->children[1], locals);
            const auto& type = constants_.at(node->children[2]->text).type;
            if (!enumeration(type) || view.kind != ValueKind::LeaseView ||
                !createsChild(leaseAcquisition(view.type, node->offset)))
                refuse(node->offset, "readEnum requires a paired view and an imported enum constant");
            return Value{type, "pl_read_enum<" + cppType(type, node->offset) + ">(" + view.code + ')'};
        }
        if (callee->kind == "name" && callee->text == "readErrno") {
            if (node->children.size() != 1 ||
                std::ranges::find(source_.headers, "errno.h") == source_.headers.end())
                refuse(node->offset, "readErrno requires errno.h and no arguments");
            return Value{cInt, "static_cast<int>(errno)"};
        }
        if (callee->kind == "name" && callee->text == "operationCancelled") {
            if (!operation_ || node->children.size() != 1 || borrowDepth_ != 0)
                refuse(node->offset, "operationCancelled requires a checked operation outside a native borrow");
            return Value{cBool, "pipelang::native::checked::OperationScope::cancelled()"};
        }
        if (callee->kind == "member" && (callee->text == "ReadCInt" || callee->text == "ReadCUInt" ||
                                          callee->text == "ReadCULong" || callee->text == "ReadFloat32")) {
            const auto view = expression(callee->children.front(), locals);
            if (view.kind != ValueKind::ByteView || node->children.size() != 2)
                refuse(node->offset, "scalar read requires a ByteView and one cint byte offset");
            const auto offset = scalarValue(node->children[1], locals);
            if (offset.type != cInt)
                refuse(node->offset, "scalar read requires a cint byte offset");
            auto type = cInt;
            if (callee->text == "ReadCUInt")
                type = Type{"cuint", {}};
            else if (callee->text == "ReadCULong")
                type = Type{"culong", {}};
            else if (callee->text == "ReadFloat32")
                type = Type{"float32", {}};
            return Value{type, "pl_read_scalar<" + cppType(type, node->offset) +
                ">(" + view.code + ", " + offset.code + ')'};
        }
        if (callee->kind == "member" && node->children.size() == 2 &&
            (callee->text == "At" || callee->text == "ContainsKey")) {
            const auto view = expression(callee->children.front(), locals);
            const auto index = scalarValue(node->children[1], locals);
            if (view.kind == ValueKind::RetainedSlots && callee->text == "At" && index.type == cInt) {
                if (endsLease_ || reportsChildLoss_)
                    refuse(node->offset, "retained slots cannot be read after parent retirement");
                return Value{view.type.arguments.front().arguments.front(),
                    "pl_retained_slot(" + view.code + ", " + index.code + ')', ValueKind::BorrowedHandle, view.path};
            }
            if (view.kind == ValueKind::Dictionary) {
                if (index.type != view.type.arguments.front())
                    refuse(node->offset, "native dictionary key must have the declared type");
                if (callee->text == "ContainsKey")
                    return Value{cBool, view.code + "->contains(" + index.code + ')'};
                const auto& mapped = view.type.arguments.back();
                const auto lookup = "pl_dictionary_at(" + view.code + ", " + index.code + ')';
                if (scalar(mapped))
                    return Value{mapped, lookup};
                return Value{Type{"View", mapped.arguments}, "pl_array_view(" + lookup + ')',
                    ValueKind::View, view.path};
            }
            if (callee->text == "ContainsKey")
                refuse(node->offset, "ContainsKey requires a native dictionary");
            if (view.kind == ValueKind::RecordTable && index.type == cInt)
                return Value{view.type.arguments.front(), view.code + ".at(" + index.code + ')',
                    ValueKind::BorrowedRecord, view.path};
            if (view.kind == ValueKind::HandleTable && index.type == cInt)
                return Value{view.type.arguments.front(), view.code + ".at(" + index.code + ')',
                    ValueKind::HandleElement, view.path};
            if (view.kind == ValueKind::Buffer && view.writable && index.type == cInt &&
                (is(view.type.arguments.front(), "cchar") || is(view.type.arguments.front(), "culong"))) {
                const auto extent = std::to_string(*view.type.fixedExtent);
                const auto element = cppType(view.type.arguments.front(), node->offset);
                return Value{view.type.arguments.front(), "pl_view<" + element + ">{" + view.code + ", " + extent +
                    "}.at(" + index.code + ')'};
            }
            if (view.kind != ValueKind::View || index.type != cInt)
                refuse(node->offset, "At requires a live native view and cint index");
            const auto& element = view.type.arguments.front();
            const auto access = view.code + ".at(" + index.code + ')';
            if (layout(element))
                return Value{element, access, ValueKind::BorrowedRecord, view.path};
            if (wraps(element, "Ptr"))
                return Value{element, access, ValueKind::Pointer, view.path};
            return Value{element, access};
        }
        if (callee->kind == "name" && node->children.size() == 2) {
            if (callee->text == "toFloat") {
                const auto value = scalarValue(node->children[1], locals);
                // Binary64 represents every signed and unsigned 32-bit integer exactly.
                if (value.type != cInt && !is(value.type, "cuint"))
                    refuse(node->offset, "toFloat requires a cint or cuint scalar");
                return Value{Type{"float", {}}, "static_cast<double>(" + value.code + ')'};
            }
            if (callee->text == "toFloat32") {
                const auto value = scalarValue(node->children[1], locals);
                if (!is(value.type, "float"))
                    refuse(node->offset, "toFloat32 requires a float scalar");
                return Value{Type{"float32", {}}, "pl_float32(" + value.code + ')'};
            }
            if (callee->text == "addressOf") {
                auto value = expression(node->children[1], locals);
                const bool scalarLocal = value.kind == ValueKind::Scalar && scalar(value.type) &&
                    node->children[1]->kind == "name";
                if (!value.writable || (value.kind != ValueKind::Storage && !scalarLocal))
                    refuse(node->offset, "addressOf requires mutable native record storage or a scalar local");
                return Value{Type{"Ref", {value.type}}, "&(" + value.code + ')', ValueKind::Address, value.path};
            }
            if (callee->text == "isNull") {
                const auto value = expression(node->children[1], locals);
                if (value.kind != ValueKind::Pointer || !wraps(value.type, "Ptr"))
                    refuse(node->offset, "isNull requires a native pointer field");
                return Value{cBool, "(" + value.code + " == nullptr)"};
            }
            if (callee->text == "toByte" || callee->text == "toCShort" ||
                callee->text == "toCUShort" || callee->text == "toCUInt") {
                const auto value = scalarValue(node->children[1], locals);
                const bool unsignedWord = callee->text == "toCUInt" && is(value.type, "culong");
                if (value.type != cInt && !unsignedWord)
                    refuse(node->offset, "checked narrowing requires a cint");
                Type type{"byte", {}};
                if (callee->text == "toCUInt")
                    type = Type{"cuint", {}};
                else if (callee->text == "toCShort")
                    type = Type{"cshort", {}};
                else if (callee->text == "toCUShort")
                    type = Type{"cushort", {}};
                return Value{type, "pl_narrow<" + cppType(type, node->offset) + ">(" + value.code + ')'};
            }
            if (callee->text == "toCLong") {
                const auto value = scalarValue(node->children[1], locals);
                if (is(value.type, "culong"))
                    return Value{Type{"clong", {}}, "pl_narrow<long>(" + value.code + ')'};
                if (value.type != cInt)
                    refuse(node->offset, "toCLong requires a cint or culong");
                return Value{Type{"clong", {}}, "static_cast<long>(" + value.code + ')'};
            }
            if (callee->text == "toCULong") {
                const auto value = scalarValue(node->children[1], locals);
                if (!is(value.type, "clong") && !is(value.type, "cuint"))
                    refuse(node->offset, "toCULong requires a signed C long or unsigned C int");
                return Value{Type{"culong", {}}, "static_cast<unsigned long>(" + value.code + ')'};
            }
            if (callee->text == "popCount" || callee->text == "toInt") {
                const auto value = scalarValue(node->children[1], locals);
                if (callee->text == "toInt" && (is(value.type, "byte") || is(value.type, "cshort") || is(value.type, "cushort")))
                    return Value{cInt, "static_cast<int>(" + value.code + ')'};
                if (callee->text == "toInt" && is(value.type, "cchar"))
                    return Value{cInt, "static_cast<int>(static_cast<unsigned char>(" + value.code + "))"};
                if (callee->text == "toInt" && enumeration(value.type))
                    return Value{cInt, "pl_enum_status(" + value.code + ')'};
                if (callee->text == "toInt" && is(value.type, "cuint"))
                    return Value{cInt, "pl_checked_int(" + value.code + ')'};
                if (callee->text == "toInt" && is(value.type, "clong"))
                    return Value{cInt, "pl_narrow<int>(" + value.code + ')'};
                if (callee->text == "popCount" && value.type == cInt)
                    return Value{cInt, "std::popcount(static_cast<unsigned int>(" + value.code + "))"};
                refuse(node->offset, "invalid C interop builtin argument");
            }
        }
        refuse(node->offset, "C calls require a separate statement or scalar initializer");
    }

    static std::string stringArgument(const Expr& argument)
    {
        if (argument->kind == "null")
            return "nullptr";
        if (argument->kind != "text" || argument->text.find('\0') != std::string::npos)
            refuse(argument->offset, "CString input requires null or a text literal without embedded NUL");

        // Escape every byte independently, including quotes and non-ASCII UTF-8.
        // Three-digit octal escapes cannot absorb a later digit.
        std::string literal = "\"";
        for (const unsigned char byte : argument->text) {
            literal += '\\';
            literal += static_cast<char>('0' + (byte >> 6));
            literal += static_cast<char>('0' + ((byte >> 3) & 7));
            literal += static_cast<char>('0' + (byte & 7));
        }
        return literal + '"';
    }

    std::string boundArgument(const Expr& node, const Locals& locals, const Type& expected,
        CallUse use, const CInteropImport& import)
    {
        const auto& operation = node->children.front()->text;
        const bool paired = operation == "addressWithLease";
        const bool handle = paired || operation == "addressWithHandle";
        const bool allowed = handle
            ? ((use == CallUse::Acquire && createsHandle(import)) ||
               (use == CallUse::Ordinary && fillsRetainedSlots(import))) && wraps(expected, "ConstRef")
            : use == CallUse::Ordinary;
        if (!allowed || node->children.size() != (paired ? 5U : 4U) || node->children[1]->kind != "name")
            refuse(node->offset, operation + " requires a local record and synchronous reference");
        const auto record = expression(node->children[1], locals);
        if (record.kind != ValueKind::Storage || !localRecords_.contains(record.code) ||
            storageProtected(record.path) || (!wraps(expected, "Ref") && !wraps(expected, "ConstRef")) ||
            expected.arguments.front() != record.type)
            refuse(node->offset, operation + " requires a local record and synchronous reference");

        const auto field = expression(node->children[2], locals);
        const auto fieldKind = handle ? ValueKind::Pointer : ValueKind::Scalar;
        if (field.kind != fieldKind || !field.writable || !within(field.path, record.path) ||
            !field.code.starts_with(record.code + '.'))
            refuse(node->offset, "identifier field must belong to the supplied record");
        auto identifier = expression(node->children[3], locals);
        std::string bindChild;
        if (paired) {
            const auto lease = expression(node->children[4], locals);
            if (lease.kind != ValueKind::LeaseFrame && lease.kind != ValueKind::LeaseView)
                refuse(node->offset, "addressWithLease requires a live paired lease");
            const auto& acquire = leaseAcquisition(lease.type, node->offset);
            const auto& child = acquire.declaration.result;
            if (!unsignedHandle(child) || independentIdentifier(acquire) ||
                identifier.kind != ValueKind::Scalar || !identifier.writable ||
                identifier.type != child || !within(identifier.path, record.path) ||
                !identifier.code.starts_with(record.code + '.'))
                refuse(node->offset, "lease child requires a matching unsigned field of the supplied record");

            // Read both values from the same admitted frame. Neither is
            // projected as an ordinary scalar or stored in the local record.
            bindChild = " pl_copy" + identifier.code.substr(record.code.size()) +
                " = static_cast<" + cppType(child, node->offset) + ">(" + lease.code + "->identifier());";
            identifier = Value{leaseOwnerType(acquire), lease.code + "->owner()", ValueKind::Handle};
        }
        if (handle) {
            const bool linkedStart = !linkedViews_.empty() && use == CallUse::Acquire && &import == entryLease_;
            const bool linkedChild = linkedStart && linkedChildHandle(identifier);
            const bool linkedSlot = linkedStart && identifier.kind == ValueKind::BorrowedHandle &&
                linkedSlotViews_.contains(identifier.path);
            if ((!linkedChild && !linkedSlot && identifier.kind != ValueKind::Handle) || !wraps(identifier.type, "Ptr") ||
                !opaque(identifier.type.arguments.front()) || field.type != identifier.type)
                refuse(node->offset, "handle requires a matching opaque pointer field and live owner");
        } else if (identifier.kind != ValueKind::Handle || !identifier.path.ends_with(".Identifier") ||
                   !unsignedHandle(identifier.type) || field.type != identifier.type) {
            refuse(node->offset, "identifier requires a matching unsigned field and live lease");
        }

        const auto size = layout(record.type)->size;
        if (size > 16384 - localArrayBytes_)
            refuse(node->offset, "native record and array storage exceeds 16384 bytes");
        localArrayBytes_ += size;
        const auto path = field.code.substr(record.code.size());
        return "pl_argument_copy{" + record.code + "}.bind([&](auto& pl_copy) { pl_copy" +
            path + " = " + identifier.code + ";" + bindChild + " })";
    }

    Value handleReference(const Expr& node, const Locals& locals)
    {
        if (node->children.size() != 3 || endsLease_ || reportsChildLoss_)
            refuse(node->offset, "handleRef requires a live borrowed handle and explicit count one");
        const auto handle = expression(node->children[1], locals);
        const auto count = scalarValue(node->children[2], locals);
        const bool ownedFrame = handle.kind == ValueKind::Handle &&
            (handle.path.ends_with(".Owner") || handle.path.ends_with(".Child"));
        if (!wraps(handle.type, "Ptr") || !opaque(handle.type.arguments.front()) ||
            (!ownedFrame && handle.kind != ValueKind::BorrowedHandle && handle.kind != ValueKind::HandleElement) ||
            (count.type != cInt && !is(count.type, "cuint")))
            refuse(node->offset, "handleRef requires a live borrowed handle and explicit count one");
        if (sizeof(void*) > 16384 - localArrayBytes_)
            refuse(node->offset, "handle references exceed the native 16384-byte storage limit");
        localArrayBytes_ += sizeof(void*);
        usesHandleReference_ = true;
        return Value{Type{"ConstRef", {handle.type}},
            "pl_handle_reference{" + handle.code + "}.checked(" + count.code + ')',
            ValueKind::HandleReference, handle.path};
    }

    bool linkedChildHandle(const Value& value) const
    {
        return value.kind == ValueKind::HandleElement &&
            std::ranges::any_of(linkedViews_, [&](const auto& name) {
                return value.path == name + ".Child";
            });
    }

    std::string handleArrayReference(const Expr& node, const Locals& locals, const Type& reference,
                                     const Value& record, CallUse use, const ForeignCall& call)
    {
        if (use != CallUse::Acquire || call.import != entryLease_ || node->children.size() < 4 ||
            node->children.size() > 6 || !wraps(reference, "ConstRef"))
            refuse(node->offset, "handleArrayRef requires two through four retained children in an acquisition");

        const auto& type = reference.arguments.front();
        if (!wraps(type, "Ptr") || !opaque(type.arguments.front()))
            refuse(node->offset, "handleArrayRef requires a read-only handle pointer field");

        const auto& field = node->children.back();
        if (field->kind != "member" || field->children.front()->kind != "name" ||
            field->children.front()->text != record.path)
            refuse(field->offset, "handleArrayRef count must belong to its supplied record");
        const auto count = scalarValue(field, locals);
        if (!is(count.type, "cuint"))
            refuse(field->offset, "handleArrayRef requires a cuint count");

        const auto size = node->children.size() - 2;
        if (size * sizeof(void*) > 16384 - localArrayBytes_)
            refuse(node->offset, "handle references exceed the native 16384-byte storage limit");
        localArrayBytes_ += size * sizeof(void*);

        std::set<std::string> seen;
        std::string arguments;
        for (std::size_t index = 1; index <= size; ++index) {
            const auto& child = node->children[index];
            const auto value = expression(child, locals);
            const auto retainedEnd = linkedViews_.end() - callViewCount_;
            if (value.type != type || value.kind != ValueKind::HandleElement ||
                std::none_of(linkedViews_.begin(), retainedEnd, [&](const auto& name) {
                    return value.path == name + ".Child";
                }))
                refuse(child->offset, "handleArrayRef requires matching retained sibling children");
            if (!seen.insert(value.path).second)
                refuse(child->offset, "handleArrayRef requires distinct sibling children");
            if (!arguments.empty())
                arguments += ", ";
            arguments += value.code;
        }
        usesHandleReference_ = true;
        return "pl_handle_array<" + cppType(type, node->offset) + ", " + std::to_string(size) +
            ">{{" + arguments + "}}.checked(" + count.code + ')';
    }

    /// Bind a bounded immutable metadata tree for this synchronous C call.
    /// Argument temporaries survive the whole C-call expression; source pointer
    /// fields remain null, and every referenced local stays protected in its scope.
    std::string recordArgument(const Expr& node, const Locals& locals, const Type& expected,
        CallUse use, ForeignCall& call, std::size_t depth = 0)
    {
        if (!((use == CallUse::Acquire && createsHandle(*call.import)) || use == CallUse::Ordinary) ||
            !wraps(expected, "ConstRef") ||
            node->children.size() < 4 || node->children.size() % 2 != 0 ||
            node->children[1]->kind != "name")
            refuse(node->offset, "addressWithRecord requires a read-only acquisition record");
        if (depth >= 32)
            refuse(node->offset, "addressWithRecord metadata depth exceeds 32");

        const auto outer = expression(node->children[1], locals);
        if (outer.kind != ValueKind::Storage || outer.type != expected.arguments.front() ||
            !localRecords_.contains(outer.code))
            refuse(node->offset, "addressWithRecord requires distinct local records and a direct field");

        const auto protect = [&](const Value& value) {
            if (storageProtected(value.path) || std::ranges::any_of(call.storage, [&](const auto& existing) {
                    return storageRoot(existing) == value.path;
                }))
                refuse(node->offset, "record borrow overlaps protected storage");
            call.storage.push_back(value.path);
        };
        protect(outer);
        const auto size = layout(outer.type)->size;
        if (size > 16384 - localArrayBytes_)
            refuse(node->offset, "native record and array storage exceeds 16384 bytes");
        localArrayBytes_ += size;

        std::set<std::string> boundFields;
        std::string parameters;
        std::string assignments;
        std::string references;
        const auto& fields = layout(outer.type)->fields;
        for (std::size_t index = 2; index < node->children.size(); index += 2) {
            const auto& field = node->children[index];
            const auto& operand = node->children[index + 1];
            if (field->kind != "member" || field->children.front()->kind != "name" ||
                field->children.front()->text != outer.path)
                refuse(node->offset, "addressWithRecord requires distinct local records and a direct field");
            if (!boundFields.insert(field->text).second)
                refuse(field->offset, "addressWithRecord cannot bind a field twice");
            const auto match = std::ranges::find_if(fields, [&](const auto& candidate) {
                return candidate.declaration.name == field->text &&
                    (wraps(candidate.declaration.type, "ConstRef") || wraps(candidate.declaration.type, "Ptr"));
            });
            if (match == fields.end())
                refuse(field->offset, "addressWithRecord requires a matching ConstRef field");
            const auto& reference = match->declaration.type;
            std::string address;
            const bool directHandle = wraps(reference, "Ptr");
            if (directHandle) {
                const auto value = expression(operand, locals);
                const bool pinnedChild = use == CallUse::Acquire && call.import == entryLease_ &&
                    linkedChildHandle(value);
                const bool borrowedChild = use == CallUse::Ordinary && joinedFrame_ &&
                    value.kind == ValueKind::HandleElement && frameViewNames_.contains(value.path);
                const bool allocatingChild = use == CallUse::Ordinary && depth == 0 && index == 2 &&
                    fillsRetainedSlots(*call.import) && value.kind == ValueKind::Handle &&
                    value.path.ends_with(".Child");
                const auto source = locals.find(value.path);
                const bool stagedChild = use == CallUse::Ordinary && value.kind == ValueKind::BorrowedHandle &&
                    source != locals.end() && source->second.staged;
                if ((!pinnedChild && !borrowedChild && !allocatingChild && !stagedChild) ||
                    !opaque(reference.arguments.front()) || reference != value.type)
                    refuse(operand->offset, "pointer metadata requires a matching linked child handle");
                address = value.code;
            } else if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                       operand->children.front()->text == "wordRef") {
                if (use != CallUse::Acquire || call.import != entryLease_ || !byteStart_ ||
                    dependentView_.empty() || !linkedViews_.empty() || depth != 0 || usesWordInput_ ||
                    operand->children.size() != 3 || !is(reference.arguments.front(), "cuint"))
                    refuse(operand->offset, "wordRef requires one cuint array in a dependent byte-view acquisition");
                const auto view = expression(operand->children[1], locals);
                const auto& count = operand->children[2];
                if (view.kind != ValueKind::ByteView || count->kind != "member" ||
                    count->children.front()->kind != "name" || count->children.front()->text != outer.path)
                    refuse(operand->offset, "wordRef requires a ByteView and its record's byte length field");
                const auto bytes = scalarValue(count, locals);
                if (!is(bytes.type, "culong") && !is(bytes.type, "cuint"))
                    refuse(count->offset, "wordRef byte length must be cuint or culong");
                usesWordInput_ = true;
                // The temporary owns aligned words until the full call expression ends.
                address = "pl_checked_borrow(pipelang::native::checked::copyWords(" +
                    view.code + ", " + bytes.code + ").get())";
            } else if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                       operand->children.front()->text == "tableRef") {
                if (operand->children.size() != 3 || operand->children[1]->kind != "name")
                    refuse(operand->offset, "tableRef requires a local record array and a direct count field");
                const auto table = expression(operand->children[1], locals);
                if ((table.kind != ValueKind::Table && table.kind != ValueKind::EnumTable &&
                     table.kind != ValueKind::CallTable) ||
                    table.type.arguments != reference.arguments)
                    refuse(operand->offset, "tableRef requires a matching initialized record array or enum array");
                if (table.kind == ValueKind::CallTable && (use != CallUse::Acquire || call.import != entryLease_))
                    refuse(operand->offset, "borrowed rows require the linked acquisition");
                if (table.kind == ValueKind::Table && !snapshotRow(*layout(table.type.arguments.front())))
                    refuse(operand->offset, "tableRef rows require scalar, enum or fixed scalar array fields");
                const auto& count = operand->children[2];
                if (count->kind != "member" || count->children.front()->kind != "name" ||
                    count->children.front()->text != outer.path)
                    refuse(operand->offset, "tableRef count must belong to its supplied record");
                const auto extent = scalarValue(count, locals);
                if (!is(extent.type, "cuint"))
                    refuse(count->offset, "tableRef requires a cuint count");
                protect(table);
                address = "pl_checked_table(" + table.code + ", " + extent.code + ')';
            } else if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                operand->children.front()->text == "handleArrayRef") {
                address = handleArrayReference(operand, locals, reference, outer, use, call);
            } else if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                operand->children.front()->text == "handleRef") {
                const auto value = handleReference(operand, locals);
                const auto& count = operand->children[2];
                if (value.type != reference || count->kind != "member" ||
                    count->children.front()->kind != "name" || count->children.front()->text != outer.path)
                    refuse(operand->offset, "metadata handleRef count must belong to its supplied record");
                address = value.code;
            } else if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                operand->children.front()->text == "addressWithRecord") {
                address = recordArgument(operand, locals, reference, use, call, depth + 1);
            } else {
                if (operand->kind != "name")
                    refuse(operand->offset, "addressWithRecord requires a named local record or scalar");
                const auto inner = expression(operand, locals);
                const bool localRecord = inner.kind == ValueKind::Storage && localRecords_.contains(inner.code);
                const bool localScalar = inner.kind == ValueKind::Scalar && inner.writable &&
                    scalar(inner.type) && inner.code == localName(inner.path);
                if ((!localRecord && !localScalar) || outer.path == inner.path)
                    refuse(operand->offset, "addressWithRecord requires distinct local records and a direct field");
                if (reference.arguments.front() != inner.type)
                    refuse(field->offset, "addressWithRecord requires a matching ConstRef field");
                protect(inner);
                address = "&" + inner.code;
            }
            const auto binding = "pl_reference_" + std::to_string(index / 2);
            parameters += directHandle ? ", auto* " : ", const auto* ";
            parameters += binding;
            assignments += " pl_copy." + field->text + " = " + binding + ";";
            references += ", " + address;
        }
        return "pl_argument_copy{" + outer.code + "}.bindReferences([&](auto& pl_copy" +
            parameters + ") {" + assignments + " }" + references + ")";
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
        const bool releaseCall = use == CallUse::Release || use == CallUse::RetainedRelease;
        if (mapsBytes(import))
            refuse(node->offset, "mapped output requires mapBytes on the owning lease");
        if ((use == CallUse::Acquire) != !import.release.empty() || releaseCall != import.releases)
            refuse(node->offset, "acquisition and release calls require their using and finally clauses");
        if (borrowDepth_ != 0)
            refuse(node->offset, "C calls are forbidden during a native borrow");
        if (node->children.size() - 1 != method.parameters.size())
            refuse(node->offset, "C argument count mismatch for " + name);
        ForeignCall result{&import, Value{method.result, functionName(name) + '('}, {}, {}};
        if (is(method.result, "void"))
            result.value.kind = ValueKind::Void;
        for (std::size_t index = 0; index < method.parameters.size(); ++index) {
            if (index != 0)
                result.value.code += ", ";
            const auto& operand = node->children[index + 1];
            const auto& expected = method.parameters[index].type;
            // A display-like owner can lend a secondary handle to a lexical
            // acquisition. The lookup and acquisition share the first owner,
            // and the secondary handle never enters the PipeLang locals.
            if (use == CallUse::Acquire && wraps(method.result, "Ptr") &&
                wraps(expected, "Ptr") && opaque(expected.arguments.front()) &&
                operand->kind == "call" && !operand->children.empty() &&
                operand->children.front()->kind == "name" && imports_.contains(operand->children.front()->text)) {
                const auto& lookup = *imports_.at(operand->children.front()->text);
                const auto& parameters = lookup.declaration.parameters;
                // Only one borrowed argument can participate. A second lookup could
                // invalidate the first before the acquisition consumes it.
                for (std::size_t sibling = 1; sibling < method.parameters.size(); ++sibling) {
                    if (sibling != index && !scalar(method.parameters[sibling].type))
                        refuse(operand->offset, "borrowed acquisition requires scalar siblings");
                }
                if (entryLease_ || index == 0 || result.owners.empty() || lookup.declaration.result != expected ||
                    parameters.empty() || parameters.front().type != method.parameters.front().type ||
                    !wraps(parameters.front().type, "Ptr") ||
                    !std::ranges::all_of(parameters.begin() + 1, parameters.end(), [](const auto& input) {
                        return scalar(input.type);
                    }))
                    refuse(operand->offset, "borrowed acquisition argument requires an owner and scalar lookup");
                const auto borrowed = foreignCall(operand, locals, CallUse::Ordinary);
                if (borrowed.owners.size() != 1 || borrowed.owners.front() != result.owners.front())
                    refuse(operand->offset, "borrowed acquisition argument must share the first owner");
                result.value.code += "pl_required_handle(" + borrowed.value.code + ')';
                continue;
            }
            if (wraps(expected, "ConstRef") && elementInteger(expected.arguments.front())) {
                // The preceding handleRef has already checked its type and count
                // argument. Its runtime guard rejects non-unit counts before entry.
                const auto& preceding = node->children[index];
                if (use != CallUse::Ordinary || index < 2 || preceding->kind != "call" ||
                    preceding->children.front()->text != "handleRef" || operand->kind != "call" ||
                    operand->children.size() != 3 || operand->children.front()->kind != "name" ||
                    operand->children.front()->text != "scalarRef")
                    refuse(operand->offset, "scalarRef requires a preceding counted handleRef");
                const auto value = scalarValue(operand->children[1], locals);
                const auto count = scalarValue(operand->children[2], locals);
                if (value.type != expected.arguments.front() ||
                    count.code != scalarValue(node->children[index - 1], locals).code)
                    refuse(operand->offset, "scalarRef requires the declared integer type and matching count");
                const auto bytes = integerBytes(value.type);
                if (bytes > 16384 - localArrayBytes_)
                    refuse(operand->offset, "scalar references exceed the native 16384-byte storage limit");
                localArrayBytes_ += bytes;
                result.value.code += "pl_scalar_reference<" + cppType(value.type, operand->offset) +
                    ">{" + value.code + "}.address()";
                continue;
            }
            if (optionalInputArray(expected)) {
                if (use != CallUse::Ordinary || operand->kind != "null" || !explicitZeroCount(node->children[index]))
                    refuse(operand->offset, "empty input array requires null after an explicit zero count");
                result.value.code += "nullptr";
                continue;
            }
            if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                operand->children.front()->text == "handleRef") {
                const auto reference = handleReference(operand, locals);
                if (use != CallUse::Ordinary || reference.type != expected || index == 0 ||
                    (method.parameters[index - 1].type != cInt && !is(method.parameters[index - 1].type, "cuint")) ||
                    scalarValue(node->children[index], locals).code != scalarValue(operand->children[2], locals).code)
                    refuse(operand->offset, "direct handleRef requires the matching preceding count argument");
                result.value.code += reference.code;
                continue;
            }
            if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                operand->children.front()->text == "addressWithRecord") {
                result.value.code += recordArgument(operand, locals, expected, use, result);
                continue;
            }
            if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                (operand->children.front()->text == "addressWithLease" ||
                 operand->children.front()->text == "addressWithIdentifier" ||
                 operand->children.front()->text == "addressWithHandle")) {
                result.value.code += boundArgument(operand, locals, expected, use, import);
                continue;
            }
            if (createsHandle(import) && nullableOpaque(expected)) {
                if (operand->kind != "null")
                    refuse(operand->offset, "optional factory handle requires the default null value");
                result.value.code += "nullptr";
                continue;
            }
            if (nullableConstContext(expected)) {
                if (operand->kind != "null")
                    refuse(operand->offset, "resource context requires the default null value");
                result.value.code += "nullptr";
                continue;
            }
            if (ownedOutput(expected) || handleOutput(expected)) {
                const auto slot = expression(operand, locals);
                if (use != CallUse::Acquire || slot.kind != ValueKind::OwnedOutput || slot.type != expected ||
                    storageProtected(slot.path))
                    refuse(operand->offset, "expected an unused owned output slot of the declared type");
                result.ownedOutput = slot.path;
                result.storage.push_back(slot.path);
                result.value.code += "&" + slot.code;
                continue;
            }
            if (borrowedOutput(expected)) {
                const auto slot = expression(operand, locals);
                if (use != CallUse::Ordinary || !lendsHandle(import) || !entryLease_ ||
                    slot.kind != ValueKind::BorrowedOutput || slot.type != expected ||
                    operand->kind != "name" || storageProtected(slot.path) ||
                    result.owners.size() != 1 || endsLease_ || reportsChildLoss_ ||
                    (!result.owners.front().ends_with(".Owner") && !result.owners.front().ends_with(".Child")))
                    refuse(operand->offset, "borrowed output requires an unused local slot and a live lease parent");
                const auto parent = locals.find(std::string(storageRoot(result.owners.front())));
                if (parent == locals.end() || parent->second.kind != ValueKind::LeaseFrame)
                    refuse(operand->offset, "borrowed output requires a live primary lease frame");
                if (!is(method.result, "void")) {
                    const auto& request = node->children[2];
                    if (slot.countRecord.empty() || request->kind != "call" ||
                        request->children.size() < 2 || request->children.front()->kind != "name" ||
                        (request->children.front()->text != "addressOf" &&
                         request->children.front()->text != "addressWithRecord") ||
                        request->children[1]->kind != "name" || request->children[1]->text != slot.countRecord)
                        refuse(operand->offset, "borrowed output requires its count-bound request record");
                }
                result.borrowedOutput = slot.path;
                result.storage.push_back(slot.path);
                result.value.code += "&" + slot.code;
                continue;
            }
            if (retainedOutput(expected)) {
                const auto slots = expression(operand, locals);
                if (linkedSlotViews_.contains(slots.path))
                    refuse(operand->offset, "linked slots are read-only");
                const auto owner = retainedSlotOwners_.find(slots.path);
                const auto count = retainedSlotCounts_.find(slots.path);
                if (use != CallUse::Ordinary || !fillsRetainedSlots(import) ||
                    slots.kind != ValueKind::RetainedSlots || slots.type != expected ||
                    owner == retainedSlotOwners_.end() || endsLease_ || reportsChildLoss_)
                    refuse(operand->offset, "retained output requires its owning frame and checked count binding");
                if (method.parameters.size() == 4) {
                    if (slots.staged)
                        refuse(operand->offset, "staged output requires a fixed count-bound record");
                    const auto& address = node->children[3];
                    if (result.owners != std::vector<std::string>{owner->second + ".Owner", owner->second + ".Child"} ||
                        address->kind != "call" || address->children.size() != 2 ||
                        address->children.front()->kind != "name" || address->children.front()->text != "addressOf" ||
                        address->children[1]->kind != "name" || count != retainedSlotCounts_.end())
                        refuse(operand->offset, "counted output requires its owning pair and a local capacity");
                    const auto capacity = expression(address->children[1], locals);
                    result.value.code = "pl_checked_slot_value(" + slots.code + ".fillCounted(" + capacity.code +
                        ", [&](auto* pl_output) { return " + result.value.code + "pl_output); }))";
                    return result;
                }
                if (count == retainedSlotCounts_.end() ||
                    result.owners != std::vector<std::string>{owner->second + ".Owner"})
                    refuse(operand->offset, "retained output requires its owning frame and checked count binding");
                const auto& metadata = node->children[2];
                const bool boundChild = metadata->kind == "call" && metadata->children.size() >= 4 &&
                    metadata->children.front()->kind == "name" &&
                    (metadata->children.front()->text == "addressWithHandle" ||
                     (slots.staged && metadata->children.front()->text == "addressWithRecord"));
                if (!boundChild ||
                    metadata->children[1]->kind != "name" || metadata->children[1]->text != count->second.first ||
                    metadata->children[3]->kind != "member" || metadata->children[3]->text != "Child" ||
                    metadata->children[3]->children.front()->kind != "name" ||
                    metadata->children[3]->children.front()->text != owner->second)
                    refuse(operand->offset, "retained output metadata must bind its owning lease child");
                result.value.code = "pl_fill_retained_slots(" + slots.code + ", " + count->second.second +
                    ", [&](auto* pl_output) { return " + result.value.code + "pl_output); })";
                return result;
            }
            if (is(expected, "CString")) {
                if (use == CallUse::Release)
                    refuse(operand->offset, "CString release requires retained composite cleanup");
                if (operand->kind == "call" && operand->children.front()->kind == "name" &&
                    operand->children.front()->text == "leaseCString") {
                    if (use != CallUse::Ordinary)
                        refuse(operand->offset, "leaseCString requires a synchronous ordinary C call");
                    const auto lease = retainedFrame(operand, locals, false);
                    result.value.code += "pl_retained_text(" + lease.code + ')';
                    continue;
                }
                if (operand->kind == "call" && operand->children.size() == 2 &&
                    operand->children.front()->kind == "name" && operand->children.front()->text == "asCString") {
                    const auto view = expression(operand->children[1], locals);
                    if (view.kind == ValueKind::Buffer && localCharacterBuffers_.contains(view.code) &&
                        is(view.type.arguments.front(), "cchar")) {
                        result.value.code += "pl_buffer_text(" + view.code + ", " +
                            std::to_string(*view.type.fixedExtent) + ')';
                        continue;
                    }
                    const bool ownedStart = use == CallUse::Acquire && entryLease_ == &import &&
                        wraps(method.result, "Ptr") && byteStart_;
                    if ((use != CallUse::Ordinary && !ownedStart) || view.kind != ValueKind::ByteView)
                        refuse(operand->offset, "asCString requires a synchronous byte view");
                    result.value.code += "pl_checked_text(" + view.code + ".data, " + view.code + ".length)";
                } else {
                    result.value.code += stringArgument(operand);
                }
                continue;
            }
            if (wraps(expected, "ErasedPtr") && is(expected.arguments.front(), "culong")) {
                if (use != CallUse::Ordinary || index == 0 || operand->kind != "call" ||
                    operand->children.size() != 2 || operand->children.front()->kind != "name" ||
                    operand->children.front()->text != "addressOf" || operand->children[1]->kind != "name")
                    refuse(operand->offset, "word output requires a synchronous local array address");
                const auto target = expression(operand->children[1], locals);
                const auto& length = node->children[index];
                if (target.kind != ValueKind::Buffer || !target.writable ||
                    target.type.arguments != expected.arguments || length->kind != "member" ||
                    length->text != "ByteLength" || length->children.front()->kind != "name" ||
                    length->children.front()->text != target.path)
                    refuse(operand->offset, "word output requires its own preceding ByteLength");
                if (storageProtected(target.path) ||
                    std::ranges::find(result.storage, target.path) != result.storage.end())
                    refuse(operand->offset, "word output requires exclusive storage");
                result.storage.push_back(target.path);
                result.value.code += target.code;
                continue;
            }
            if (wraps(expected, "ConstElements")) {
                const auto array = expression(operand, locals);
                if (use != CallUse::Ordinary || array.kind != ValueKind::Buffer ||
                    array.type.arguments != expected.arguments || array.writable ||
                    index + 2 >= node->children.size() || !lengthOf(node->children[index + 2], array.path))
                    refuse(operand->offset, "element input requires a fixed array and its matching Length");
                result.value.code += "reinterpret_cast<const unsigned char*>(" + array.code + ')';
                continue;
            }
            if (is(expected, "ConstByteData")) {
                const auto view = expression(operand, locals);
                const auto& count = node->children[index + 2];
                if (view.kind != ValueKind::ByteView || count->kind != "call" || count->children.size() != 2 ||
                    count->children.front()->kind != "name" || count->children.front()->text != "toInt" ||
                    !lengthOf(count->children[1], view.path))
                    refuse(operand->offset, "byte data requires toInt of its matching Length");
                result.value.code += "static_cast<const unsigned char*>(" + view.code + ".data)";
                continue;
            }
            if (is(expected, "ConstBytes")) {
                const auto view = expression(operand, locals);
                const auto count = byteCountIndex(index, method.parameters.size());
                if (view.kind != ValueKind::ByteView || count >= method.parameters.size() ||
                    !byteLengthOf(node->children[count + 1], view.path, method.parameters[count].type))
                    refuse(operand->offset, "byte input requires its matching Length argument");
                result.value.code += view.code + ".data";
                continue;
            }
            if (nullableRecordArray(expected)) {
                // A table fill is synchronous and has no ownership transfer.
                // Only the final adjacent count and output pair may be mutable.
                if (use != CallUse::Ordinary || index == 0 || index + 1 != method.parameters.size() ||
                    (!enumeration(method.result) && method.result != cInt && !is(method.result, "void")) ||
                    !wraps(method.parameters[index - 1].type, "Ref") ||
                    !is(method.parameters[index - 1].type.arguments.front(), "cuint") ||
                    result.storage.size() != 1 || node->children[index]->kind != "call" ||
                    node->children[index]->children.size() != 2 ||
                    node->children[index]->children.front()->text != "addressOf")
                    refuse(operand->offset, "record query requires a final count and table pair with status or void result");
                const auto count = expression(node->children[index]->children[1], locals);
                if (count.kind != ValueKind::Scalar || !count.writable || !is(count.type, "cuint"))
                    refuse(operand->offset, "record query requires a writable cuint count");
                if (operand->kind == "null") {
                    result.value.code += "nullptr";
                    continue;
                }
                const auto table = expression(operand, locals);
                if (table.kind != ValueKind::RecordTable ||
                    table.type.arguments.front() != expected.arguments.front().arguments.front())
                    refuse(operand->offset, "record fill requires a matching zeroed output table");
                result.value.code = table.code + ".fill(" + count.code +
                    ", [&](auto* pl_rows) { return " + result.value.code + "pl_rows); })";
                return result;
            }
            if (nullableHandleArray(expected)) {
                if (operand->kind == "null") {
                    result.value.code += "nullptr";
                    continue;
                }
                const auto table = expression(operand, locals);
                if (table.kind != ValueKind::HandleTable ||
                    table.type.arguments.front() != expected.arguments.front().arguments.front())
                    refuse(operand->offset, "optional handle array requires null or a matching handle table");

                // Only a lease frame may lend its owner to an enumeration.
                // The count has already passed the mutable-reference checks.
                if (use != CallUse::Ordinary || index != 2 || method.parameters.size() != 3 ||
                    (!enumeration(method.result) && method.result != cInt) ||
                    !wraps(method.parameters[1].type, "Ref") ||
                    !is(method.parameters[1].type.arguments.front(), "cuint") ||
                    result.owners.size() != 1 || !result.owners.front().ends_with(".Owner") ||
                    result.storage.size() != 1 || node->children[2]->kind != "call" ||
                    node->children[2]->children.size() != 2 ||
                    node->children[2]->children.front()->text != "addressOf")
                    refuse(operand->offset, "handle fill requires a lease owner, count reference and status result");
                const auto count = expression(node->children[2]->children[1], locals);
                if (count.kind != ValueKind::Scalar || !count.writable || !is(count.type, "cuint"))
                    refuse(operand->offset, "handle fill requires a writable cuint count");
                result.value.code = table.code + ".fill(" + count.code +
                    ", [&](auto* pl_rows) { return " + result.value.code + "pl_rows); })";
                return result;
            }
            if (operand->kind == "null") {
                if (!nullableOpaque(expected))
                    refuse(operand->offset, "null requires an optional opaque pointer parameter");
                result.value.code += "nullptr";
                continue;
            }
            if (operand->kind == "call" && operand->children.size() == 2 &&
                operand->children.front()->kind == "name" && operand->children.front()->text == "addressOf") {
                const auto target = expression(operand->children[1], locals);
                if (target.kind == ValueKind::Buffer && target.writable) {
                    const bool construction = use == CallUse::Acquire &&
                        signedHandle(import) && localCharacterBuffers_.contains(target.code);
                    if (expected != Type{"Ref", target.type.arguments} ||
                        (!construction && (use != CallUse::Ordinary || index + 2 >= node->children.size() ||
                            !lengthOf(node->children[index + 2], target.path))))
                        refuse(operand->offset, "buffer length must follow its synchronous reference");
                    if (storageProtected(target.path))
                        refuse(operand->offset, "mutable C argument overlaps an acquired resource");
                    if (std::ranges::find(result.storage, target.path) != result.storage.end())
                        refuse(operand->offset, "mutable buffer cannot be supplied twice");
                    result.storage.push_back(target.path);
                    result.value.code += target.code;
                    continue;
                }
                if (target.kind == ValueKind::Table) {
                    if (use != CallUse::Ordinary || method.parameters[index].type != Type{"Ref", target.type.arguments} ||
                        index + 2 >= node->children.size() || !lengthOf(node->children[index + 2], target.path) ||
                        !result.storage.empty())
                        refuse(operand->offset, "table length must follow a single synchronous table reference");
                    result.storage.push_back(target.path);
                    result.value.code += target.code;
                    continue;
                }
            }
            if (wraps(expected, "Ref") && is(expected.arguments.front(), "cchar"))
                refuse(operand->offset, "buffer length and output storage required for a char reference");
            const auto argument = expression(operand, locals);
            if (use == CallUse::Acquire && index == 0 && createsFromElement(import)) {
                const auto table = locals.find(argument.path);
                if (argument.kind != ValueKind::HandleElement || argument.type != expected ||
                    table == locals.end() || table->second.kind != ValueKind::HandleTable)
                    refuse(operand->offset, "independent output requires an enumerated handle");
                result.enumeratedSource = argument.code;
                result.value.code += "pl_enumerated_source";
                continue;
            }
            const bool dependentParent = !dependentView_.empty() && index == 0 &&
                argument.kind == ValueKind::BorrowedOwner && argument.path == dependentView_ + ".Owner" &&
                ((use == CallUse::Acquire && &import == entryLease_) ||
                 (use == CallUse::Release && name == entryLease_->release));
            const bool present = nullableOpaque(expected) && argument.type == expected.arguments.front();
            const bool readOnly = wraps(expected, "ConstRef") && wraps(argument.type, "Ref") &&
                expected.arguments.front() == argument.type.arguments.front();
            if ((!present && !readOnly && argument.type != expected) ||
                (argument.kind != ValueKind::Scalar && argument.kind != ValueKind::Handle &&
                 argument.kind != ValueKind::Address &&
                 !(argument.kind == ValueKind::HandleElement && use == CallUse::Ordinary) &&
                 !(argument.kind == ValueKind::BorrowedOwner && use == CallUse::Ordinary) &&
                 !dependentParent &&
                 !(argument.kind == ValueKind::BorrowedHandle && use == CallUse::Ordinary &&
                    !endsLease_ && !reportsChildLoss_)))
                refuse(node->children[index + 1]->offset, "C argument type mismatch for " + name);
            if (argument.kind == ValueKind::Handle || argument.kind == ValueKind::BorrowedOwner)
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

    // A borrowed C return can only be inspected or copied immediately.
    // It cannot become a PipeLang local, argument or retained pointer.
    Value consumeReturn(const Expr& node, const Locals& locals)
    {
        const auto& action = node->children.front()->text;
        const bool identity = action == "matchesHandle";
        const bool copiesScalar = action == "writeCInt" || action == "writeCUInt" ||
            action == "writeCLong" || action == "writeCULong" || action == "writeFloat32" || action == "writeFloat";
        if (node->children.size() != (identity ? 3U : 2U) || (borrowDepth_ != 0 && !copiesScalar))
            refuse(node->offset, "invalid C return consumer arguments");

        // The packet receives a scalar copy. The usual expression checks still
        // prohibit calling a foreign function or exporting a borrowed address.
        std::string operand;
        if (action == "writeCString" && node->children[1]->kind == "member") {
            const auto view = expression(node->children[1], locals);
            if (view.kind != ValueKind::View || !is(view.type.arguments.front(), "cchar"))
                refuse(node->offset, "writeCString requires a fixed character field or a C string result");
            if (!operation_)
                refuse(node->offset, "packet writes require a checked operation");
            writesPacket_ = true;
            return Value{Type{"void", {}},
                "if (!pipelang::native::checked::OperationScope::writeCharacterField(" + view.code +
                    ")) throw pl_invalid_access{}", ValueKind::Void};
        }
        if (copiesScalar) {
            const auto value = scalarValue(node->children[1], locals);
            if (action == "writeCInt" && value.type != cInt)
                refuse(node->offset, "writeCInt requires a cint");
            if (action == "writeCUInt" && !is(value.type, "cuint"))
                refuse(node->offset, "writeCUInt requires a cuint");
            if (action == "writeCLong" && !is(value.type, "clong"))
                refuse(node->offset, "writeCLong requires a clong");
            if (action == "writeCULong" && !is(value.type, "culong"))
                refuse(node->offset, "writeCULong requires a culong");
            if (action == "writeFloat32" && !is(value.type, "float32"))
                refuse(node->offset, "writeFloat32 requires a float32");
            if (action == "writeFloat" && !is(value.type, "float"))
                refuse(node->offset, "writeFloat requires a float");
            if (outputWords_) {
                if (action != "writeCInt")
                    refuse(node->offset, "borrowed integer replies accept only writeCInt");
                writesPacket_ = true;
                return Value{Type{"void", {}}, "pl_write_word(" + value.code + ")", ValueKind::Void};
            }
            if (outputBytes_) {
                writesPacket_ = true;
                const auto type = cppType(value.type, node->offset);
                return Value{Type{"void", {}},
                    "pl_write_scalar(static_cast<" + type + ">(" + value.code + "))", ValueKind::Void};
            }
            operand = value.code;
        } else {
            const auto call = foreignCall(node->children[1], locals, CallUse::Ordinary);
            if (identity) {
                const auto owner = expression(node->children[2], locals);
                if (owner.kind != ValueKind::Handle || owner.type != call.value.type)
                    refuse(node->offset, "matchesHandle requires an identical opaque pointer type");
                return Value{cBool, "(" + call.value.code + " == " + owner.code + ")"};
            }
            if (!is(call.value.type, "CString"))
                refuse(node->offset, "expected a C string return");
            if (action == "hasCString")
                return Value{cBool, "pl_has_text(" + call.value.code + ")"};
            operand = call.value.code;
        }

        if (!operation_)
            refuse(node->offset, "packet writes require a checked operation");
        writesPacket_ = true;
        const std::string method = action == "writeCString" ? "writeString" : "writeScalar";
        return Value{Type{"void", {}}, "if (!pipelang::native::checked::OperationScope::" +
            method + "(" + operand + ")) throw pl_invalid_access{}", ValueKind::Void};
    }

    Value setArrayField(const Expr& node, const Locals& locals)
    {
        const auto& target = node->children.front()->children.front();
        if (target->kind != "member" || node->children.size() != 3)
            refuse(node->offset, "Set requires a local fixed array field");
        const auto receiver = expression(target->children.front(), locals);
        if (receiver.kind != ValueKind::Storage || !receiver.writable || storageProtected(receiver.path) ||
            !localRecords_.contains(localName(storageRoot(receiver.path))))
            refuse(node->offset, "Set requires a local fixed array field");
        const auto& fields = layout(receiver.type)->fields;
        const auto field = std::ranges::find_if(fields, [&](const auto& item) {
            return item.arrayLength && item.declaration.name == target->text;
        });
        if (field == fields.end())
            refuse(node->offset, "Set requires a local fixed array field");
        const auto index = scalarValue(node->children[1], locals);
        const auto value = expression(node->children[2], locals);
        if (index.type != cInt || value.type != field->declaration.type)
            refuse(node->offset, "Set requires a cint index and exact element type");
        const auto array = receiver.code + '.' + field->arrayMember;
        const auto element = "pl_field_at(" + array + ", " + index.code + ')';
        if (scalar(value.type)) {
            if (value.kind != ValueKind::Scalar)
                refuse(node->offset, "native references and borrows cannot escape as values");
            return Value{Type{"void", {}}, "pl_set_field(" + array + ", " + index.code + ", " +
                value.code + ')', ValueKind::Void};
        }
        if (!fixedRecordElement(value.type) || value.kind != ValueKind::Storage ||
            !localRecords_.contains(value.code) || storageProtected(value.path))
            refuse(node->offset, "Set requires a local scalar-only record element");

        // Check the index once. The layout may expose only part of a C
        // record, so never copy undeclared members from foreign storage.
        std::ostringstream code;
        code << "{\nauto& pl_element = " << element << ";\n";
        for (const auto& member : layout(value.type)->fields) {
            const auto& name = member.declaration.name;
            code << "pl_element." << name << " = " << value.code << '.' << name << ";\n";
        }
        code << '}';
        return Value{Type{"void", {}}, code.str(), ValueKind::Void};
    }

    Value addDictionaryRow(const Expr& node, const Locals& locals)
    {
        const auto receiver = expression(node->children.front()->children.front(), locals);
        if (receiver.kind != ValueKind::Dictionary || !receiver.writable || node->children.size() != 3)
            refuse(node->offset, "Add requires an output dictionary, key and value");
        const auto key = scalarValue(node->children[1], locals);
        if (key.type != receiver.type.arguments.front())
            refuse(node->offset, "native dictionary key must have the declared type");

        const auto& mapped = receiver.type.arguments.back();
        const auto& row = node->children[2];
        const auto element = [&](const Expr& argument, const Type& expected) {
            const auto value = scalarValue(argument, locals);
            if (value.type != expected)
                refuse(argument->offset, "dictionary element type mismatch");
            return value.code;
        };
        std::string value;
        if (wraps(mapped, "FixedArray")) {
            if (row->kind != "collection_literal" || row->children.size() != *mapped.fixedExtent)
                refuse(row->offset, "dictionary row must match its fixed extent");
            value = dictionaryType(receiver.type, node->offset) + "::mapped_type{";
            for (const auto& item : row->children)
                value += element(item, mapped.arguments.front()) + ',';
            value += '}';
        } else {
            value = element(row, mapped);
        }
        const auto insertion = receiver.code + "->emplace(" + key.code + ", " + value + ").second";
        return Value{Type{"void", {}}, "if (" + receiver.code +
            "->size() >= 4096 || !" + insertion + ") throw pl_invalid_access{}", ValueKind::Void};
    }

    Value setString(const Expr& node, const Locals& locals)
    {
        const auto& target = node->children.front()->children.front();
        if (target->kind != "member" || node->children.size() != 2)
            refuse(node->offset, "SetString requires one text literal or retained byte input");

        const auto receiver = expression(target->children.front(), locals);
        if (receiver.kind != ValueKind::Storage || !receiver.writable ||
            !localRecords_.contains(receiver.code) || storageProtected(receiver.path))
            refuse(node->offset, "SetString requires an unprotected local record");
        const auto& fields = layout(receiver.type)->fields;
        if (std::ranges::none_of(fields, [&](const auto& candidate) {
                return candidate.declaration.name == target->text && is(candidate.declaration.type, "CString");
            }))
            refuse(node->offset, "SetString requires a CString field");

        const auto& argument = node->children[1];
        std::string text;
        if (argument->kind == "text") {
            text = stringArgument(argument);
        } else if (argument->kind == "call" && argument->children.size() == 2 &&
                   argument->children.front()->kind == "member" && argument->children.front()->text == "At") {
            const auto table = expression(argument->children.front()->children.front(), locals);
            const auto index = expression(argument->children[1], locals);
            if (table.kind != ValueKind::CStringTable || index.type != cInt)
                refuse(argument->offset, "SetString requires a CStringTable and cint index");
            text = table.code + ".entries[pl_string_index(" + table.code + ", " + index.code + ")]";
        } else {
            if (!byteStart_ || argument->kind != "call" || argument->children.size() != 2 ||
                argument->children.front()->kind != "name" || argument->children.front()->text != "asCString")
                refuse(argument->offset, "SetString requires one text literal or retained byte input");
            const auto view = expression(argument->children[1], locals);
            if (view.kind != ValueKind::ByteView)
                refuse(argument->offset, "SetString requires a retained start ByteView");
            retainsInputString_ = true;
            text = "pl_checked_text(" + view.code + ".data, " + view.code + ".length)";
        }
        return Value{Type{"void", {}}, receiver.code + '.' + target->text + " = " + text, ValueKind::Void};
    }

    Value setStrings(const Expr& node, const Locals& locals)
    {
        const auto& target = node->children.front()->children.front();
        const auto count = node->children.size() - 1;
        if (target->kind != "member" || count == 0 || count > 4096)
            refuse(node->offset, "SetStrings requires a local CStringList field and 1 to 4096 literals");

        const auto receiver = expression(target->children.front(), locals);
        if (receiver.kind != ValueKind::Storage || !receiver.writable || storageProtected(receiver.path) ||
            !localRecords_.contains(localName(storageRoot(receiver.path))))
            refuse(node->offset, "SetStrings requires a local CStringList field");
        const auto& fields = layout(receiver.type)->fields;
        const auto field = std::ranges::find_if(fields, [&](const auto& candidate) {
            return candidate.declaration.name == target->text && is(candidate.declaration.type, "CStringList");
        });
        if (field == fields.end() || field == fields.begin())
            refuse(node->offset, "SetStrings requires a local CStringList field");

        if (count == 2 && node->children[1]->kind == "name" && node->children[1]->text != "null") {
            const auto table = expression(node->children[1], locals);
            const auto first = expression(node->children[2], locals);
            if (table.kind != ValueKind::CStringTable || first.type != cInt)
                refuse(node->offset, "dynamic SetStrings requires a CStringTable and cint start index");

            // Evaluate the checked index once before updating either field.
            std::ostringstream code;
            code << "{\nconst int pl_first = pl_string_index(" << table.code << ", " << first.code << ");\n"
                 << receiver.code << '.' << target->text << " = " << table.code << ".entries + pl_first;\n"
                 << receiver.code << '.' << (field - 1)->declaration.name << " = static_cast<unsigned int>("
                 << table.code << ".count - pl_first);\n}";
            return Value{Type{"void", {}}, code.str(), ValueKind::Void};
        }

        // Both the table and its strings have static storage duration.
        // Publish the matching count together with the immutable table.
        std::ostringstream code;
        code << "{\nstatic constexpr const char* const pl_strings[] = {\n";
        for (std::size_t index = 1; index <= count; ++index) {
            const auto& item = node->children[index];
            if (item->kind != "text")
                refuse(item->offset, "SetStrings requires non-null text literals");
            code << stringArgument(item) << ",\n";
        }
        code << "};\n" << receiver.code << '.' << target->text << " = pl_strings;\n"
             << receiver.code << '.' << (field - 1)->declaration.name << " = " << count << "u;\n}";
        return Value{Type{"void", {}}, code.str(), ValueKind::Void};
    }

    Value retainedFrame(const Expr& node, const Locals& locals, bool mutation)
    {
        if (node->children.size() != 2 || borrowDepth_ != 0)
            refuse(node->offset, "retained storage operation requires a live signed frame lease outside a borrow");
        const auto lease = expression(node->children[1], locals);
        if (lease.kind != ValueKind::LeaseFrame || !signedHandle(leaseAcquisition(lease.type, node->offset)))
            refuse(node->offset, "retained storage operation requires a live signed frame lease outside a borrow");
        if (mutation && !acquisitions_.empty())
            refuse(node->offset, "partial lease release requires no active native resource scopes");
        return lease;
    }

    Value setOutputCount(const Expr& node, Locals& locals)
    {
        const auto& target = node->children.front()->children.front();
        if (node->children.size() != 2 || target->kind != "member" ||
            target->children.front()->kind != "name")
            refuse(node->offset, "SetOutputCount requires a direct local count field and retained slots");
        const auto record = expression(target->children.front(), locals);
        const auto field = expression(target, locals);
        const auto slots = expression(node->children[1], locals);
        if (record.kind != ValueKind::Storage || !localRecords_.contains(record.code) ||
            storageProtected(record.path) || field.kind != ValueKind::Scalar || !field.writable ||
            (field.type != cInt && !is(field.type, "cuint")))
            refuse(node->offset, "SetOutputCount requires a direct local count field and retained slots");
        if (slots.kind == ValueKind::BorrowedOutput && node->children[1]->kind == "name") {
            auto& output = locals.at(slots.path);
            if (!output.countRecord.empty())
                refuse(node->offset, "borrowed output requires exactly one count binding");
            output.countRecord = record.path;
            output.countField = field.code;
            return Value{Type{"void", {}}, field.code + " = 1", ValueKind::Void};
        }
        if (slots.kind != ValueKind::RetainedSlots)
            refuse(node->offset, "SetOutputCount requires a direct local count field and retained slots");
        if (linkedSlotViews_.contains(slots.path))
            refuse(node->offset, "linked slots are read-only");
        if (!retainedSlotCounts_.emplace(slots.path, std::pair{record.path, field.code}).second)
            refuse(node->offset, "retained slots require exactly one count binding");
        return Value{Type{"void", {}}, field.code + " = static_cast<" + cppType(field.type, node->offset) +
            ">(" + std::to_string(*slots.type.arguments.front().fixedExtent) + ")", ValueKind::Void};
    }

    Value mappingOperation(const Expr& node, const Locals& locals, const std::string& action)
    {
        const auto& arguments = node->children;
        const bool mapping = action == "mapBytes";
        const bool copying = action == "copyMappedBytes";
        std::size_t count = 3;
        if (mapping)
            count = 6;
        else if (copying)
            count = 5;
        if (arguments.size() != count || arguments[2]->kind != "name" || !operation_ ||
            borrowDepth_ != 0 || endsLease_ || reportsChildLoss_ || joinedFrame_)
            refuse(node->offset, "mapped bytes require an exclusive checked lease frame");
        const auto lease = expression(arguments[1], locals);
        if (lease.kind != ValueKind::LeaseFrame || !entryLease_ || !createsChild(*entryLease_))
            refuse(node->offset, "mapped bytes require a paired owner and child");
        const auto found = imports_.find(arguments[2]->text);
        if (found == imports_.end() || !mapsBytes(*found->second))
            refuse(node->offset, "expected a mapped output acquisition");
        const auto& provider = *found->second;
        const auto& parameters = provider.declaration.parameters;
        const auto& child = entryLease_->declaration.parameters.back().type.arguments.front();
        if (parameters[0].type != leaseOwnerType(*entryLease_) || parameters[1].type != child)
            refuse(node->offset, "mapping requires the lease owner and child types");

        usesMappedBytes_ = true;
        const auto storage = "pl_checked_slot_value(" + lease.code + "->mappedBytes<" +
            cppType(child.arguments.front(), node->offset) + ", &" + functionName(provider.release) + ">())";
        if (!mapping && !copying)
            return Value{cInt, "pl_checked_slot_value(" + storage + "->unmap())"};

        const auto offset = scalarValue(arguments[3], locals);
        if (!is(offset.type, "culong"))
            refuse(node->offset, "mapping offset must be culong");
        if (copying) {
            const auto input = expression(arguments[4], locals);
            if (input.kind != ValueKind::ByteView)
                refuse(node->offset, "mapped copy requires a synchronous ByteView");
            return Value{cInt, "pl_checked_slot_value(" + storage + "->copyFrom(" + offset.code +
                ", " + input.code + ".data, " + input.code + ".length))"};
        }

        const auto length = scalarValue(arguments[4], locals);
        const auto flags = scalarValue(arguments[5], locals);
        if (!is(length.type, "culong") || !is(flags.type, "cuint"))
            refuse(node->offset, "mapping requires culong length and cuint flags");
        const auto call = functionName(provider.declaration.name) + "(" + lease.code +
            "->owner(), static_cast<" + cppType(child, node->offset) + ">(" + lease.code +
            "->child()), pl_offset, pl_length, pl_flags, pl_destination)";
        const auto status = enumeration(provider.declaration.result) ? "pl_enum_status(" + call + ")" : call;
        const auto operation = "pl_map_range(" + storage + ", " + offset.code + ", " +
            length.code + ", " + flags.code + ", [&](unsigned long pl_offset, unsigned long pl_length, "
            "unsigned int pl_flags, void** pl_destination) { return " + status + "; })";
        return Value{cInt, operation};
    }

#include "NativeValueCalls.inc"

    Value statementValue(const Expr& node, Locals& locals)
    {
        if (node->kind == "call" && node->children.front()->kind == "member") {
            const auto& receiver = node->children.front()->children.front();
            if (receiver->kind == "name") {
                const auto value = locals.find(receiver->text);
                if (value != locals.end() && value->second.kind == ValueKind::NativeValue)
                    return nativeCall(node, value->second, locals);
            }
        }
        if (node->kind == "call" && node->children.front()->kind == "name") {
            const auto& action = node->children.front()->text;
            if (action == "mapBytes" || action == "copyMappedBytes" || action == "unmapBytes")
                return mappingOperation(node, locals, action);
            if (action == "rememberEnum") {
                if (node->children.size() != 3 || !operation_ || !entryLease_ || !createsChild(*entryLease_) ||
                    acquisitions_.empty() || acquisitions_.back().import != entryLease_)
                    refuse(node->offset, "rememberEnum requires a successful paired lease start");
                const auto lease = expression(node->children[1], locals);
                const auto value = scalarValue(node->children[2], locals);
                if (lease.kind != ValueKind::LeaseStart || !enumeration(value.type))
                    refuse(node->offset, "rememberEnum requires a lease start and an imported enum value");
                return Value{Type{"void", {}}, "pl_remember_enum(" + lease.code + ", " + value.code + ')',
                             ValueKind::Void};
            }
            if (action == "closeLeaseHandle" || action == "removeLeaseStorage" || action == "commitLeaseStorage") {
                const auto lease = retainedFrame(node, locals, true);
                if (action == "commitLeaseStorage")
                    return Value{Type{"void", {}}, "pl_commit_storage(" + lease.code + ')', ValueKind::Void};
                const auto method = action == "closeLeaseHandle" ? "releaseHandle" : "releaseStorage";
                return Value{cInt, "pl_release_status(" + lease.code + "->" + method + "())"};
            }
        }
        if (node->kind == "call" && node->children.front()->kind == "member" &&
            node->children.front()->text == "Discard") {
            const auto slot = expression(node->children.front()->children.front(), locals);
            if (node->children.size() != 1 || !slot.staged || linkedSlotViews_.contains(slot.path) ||
                endsLease_ || reportsChildLoss_)
                refuse(node->offset, "Discard requires a live writable staged slot");
            return Value{Type{"void", {}}, "if (!" + slot.code +
                ".discard()) throw pl_invalid_access{}", ValueKind::Void};
        }
        if (node->kind == "call" && node->children.front()->kind == "member" &&
            node->children.front()->text == "SetOutputCount")
            return setOutputCount(node, locals);
        if (node->kind == "call" && node->children.front()->kind == "member" &&
            node->children.front()->text == "SetString")
            return setString(node, locals);
        if (node->kind == "call" && node->children.front()->kind == "member" &&
            node->children.front()->text == "SetStrings")
            return setStrings(node, locals);
        if (node->kind == "call" && node->children.front()->kind == "member" &&
            node->children.front()->text == "Set")
            return setArrayField(node, locals);
        if (node->kind == "call" && node->children.front()->kind == "member" &&
            node->children.front()->text == "Add")
            return addDictionaryRow(node, locals);
        if (node->kind == "call" && node->children.front()->kind == "name" &&
            node->children.front()->text == "endLease") {
            if (node->children.size() != 2 || borrowDepth_ != 0)
                refuse(node->offset, "endLease requires a live frame lease outside a native borrow");
            const auto lease = expression(node->children[1], locals);
            if (lease.kind != ValueKind::LeaseFrame)
                refuse(node->offset, "endLease requires a live frame lease outside a native borrow");
            endsLease_ = true;
            return Value{Type{"void", {}}, lease.code + "->end()", ValueKind::Void};
        }
        if (node->kind == "call" && node->children.front()->kind == "name" &&
            node->children.front()->text == "endLeaseWithCleanupStatus") {
            if (node->children.size() != 2 || borrowDepth_ != 0)
                refuse(node->offset, "endLeaseWithCleanupStatus requires a live signed frame lease");
            const auto lease = expression(node->children[1], locals);
            if (lease.kind != ValueKind::LeaseFrame || !signedHandle(leaseAcquisition(lease.type, node->offset)))
                refuse(node->offset, "endLeaseWithCleanupStatus requires a live signed frame lease");
            endsLease_ = true;
            reportsRetainedCleanup_ = true;
            return Value{Type{"void", {}}, lease.code + "->end()", ValueKind::Void};
        }
        if (node->kind == "call" && node->children.front()->kind == "name") {
            const auto& name = node->children.front()->text;
            if (name == "writeCInt" || name == "writeCUInt" || name == "writeCLong" ||
                name == "writeCULong" || name == "writeFloat32" || name == "writeFloat" || name == "writeCString" || name == "hasCString" || name == "matchesHandle")
                return consumeReturn(node, locals);
            if (imports_.contains(name)) {
                if (lendsHandle(*imports_.at(name)))
                    refuse(node->offset, "borrowed output status requires a local initializer");
                const auto value = foreignCall(node, locals, CallUse::Ordinary).value;
                if (is(value.type, "CString") || wraps(value.type, "Ptr"))
                    refuse(node->offset, "borrowed C return requires immediate consumption");
                return value;
            }
        }
        return expression(node, locals);
    }

    void emitByteSlice(const Statement& statement, Locals& locals)
    {
        const auto& call = statement.expression;
        if (byteStart_ || !call || call->kind != "call" || call->children.size() != 3 ||
            call->children.front()->kind != "member" || call->children.front()->text != "Slice")
            refuse(statement.offset, "local ByteView requires a synchronous frame slice");

        const auto source = expression(call->children.front()->children.front(), locals);
        const auto offset = scalarValue(call->children[1], locals);
        const auto length = scalarValue(call->children[2], locals);
        if (source.kind != ValueKind::ByteView || offset.type != cInt || length.type != cInt)
            refuse(statement.offset, "ByteView slice requires a view, cint offset and cint length");

        const auto name = localName(statement.name);
        bind(locals, statement.name, Value{statement.type, name, ValueKind::ByteView, statement.name},
             statement.offset);
        output_ << "const auto " << name << " = pl_byte_slice(" << source.code << ", " << offset.code
                << ", " << length.code << ");\n";
    }

    void emitLocalView(const Statement& statement, Locals& locals)
    {
        const auto& call = statement.expression;
        if (call && call->kind == "call" && call->children.front()->kind == "member" &&
            call->children.front()->text == "At") {
            const auto view = expression(call, locals);
            if (view.kind != ValueKind::View || view.type != statement.type)
                refuse(statement.offset, "local view must match the dictionary's fixed array element type");

            const auto name = localName(statement.name);
            bind(locals, statement.name,
                Value{statement.type, name, ValueKind::View, view.path}, statement.offset);
            output_ << "const auto " << name << " = " << view.code << ";\n";
            return;
        }

        if (!call || call->kind != "call" || call->children.front()->kind != "name" ||
            call->children.front()->text != "constantView")
            refuse(statement.offset, "local view requires a constantView initializer");

        const auto& element = statement.type.arguments.front();
        const auto count = call->children.size() - 1;
        if (count == 0 || count > 4096)
            refuse(statement.offset, "constantView requires between 1 and 4096 imported constants");

        const auto name = localName(statement.name);
        const auto data = "pl_table_" + statement.name;
        bind(locals, statement.name, Value{statement.type, name, ValueKind::View}, statement.offset);
        output_ << "static constexpr " << cppType(element, statement.offset) << ' ' << data << "[] = {";
        for (std::size_t index = 1; index < call->children.size(); ++index) {
            const auto& argument = call->children[index];
            const auto found = constants_.find(argument->text);
            if (argument->kind != "name" || found == constants_.end() || found->second.type != element)
                refuse(argument->offset, "constantView requires imported constants of the exact element type");
            output_ << found->second.code << ',';
        }
        output_ << "};\nconstexpr pl_view<" << cppType(element, statement.offset) << "> "
                << name << "{" << data << ", " << count << "};\n";
    }

    static bool lengthOf(const Expr& node, const std::string& name)
    {
        return node->kind == "member" && node->text == "Length" &&
            node->children.front()->kind == "name" && node->children.front()->text == name;
    }

    static bool byteLengthOf(const Expr& node, const std::string& name, const Type& type)
    {
        if (is(type, "cuint"))
            return lengthOf(node, name);
        return is(type, "culong") && node->kind == "call" && node->children.size() == 2 &&
            node->children.front()->kind == "name" && node->children.front()->text == "toCULong" &&
            lengthOf(node->children[1], name);
    }

    bool snapshotRow(const CInteropLayout& record) const
    {
        return !record.fields.empty() && std::ranges::all_of(record.fields, [&](const auto& field) {
            const auto& type = field.declaration.type;
            return scalar(type) || (!field.arrayLength && enumeration(type));
        });
    }

    void emitRowSnapshot(const Expr& row, const CInteropLayout& record, const Locals& locals,
                         const std::string& destination)
    {
        const auto value = expression(row, locals);
        if (value.kind != ValueKind::Storage || !is(value.type, record.name) ||
            !localRecords_.contains(value.code) || storageProtected(value.path) || !snapshotRow(record))
            refuse(row->offset, "table snapshot requires a matching local record with value fields");

        // A layout may omit native members. Leave them zeroed and copy
        // only the declared values, including checked array member paths.
        for (const auto& field : record.fields) {
            if (!field.arrayLength) {
                const auto& name = field.declaration.name;
                output_ << destination << '.' << name << " = " << value.code << '.' << name << ";\n";
                continue;
            }

            output_ << "for (std::size_t pl_column = 0; pl_column < " << field.arrayLength << "; ++pl_column)\n"
                    << "    " << destination << '.' << field.arrayMember << "[pl_column] = "
                    << value.code << '.' << field.arrayMember << "[pl_column];\n";
        }
    }

    void emitTableRow(const Expr& row, const CInteropLayout& record, const Locals& locals,
                      const std::string& destination, bool callTable)
    {
        if (row->kind == "name") {
            emitRowSnapshot(row, record, locals, destination);
            return;
        }

        if (row->kind != "call" || row->children.front()->kind != "name" ||
            row->children.front()->text != record.name || row->children.size() != record.fields.size() + 1)
            refuse(row->offset, "table field list must match the declared layout");

        for (std::size_t index = 0; index < record.fields.size(); ++index) {
            const auto& field = record.fields[index];
            const auto& expected = field.declaration.type;
            const auto& item = row->children[index + 1];
            output_ << destination << '.' << field.declaration.name << " = ";
            if (callTable && wraps(expected, "Ptr")) {
                const auto value = expression(item, locals);
                if (field.arrayLength || !linkedChildHandle(value) || value.type != expected ||
                    item->kind != "member" || item->children.front()->kind != "name" ||
                    !wraps(locals.at(item->children.front()->text).type, "CallView"))
                    refuse(item->offset, "borrowed row requires a matching CallView child");
                output_ << value.code;
            } else if (callTable && is(expected, "CString")) {
                if (field.arrayLength || item->kind != "text")
                    refuse(item->offset, "borrowed row requires a constant string");
                output_ << stringArgument(item);
            } else if (wraps(expected, "Ptr") && is(expected.arguments.front(), "byte")) {
                if (item->kind != "call" || item->children.size() != 2 ||
                    item->children.front()->kind != "name" || item->children.front()->text != "addressOf")
                    refuse(item->offset, "table field requires addressOf a byte buffer");
                const auto buffer = expression(item->children[1], locals);
                if (buffer.kind != ValueKind::Buffer || !wraps(buffer.type, "FixedArray") ||
                    !is(buffer.type.arguments.front(), "byte") || index == 0 ||
                    !lengthOf(row->children[index], buffer.path))
                    refuse(item->offset, "table field requires the preceding buffer.Length and its byte buffer");
                output_ << buffer.code;
            } else {
                const auto value = expression(item, locals);
                if (field.arrayLength || value.kind != ValueKind::Scalar || value.type != expected)
                    refuse(item->offset, "table field must match its declared scalar type");
                output_ << value.code;
            }
            output_ << ";\n";
        }
    }

    static std::size_t integerBytes(const Type& type)
    {
        if (is(type, "cshort") || is(type, "cushort"))
            return 2;
        if (is(type, "cint") || is(type, "cuint"))
            return 4;
        return 8;
    }

    void emitScalarArray(const Statement& statement, const Type& element, std::size_t count, Locals& locals)
    {
        const auto& initializer = statement.expression;
        if (initializer->kind != "collection_literal" || initializer->children.size() != count)
            refuse(statement.offset, "fixed scalar array requires its exact extent and element type");

        const auto bytes = enumeration(element) ? 4 : integerBytes(element);
        if (count > (16384 - localArrayBytes_) / bytes)
            refuse(statement.offset, "native local arrays exceed 16384 bytes");
        localArrayBytes_ += count * bytes;

        const auto name = localName(statement.name);
        const auto type = cppType(element, statement.offset);
        output_ << "static_assert(sizeof(" << type << ") == " << bytes << ");\n";
        output_ << "const " << type << ' ' << name << '[' << count << "]{";
        for (const auto& item : initializer->children) {
            const auto value = scalarValue(item, locals);
            if (value.type != element)
                refuse(item->offset, "fixed scalar array requires its exact extent and element type");
            output_ << value.code << ',';
        }
        output_ << "};\n";
        const auto kind = enumeration(element) ? ValueKind::EnumTable : ValueKind::Buffer;
        bind(locals, statement.name, Value{statement.type, name, kind, statement.name}, statement.offset);
    }

    void emitLocalArray(const Statement& statement, Locals& locals)
    {
        const auto& element = statement.type.arguments.front();
        const auto* record = layout(element);
        const auto count = statement.type.fixedExtent.value_or(0);
        const auto& initializer = statement.expression;
        if (initializer && count && (elementInteger(element) || enumeration(element)) &&
            initializer->kind == "collection_literal") {
            emitScalarArray(statement, element, count, locals);
            return;
        }
        if (record && count && initializer && initializer->kind == "call" &&
            initializer->children.size() == 1 && initializer->children.front()->kind == "name" &&
            (initializer->children.front()->text == "zeroed" ||
             initializer->children.front()->text == "packetScratch")) {
            for (const auto& field : record->fields) {
                const auto& type = field.declaration.type;
                const bool enumField = !field.arrayLength && enumeration(type);
                if (!scalar(type) && !enumField)
                    refuse(statement.offset, "output table fields must be scalar values, enums or fixed scalar arrays");
            }
            // Reserve one alignment unit for the published count and tail padding.
            const auto overhead = std::max<std::size_t>(4, record->alignment);
            const auto name = localName(statement.name);
            const auto table = "pl_output_table<" + cppType(element, statement.offset) +
                ", " + std::to_string(count) + ">";
            if (initializer->children.front()->text == "packetScratch") {
                if (!operation_)
                    refuse(statement.offset, "packetScratch requires a checked operation");
                constexpr std::size_t packetLimit = 1048576;
                if (!record->size || overhead > packetLimit || count > (packetLimit - overhead) / record->size)
                    refuse(statement.offset, "record table exceeds the checked packet limit");
                output_ << "auto* pl_storage_" << name
                        << " = pipelang::native::checked::OperationScope::reserveTable<" << table << ">();\n"
                        << "if (!pl_storage_" << name << ")\n"
                        << "    throw pl_invalid_access{};\n"
                        << "auto& " << name << " = *pl_storage_" << name << ";\n";
            } else {
                if (record->size == 0 || localArrayBytes_ + overhead > 16384 ||
                    count > (16384 - localArrayBytes_ - overhead) / record->size)
                    refuse(statement.offset, "native local arrays exceed 16384 bytes");
                localArrayBytes_ += count * record->size + overhead;
                output_ << table << " " << name << "{};\n";
            }
            bind(locals, statement.name, Value{statement.type, name, ValueKind::RecordTable, statement.name},
                 statement.offset);
            return;
        }
        if (wraps(element, "Ptr") && opaque(element.arguments.front())) {
            if (!entryLease_ || !count || !initializer || initializer->kind != "call" ||
                initializer->children.size() != 1 || initializer->children.front()->kind != "name" ||
                initializer->children.front()->text != "zeroed")
                refuse(statement.offset, "handle table requires zeroed storage in a lease frame");
            if (localArrayBytes_ > 16376 || count > (16376 - localArrayBytes_) / 8)
                refuse(statement.offset, "native local arrays exceed 16384 bytes");
            localArrayBytes_ += count * 8 + 8;
            const auto name = localName(statement.name);
            output_ << "pl_output_table<" << cppType(element, statement.offset)
                    << ", " << count << "> " << name << "{};\n";
            bind(locals, statement.name, Value{statement.type, name, ValueKind::HandleTable, statement.name},
                 statement.offset);
            return;
        }
        if (is(element, "culong")) {
            if (!count || !initializer || initializer->kind != "call" || initializer->children.size() != 1 ||
                initializer->children.front()->kind != "name" || initializer->children.front()->text != "zeroed")
                refuse(statement.offset, "word output arrays require zeroed storage");
            if (count > (16384 - localArrayBytes_) / 8)
                refuse(statement.offset, "native local arrays exceed 16384 bytes");
            localArrayBytes_ += count * 8;
            const auto name = localName(statement.name);
            output_ << "static_assert(sizeof(unsigned long) == 8);\n"
                    << "unsigned long " << name << '[' << count << "]{};\n";
            bind(locals, statement.name, Value{statement.type, name, ValueKind::Buffer, statement.name, true},
                 statement.offset);
            return;
        }
        const bool characters = is(element, "cchar");
        if (!initializer || !count || (!record && !characters && !is(element, "byte")))
            refuse(statement.offset, "table extent must be positive with initialized records or bytes");

        // Account for every declaration, including those in nested branches.
        const auto bytes = count * (record ? record->size : 1);
        if (bytes > 16384 - localArrayBytes_)
            refuse(statement.offset, "native local arrays exceed 16384 bytes");
        localArrayBytes_ += bytes;

        const auto name = localName(statement.name);
        output_ << cppType(element, statement.offset) << ' ' << name << '[' << count << "]{};\n";
        // Keep borrowed rows out of the mutable addressOf and output table paths.
        const bool callTable = record && std::ranges::any_of(record->fields, [&](const auto& field) {
            const auto& type = field.declaration.type;
            return wraps(type, "Ptr") && opaque(type.arguments.front());
        });
        if (record) {
            if (initializer->kind != "collection_literal" || initializer->children.size() != count)
                refuse(statement.offset, "table extent must match the number of rows");
            for (std::size_t index = 0; index < count; ++index)
                emitTableRow(initializer->children[index], *record, locals,
                             name + '[' + std::to_string(index) + ']', callTable);
            if (callTable) {
                bind(locals, statement.name, Value{statement.type, name, ValueKind::CallTable, statement.name},
                     statement.offset);
                return;
            }
        } else if (characters) {
            if (initializer->kind == "call" && initializer->children.size() == 2 &&
                initializer->children.front()->kind == "name" && initializer->children.front()->text == "copyCString") {
                const auto view = expression(initializer->children[1], locals);
                if (view.kind != ValueKind::ByteView)
                    refuse(statement.offset, "copyCString requires a synchronous ByteView");
                output_ << "if (" << view.code << ".length > " << count << ") throw pl_invalid_access{};\n"
                        << "std::memcpy(" << name << ", pl_checked_text(" << view.code << ".data, "
                        << view.code << ".length), " << view.code << ".length);\n";
            } else if (initializer->kind != "call" || initializer->children.size() != 1 ||
                initializer->children.front()->kind != "name" || initializer->children.front()->text != "zeroed") {
                refuse(statement.offset, "local character buffers require zeroed() or copyCString(ByteView)");
            }
            localCharacterBuffers_.insert(name);
        } else {
            if (initializer->kind != "call" || initializer->children.front()->kind != "name" ||
                initializer->children.front()->text != "bitMask" || initializer->children.size() < 2)
                refuse(statement.offset, "bitMask requires one or more cint bit indices");
            for (std::size_t index = 1; index < initializer->children.size(); ++index) {
                const auto bit = expression(initializer->children[index], locals);
                if (bit.kind != ValueKind::Scalar || bit.type != cInt)
                    refuse(statement.offset, "bitMask requires cint indices");
                output_ << "pl_set_bit(" << name << ", " << bit.code << ");\n";
            }
        }
        const auto kind = record ? ValueKind::Table : ValueKind::Buffer;
        bind(locals, statement.name, Value{statement.type, name, kind, statement.name, characters}, statement.offset);
    }

    void emitLocalRecord(const Statement& statement, Locals& locals)
    {
        const auto& initializer = statement.expression;
        if (!initializer || initializer->kind != "call" || initializer->children.size() != 1 ||
            initializer->children.front()->kind != "name" || initializer->children.front()->text != "zeroed")
            refuse(statement.offset, "native record locals require zeroed()");
        const auto size = layout(statement.type)->size;
        if (size > 16384 - localArrayBytes_)
            refuse(statement.offset, "native record and array storage exceeds 16384 bytes");
        localArrayBytes_ += size;

        const auto name = localName(statement.name);
        const auto type = cppType(statement.type, statement.offset);
        bind(locals, statement.name, Value{statement.type, name, ValueKind::Storage, statement.name, true},
             statement.offset);
        localRecords_.insert(name);
        output_ << "static_assert(std::is_trivial_v<" << type << ">);\n"
                << type << ' ' << name << "{};\n";
    }

    void emitChildLoss(const Expr& call, const Locals& locals)
    {
        if (!pairedOperation() || call->children.size() != 3 || borrowDepth_ != 0 ||
            !acquisitions_.empty() || call->children[2]->kind != "integer")
            refuse(call->offset, "child loss requires a paired frame and a nonnegative cint result");
        const auto lease = expression(call->children[1], locals);
        if (lease.kind != ValueKind::LeaseFrame)
            refuse(call->offset, "child loss requires a paired frame and a nonnegative cint result");
        const auto outcome = scalarValue(call->children[2], locals);
        reportsChildLoss_ = true;
        output_ << "return " << lease.code << "->endAfterChildLoss(" << outcome.code;
        if (call->children.front()->text == "retainParentAfterChildLoss")
            output_ << ", true";
        output_ << ");\n";
    }

    /// Keep failed outputs inaccessible even when the caller overwrites the
    /// status local or the provider writes a nonnull handle before failing.
    void emitBorrowedOutput(const Statement& statement, Locals& locals)
    {
        const auto call = foreignCall(statement.expression, locals, CallUse::Ordinary);
        auto& slot = locals.at(call.borrowedOutput);
        output_ << slot.code << " = nullptr;\n";
        if (call.value.kind == ValueKind::Void) {
            if (statement.kind != "expression" || !slot.countRecord.empty())
                refuse(statement.offset, "void borrowed output requires an uncounted query statement");
            output_ << call.value.code << ";\n"
                    << "if (!" << slot.code << ") throw pl_invalid_access{};\n";
        } else {
            if (statement.kind != "local" || statement.type != call.value.type)
                refuse(statement.offset, "borrowed output status requires an exact local initializer");
            const auto status = localName(statement.name);
            bind(locals, statement.name,
                Value{statement.type, status, ValueKind::Scalar, statement.name, true}, statement.offset);
            output_ << "if (" << slot.countField << " != 1) throw pl_invalid_access{};\n"
                    << cppType(statement.type, statement.offset) << ' ' << status << " = " << call.value.code << ";\n"
                    << "if (" << status << " != " << cppType(statement.type, statement.offset)
                    << "{}) " << slot.code << " = nullptr;\n"
                    << "else if (!" << slot.code << ") throw pl_invalid_access{};\n";
            slot.code = "pl_checked_borrow(" + slot.code + ")";
        }
        const auto handleType = slot.type.arguments.front();
        slot.type = handleType;
        slot.kind = ValueKind::BorrowedHandle;
    }

    void emitRetainedSlots(const Statement& statement, Locals& locals)
    {
        const auto& initializer = statement.expression;
        if (!initializer || initializer->kind != "call" || initializer->children.size() < 2 ||
            initializer->children.front()->kind != "name" ||
            (initializer->children.front()->text != "retainedSlots" && initializer->children.front()->text != "stagedSlot") ||
            (initializer->children.size() != 2 &&
             (initializer->children.front()->text != "stagedSlot" || initializer->children.size() != 4)) ||
            initializer->children[1]->kind != "name")
            refuse(statement.offset, "retained output locals require retainedSlots with a live owning frame");
        const auto lease = expression(initializer->children[1], locals);
        const bool staged = initializer->children.front()->text == "stagedSlot";
        const auto extent = *statement.type.arguments.front().fixedExtent;
        if (staged && (extent != 1 || !operation_ || !entryLease_))
            refuse(statement.offset, "stagedSlot requires a checked single-handle frame");
        const bool linked = lease.kind == ValueKind::LeaseView &&
            (staged ? joinedFrame_ : std::ranges::find(linkedViews_, lease.path) != linkedViews_.end());
        if ((!linked && lease.kind != ValueKind::LeaseFrame) ||
            !createsChild(leaseAcquisition(lease.type, statement.offset)) || endsLease_ || reportsChildLoss_)
            refuse(statement.offset, "retained output locals require a paired owning lease frame");
        auto bytes = extent * sizeof(void*) * 2 + 2 * sizeof(std::size_t) + (staged ? sizeof(void*) : 0);
        std::size_t capacity = 0;
        std::string selection;
        if (initializer->children.size() == 4) {
            const auto index = scalarValue(initializer->children[2], locals);
            if (index.type != cInt)
                refuse(statement.offset, "stagedSlot index must be a cint");
            const auto& bound = initializer->children[3];
            const auto& literal = bound->text;
            const auto end = literal.data() + literal.size();
            const auto parsed = std::from_chars(literal.data(), end, capacity);
            if (bound->kind != "integer" || parsed.ec != std::errc{} || parsed.ptr != end ||
                !capacity || capacity > 64)
                refuse(statement.offset, "stagedSlot capacity must be a literal from 1 to 64");
            selection = index.code;
            bytes = sizeof(void*) + capacity * bytes;
        }
        if (bytes > 16384 - localArrayBytes_)
            refuse(statement.offset, "retained slots exceed the native 16384-byte storage limit");
        localArrayBytes_ += bytes;
        if (linked)
            linkedSlotViews_.insert(statement.name);
        else
            usesRetainedSlots_ = true;
        const auto name = localName(statement.name);
        const auto& handle = statement.type.arguments.front().arguments.front();
        Value binding{statement.type, name, ValueKind::RetainedSlots, statement.name};
        binding.staged = staged;
        bind(locals, statement.name, std::move(binding), statement.offset);
        if (!linked)
            retainedSlotOwners_.emplace(statement.name, lease.path);
        if (staged) {
            const auto type = cppType(handle, statement.offset);
            if (capacity) {
                output_ << "static_assert(sizeof(pipelang::native::NativeStagedSlots<" << type
                        << ", " << capacity << ">) <= " << bytes << ");\n"
                        << "auto& " << name << " = *pl_checked_slot_value(" << lease.code
                        << "->stagedSlot<" << type << ", " << capacity << ">(" << selection << "));\n";
                return;
            }
            output_ << "static_assert(sizeof(pipelang::native::NativeStagedSlot<" << type
                    << ">) <= " << bytes << ");\n"
                    << "auto& " << name << " = *pl_checked_slot_value(" << lease.code
                    << "->stagedSlot<" << type << ">());\n";
            return;
        }
        output_ << "static_assert(sizeof(pipelang::native::NativeRetainedSlots<" << cppType(handle, statement.offset)
                << ", " << extent << ">) <= " << bytes << ");\n"
                << "auto& " << name << " = pl_retained_slots<" << cppType(handle, statement.offset) << ", "
                << extent << ">(" << lease.code << ");\n";
    }

    void emitStatement(const Statement& statement, Locals& locals)
    {
        const auto& initializer = statement.expression;
        if ((statement.kind == "local" || statement.kind == "expression") && initializer &&
            initializer->kind == "call" && initializer->children.front()->kind == "name") {
            const auto import = imports_.find(initializer->children.front()->text);
            if (import != imports_.end() && lendsHandle(*import->second)) {
                emitBorrowedOutput(statement, locals);
                return;
            }
        }
        if (statement.kind == "local" && retainedOutput(statement.type)) {
            emitRetainedSlots(statement, locals);
        } else if (statement.kind == "local" && borrowedOutput(statement.type)) {
            if (!statement.expression || statement.expression->kind != "null")
                refuse(statement.offset, "borrowed output slots must start null");
            const auto name = localName(statement.name);
            bind(locals, statement.name,
                Value{statement.type, name, ValueKind::BorrowedOutput, statement.name}, statement.offset);
            output_ << cppType(statement.type.arguments.front(), statement.offset) << ' ' << name << " = nullptr;\n";
        } else if (statement.kind == "local" && (ownedOutput(statement.type) || handleOutput(statement.type))) {
            if (!statement.expression || statement.expression->kind != "null")
                refuse(statement.offset, "owned output slots must start null");
            const auto name = localName(statement.name);
            bind(locals, statement.name, Value{statement.type, name, ValueKind::OwnedOutput, statement.name},
                statement.offset);
            const auto pointer = handleOutput(statement.type)
                ? cppType(statement.type.arguments.front(), statement.offset) : "unsigned char*";
            output_ << pointer << ' ' << name << " = nullptr;\n";
        } else if (statement.kind == "local" && layout(statement.type)) {
            emitLocalRecord(statement, locals);
        } else if (statement.kind == "local" && wraps(statement.type, "FixedArray")) {
            emitLocalArray(statement, locals);
        } else if (statement.kind == "local" && is(statement.type, "ByteView")) {
            emitByteSlice(statement, locals);
        } else if (statement.kind == "local" && wraps(statement.type, "View")) {
            emitLocalView(statement, locals);
        } else if (statement.kind == "local") {
            const auto value = statementValue(statement.expression, locals);
            if (value.kind != ValueKind::Scalar || statement.type != value.type)
                refuse(statement.offset, "C local requires its exact scalar type");
            const auto name = localName(statement.name);
            bind(locals, statement.name, Value{value.type, name, ValueKind::Scalar, statement.name, true}, statement.offset);
            output_ << cppType(value.type, statement.offset) << ' ' << name << " = " << value.code << ";\n";
        } else if (statement.kind == "assign") {
            assign(statement, locals, statementValue(statement.expression, locals));
        } else if (statement.kind == "return" && statement.expression) {
            const auto& result = statement.expression;
            if (result->kind == "call" && result->children.front()->kind == "name" &&
                (result->children.front()->text == "endLeaseAfterChildLoss" ||
                 result->children.front()->text == "retainParentAfterChildLoss")) {
                emitChildLoss(result, locals);
                return;
            }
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

    const Value* beginLease(const Statement& statement, const Locals& locals,
        const ForeignCall& acquire, const Statement& cleanup)
    {
        const bool isLease = statement.kind == "native_lease";
        const Value* lease = nullptr;
        if (isLease) {
            const auto found = locals.find(statement.name);
            if (found == locals.end() || found->second.kind != ValueKind::LeaseStart ||
                &leaseAcquisition(found->second.type, statement.offset) != acquire.import)
                refuse(statement.offset, "using lease requires a matching LeaseStart context");
            const bool guardedReturn = wraps(acquire.value.type, "Ptr") &&
                std::ranges::all_of(acquisitions_, [](const ForeignCall& active) {
                    return active.value.kind == ValueKind::Void;
                });
            const bool temporaryIdentifiers = unsignedHandle(acquire.value.type) &&
                std::ranges::all_of(acquisitions_, [](const ForeignCall& active) {
                    return unsignedHandle(active.value.type);
                });
            const bool nestedChild = !pairedParent_.empty() && acquisitions_.size() == 1 &&
                (pairedOperation() || createsChild(*acquire.import));
            const bool dependentChild = !dependentView_.empty() && acquisitions_.empty() &&
                acquire.owners.size() == 1 && acquire.owners.front() == dependentView_ + ".Owner";
            if (createsChild(*acquire.import) && !dependentChild && (!nestedChild ||
                acquire.owners.size() != 1 || acquire.owners.front() != pairedParent_))
                refuse(statement.offset, "output child must use the parent acquired by this lease");
            if (leaseSite_ || (!acquisitions_.empty() && !guardedReturn && !temporaryIdentifiers && !nestedChild))
                refuse(statement.offset, "using lease requires one acquisition site outside native resource scopes");
            if (cleanup.kind != "expression")
                refuse(cleanup.offset, "native lease cleanup status is returned separately by the SDK");

            leaseSite_ = true;
            lease = &found->second;
            if (nestedChild)
                output_ << "if (!" << lease->code << "->canAcquireChild(" << locals.at(pairedParent_).code
                        << ")) throw pl_invalid_access{};\n";
            else
                output_ << "if (!" << lease->code << "->canAcquire()) throw pl_invalid_access{};\n";
        }
        return lease;
    }

    void emitAcquiredBody(const Statement& statement, const Locals& locals,
        const ForeignCall& acquire, const Statement& cleanup, const ForeignCall& release,
        const Value* lease, const std::string& ownerName, const std::string& resourceKey,
        const std::string& notification = {})
    {
        if (lease) {
            if (createsChild(*acquire.import)) {
                const bool dependent = !dependentView_.empty();
                const auto& child = locals.at(ownerName);
                const std::string parent = dependent ? "pl_dependent_parent" : locals.at(pairedParent_).code;
                const auto& parentType = leaseOwnerType(*acquire.import);
                output_ << lease->code << (dependent ? "->armDependentChild(" : "->armOwnedChild(")
                        << parent << ", " << child.code
                        << ", +[](" << cppType(parentType, statement.offset) << ' ' << parent
                        << ", void* pl_child) noexcept -> pipelang::native::lease_detail::ReleaseStatus {\n"
                        << "auto* const " << child.code << " = static_cast<" << cppType(child.type, statement.offset)
                        << ">(pl_child);\n";
            } else if (ownerlessLease(*acquire.import)) {
                output_ << lease->code << "->arm(nullptr, +[](void*, std::uint64_t";
            } else {
                const auto& owner = locals.at(ownerName);
                const bool child = pairedOperation() && acquire.import == entryLease_;
                output_ << lease->code << (child ? "->armChild(" : "->arm(") << owner.code << ", +[]("
                        << cppType(owner.type, statement.offset) << ' ' << owner.code
                        << ", std::uint64_t";
            }
            const bool numeric = numericHandle(*acquire.import);
            if (numeric)
                output_ << ' ' << localName(statement.initialization.front().name);
            if (!createsChild(*acquire.import))
                output_ << ") noexcept -> pipelang::native::lease_detail::ReleaseStatus {\n";
            if (!notification.empty()) {
                // Retirement is already committed. The owner notification cannot
                // replace the release status or consume another evaluation step.
                output_ << "const auto pl_cleanup_status = " << release.value.code << ";\n"
                        << "static_cast<void>(" << notification << ");\n"
                        << "return {true, pl_cleanup_status};\n";
            } else if (release.value.kind == ValueKind::Void) {
                output_ << release.value.code << ";\nreturn {false, 0};\n";
            } else {
                output_ << "return {true, " << release.value.code << "};\n";
            }
            output_ << "}";
            if (!createsChild(*acquire.import))
                output_ << ", " << resourceKey;
            if (numeric) {
                output_ << ", " << localName(statement.initialization.front().name);
                if (!pairedOperation() || acquire.import != entryLease_)
                    output_ << ", true";
            }
            output_ << ");\n";
            if (!acquire.enumeratedSource.empty() && acquire.import == entryLease_)
                output_ << lease->code << "->rememberSource(pl_enumerated_source);\n";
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
        if (lease && acquire.import == entryLease_)
            output_ << lease->code << "->publish();\n";
        output_ << "}\n";
    }

    // Bind only in the success branch. The guard runs before any outer owner
    // goes out of scope, including on return or execution-budget exhaustion.
    void emitHandleScope(const Statement& statement,
        Locals locals,
        const ForeignCall& acquire,
        const Statement& cleanup)
    {
        const auto& declaration = statement.initialization.front();
        if (declaration.kind != "local" ||
            declaration.type != acquire.value.type)
            refuse(declaration.offset, "opaque acquisition requires a scoped local of the exact pointer type");
        const bool records = layout(declaration.type.arguments.front()) != nullptr;
        if (records && statement.kind == "native_lease")
            refuse(declaration.offset, "returned record arrays require lexical ownership");
        if (!acquire.storage.empty() && !records)
            refuse(declaration.offset, "opaque acquisition cannot retain mutable storage");
        for (const auto& path : acquire.storage) {
            const auto found = locals.find(path);
            if (found == locals.end() || found->second.kind != ValueKind::Scalar)
                refuse(declaration.offset, "record acquisition accepts only scalar output locals");
        }

        const auto name = localName(declaration.name);
        bind(locals, declaration.name,
            Value{declaration.type, name, ValueKind::Handle, declaration.name}, declaration.offset);
        const auto release = foreignCall(cleanup.expression, locals, CallUse::Release);
        if (release.import->declaration.name != acquire.import->release ||
            release.owners.size() != 1 || release.owners.front() != declaration.name)
            refuse(cleanup.offset, "finally must release the returned opaque handle");

        if (statement.kind != "native_lease" && entryLease_ && acquire.import->release == entryLease_->release)
            refuse(statement.offset, "a lease entry cannot acquire its leased resource lexically");
        if (statement.kind == "native_lease" && parentOwnedIdentifier()) {
            // The outer acquisition is only a rollback guard. Publication is
            // armed exclusively by fallthrough of its one matching child.
            const auto context = locals.find(statement.name);
            if (context == locals.end() || context->second.kind != ValueKind::LeaseStart ||
                !acquisitions_.empty() || leaseSite_ || pairedSite_ || declaration.type != leaseOwnerType(*entryLease_) ||
                cleanup.kind != "expression" || release.import->declaration.parameters.size() != 1 ||
                release.import->declaration.result != cInt ||
                imports_.at(entryLease_->release)->declaration.result != cInt)
                refuse(statement.offset, "paired lease requires one owned parent and two cint releases");
            pairedSite_ = true;
            pairedParent_ = declaration.name;
            output_ << "if (!" << context->second.code << "->canAcquire()) throw pl_invalid_access{};\n"
                    << "if (auto* const " << name << " = " << acquire.value.code << ") {\n";
            emitAcquiredBody(statement, locals, acquire, cleanup, release, &context->second, declaration.name, "{}");
            pairedParent_.clear();
            if (!leaseSite_)
                refuse(statement.offset, "paired lease requires a matching child acquisition");
            return;
        }
        const auto* lease = beginLease(statement, locals, acquire, cleanup);
        output_ << "if (auto* const " << name << " = " << acquire.value.code << ") {\n";
        if (records)
            storage_.push_back(declaration.name);
        emitAcquiredBody(statement, locals, acquire, cleanup, release, lease, declaration.name, "{}");
        if (records)
            storage_.pop_back();
    }

    // Numeric identifiers are resources, not copyable scalar locals. Teardown
    // must target the same parent handles, in order, and the newly acquired ID.
    void emitUnsignedHandleScope(const Statement& statement, Locals locals,
        const ForeignCall& acquire, const Statement& cleanup)
    {
        const auto& declaration = statement.initialization.front();
        const bool leased = statement.kind == "native_lease";
        if (declaration.kind != "local" || declaration.type != acquire.value.type)
            refuse(declaration.offset, "unsigned handle requires a lexical local of its exact type");
        for (const auto& storage : acquire.storage) {
            const auto found = locals.find(storage);
            const bool characterBuffer = localCharacterBuffers_.contains(localName(storage)) &&
                found != locals.end() && found->second.kind == ValueKind::Buffer;
            if (found == locals.end() || found->second.code != localName(storage) ||
                (!characterBuffer && (!localRecords_.contains(localName(storage)) || found->second.kind != ValueKind::Storage)))
                refuse(declaration.offset, leased ? "numeric lease requires local construction records" :
                    "unsigned handle requires local construction records");
        }

        const auto name = localName(declaration.name);
        bind(locals, declaration.name,
            Value{declaration.type, name, ValueKind::Handle, declaration.name}, declaration.offset);
        const auto release = foreignCall(cleanup.expression, locals, CallUse::Release);
        if (leased) {
            std::string owner;
            std::vector<std::string> expected;
            if (!independentIdentifier(*acquire.import)) {
                if (declaration.expression->children.size() < 2)
                    refuse(cleanup.offset, "numeric lease requires a parent");
                const auto& parent = declaration.expression->children[1];
                const bool validParent = pairedOperation() ? !pairedParent_.empty() && parent->text == pairedParent_ :
                    entryOwners_.contains(parent->text);
                if (parent->kind != "name" || !validParent)
                    refuse(cleanup.offset, "numeric lease requires the original entry owner and returned identifier");
                owner = parent->text;
                expected.push_back(owner);
            } else if (!acquire.owners.empty() || !acquisitions_.empty()) {
                refuse(cleanup.offset, "independent identifier cannot retain a parent");
            }
            expected.push_back(declaration.name);
            if (release.import->declaration.name != acquire.import->release || release.owners != expected)
                refuse(cleanup.offset, "numeric lease requires the original entry owner and returned identifier");
            const auto* lease = beginLease(statement, locals, acquire, cleanup);
            emitNumericHandleCondition(name, acquire);
            emitAcquiredBody(statement, locals, acquire, cleanup, release, lease, owner, "{}");
            return;
        }
        if (release.import->declaration.name != acquire.import->release || release.owners.empty() ||
            release.owners.back() != declaration.name)
            refuse(cleanup.offset, "release must match the parent owners and acquired unsigned handle");
        const std::vector<std::string> parents(release.owners.begin(), release.owners.end() - 1);
        if (acquire.owners.size() < parents.size() ||
            !std::equal(parents.begin(), parents.end(), acquire.owners.begin()))
            refuse(cleanup.offset, "release must match the parent owners and acquired unsigned handle");
        // Additional construction inputs may be live lexical identifiers. They
        // remain owned by their outer guards and must share these exact parents.
        // Opaque parents and leased identifiers cannot disappear from cleanup.
        for (std::size_t index = parents.size(); index < acquire.owners.size(); ++index) {
            const auto temporary = lexicalIdentifierOwners_.find(acquire.owners[index]);
            if (temporary == lexicalIdentifierOwners_.end() || temporary->second != parents)
                refuse(cleanup.offset, "release must match the parent owners and acquired unsigned handle");
        }

        emitNumericHandleCondition(name, acquire);
        lexicalIdentifierOwners_.emplace(declaration.name, parents);
        emitAcquiredBody(statement, locals, acquire, cleanup, release, nullptr, "", "{}");
        lexicalIdentifierOwners_.erase(declaration.name);
    }

    void emitNumericHandleCondition(const std::string& name, const ForeignCall& acquire)
    {
        output_ << "if (const auto " << name << " = " << acquire.value.code;
        if (signedHandle(*acquire.import))
            output_ << "; " << name << " != " << scalarValue(acquire.import->successValue, {}).code;
        output_ << ") {\n";
    }

    void emitUnconditionalScope(const Statement& statement, const Locals& locals,
        const ForeignCall& acquire, const Statement& cleanup)
    {
        if (statement.kind != "native_using" || statement.initialization.front().kind != "expression" ||
            cleanup.kind != "expression")
            refuse(statement.offset, "unconditional acquisition requires lexical calls without assignment");
        const auto release = foreignCall(cleanup.expression, locals, CallUse::Release);
        if (release.import->declaration.name != acquire.import->release)
            refuse(cleanup.offset, "unconditional acquisition requires its declared release");
        if (std::ranges::any_of(acquisitions_, [&](const ForeignCall& active) {
                return active.import->release == acquire.import->release;
            }))
            refuse(statement.offset, "the same native resource is already acquired");

        output_ << "{\n" << acquire.value.code << ";\n";
        emitAcquiredBody(statement, locals, acquire, cleanup, release, nullptr, "", "{}");
    }

    void emitHandleOutputScope(const Statement& statement, Locals locals, const ForeignCall& acquire,
        const Statement& cleanup)
    {
        const auto& acquisition = statement.initialization.front();
        if (acquisition.kind != "assign" || acquisition.target->kind != "name")
            refuse(statement.offset, "owned handle requires a status assignment");
        const bool parent = statement.kind == "native_lease" && entryLease_ &&
            createsChild(*entryLease_) && acquire.import != entryLease_;
        const Value* lease = nullptr;
        if (parent) {
            if (!dependentView_.empty())
                refuse(statement.offset, "a dependent lease cannot acquire a second parent");
            const auto context = locals.find(statement.name);
            if (context == locals.end() || context->second.kind != ValueKind::LeaseStart ||
                !acquisitions_.empty() || pairedSite_ || leaseSite_ || createsChild(*acquire.import) ||
                !consumesCreationInputs(*acquire.import) || cleanup.kind != "expression" ||
                leaseOwnerType(*acquire.import) != leaseOwnerType(*entryLease_))
                refuse(statement.offset, "paired output lease requires one matching owned parent");
            lease = &context->second;
            pairedSite_ = true;
            pairedParent_ = acquire.ownedOutput;
            output_ << "if (!" << lease->code << "->canAcquire()) throw pl_invalid_access{};\n";
        } else {
            lease = beginLease(statement, locals, acquire, cleanup);
        }

        auto& slot = locals.at(acquire.ownedOutput);
        const auto handleType = slot.type.arguments.front();
        slot.type = handleType;
        slot.kind = ValueKind::Handle;
        const auto release = foreignCall(cleanup.expression, locals, CallUse::Release);
        auto expectedOwners = acquire.owners;
        expectedOwners.push_back(acquire.ownedOutput);
        if (release.import->declaration.name != acquire.import->release || release.owners != expectedOwners)
            refuse(cleanup.offset, "finally must release the acquired handle");

        // Failed status leaves the output indeterminate for some providers.
        // Read the handle and install its release guard only on success.
        output_ << "{\n" << slot.code << " = nullptr;\n";
        if (!acquire.enumeratedSource.empty())
            output_ << "auto* const pl_enumerated_source = " << acquire.enumeratedSource << ";\n";
        assign(acquisition, locals, acquire.value);
        const auto status = scalarValue(acquisition.target, locals);
        const auto success = scalarValue(acquire.import->successValue, {});
        output_ << "if (" << status.code << " == " << success.code << ") {\n"
                << "if (!" << slot.code << ") throw pl_invalid_access{};\n";
        if (lease) {
            emitAcquiredBody(statement, locals, acquire, cleanup, release, lease, acquire.ownedOutput, "{}");
            if (parent) {
                pairedParent_.clear();
                if (!leaseSite_)
                    refuse(statement.offset, "paired output lease requires a matching child acquisition");
            }
            output_ << "}\n";
            return;
        }
        output_ << "const pl_cleanup pl_release_guard{[&]() noexcept {\n";
        emitLexicalRelease(cleanup, locals, release);
        output_ << slot.code << " = nullptr;\n}};\n";
        const auto previous = storage_.size();
        storage_.insert(storage_.end(), acquire.storage.begin(), acquire.storage.end());
        acquisitions_.push_back(acquire);
        emitBlock(statement.body, locals);
        acquisitions_.pop_back();
        storage_.resize(previous);
        output_ << "}\n}\n";
    }

    void emitOwnedOutputScope(const Statement& statement, Locals locals, const ForeignCall& acquire,
        const Statement& cleanup)
    {
        const auto& acquisition = statement.initialization.front();
        if (statement.kind != "native_using" || acquisition.kind != "assign" || acquisition.target->kind != "name")
            refuse(statement.offset, "owned output requires a lexical status assignment");
        const auto& call = cleanup.expression;
        if (call->kind != "call" || call->children.size() != 2 || call->children.front()->kind != "name" ||
            call->children.front()->text != acquire.import->release || call->children.back()->kind != "name" ||
            call->children.back()->text != acquire.ownedOutput)
            refuse(cleanup.offset, "finally must release exactly the acquired output slot");
        if (std::ranges::find(acquire.storage, acquisition.target->text) != acquire.storage.end())
            refuse(statement.offset, "acquisition status must have separate storage");

        auto& slot = locals.at(acquire.ownedOutput);
        const auto& release = *imports_.at(acquire.import->release);
        Value result{release.declaration.result, functionName(release.declaration.name) + "(" + slot.code + ")"};
        if (is(result.type, "void"))
            result.kind = ValueKind::Void;
        const ForeignCall freeOutput{&release, result, {}, {}};
        output_ << "{\n";
        assign(acquisition, locals, acquire.value);
        // Even on a failed status the API may have populated its output.
        output_ << "const pl_cleanup pl_release_guard{[&]() noexcept {\n"
                << "if (" << slot.code << " != nullptr) {\n";
        emitLexicalRelease(cleanup, locals, freeOutput);
        output_ << slot.code << " = nullptr;\n}\n}};\n";
        const auto status = scalarValue(acquisition.target, locals);
        const auto success = scalarValue(acquire.import->successValue, {});
        output_ << "if (" << status.code << ' ' << acquire.import->successOperator << ' ' << success.code << ") {\n";
        const auto element = slot.type.arguments.back();
        slot.kind = ValueKind::Pointer;
        slot.type = Type{"Ptr", {element}};
        const auto previous = storage_.size();
        storage_.insert(storage_.end(), acquire.storage.begin(), acquire.storage.end());
        acquisitions_.push_back(acquire);
        emitBlock(statement.body, locals);
        acquisitions_.pop_back();
        storage_.resize(previous);
        output_ << "}\n}\n";
    }

    void emitUsing(const Statement& statement, const Locals& locals)
    {
        const auto& acquisition = statement.initialization.front();
        const auto acquire = foreignCall(acquisition.expression, locals, CallUse::Acquire);
        const bool notifyOwner = statement.cleanup.size() == 2 && statement.kind == "native_lease" &&
            acquisition.kind == "assign" && acquire.value.type == cInt && acquire.owners.size() == 1 &&
            acquire.storage.empty() && acquire.ownedOutput.empty() && !createsHandle(*acquire.import) &&
            !numericHandle(*acquire.import) && !createsChild(*acquire.import);
        if (statement.cleanup.size() == 2 && !notifyOwner) {
            emitRetainedHandleScope(statement, locals, acquire);
            return;
        }
        if (statement.cleanup.size() != 1 && !notifyOwner)
            refuse(statement.offset, "finally must contain exactly one C release call");
        const auto& cleanup = statement.cleanup.front();
        if ((cleanup.kind != "assign" && cleanup.kind != "expression") || !cleanup.expression)
            refuse(cleanup.offset, "finally must call the matching C release");
        if (createsHandle(*acquire.import)) {
            emitHandleOutputScope(statement, locals, acquire, cleanup);
            return;
        }
        if (!acquire.ownedOutput.empty()) {
            emitOwnedOutputScope(statement, locals, acquire, cleanup);
            return;
        }
        if (numericHandle(*acquire.import)) {
            emitUnsignedHandleScope(statement, locals, acquire, cleanup);
            return;
        }
        if (wraps(acquire.value.type, "Ptr")) {
            emitHandleScope(statement, locals, acquire, cleanup);
            return;
        }
        if (acquire.value.kind == ValueKind::Void) {
            emitUnconditionalScope(statement, locals, acquire, cleanup);
            return;
        }
        if (acquisition.kind != "assign" || acquisition.target->kind != "name")
            refuse(acquisition.offset, "using acquisition must assign a local status");
        const auto release = foreignCall(cleanup.expression, locals, CallUse::Release);
        if (release.import->declaration.name != acquire.import->release ||
            (acquire.owners.empty() && acquire.storage.empty() && !keyedReference(*acquire.import)) ||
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

        const auto* lease = beginLease(statement, locals, acquire, cleanup);

        std::string notification;
        if (notifyOwner) {
            const auto& followup = statement.cleanup.back();
            if (release.value.type != cInt || followup.kind != "expression" || !followup.expression)
                refuse(followup.offset, "lease notification requires a status release and a standalone call");
            const auto call = foreignCall(followup.expression, locals, CallUse::Ordinary);
            if (call.import->declaration.parameters.size() != 1 || call.owners != acquire.owners ||
                (call.value.type != cInt && call.value.kind != ValueKind::Void))
                refuse(followup.offset, "lease notification must take only the same owner and return void or cint");
            notification = call.value.code;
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
                const auto address = keyedReference(*acquire.import) ? "nullptr" :
                    expression(cleanup.expression->children[1], locals).code;
                output_ << "if (" << leaseContext_ << "->conflicts(" << address << ", " << resourceKey
                        << ")) throw pl_invalid_access{};\n";
            }
        }
        assign(acquisition, locals, acquire.value);
        const auto status = scalarValue(acquisition.target, locals);
        const auto success = scalarValue(acquire.import->successValue, {});
        output_ << "if (" << status.code << ' ' << acquire.import->successOperator << ' ' << success.code << ") {\n";
        emitAcquiredBody(statement, locals, acquire, cleanup, release, lease,
            lease && !acquire.owners.empty() ? acquire.owners.front() : "", resourceKey, notification);
    }

    void emitRetainedHandleScope(const Statement& statement, Locals locals, const ForeignCall& acquire)
    {
        const auto& declaration = statement.initialization.front();
        if (statement.kind != "native_lease" || !signedHandle(*acquire.import) ||
            !independentIdentifier(*acquire.import) || declaration.kind != "local" ||
            declaration.type != cInt || acquire.storage.size() != 1)
            refuse(statement.offset, "composite cleanup requires a signed lease and one local character buffer");
        const auto buffer = locals.find(acquire.storage.front());
        if (buffer == locals.end() || buffer->second.kind != ValueKind::Buffer ||
            !localCharacterBuffers_.contains(buffer->second.code))
            refuse(statement.offset, "composite cleanup requires a signed lease and one local character buffer");
        const auto& first = statement.cleanup.front();
        const auto& second = statement.cleanup.back();
        if (first.kind != "expression" || second.kind != "expression")
            refuse(statement.offset, "composite cleanup requires two ordered release calls");
        const auto identifier = localName(declaration.name);
        bind(locals, declaration.name, Value{cInt, identifier, ValueKind::Handle, declaration.name}, declaration.offset);
        const auto release = foreignCall(first.expression, locals, CallUse::Release);
        const auto remove = foreignCall(second.expression, locals, CallUse::RetainedRelease);
        if (release.import->declaration.name != acquire.import->release ||
            release.owners != std::vector<std::string>{declaration.name} || release.value.type != cInt ||
            remove.value.type != cInt || remove.import->declaration.parameters.size() != 1 ||
            !is(remove.import->declaration.parameters.front().type, "CString"))
            refuse(statement.offset, "composite cleanup requires the acquired handle then its character buffer");
        const auto& argument = second.expression;
        if (argument->kind != "call" || argument->children.size() != 2 ||
            argument->children[1]->kind != "call" || argument->children[1]->children.size() != 2 ||
            argument->children[1]->children.front()->kind != "name" ||
            argument->children[1]->children.front()->text != "asCString" ||
            argument->children[1]->children[1]->kind != "name" ||
            argument->children[1]->children[1]->text != acquire.storage.front())
            refuse(second.offset, "composite cleanup must release the same local character buffer");
        const auto* lease = beginLease(statement, locals, acquire, first);
        const auto suffix = std::to_string(retainedScopeCount_++);
        const auto type = "pl_retained_" + suffix;
        const auto guard = "pl_retained_guard_" + suffix;
        const auto extent = std::to_string(*buffer->second.type.fixedExtent);
        const auto name = buffer->second.code;
        output_ << "{\nstruct " << type << " { char bytes[" << extent << "]; };\n"
                << "auto " << guard << " = std::make_unique<" << type << ">();\n"
                << "std::memcpy(" << guard << "->bytes, " << name << ", " << extent << ");\n"
                << "auto& " << name << " = " << guard << "->bytes;\n";
        emitNumericHandleCondition(identifier, acquire);
        output_ << lease->code << "->armRetainedPhased(" << guard << ".release(), +[](void* pl_storage, std::uint64_t pl_identifier, "
                << "pipelang::native::lease_detail::ReleasePhase pl_phase) noexcept"
                << " -> pipelang::native::lease_detail::ReleaseStatus {\n"
                << "auto* const pl_owned = static_cast<" << type << "*>(pl_storage);\n"
                << "const int " << identifier << " = static_cast<int>(pl_identifier);\n"
                << "auto& " << name << " = pl_owned->bytes;\n"
                << "if (pl_phase == pipelang::native::lease_detail::ReleasePhase::Destroy) {\n"
                << "delete pl_owned;\nreturn {false, 0};\n}\n"
                << "if (pl_phase == pipelang::native::lease_detail::ReleasePhase::Handle) return {true, " << release.value.code << "};\n"
                << "if (!std::memchr(" << name << ", 0, " << extent << ")) return {true, -2};\n"
                << "return {true, " << remove.value.code << "};\n}, {}, " << identifier << ", " << name << ", " << extent << ");\n";
        const auto previous = storage_.size();
        storage_.insert(storage_.end(), acquire.storage.begin(), acquire.storage.end());
        acquisitions_.push_back(acquire);
        emitBlock(statement.body, locals);
        acquisitions_.pop_back();
        storage_.resize(previous);
        output_ << lease->code << "->publish();\n}\n}\n";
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

    bool leadingTag(const Type& type, const std::string& name) const
    {
        const auto* record = layout(type);
        return record && std::ranges::any_of(record->fields, [&](const auto& field) {
            return field.declaration.name == name && field.declaration.type == cInt &&
                field.byteOffset == 0 && !field.arrayLength;
        });
    }

    void emitTagGuard(const Statement& statement, const Value& pointer)
    {
        const auto& condition = statement.target;
        if (condition->kind != "binary" || condition->text != "==" ||
            condition->children[0]->kind != "name" || !wraps(pointer.type, "Ptr"))
            refuse(statement.offset, "tagged borrow requires a field == constant guard");
        const auto& tag = condition->children[0]->text;
        if (!leadingTag(pointer.type.arguments.front(), tag) || !leadingTag(statement.type, tag))
            refuse(statement.offset, "tagged borrow requires matching leading cint fields");

        const auto& expected = condition->children[1];
        const auto found = constants_.find(expected->text);
        if (expected->kind != "name" || found == constants_.end() || found->second.type != cInt)
            refuse(statement.offset, "tagged borrow requires a declared cint constant");
        output_ << "if (pl_record_tag(" << pointer.code << ") == " << found->second.code << ") ";
    }

    void emitBorrow(const Statement& statement, Locals locals)
    {
        const auto pointer = expression(statement.expression, locals);
        const bool records = pointer.kind == ValueKind::Handle && wraps(pointer.type, "Ptr") &&
            layout(pointer.type.arguments.front());
        if ((!records && pointer.kind != ValueKind::Pointer) || !borrowedFromAcquisition(pointer.path))
            refuse(statement.offset, "borrow must come from a live acquired record");
        const auto& pointee = pointer.type.arguments.front();
        const auto name = localName(statement.name);
        const bool tagged = statement.target && !wraps(statement.type, "View");
        if (tagged)
            emitTagGuard(statement, pointer);
        output_ << "{\n";
        if (wraps(statement.type, "View")) {
            const auto count = scalarValue(statement.target, locals);
            const auto& element = statement.type.arguments.front();
            const bool recordElement = layout(element) ||
                (wraps(element, "Ptr") && layout(element.arguments.front()));
            if (count.type != cInt || !wraps(pointer.type, "Ptr") || element != pointee ||
                (!scalar(element) && !recordElement) || !statement.type.fixedExtent)
                refuse(statement.offset, "view requires the declared scalar pointer type and a bounded cint length");
            bind(locals, statement.name, Value{statement.type, name, ValueKind::View, pointer.path}, statement.offset);
            const bool bytes = std::ranges::any_of(acquisitions_, [&](const ForeignCall& active) {
                return !active.ownedOutput.empty() && active.ownedOutput == pointer.path;
            });
            output_ << "const auto " << name << " = ";
            if (bytes)
                output_ << "pl_output_view<" << cppType(element, statement.offset) << ">";
            else
                output_ << "pl_make_view";
            output_ << "(" << pointer.code << ", " << count.code << ", " << *statement.type.fixedExtent << ");\n";
        } else {
            if (!layout(statement.type) || (!tagged && pointee != statement.type))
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
    std::set<std::string> enums_;
    std::set<std::string> names_;
    std::map<std::string, const CInteropLayout*> layouts_;
    std::map<std::string, Value> constants_;
    std::map<std::string, const CInteropImport*> imports_;
    std::map<std::string, std::string> retainedSlotOwners_;
    std::set<std::string> linkedSlotViews_;
    std::map<std::string, std::pair<std::string, std::string>> retainedSlotCounts_;
    std::vector<std::string> storage_;
    std::vector<ForeignCall> acquisitions_;
    const CInteropImport* entryLease_ = nullptr;
    std::string leaseContext_;
    std::set<std::string> entryOwners_;
    std::set<std::string> localRecords_;
    std::set<std::string> localCharacterBuffers_;
    std::map<std::string, std::vector<std::string>> lexicalIdentifierOwners_;
    std::size_t outputBytes_ = 0;
    std::size_t outputWords_ = 0;
    std::size_t localArrayBytes_ = 0;
    unsigned borrowDepth_ = 0;
    bool writesPacket_ = false;
    bool usesMappedBytes_ = false;
    bool usesRetainedSlots_ = false;
    bool usesHandleReference_ = false;
    bool operation_ = false;
    bool dynamic_ = false;
    bool leaseSite_ = false;
    bool byteStart_ = false;
    bool usesWordInput_ = false;
    bool retainsInputString_ = false;
    bool endsLease_ = false;
    bool readsFrameResource_ = false;
    bool reportsChildLoss_ = false;
    bool reportsRetainedCleanup_ = false;
    unsigned retainedScopeCount_ = 0;
    bool pairedSite_ = false;
    std::string pairedParent_;
    std::string dependentView_;
    std::vector<std::string> linkedViews_;
    std::size_t callViewCount_ = 0;
    std::set<std::string> frameViewNames_;
    bool joinedFrame_ = false;
    std::vector<const CInteropImport*> frameViews_;
};

}

std::string generateCInterop(const CInteropSource& source,
    std::string_view entry,
    std::string_view symbol,
    std::string_view operation,
    std::string_view module,
    const std::set<std::string>& requiredSymbols,
    bool hostedOwner,
    BorrowedIdentifierAbi borrowed)
{
    return Compiler(source).generate(entry, symbol, operation, module, requiredSymbols, hostedOwner, borrowed);
}

}
