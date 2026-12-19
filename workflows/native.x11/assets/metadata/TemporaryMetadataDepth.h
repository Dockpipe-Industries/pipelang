// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryMetadata.h"

struct MetadataDepthNode {
    const MetadataDepthNode* next;
};

extern "C" int CreateMetadataDepth(const MetadataDepthNode*, const MetadataAllocator*, MetadataResource**);
