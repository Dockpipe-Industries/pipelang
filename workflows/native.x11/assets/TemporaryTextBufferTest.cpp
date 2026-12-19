// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryTextBuffer.h"

#include <array>
#include <cassert>
#include <climits>
#include <cstring>
#include <pthread.h>
#include <thread>

extern "C" int read_text_buffer(pthread_t owner, int mode, char (*buffer)[4],
    int* written, unsigned long* tag) noexcept;

namespace {

int fills = 0;

void verifyOutcome(int mode, int expected)
{
    char buffer[4] = {'a', 'b', 'c', 'd'};
    const std::array<char, 4> original{'a', 'b', 'c', 'd'};
    int written = -17;
    unsigned long tag = 23;
    fills = 0;
    assert(read_text_buffer(pthread_self(), mode, &buffer, &written, &tag) == expected);
    assert(fills == 1);
    if (expected == 0) {
        assert(written == 4 && tag == ULONG_MAX);
        assert(static_cast<unsigned char>(buffer[0]) == 0);
        assert(static_cast<unsigned char>(buffer[1]) == 127);
        assert(static_cast<unsigned char>(buffer[2]) == 128);
        assert(static_cast<unsigned char>(buffer[3]) == 255);
    } else {
        assert(written == -17 && tag == 23);
        assert(std::memcmp(buffer, original.data(), sizeof(buffer)) == 0);
    }
}

void verifyBoundaryRejections()
{
    char buffer[4] = {'a', 'b', 'c', 'd'};
    int written = -17;
    unsigned long tag = 23;
    fills = 0;
    const auto owner = pthread_self();
    assert(read_text_buffer(owner, 0, nullptr, &written, &tag) == -2);
    assert(read_text_buffer(owner, 0, &buffer, nullptr, &tag) == -2);
    assert(read_text_buffer(owner, 0, &buffer, &written, nullptr) == -2);
    assert(fills == 0);

    int outcome = 0;
    std::thread other([&] {
        outcome = read_text_buffer(owner, 0, &buffer, &written, &tag);
    });
    other.join();
    assert(outcome == -1 && fills == 0);
    assert(written == -17 && tag == 23);
    assert(std::memcmp(buffer, "abcd", sizeof(buffer)) == 0);

    alignas(unsigned long) std::array<unsigned char, 24> storage;
    storage.fill(0x55);
    const auto original = storage;
    auto* overlappingBuffer = reinterpret_cast<char (*)[4]>(storage.data());
    auto* overlappingWritten = reinterpret_cast<int*>(storage.data());
    auto* separateTag = reinterpret_cast<unsigned long*>(storage.data() + 8);
    assert(read_text_buffer(owner, 0, overlappingBuffer, overlappingWritten, separateTag) == -2);
    assert(storage == original && fills == 0);

    auto* separateWritten = reinterpret_cast<int*>(storage.data() + 8);
    auto* overlappingTag = reinterpret_cast<unsigned long*>(storage.data() + 8);
    assert(read_text_buffer(owner, 0, overlappingBuffer, separateWritten, overlappingTag) == -2);
    assert(storage == original && fills == 0);

    auto* misalignedWritten = reinterpret_cast<int*>(storage.data() + 5);
    auto* separateAlignedTag = reinterpret_cast<unsigned long*>(storage.data() + 16);
    assert(read_text_buffer(owner, 0, overlappingBuffer, misalignedWritten, separateAlignedTag) == -2);
    assert(storage == original && fills == 0);
}

}

extern "C" int Fill(int mode, char* data, int capacity, unsigned long* marker, Context* context)
{
    ++fills;
    assert(data != nullptr && capacity == 4 && marker != nullptr && context == nullptr);
    assert(*marker == 0);
    const unsigned char bytes[4] = {0, 127, 128, 255};
    std::memcpy(data, bytes, sizeof(bytes));
    *marker = ULONG_MAX;
    return mode == 1 ? -9 : 4;
}

int main()
{
    verifyOutcome(0, 0);
    verifyOutcome(1, 7);
    verifyOutcome(2, -2);
    verifyOutcome(3, -2);
    verifyBoundaryRejections();
    verifyOutcome(0, 0);
}
