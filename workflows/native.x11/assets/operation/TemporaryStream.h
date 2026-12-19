// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct StreamOptions {
    unsigned short capacity;
    unsigned char mode;
};

extern "C" {
unsigned int StreamCreate(const StreamOptions* options, int value);
void StreamRelease(unsigned int identifier);
int StreamWrite(unsigned int identifier, const void* data, unsigned int length);
int StreamReleases();
}
