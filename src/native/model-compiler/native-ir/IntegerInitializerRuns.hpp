// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScalarFunction.hpp"

#include <ostream>
#include <span>
#include <string>

namespace pipelang::models::native_ir {

native_app_v19::IntegerOperation nativeIntegerOperation(IntegerOperation operation);

struct IntegerInitializer {
    std::int64_t right;
    std::size_t inputSlot;
    std::size_t outputSlot;
    native_app_v19::IntegerOperation operation;
};

inline constexpr std::size_t integerInitializerSize = 7;
std::optional<IntegerInitializer> integerInitializer(std::span<const Instruction> instructions);

class IntegerInitializerRuns final {
public:
    static void emitTableType(std::ostream& output);
    std::string emitTable(std::ostream& output, std::span<const IntegerInitializer> initializers,
                          std::span<const std::size_t> slotWords);
    void emitLoop(std::ostream& output) const;

private:
    std::size_t tables_ = 0;
};

}
