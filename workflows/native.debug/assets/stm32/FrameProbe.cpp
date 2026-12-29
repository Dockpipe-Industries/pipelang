// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
extern "C" {
#include "AlarmProbe.h"
#include "FramePool.h"
}

enum { depthLimit = 3 };
enum Outcome { completed, depthExceeded, poolExhausted };
static FramePool pool;
struct InterruptCounters {
    volatile unsigned ticks;
    volatile unsigned refusedInterrupts;
};

static InterruptCounters counters;
static_assert(sizeof(InterruptCounters) == 8);

static_assert(sizeof(FramePool) == 72, "unexpected frame storage");
static_assert(alignof(AlarmFrame) == 8, "unexpected frame alignment");

// The bare main loop and SysTick share MSP. Paint only unoccupied words
// after startup and before enabling the timer. Count the active caller too.
extern "C" unsigned char _stack_limit;
extern "C" unsigned char _estack;
static const uint32_t marker = 0xa55ac33c;

static void markStack(void)
{
    uintptr_t bottom = (uintptr_t)&_stack_limit;
    uintptr_t top = (uintptr_t)&_estack;
    uintptr_t current = __get_MSP();
    if (current <= bottom || current > top || (current & 3))
        failProbe(9111);
    for (uintptr_t address = bottom; address < current; address += sizeof(uint32_t))
        *(volatile uint32_t *)address = marker;
}

static __attribute__((noinline)) void reportStack(void)
{
    __disable_irq();
    uintptr_t bottom = (uintptr_t)&_stack_limit;
    uintptr_t top = (uintptr_t)&_estack;
#ifdef DAMAGE_GUARD
    *(volatile uint32_t *)bottom = 0;
#endif
    uintptr_t address = bottom;
    while (address < top && *(volatile uint32_t *)address == marker)
        address += sizeof(uint32_t);
    unsigned used = top - address;
    if (!used || used > 512)
        failProbe(9112);
    sendByte('|');
    sendByte('0' + used / 100);
    sendByte('0' + used / 10 % 10);
    sendByte('0' + used % 10);
}

extern "C" void SysTick_Handler(void)
{
    if (borrowFrame(&pool))
        failProbe(9100);
    ++counters.refusedInterrupts;
    ++counters.ticks;
}

// Reserve the complete batch before performing any I/O. Failures unwind
// earlier reservations without consuming samples or changing alarm state.
static enum Outcome processBatch(unsigned first, unsigned count, unsigned depth, int64_t *state)
{
    if (depth == depthLimit)
        return depthExceeded;

    AlarmFrame *frame = borrowFrame(&pool);
    if (!frame)
        return poolExhausted;

    frame->index = first + count - 1;
    enum Outcome outcome = completed;
    if (count > 1)
        outcome = processBatch(first, count - 1, depth + 1, state);

    if (outcome == completed) {
        unsigned before = counters.ticks;
        while (counters.ticks == before)
            __WFI();
        frame->state = advance(*state, frame->index);
        *state = frame->state;
    }

#ifdef LEAK_ON_FAILURE
    if (outcome != completed)
        return outcome;
#endif
    if (!releaseFrame(&pool, frame))
        failProbe(9101);
    return outcome;
}

void runFrameProbe(void)
{
    int64_t state = 0;
    markStack();
    if (SysTick_Config(16000))
        failProbe(9113);
    while (!counters.ticks)
        __WFI();
    sendByte('P');
    if (processBatch(0, depthLimit + 1, 0, &state) != depthExceeded)
        failProbe(9102);
    if (pool.used || pool.peak != depthLimit || state)
        failProbe(9103);
    sendByte('D');

    AlarmFrame *first = borrowFrame(&pool);
    AlarmFrame *second = borrowFrame(&pool);
    if (!first || !second || releaseFrame(&pool, first))
        failProbe(9104);
    first->state = 42;
    second->index = 11;
    if (processBatch(0, depthLimit, 0, &state) != poolExhausted)
        failProbe(9105);
    if (pool.used != 2 || pool.peak != frameCapacity || state ||
        first->state != 42 || second->index != 11)
        failProbe(9106);
    if (!releaseFrame(&pool, second) || !releaseFrame(&pool, first) || releaseFrame(&pool, first))
        failProbe(9107);
    sendByte('E');

    for (unsigned index = 0; index < 12; index += depthLimit) {
        if (processBatch(index, depthLimit, 0, &state) != completed || pool.used)
            failProbe(9108);
    }
    if (counters.refusedInterrupts < 12 || borrowFrame(&pool) != first || first->state || first->index)
        failProbe(9109);
    if (!releaseFrame(&pool, first) || pool.used)
        failProbe(9110);
    sendByte('I');
    reportStack();
}
