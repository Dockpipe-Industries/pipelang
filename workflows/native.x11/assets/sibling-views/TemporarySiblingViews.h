// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "TemporarySubmission.h"
#include "TemporaryRelatedInfo.h"
#include "TemporaryAllocationInfo.h"
#include "TemporaryCommandInfo.h"
#include "TemporaryFenceReading.h"
#include "TemporaryNumericReading.h"
#include "TemporaryQueueRequest.h"
#include "TemporaryStageInfo.h"
#include "TemporaryCommandUpdate.h"
#include "TemporaryWordInput.h"
struct Device;
struct Pool;
struct Semaphore;
struct Fence;
struct Queue;
struct Allocator;
enum Channel { ChannelLeft = 3, ChannelRight = 7 };
enum AlternateChannel { AlternateRight = 7 };
extern "C" int OpenDevice(int, Device**);
extern "C" void CloseDevice(Device*);
extern "C" int CreatePool(Device*, const Allocator*, Pool**);
extern "C" void DestroyPool(Device*, Pool*, const Allocator*);
extern "C" int CreateSemaphore(Device*, const Allocator*, Semaphore**);
extern "C" void DestroySemaphore(Device*, Semaphore*, const Allocator*);
extern "C" int CreateWordFence(Device*, const WordInput*, const Allocator*, Fence**);
extern "C" int CreateFence(Device*, const Allocator*, Fence**);
extern "C" void DestroyFence(Device*, Fence*, const Allocator*);
extern "C" void GetQueue(Device*, unsigned, unsigned, Queue**);
enum QueueStatus { QueueReady = 0, QueueUnavailable = -42 };
extern "C" QueueStatus SelectQueue(Device*, const QueueRequest*, Queue**);
extern "C" int Submit(Queue*, unsigned, const Submission*, Fence*);
extern "C" int CheckOriginal(const Submission*);
extern "C" int WaitFences(Device*, unsigned, Fence* const*, unsigned, unsigned long);
extern "C" void CheckOffset(Device*, unsigned, Fence* const*, const unsigned long*);
extern "C" int ResetFences(Device*, unsigned, Fence* const*);
extern "C" void CheckOffsets(Device*, unsigned, const unsigned*);
extern "C" void CheckInputs(Device*, int, const FenceReading*, unsigned, const unsigned*, const FenceReading*);
extern "C" void CheckNumeric(Device*, const NumericReading*);
extern "C" int SiblingStats(int);
extern "C" int AllocateCommands(Device*, const AllocationInfo*, Command**);
extern "C" int AllocateCommand(Device*, const StageInfo*, Command**);
extern "C" void UpdateCommand(Device*, const CommandUpdate*);
extern "C" int ReadCommandIndex(Device*, unsigned, Command* const*);
extern "C" int CreateLinkedFence(Device*, const AllocationInfo*, const Allocator*, Fence**);
extern "C" void DestroyLinkedFence(Device*, Fence*, const Allocator*);
extern "C" int CreateCommandFence(Device*, const CommandInfo*, const Allocator*, Fence**);
extern "C" int CreateRelatedFence(Device*, Pool*, unsigned, const RelatedInfo*, const Allocator*, Fence**);
extern "C" int ObservePool(Device*, Pool*, Semaphore*);
extern "C" int ObserveRelated(Device*, const RelatedInfo*);
extern "C" int ReadWords(Device*, unsigned long, void*);

struct MeasuredRow {
    unsigned index;
    unsigned length;
};

enum MeasureMode {
    MeasureFirst = 3,
    MeasureLast = 9
};

struct VectorSample {
    struct {
        float values[4];
    } data;
    unsigned tag;
};

struct MeasuredTable {
    unsigned count;
    const MeasuredRow* rows;
    const MeasureMode* modes;
    const VectorSample* samples;
};

extern "C" void CheckByteData(Device*, const unsigned char*, int);
extern "C" void CheckBytes(Device*, const void*, unsigned, unsigned, unsigned long, const void*);
extern "C" void SubmitBytes(Device*, unsigned, unsigned, const void*);
extern "C" int ObserveTable(Device*, const MeasuredTable*);
