// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Owner;

struct Record {
    unsigned long marker;
    int count;
};

extern "C" unsigned long Create(Owner* parent, int mode);
extern "C" int Dispose(Owner* parent, unsigned long temporary);
extern "C" unsigned long Acquire(Owner* parent, unsigned long temporary, Record* settings, int mode);
extern "C" int Release(Owner* parent, unsigned long identifier);

extern "C" unsigned long AcquireLexical(Owner* parent, unsigned long source, unsigned long mask,
    Record* foreground, Record* background, int mode);
extern "C" int Observe(Owner* parent, unsigned long identifier, Record* settings, int mode);
extern "C" int Name(Owner* parent, unsigned long identifier, const char* text);
