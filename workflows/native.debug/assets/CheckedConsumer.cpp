// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
using Integer = long long;
using Status = unsigned char;
static_assert(sizeof(Integer) == 8);

extern "C" Status adjust(Integer, Integer, Integer*) asm("CheckedConsumer.Decoder.Adjust.checked.v1");

int main() {
    constexpr Integer maximum = 9223372036854775807LL;
    Integer result = 0;
    if (adjust(0, 79, &result) != 0 || result != 79)
        return 1;
    if (adjust(0, 80, &result) != 0 || result != 81)
        return 2;
    if (adjust(1, 80, &result) != 0 || result != 82)
        return 3;
    if (adjust(2, 60, &result) != 0 || result != 62)
        return 4;
    if (adjust(2, 59, &result) != 0 || result != 59)
        return 5;
    if (adjust(2, maximum - 2, &result) != 0 || result != maximum)
        return 6;
    if (adjust(2, maximum - 1, &result) != 1 || result != maximum)
        return 7;
    if (adjust(0, maximum, &result) != 1 || result != maximum)
        return 8;
    return 0;
}
