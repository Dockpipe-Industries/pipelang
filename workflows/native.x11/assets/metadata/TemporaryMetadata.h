// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryMetadataRequest.h"

struct MetadataResource;
struct MetadataAllocator;

extern "C" int CreateMetadata(const MetadataRequest*, const MetadataAllocator*, MetadataResource**);
extern "C" void DestroyMetadata(MetadataResource*, const MetadataAllocator*);
extern "C" int InspectMetadata(MetadataResource*);
extern "C" int VerifyMetadataSource(const MetadataRequest*, const MetadataQueue*);
