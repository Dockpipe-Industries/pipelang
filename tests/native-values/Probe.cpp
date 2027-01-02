// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native_document.hpp>
#include <limits>
#include <string>
#include <vector>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

using pipelang::native::JsonDocument;
extern "C" int probe_values(unsigned long, std::string*, const std::string*,
                            const std::vector<int>*, JsonDocument*, int) noexcept;

static void check(bool condition)
{
    if (!condition)
        throw std::runtime_error("native value contract failed");
}

int main()
{
#ifdef _WIN32
    const unsigned long owner = GetCurrentThreadId();
#elif defined(__APPLE__)
    const auto owner = reinterpret_cast<unsigned long>(pthread_self());
#else
    const unsigned long owner = pthread_self();
#endif
    const auto run = [&](const std::vector<int>& positions, int outcome, int expected) {
        JsonDocument document;
        std::string field = "abc";
        const std::string input = "\xc3\xa9";
        check(probe_values(owner, &field, &input, &positions, &document, outcome) == expected);
        check(field == (expected == 0 ? "a" + input : "abc"));
        if (!expected)
            check(document.IntegerField(1, "first") == 195);
    };
    run({1, 0}, 0, 0);
    run({1, 0}, 1, 1);
    run({1, 0}, 3, -2);
    run({1, 0}, 9, -2);
    run({1, 0}, 10, -2);
    run({1, 0}, 11, -2);
    run({1}, 0, -2);
    run({1, -1}, 0, -2);
    run({1, 2}, 0, -2);
    run({4, 0}, 0, -2);
    run(std::vector<int>(4097), 0, -2);

    JsonDocument data;
    JsonDocument display(JsonDocument::NullPolicy::AsMissing);
    check(data.put(nullptr) != 0);
    check(display.put(nullptr) == 0);
    check(data.Field(data.Object(), "absent") == 0);
    const int record = data.Object();
    data.SetField(record, "count", data.put(static_cast<unsigned>(INT_MAX)));
    check(data.IntegerField(record, "count") == INT_MAX);
    data.SetField(record, "count", data.put(std::numeric_limits<unsigned long long>::max()));
    bool rejected = false;
    try {
        data.IntegerField(record, "count");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected);

    std::string field = "x";
    const std::vector<int> positions{1, 0};
    const std::string large(1048576, 'x');
    check(probe_values(owner, &field, &large, &positions, &data, 0) == -2);
    check(probe_values(owner, &field, &field, &positions, &data, 0) == -2);
    check(probe_values(owner, nullptr, &field, &positions, &data, 0) == -2);
    check(field == "x");

    const int full = data.put(large);
    bool overflow = false;
    try {
        data.AppendText(full, "!");
    } catch (const std::length_error&) {
        overflow = true;
    }
    check(overflow && data.ByteLength(full) == 1048576);
    check(data.FindAny(full, 1048576, "x") == -1);
    check(data.ByteAt(data.put(std::string("\xc3\xa9")), 0) == 195);
}
