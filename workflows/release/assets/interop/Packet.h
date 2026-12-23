// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef struct Session Session;
typedef struct Packet {
    int length;
    unsigned char* data;
} Packet;

int seed(Session* owner);
Packet* acquirePackets(int* count);
void releasePackets(Packet* packets);

#ifdef __cplusplus
}
#endif
