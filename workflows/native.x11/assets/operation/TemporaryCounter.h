// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct ProofCounter;
struct ProofReading {
    int initial;
    int current;
};

extern "C" {
ProofReading* CounterReadings(int* count);
void CounterFreeReadings(ProofReading* readings);
ProofCounter* CounterConnect(const char* label, int initial);
int CounterFinish(ProofCounter* handle);
ProofCounter* CounterOpen(int initial);
void CounterClose(ProofCounter* counter);
int CounterInitial(ProofCounter* counter);
int CounterRead(ProofCounter* counter);
int CounterCloses();
int CounterTextInputs(const char* optional, const char* label, const char* empty);
unsigned int CounterFlags(int mode);
const char* CounterLabel(int mode);
ProofCounter* CounterFind(int initial);
void CounterWait();
}
