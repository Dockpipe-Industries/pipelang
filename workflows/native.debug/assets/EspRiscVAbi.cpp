// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Espressif GCC witness, separate from the PipeLang application.
using Integer = long long;
static_assert(sizeof(Integer) == 8 && alignof(Integer) == 8);
static_assert(sizeof(void*) == 4 && sizeof(long) == 4);

extern "C" Integer selectValue(Integer) asm("Select.Selection.Select");
extern "C" Integer echoValue(Integer) asm("Legacy.Legacy.Echo");
extern "C" Integer nextAlarm(Integer, Integer) asm("NativeProof.TelemetryAlarm.Alarm.Next");
extern "C" const unsigned char telemetry_samples[12];
#ifdef TEST_INTERRUPT_CALLS
extern "C" Integer interruptValue(Integer) asm("NativeProof.Interrupt.InterruptProbe.Run");
#endif

#ifdef TEST_ATOMICS
static unsigned transitions;

extern "C" __attribute__((noinline)) unsigned increment(unsigned* word)
{
    return __atomic_fetch_add(word, 1u, __ATOMIC_SEQ_CST);
}
#endif

extern "C" int checkApplication()
{
    constexpr Integer minimum = -9223372036854775807LL - 1;
    constexpr Integer maximum = 9223372036854775807LL;
    constexpr Integer inputs[] = {minimum, -4294967257LL, 38, 39, 4294967296LL, maximum};
    for (const auto value : inputs) {
#ifdef TEST_INTERRUPT_CALLS
        if (interruptValue(value) != (value > 0 ? 1 : 0))
            return 5;
#endif
        if (echoValue(value) != value)
            return 1;
        if (selectValue(value) != (value >= 39 ? 42 : 7))
            return 2;
    }
    if (nextAlarm(1, 4294967296LL) != 2 || nextAlarm(4294967297LL, 81) != 1)
        return 3;

    constexpr char expected[] = "001012220120";
    Integer state = 0;
    for (unsigned index = 0; index < 12; ++index) {
        state = nextAlarm(state, telemetry_samples[index]);
        if (state != expected[index] - '0')
            return 4;
#ifdef TEST_ATOMICS
        if (increment(&transitions) != index)
            return 5;
#endif
    }
#ifdef TEST_ATOMICS
    if (transitions != 12)
        return 6;
#endif
    return 0;
}
