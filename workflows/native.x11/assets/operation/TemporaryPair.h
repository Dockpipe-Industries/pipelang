// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct PairOwner;

extern "C" PairOwner* ParentOpen(int mode);
extern "C" int ParentClose(PairOwner* owner);
extern "C" unsigned long ChildAcquire(PairOwner* owner, int mode);
extern "C" int ChildClose(PairOwner* owner, unsigned long child);
extern "C" int PairUse(PairOwner* owner, unsigned long child);
extern "C" int PairTrace();

inline constexpr unsigned long PairNoChild = 0;
inline constexpr long PairHighMask = (-9223372036854775807L - 1L);
inline constexpr long PairLowMask = 4294967296L;

extern "C" unsigned long PairWord(PairOwner* owner, int mode);
extern "C" unsigned long PairIdentifier(PairOwner* owner);
extern "C" long PairFlags(PairOwner* owner);
extern "C" int PairFill(PairOwner* owner, unsigned int mode, unsigned int word, char* buffer, int capacity);

extern "C" int PairSetName(PairOwner* owner, unsigned long child, const char* name);
extern "C" int PairNameCalls();

extern "C" void PairDestroyChild(PairOwner* owner, unsigned long child, int command);

// A nested array lives inside a union to witness the mapped data.l field path.
struct PairNested {
    unsigned long child;
    union {
        long l[5];
        unsigned char bytes[5 * sizeof(long)];
    } data;
};

struct PairOuter {
    unsigned long marker;
    PairNested nested;
};

extern "C" int PairBind(PairOwner* owner, PairOuter* record);

inline constexpr unsigned long PairHint = 17;
inline constexpr unsigned long PairWideHint = 4294967296UL;
extern "C" int PairHints(PairOwner* owner, const unsigned char* elements, int count);

struct Binding;
struct Attachment;
struct BindingRequest {
    PairOwner* parent;
    unsigned long identifier;
    const char* label;
    unsigned int count;
    const char* const* features;
};
extern "C" int NewBinding(int mode, Binding** output);
extern "C" void FreeBinding(Binding* value);
extern "C" int Attach(Binding* value, const BindingRequest* request, Attachment** output);
extern "C" void Detach(Binding* value, Attachment* attachment);
