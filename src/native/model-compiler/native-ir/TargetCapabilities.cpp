// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TargetCapabilities.hpp"
#include "NativeDependencySet.hpp"
#include "PackageEffects.hpp"

namespace pipelang::models::native_ir {

// Profiles built without the corresponding service instructions still
// share the same classification. These declarations add no IR alternatives.
struct FileReadCall;
struct FileWriteCall;
struct WorkspaceCall;
struct ProcessCall;
struct TcpCall;
struct NativeDependencyCall;
struct CallbackCall;
struct JsonServiceCall;
struct ArrayLiteral;
struct CaptureException;
struct CapturedExceptionMessage;

namespace {

template<class Operation, class... Choices>
constexpr bool oneOf = (std::is_same_v<Operation, Choices> || ...);

// New IR must be reviewed for both service requirements and call edges.
// An empty requirement means no additional target service. In particular,
// a direct or awaited call inherits its callee's services through follow().
template<class Operation>
std::string_view requirement(const Operation&)
{
    if constexpr (oneOf<Operation, FileReadCall, FileWriteCall, WorkspaceCall>) {
        return "filesystem";
    } else if constexpr (oneOf<Operation, ProcessCall>) {
        return "process";
    } else if constexpr (oneOf<Operation, TcpCall>) {
        return "network";
    } else if constexpr (oneOf<Operation, HostCall, CallbackCall>) {
        return "host";
    } else if constexpr (oneOf<Operation, NativeDependencyCall>) {
        return "native";
    } else if constexpr (oneOf<Operation, SynchronizationOperation, Suspend>) {
        return "synchronization";
    } else {
        static_assert(oneOf<Operation,
            Load, Store, Compare, DirectCall, AllocateObject, ReadField, WriteField,
            TextLiteral, TextCall, ConstructResult, ReadResult, EraseResult, ValidateConstructedValue,
            CollectionCall, ArrayCall, ArrayLiteral, CheckedInteger, UInt32Compute,
            FloatingCompute, FloatingCall, ByteLength, ByteCall, JsonServiceCall, BudgetStep,
            // The preceding host, native dependency or TCP call owns the service
            // requirement. Its shared continuation adds no further capability.
            AwaitHost,
            ResumedWait, ResumedCall, BeginCleanup, EndCleanup, CaptureError, CaptureException,
            CapturedExceptionMessage, RaiseError, CancellationRequested, ConstructRecord,
            ReadRecordField, UpdateRecordField, ListAppend, SetCall, SequenceCall, ConstructOptional,
            ReadOptional, CompareOwned, DictionaryCall, ReadReceiverTag, RequireReceiver,
            FillFixedArray, FixedArrayIndex, Jump, Branch, Return, Unreachable, AwaitCall,
            DispatchTransfer, DispatchReceiver, InvalidDispatch>,
            "Classify the new IR operation and review its package call edges");
        return {};
    }
}

template<class Operation, class Follow>
void checkSynchronizationEdge(const Operation& operation, const Follow& follow)
{
    if constexpr (std::is_same_v<Operation, ParallelInvocation>) {
        follow(operation.worker);
    } else {
        static_assert(oneOf<Operation,
            CreateContextOwner, ContextOwnerCall, CreateSemaphore, CreateSharedSemaphore, ShareSemaphore,
            ReadSemaphoreCount, ReleaseSemaphore, CreateConcurrentSequence, ConcurrentSequenceCall,
            CreateConcurrentDictionary, ConcurrentDictionaryCall, WaitSemaphore, CreateLock, AcquireLock,
            ReleaseLock, CreateAtomic, AtomicCall>,
            "Review the new synchronization operation for package call edges");
    }
}

}

void TargetCapabilities::check(const ScalarProgram& program, PackageEffects& effects,
                               const NativeDependencySet* dependencies) const
{
    // Preserve the old desktop default only for callers without an effects
    // contract. Publisher requirements and effect discovery describe what
    // the package uses. Neither grants the application access to a service.
    if (unrestricted_ && !effects.active())
        return;

    // Lowering has already specialized generic methods. Traverse exported
    // roots first for a shortest witness, then check any extra emitted body.
    std::map<std::string_view, const ScalarFunction*> symbols;
    std::map<const ScalarFunction*, const ScalarFunction*> parents;
    std::vector<const ScalarFunction*> queue;
    const auto addEntry = [&](const ScalarFunction& function) {
        if (!parents.emplace(&function, nullptr).second)
            return;
        queue.push_back(&function);
        if (effects.active())
            effects.entry(function);
    };
    for (const auto& function : program.functions) {
        symbols.emplace(function.symbol, &function);
        if (function.exported)
            addEntry(function);
    }
    if (program.numericExport)
        addEntry(program.functions.back());

    // Hosted bindings expose methods through tables instead of exported
    // function symbols. A single primary method has no table.
    if (program.hosted) {
        const auto& host = *program.hosted;
        const auto addMethods = [&](const std::vector<HostedMethodEntry>& methods) {
            for (const auto& method : methods)
                addEntry(program.functions.at(method.function));
        };
        const auto addCleanup = [&](const std::string& symbol) {
            if (!symbol.empty())
                addEntry(*symbols.at(symbol));
        };
        addEntry(*symbols.at(host.constructor));
        if (host.methods.empty())
            addEntry(program.functions.back());
        else
            addMethods(host.methods);
        for (const auto& recipe : host.recipes) {
            addEntry(*symbols.at(recipe.callable));
            addCleanup(recipe.cleanup);
        }
        for (const auto& service : host.composition) {
            addMethods(service.methods);
            for (const auto& variant : service.variants) {
                addMethods(variant.methods);
                addCleanup(variant.cleanup);
            }
        }
    }
    const auto inspect = [&](const ScalarFunction& function, bool recordEffects) {
        const auto follow = [&](std::string_view symbol) {
            const auto* callee = symbols.at(symbol);
            if (recordEffects)
                effects.call(function, *callee);
            if (parents.emplace(callee, &function).second)
                queue.push_back(callee);
        };
        const auto reject = [&](std::string reason, std::size_t offset, std::string_view operation) {
            std::vector<const ScalarFunction*> path;
            for (auto* current = &function; current; current = parents.at(current))
                path.push_back(current);
            std::string message = "target " + targetName_ + " " + reason + " required by ";
            for (auto step = path.rbegin(); step != path.rend(); ++step) {
                if (step != path.rbegin())
                    message += " -> ";
                message += (*step)->name;
            }
            if (!operation.empty())
                message += " -> native operation " + std::string(operation);
            Diagnostic error(message, offset);
            error.path = function.sourceFile;
            throw error;
        };
        const auto demand = [&](std::string_view capability, std::size_t offset, std::string_view operation = {}) {
            if (capability.empty())
                return;
            if (recordEffects)
                effects.demand(function, capability, offset, operation);
            if (!allowed_.contains(capability))
                reject("lacks capability " + std::string(capability), offset, operation);
        };
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (const auto* call = std::get_if<DirectCall>(&instruction.operation))
                    follow(call->destination);
                if (const auto* sync = std::get_if<SynchronizationOperation>(&instruction.operation)) {
                    std::visit([&](const auto& operation) {
                        checkSynchronizationEdge(operation, follow);
                    }, *sync);
                }
                const auto* native = std::get_if<NativeDependencyCall>(&instruction.operation);
                demand(std::visit([](const auto& operation) {
                    return requirement(operation);
                }, instruction.operation), instruction.offset,
                    native ? std::string_view(native->operation) : std::string_view{});
                if (const auto* child = std::get_if<ProcessCall>(&instruction.operation)) {
                    for (std::size_t index = 0; index < serviceNames.size(); ++index) {
                        if (child->childCapabilities[index])
                            demand(serviceNames[index], instruction.offset);
                    }
                }
                if (native && dependencies) {
                    const auto* services = dependencies->servicesFor(native->operation);
                    if (!services) {
                        reject("lacks a native capability declaration", instruction.offset, native->operation);
                        continue;
                    }
                    for (const auto& service : *services)
                        demand(service, instruction.offset, native->operation);
                }
            }
            if (!block.exit)
                continue;
            if (const auto* call = std::get_if<AwaitCall>(&*block.exit))
                follow(call->destination);
            demand(std::visit([](const auto& operation) {
                return requirement(operation);
            }, *block.exit), block.exitOffset);
        }
    };
    std::size_t next = 0;
    const auto drain = [&](bool recordEffects) {
        while (next < queue.size())
            inspect(*queue[next++], recordEffects);
    };
    drain(effects.active());
    // Retained bodies must obey target policy, but disconnected calls
    // cannot witness the selected entry's package API coverage.
    for (const auto& function : program.functions) {
        if (parents.emplace(&function, nullptr).second) {
            queue.push_back(&function);
            drain(false);
        }
    }
    effects.finish(program, targetName_, parents);
}

}
