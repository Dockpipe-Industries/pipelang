// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryUnsignedOwner.h"

#include <cassert>
#include <climits>
#include <pthread.h>

struct ProofParent {
    unsigned int id = 0;
    int closed = 0;
    int mode = 0;
};

extern "C" int exercise_child(pthread_t owner, ProofParent* parent, ProofParent* other, int mode);

unsigned int OpenChild(ProofParent* parent, int mode)
{
    assert(!parent->id);
    parent->mode = mode;
    if (mode != 1)
        parent->id = UINT_MAX;
    return parent->id;
}

int CloseChild(ProofParent* parent, unsigned int child)
{
    assert(child == UINT_MAX && parent->id == child);
    ++parent->closed;
    parent->id = 0;
    return parent->mode == 3;
}

int InspectChild(ProofParent* parent, unsigned int child)
{
    assert(child == UINT_MAX && parent->id == child && parent->mode != 2);
    return 0;
}

int main()
{
    for (int mode = 0; mode <= 3; ++mode) {
        ProofParent parent;
        ProofParent other;
        assert(exercise_child(pthread_self(), &parent, &other, mode) == mode);
        assert(!parent.id && !other.id && !other.closed);
        assert(parent.closed == (mode == 1 ? 0 : 1));
    }
}
