// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

enum MemoryKind { MemoryNone = 0, MemoryDevice = 7 };
struct MemoryRow {
    unsigned int propertyFlags;
    MemoryKind kind;
};
struct MemoryProperties {
    unsigned int count;
    MemoryRow memoryTypes[32];
};
extern "C" void queryMemory(MemoryProperties* properties);
