// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <thread>

extern "C" std::int64_t echo(std::int64_t) asm("Legacy.Legacy.Echo");
extern "C" std::int64_t transition(std::int64_t, std::int64_t) asm("NativeProof.TelemetryAlarm.Alarm.Next");
extern "C" double mixedArguments(double, std::int64_t, double);
extern "C" const unsigned char telemetry_samples[12];

namespace {

static_assert(sizeof(void*) == 8 && sizeof(long) == 8);
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
constexpr std::uint64_t rounds = 256;
constexpr std::uint64_t count = rounds * 12;
constexpr char expected[] = "001012220120";
constexpr std::int64_t base = 0x1234567800000000LL;

struct Sample {
    std::int64_t sequence;
    std::int64_t value;
};

void awaitTurn(const std::atomic<std::uint64_t>& turn, std::uint64_t expectedTurn)
{
    while (turn.load(std::memory_order_acquire) != expectedTurn)
        std::this_thread::yield();
}

}

int main()
{
    if (mixedArguments(1.25, 39, 1.75) != 42.0)
        return 11;

    // Even turns belong to the writer. The reader publishes the next
    // even turn only after copying the non-atomic payload.
    Sample slot{};
    std::atomic<std::uint64_t> turn{0};
    std::atomic<std::uint64_t> visits{0};
    int result = 0;
    std::thread reader([&] {
        std::int64_t state = 0;
        for (std::uint64_t index = 0; index < count; ++index) {
            awaitTurn(turn, 2 * index + 1);
            const auto sample = slot;
            turn.store(2 * index + 2, std::memory_order_release);
            if (echo(sample.sequence) != base + static_cast<std::int64_t>(index))
                result = 12;
            state = transition(state, sample.value);
            if (state != expected[index % 12] - '0')
                result = 13;
            visits.fetch_add(1, std::memory_order_relaxed);
        }
    });

    for (std::uint64_t index = 0; index < count; ++index) {
        awaitTurn(turn, 2 * index);
        slot.sequence = echo(base + static_cast<std::int64_t>(index));
        slot.value = telemetry_samples[index % 12];
        visits.fetch_add(1, std::memory_order_relaxed);
        turn.store(2 * index + 1, std::memory_order_release);
    }
    reader.join();
    if (result != 0)
        return result;
    if (visits.load() != 2 * count || turn.load() != 2 * count)
        return 14;
    std::puts("3072 ordered handoffs, 6144 atomic increments");
    return 0;
}
