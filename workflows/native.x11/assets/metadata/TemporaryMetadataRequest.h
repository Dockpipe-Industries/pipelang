// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryMetadataFeatures.h"
#include "TemporaryMetadataQueue.h"

struct MetadataRequest {
    unsigned queueCount;
    const MetadataQueue* queues;
    const MetadataFeatures* features;
    unsigned extensionCount;
    const char* const* extensions;
    int mode;
};
