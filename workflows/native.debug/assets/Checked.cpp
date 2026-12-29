// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
using Integer = long long;
using Word = unsigned long long;
using Status = unsigned char;
using Function = Status (*)(Integer, Integer, Integer*);
constexpr Integer sentinel = static_cast<Integer>(0xa5a5a5a5a5a5a5a5ULL);

extern "C" Status Add(Integer, Integer, Integer*) asm("NativeProof.Checked.Math.Add.checked.v1");
extern "C" Status Subtract(Integer, Integer, Integer*) asm("NativeProof.Checked.Math.Subtract.checked.v1");
extern "C" Status Multiply(Integer, Integer, Integer*) asm("NativeProof.Checked.Math.Multiply.checked.v1");
extern "C" Status Divide(Integer, Integer, Integer*) asm("NativeProof.Checked.Math.Divide.checked.v1");
extern "C" Status Remainder(Integer, Integer, Integer*) asm("NativeProof.Checked.Math.Remainder.checked.v1");
extern "C" Status Negate(Integer, Integer, Integer*) asm("NativeProof.Checked.Math.Negate.checked.v1");
extern "C" Status Nested(Integer, Integer, Integer*) asm("NativeProof.Checked.Math.Nested.checked.v1");

extern "C" Status Unused(Integer, Integer, Integer*) asm("NativeProof.Unused.Probe.Run.checked.v1");

struct Outcome {
    Status status;
    Word result;
};

struct Vector {
    Word left;
    Word right;
    Outcome expected[7];
};

constexpr Vector cases[]{
#include "vectors.inc"
};
static_assert(sizeof(cases) / sizeof(Vector) == 48);
constexpr Function functions[]{Add, Subtract, Multiply, Divide, Remainder, Negate, Nested};

Outcome reference(int index, Integer left, Integer right) {
    constexpr Integer minimum = static_cast<Integer>(0x8000000000000000ULL);
    constexpr Word unchanged = static_cast<Word>(sentinel);
    Integer result = 0;
    switch (index) {
    case 0:
        if (__builtin_add_overflow(left, right, &result))
            return {1, unchanged};
        break;
    case 1:
        if (__builtin_sub_overflow(left, right, &result))
            return {2, unchanged};
        break;
    case 2:
        if (__builtin_mul_overflow(left, right, &result))
            return {3, unchanged};
        break;
    case 3:
    case 6:
        if (right == 0)
            return {4, unchanged};
        if (left == minimum && right == -1)
            return {5, unchanged};
        result = left / right;
        if (index == 6 && __builtin_add_overflow(result, 1, &result))
            return {1, unchanged};
        break;
    case 4:
        if (right == 0)
            return {6, unchanged};
        if (right != -1)
            result = left % right;
        break;
    case 5:
        if (__builtin_sub_overflow(0LL, left, &result))
            return {2, unchanged};
        break;
    }
    return {0, static_cast<Word>(result)};
}

int verify(Integer left, Integer right, const Outcome* frozen) {
    for (int index = 0; index < 7; ++index) {
        const auto expected = reference(index, left, right);
        if (frozen && (expected.status != frozen[index].status || expected.result != frozen[index].result))
            return 10 + index;

        Integer result = sentinel;
        const Status status = functions[index](left, right, &result);
        if (status != expected.status || static_cast<Word>(result) != expected.result)
            return 20 + index;
    }
    return 0;
}

int main() {
    Integer result = sentinel;
    if (Unused(9, 0, &result) != 4 || result != sentinel)
        return 31;
    if (Unused(9, 3, &result) != 0 || result != 42)
        return 32;
    for (const auto& input : cases) {
        const int status = verify(input.left, input.right, input.expected);
        if (status)
            return status;
    }
    for (Integer left = -128; left <= 127; ++left) {
        for (Integer right = -128; right <= 127; ++right) {
            const int status = verify(left, right, nullptr);
            if (status)
                return status;
        }
    }
    return 0;
}
