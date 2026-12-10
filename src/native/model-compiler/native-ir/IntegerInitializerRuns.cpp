// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "IntegerInitializerRuns.hpp"

namespace pipelang::models::native_ir {

native_app_v19::IntegerOperation nativeIntegerOperation(IntegerOperation operation)
{
    using Abi = native_app_v19::IntegerOperation;
    switch (operation) {
    case IntegerOperation::Add: return Abi::Add;
    case IntegerOperation::Subtract: return Abi::Subtract;
    case IntegerOperation::Multiply: return Abi::Multiply;
    case IntegerOperation::Divide: return Abi::Divide;
    case IntegerOperation::Remainder: return Abi::Remainder;
    }
    throw std::logic_error("unrecognized native integer operation");
}

std::optional<IntegerInitializer> integerInitializer(std::span<const Instruction> instructions)
{
    if (instructions.size() < integerInitializerSize)
        return {};

    const auto* store = std::get_if<Store>(&instructions[6].operation);
    if (!store || store->initializerInstructionCount != integerInitializerSize)
        return {};

    const auto* load = std::get_if<Load>(&instructions[3].operation);
    const auto* integer = std::get_if<CheckedInteger>(&instructions[5].operation);
    if (!load || !integer || integer->knownValue || integer->left.type != ScalarType::Integer ||
        integer->right.type != ScalarType::Integer || store->value.type != ScalarType::Integer)
        return {};

    const auto isStep = [&](std::size_t index, bool boundary) {
        const auto* step = std::get_if<BudgetStep>(&instructions[index].operation);
        return step && step->count == 1 && step->atStatementBoundary == boundary;
    };
    if (!isStep(0, true) || !isStep(1, false) || !isStep(2, false) || !isStep(4, false))
        return {};

    const auto* left = std::get_if<Register>(&integer->left.value);
    const auto* right = std::get_if<std::int64_t>(&integer->right.value);
    const auto* result = std::get_if<Register>(&store->value.value);
    if (!left || left->index != load->result.index || !right || !result || result->index != integer->result.index)
        return {};

    // Lowering marks a whole lexical initializer, so its expression temporaries
    // have no users after the final store. The slots remain visible to later code.
    return IntegerInitializer{*right, load->slot, store->slot, nativeIntegerOperation(integer->operation)};
}

void IntegerInitializerRuns::emitTableType(std::ostream& output)
{
    output << "%pipe.integer.initializer = type {i64, i32, i16, i16}\n";
}

std::string IntegerInitializerRuns::emitTable(std::ostream& output,
                                              std::span<const IntegerInitializer> initializers,
                                              std::span<const std::size_t> slotWords)
{
    const auto name = "@.pipe.integer.initializers." + std::to_string(tables_++);
    output << name << " = private unnamed_addr constant [" << initializers.size()
           << " x %pipe.integer.initializer] [\n";
    for (std::size_t index = 0; index < initializers.size(); ++index) {
        const auto& initializer = initializers[index];
        output << "  %pipe.integer.initializer {i64 " << initializer.right
               << ", i32 " << static_cast<int>(initializer.operation)
               << ", i16 " << slotWords[initializer.inputSlot]
               << ", i16 " << slotWords[initializer.outputSlot] << '}';
        output << (index + 1 == initializers.size() ? "\n" : ",\n");
    }
    output << "]\n";
    return name;
}

void IntegerInitializerRuns::emitLoop(std::ostream& output) const
{
    if (tables_ == 0)
        return;

    // Keep the original statement's byte-root collection, step checks, load,
    // checked arithmetic and successful store in their original order.
    output << R"ir(define internal i32 @.pipe.run.integer.initializers(ptr %runtime, ptr %storage, ptr %scratch,
                                             ptr %roots, i64 %root.words, ptr %table, i64 %length) noinline {
entry:
  br label %next
next:
  %index = phi i64 [0, %entry], [%following, %store]
  %boundary = call i32 @pipelang_native_v19_step_with_byte_roots(ptr %runtime, ptr %roots, i64 %root.words, i64 1)
  %boundary.ok = icmp eq i32 %boundary, 0
  br i1 %boundary.ok, label %expression, label %failure
expression:
  %expression.step = call i32 @pipelang_native_v19_step(ptr %runtime)
  %expression.ok = icmp eq i32 %expression.step, 0
  br i1 %expression.ok, label %left, label %failure
left:
  %left.step = call i32 @pipelang_native_v19_step(ptr %runtime)
  %left.ok = icmp eq i32 %left.step, 0
  br i1 %left.ok, label %load, label %failure
load:
  %row = getelementptr %pipe.integer.initializer, ptr %table, i64 %index
  %input.index.address = getelementptr %pipe.integer.initializer, ptr %row, i32 0, i32 2
  %input.index = load i16, ptr %input.index.address
  %input.word = zext i16 %input.index to i64
  %input.slot = getelementptr i64, ptr %storage, i64 %input.word
  %left.value = load i64, ptr %input.slot
  %right.step = call i32 @pipelang_native_v19_step(ptr %runtime)
  %right.ok = icmp eq i32 %right.step, 0
  br i1 %right.ok, label %arithmetic, label %failure
arithmetic:
  %right.value = load i64, ptr %row
  %operation.address = getelementptr %pipe.integer.initializer, ptr %row, i32 0, i32 1
  %operation = load i32, ptr %operation.address
  %checked = call i32 @pipelang_native_v19_integer(ptr %runtime, i32 %operation, i64 %left.value, i64 %right.value, ptr %scratch)
  %checked.ok = icmp eq i32 %checked, 0
  br i1 %checked.ok, label %store, label %failure
store:
  %value = load i64, ptr %scratch
  %output.index.address = getelementptr %pipe.integer.initializer, ptr %row, i32 0, i32 3
  %output.index = load i16, ptr %output.index.address
  %output.word = zext i16 %output.index to i64
  %output.slot = getelementptr i64, ptr %storage, i64 %output.word
  store i64 %value, ptr %output.slot
  %following = add i64 %index, 1
  %done = icmp eq i64 %following, %length
  br i1 %done, label %success, label %next
success:
  ret i32 0
failure:
  ret i32 1
}
)ir";
}

}
