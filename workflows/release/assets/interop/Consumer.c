// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Packet.h"

#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>

struct Session {
    int base;
};

static unsigned char data[] = {255, 0};
static Packet packet = {2, data};
static int releases;

extern int portable_read(pthread_t owner, Session* session);

int seed(Session* owner)
{
    return owner->base;
}

Packet* acquirePackets(int* count)
{
    *count = 1;
    return &packet;
}

void releasePackets(Packet* packets)
{
    if (packets != &packet)
        abort();
    ++releases;
}

int main(void)
{
    Session session = {9};
    if (portable_read(pthread_self(), &session) != 264 || releases != 1)
        return 1;

    packet.length = 5;
    if (portable_read(pthread_self(), &session) != -2 || releases != 2)
        return 2;

    if (portable_read(pthread_self(), NULL) != -2 || releases != 2)
        return 3;
    return 0;
}
