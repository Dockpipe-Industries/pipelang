// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Board adapter for the unchanged PipeLang alarm. Samples are a fixed test input.
#include <Arduino.h>

using Integer = long long;
static_assert(sizeof(Integer) == 8 && sizeof(void*) == 4);
extern "C" Integer nextAlarm(Integer, Integer) asm("NativeProof.TelemetryAlarm.Alarm.Next");
extern "C" const unsigned char telemetry_samples[12];

static Integer state;
static unsigned cursor;

void setup()
{
    state = 0;
    cursor = 0;
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, LOW);
}

void loop()
{
    state = nextAlarm(state, telemetry_samples[cursor]);
    digitalWrite(LED_BUILTIN, state == 2 ? HIGH : LOW);
    ++cursor;
    if (cursor == sizeof(telemetry_samples))
        cursor = 0;
}
