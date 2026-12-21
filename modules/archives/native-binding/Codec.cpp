// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>
#include <zlib.h>

#include <memory>
#include <new>

namespace {
char codecType;

struct Codec {
    z_stream state{};
    uLong checksum = 0;
    bool encode = false;
    bool complete = false;
    bool failed = false;

    ~Codec()
    {
        if (encode)
            deflateEnd(&state);
        else
            inflateEnd(&state);
    }

    bool open(int64_t format)
    {
        encode = format == 6;
        if (encode)
            return deflateInit2(&state, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK;
        return (format == -15 || format == 31) && inflateInit2(&state, static_cast<int>(format)) == Z_OK;
    }

    bool step(const pipelang_dependency_request_v1& input, pipelang_dependency_reply_v1& output)
    {
        state.next_in = const_cast<Bytef*>(input.bytes);
        state.avail_in = static_cast<uInt>(input.size);
        state.next_out = input.output;
        state.avail_out = static_cast<uInt>(input.output_capacity);
        const int status = encode ? deflate(&state, input.size ? Z_NO_FLUSH : Z_FINISH)
                                  : inflate(&state, Z_NO_FLUSH);
        state.next_in = nullptr;
        state.next_out = nullptr;

        const auto consumed = static_cast<uInt>(input.size) - state.avail_in;
        const auto produced = static_cast<uInt>(input.output_capacity) - state.avail_out;
        if (status != Z_OK && status != Z_STREAM_END)
            return false;
        complete = status == Z_STREAM_END;
        if (!complete && !consumed && !produced)
            return false;
        if (encode && (state.avail_in || (!input.size && !complete)))
            return false;
        if (complete && state.avail_in)
            return false;

        if (encode && consumed)
            checksum = crc32(checksum, input.bytes, consumed);
        if (!encode && produced)
            checksum = crc32(checksum, input.output, produced);
        output = {PIPELANG_DEPENDENCY_SUCCESS_V1, complete ? -1 : static_cast<int64_t>(consumed), produced};
        return true;
    }
};
}

/// Allocate a streaming codec for the requested archive format.
PIPELANG_DEFINE_DEPENDENCY_V1(codec_open)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    std::unique_ptr<Codec> codec(new (std::nothrow) Codec);
    if (!codec || request->size || !codec->open(request->scalar))
        return;
    if (pipelang_dependency_publish_v1(request, &codecType, codec.get(),
            [](void* raw) { delete static_cast<Codec*>(raw); }, &reply->scalar)) {
        codec.release();
        reply->outcome = PIPELANG_DEPENDENCY_SUCCESS_V1;
    }
}

/// Process a bounded block and report progress to the archive reader or writer.
PIPELANG_DEFINE_DEPENDENCY_V1(codec_step)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* codec = static_cast<Codec*>(pipelang_dependency_borrow_v1(request, &codecType));
    if (!codec || codec->complete || codec->failed)
        return;
    codec->failed = true;
    if (request->cancelled(request->cancellation_context)) {
        reply->outcome = PIPELANG_DEPENDENCY_CANCELLED_V1;
        return;
    }
    if (request->size > 131072 || !request->output_capacity || request->output_capacity > 262144)
        return;
    codec->failed = !codec->step(*request, *reply);
}

/// Release codec state and return the final stream status.
PIPELANG_DEFINE_DEPENDENCY_V1(codec_close)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* codec = static_cast<Codec*>(pipelang_dependency_borrow_v1(request, &codecType));
    if (!codec)
        return;
    if (codec->complete && !codec->failed)
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, static_cast<int64_t>(codec->checksum), 0};
    pipelang_dependency_retire_v1(request);
}
