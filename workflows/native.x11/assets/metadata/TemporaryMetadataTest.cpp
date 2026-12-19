// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "TemporaryMetadata.h"
#include "TemporaryMetadataResource.h"

#include <cassert>
#include <bit>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <pthread.h>

namespace {
MetadataResource resource;
bool open = false;
unsigned creates = 0;
unsigned releases = 0;
unsigned sourceChecks = 0;
}

extern "C" int CreateMetadata(const MetadataRequest* request,
    const MetadataAllocator* allocator,
    MetadataResource** output)
{
    assert(request && !allocator && output && !*output && !open);
    assert(request->queueCount == 1 && request->queues);
    assert(request->queues->count == 1 && request->queues->priorities);
    assert(*request->queues->priorities == 1.0f);
    assert(std::bit_cast<std::uint32_t>(*request->queues->priorities) == 0x3f800000U);
    assert(request->features && request->features->enabled == 1);
    assert(request->extensionCount == 2 && request->extensions);
    assert(std::strcmp(request->extensions[0], "metadata") == 0);
    assert(std::strcmp(request->extensions[1], "immutable") == 0);
    ++creates;
    if (request->mode == 1)
        return -3;
    if (request->mode == 3)
        return 0;
    *output = &resource;
    open = true;
    return 0;
}

extern "C" void DestroyMetadata(MetadataResource* value, const MetadataAllocator* allocator)
{
    assert(!allocator && open && value == &resource);
    open = false;
    ++releases;
}

extern "C" int InspectMetadata(MetadataResource* value)
{
    assert(open && value == &resource);
    return value->value;
}

extern "C" int VerifyMetadataSource(const MetadataRequest* request, const MetadataQueue* queue)
{
    assert(request && queue && !request->queues && !request->features && !queue->priorities);
    assert(request->extensionCount == 2 && request->extensions);
    ++sourceChecks;
    return 0;
}

extern "C" int metadata_create(pthread_t, int, double, int*) noexcept;

int main()
{
    const auto owner = pthread_self();
    int code = 17;
    assert(metadata_create(owner, 0, 1.0, &code) == 0 && code == 43);
    assert(creates == 1 && releases == 1 && sourceChecks == 1 && !open);
    assert(metadata_create(owner, 1, 1.0, &code) == 0 && code == -3);
    assert(creates == 2 && releases == 1 && sourceChecks == 2 && !open);
    code = 17;
    assert(metadata_create(owner, 2, 1.0, &code) == -2 && code == 17);
    assert(creates == 3 && releases == 2 && sourceChecks == 2 && !open);
    assert(metadata_create(owner, 3, 1.0, &code) == -2 && code == 17);
    assert(creates == 4 && releases == 2 && !open);

    // Checked conversion refuses out-of-range and non-finite values before C I/O.
    for (const auto invalid : {1.0e40, -1.0e40, std::numeric_limits<double>::infinity(),
             std::numeric_limits<double>::quiet_NaN()}) {
        assert(metadata_create(owner, 0, invalid, &code) == -2 && code == 17);
        assert(creates == 4 && releases == 2 && !open);
    }
    assert(metadata_create(owner, 0, 1.0, &code) == 0 && code == 43);
    assert(creates == 5 && releases == 3 && sourceChecks == 3 && !open);
}
