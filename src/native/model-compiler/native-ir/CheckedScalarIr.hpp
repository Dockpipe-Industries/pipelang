// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScalarFunction.hpp"

#include <ostream>
#include <set>
#include <stdexcept>

namespace pipelang::models::native_ir {

inline const char* checkedHelper(IntegerOperation operation)
{
    switch (operation) {
    case IntegerOperation::Add: return "pipe.checked.add";
    case IntegerOperation::Subtract: return "pipe.checked.subtract";
    case IntegerOperation::Multiply: return "pipe.checked.multiply";
    case IntegerOperation::Divide: return "pipe.checked.divide";
    case IntegerOperation::Remainder: return "pipe.checked.remainder";
    }
    throw std::logic_error("unknown checked scalar operation");
}

// Work in unsigned magnitudes. Plain LLVM arithmetic wraps, including
// negation of MIN. No instruction needs a signed overflow assumption.
inline void emitCheckedBody(std::ostream& output, IntegerOperation operation)
{
    if (operation == IntegerOperation::Add || operation == IntegerOperation::Subtract) {
        const bool add = operation == IntegerOperation::Add;
        output << "  %value = " << (add ? "add" : "sub") << " i64 %left, %right\n"
               << "  %changed = xor i64 %left, %value\n"
               << "  %other = xor i64 %right, " << (add ? "%value" : "%left") << "\n"
               << "  %bits = and i64 %changed, %other\n"
               << "  %overflow = icmp slt i64 %bits, 0\n"
               << "  br i1 %overflow, label %failure, label %success\n"
               << "failure:\n  ret i8 " << (add ? 1 : 2) << "\n";
        return;
    }

    output << R"ir(  %leftNegative = icmp slt i64 %left, 0
  %rightNegative = icmp slt i64 %right, 0
  %negative = xor i1 %leftNegative, %rightNegative
  %leftNegated = sub i64 0, %left
  %rightNegated = sub i64 0, %right
  %a = select i1 %leftNegative, i64 %leftNegated, i64 %left
  %b = select i1 %rightNegative, i64 %rightNegated, i64 %right
)ir";
    if (operation == IntegerOperation::Multiply) {
        // Before doubling, the multiplicand must still fit the result
        // magnitude. Every remaining nonzero multiplier uses at least that much.
        // A high bit is legal only for the exact negative minimum.
        // Derive that test without a 64-bit literal pool on Xtensa.
        output << R"ir(  br label %loop
loop:
  %factor = phi i64 [ %a, %entry ], [ %double, %shift ]
  %bits = phi i64 [ %b, %entry ], [ %remaining, %shift ]
  %sum = phi i64 [ 0, %entry ], [ %next, %shift ]
  %low = trunc i64 %bits to i1
  %term = select i1 %low, i64 %factor, i64 0
  %next = add i64 %sum, %term
  %wrap = icmp ult i64 %next, %sum
  %wide = icmp slt i64 %next, 0
  %twice = shl i64 %next, 1
  %lowZero = icmp eq i64 %twice, 0
  %minimum = and i1 %negative, %lowZero
  %invalid = xor i1 %minimum, true
  %excess = and i1 %wide, %invalid
  %overflow = or i1 %wrap, %excess
  br i1 %overflow, label %failure, label %advance
advance:
  %remaining = lshr i64 %bits, 1
  %done = icmp eq i64 %remaining, 0
  br i1 %done, label %success, label %shift
shift:
  %double = shl i64 %factor, 1
  %tooLarge = icmp slt i64 %factor, 0
  br i1 %tooLarge, label %failure, label %loop
failure:
  ret i8 3
success:
  %negated = sub i64 0, %next
  %value = select i1 %negative, i64 %negated, i64 %next
)ir";
        return;
    }

    const bool divide = operation == IntegerOperation::Divide;
    output << "  %zero = icmp eq i64 %b, 0\n"
           << "  br i1 %zero, label %failure, label %start\n"
           << "failure:\n  ret i8 " << (divide ? 4 : 6) << "\nstart:\n";
    // The remainder is always below the divisor (at most 2^63).
    // Bringing down the next bit therefore never loses a high bit.
    output << R"ir(  br label %loop
loop:
  %count = phi i8 [ 64, %start ], [ %remaining, %loop ]
  %bits = phi i64 [ %a, %start ], [ %quotient, %loop ]
  %partial = phi i64 [ 0, %start ], [ %remainder, %loop ]
  %high = icmp slt i64 %bits, 0
  %digit = zext i1 %high to i64
  %shifted = shl i64 %partial, 1
  %candidate = or i64 %shifted, %digit
  %fits = icmp uge i64 %candidate, %b
  %difference = sub i64 %candidate, %b
  %remainder = select i1 %fits, i64 %difference, i64 %candidate
  %bit = zext i1 %fits to i64
  %next = shl i64 %bits, 1
  %quotient = or i64 %next, %bit
  %remaining = sub i8 %count, 1
  %done = icmp eq i8 %remaining, 0
  br i1 %done, label %finish, label %loop
finish:
)ir";
    if (divide) {
        output << R"ir(  %wide = icmp slt i64 %quotient, 0
  %positive = xor i1 %negative, true
  %overflow = and i1 %wide, %positive
  br i1 %overflow, label %unrepresentable, label %success
unrepresentable:
  ret i8 5
success:
  %negated = sub i64 0, %quotient
  %value = select i1 %negative, i64 %negated, i64 %quotient
)ir";
    } else {
        output << R"ir(  %negated = sub i64 0, %remainder
  %value = select i1 %leftNegative, i64 %negated, i64 %remainder
)ir";
    }
}

inline void emitCheckedHelpers(std::ostream& output, const std::vector<ScalarFunction>& functions)
{
    std::set<IntegerOperation> operations;
    for (const auto& function : functions) {
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                const auto* arithmetic = std::get_if<CheckedInteger>(&instruction.operation);
                if (arithmetic && !arithmetic->knownValue)
                    operations.insert(arithmetic->operation);
            }
        }
    }
    for (const auto operation : operations) {
        output << "define internal i8 @" << checkedHelper(operation)
               << "(i64 %left, i64 %right, ptr %out) nounwind {\nentry:\n";
        emitCheckedBody(output, operation);
        if (operation == IntegerOperation::Add || operation == IntegerOperation::Subtract)
            output << "success:\n";
        output << "  store i64 %value, ptr %out, align 1\n  ret i8 0\n}\n\n";
    }
}

}
