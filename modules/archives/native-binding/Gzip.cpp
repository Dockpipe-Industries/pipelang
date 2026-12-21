// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/native/dependency_resource_v1.h>
#include <zlib.h>
#include <array>
#include <memory>
#include <new>
#include <string_view>

namespace {
char streamType;
struct Stream {
    z_stream state{};
    gz_header header{};
    bool checking = false;
    bool complete = false;
    bool failed = false;
    int64_t remaining = 0;

    ~Stream()
    {
        if (checking)
            inflateEnd(&state);
        else
            deflateEnd(&state);
    }

    bool open(bool verify, int64_t expected)
    {
        checking = verify;
        remaining = expected;
        if (checking)
            return inflateInit2(&state, 31) == Z_OK;
        header.os = 255;
        return expected == 0 && deflateInit2(&state, 9, Z_DEFLATED, 31, 8, Z_DEFAULT_STRATEGY) == Z_OK &&
               deflateSetHeader(&state, &header) == Z_OK;
    }
};

bool cancelled(const pipelang_dependency_request_v1& input, pipelang_dependency_reply_v1& output)
{
    if (!input.cancelled(input.cancellation_context))
        return false;
    output = {PIPELANG_DEPENDENCY_CANCELLED_V1, 0, 0};
    return true;
}
}

/// Start a gzip stream with the selected compression or verification settings.
PIPELANG_DEFINE_DEPENDENCY_V1(gzip_open)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    if (cancelled(*request, *reply) || request->scalar < 0)
        return;

    // Legacy callers used an empty packet for both compression and nonempty checks.
    bool verify = request->scalar > 0;
    if (request->size != 0) {
        const std::string_view mode(reinterpret_cast<const char*>(request->bytes), request->size);
        if (mode != "verify")
            return;
        verify = true;
    }

    std::unique_ptr<Stream> stream(new (std::nothrow) Stream);
    if (!stream || !stream->open(verify, request->scalar))
        return;
    if (pipelang_dependency_publish_v1(request, &streamType, stream.get(),
            [](void* raw) { delete static_cast<Stream*>(raw); }, &reply->scalar)) {
        stream.release();
        reply->outcome = PIPELANG_DEPENDENCY_SUCCESS_V1;
    }
}

/// Process the next bounded gzip block and report consumed input.
PIPELANG_DEFINE_DEPENDENCY_V1(gzip_step)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* stream = static_cast<Stream*>(pipelang_dependency_borrow_v1(request, &streamType));
    if (!stream || stream->failed || stream->complete || request->size > 131072)
        return;
    stream->failed = true;
    if (cancelled(*request, *reply))
        return;
    auto& state = stream->state;
    state.next_in = const_cast<Bytef*>(request->bytes);
    state.avail_in = static_cast<uInt>(request->size);
    size_t written = 0;
    if (stream->checking) {
        std::array<Bytef, 32768> block;
        while (state.avail_in) {
            if (cancelled(*request, *reply))
                return;
            state.next_out = block.data();
            state.avail_out = block.size();
            const int status = inflate(&state, Z_NO_FLUSH);
            stream->remaining -= static_cast<int64_t>(block.size() - state.avail_out);
            if (stream->remaining < 0 || (status != Z_OK && status != Z_STREAM_END))
                return;
            if (status == Z_STREAM_END) {
                if (state.avail_in || stream->remaining)
                    return;
                stream->complete = true;
            }
        }
    } else {
        if (request->output_capacity != 262144)
            return;
        state.next_out = request->output;
        state.avail_out = 262144;
        const bool finish = request->size == 0;
        const int status = deflate(&state, finish ? Z_FINISH : Z_NO_FLUSH);
        if (status != (finish ? Z_STREAM_END : Z_OK) || state.avail_in || !state.avail_out)
            return;
        written = 262144 - state.avail_out;
        stream->complete = finish;
    }
    state.next_in = nullptr;
    state.next_out = nullptr;
    stream->failed = false;
    *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, written};
}

/// Release the gzip stream and report incomplete processing.
PIPELANG_DEFINE_DEPENDENCY_V1(gzip_close)
{
    *reply = {PIPELANG_DEPENDENCY_FAILURE_V1, 1, 0};
    auto* stream = static_cast<Stream*>(pipelang_dependency_borrow_v1(request, &streamType));
    if (!stream)
        return;
    if (stream->complete && !stream->failed)
        *reply = {PIPELANG_DEPENDENCY_SUCCESS_V1, 0, 0};
    pipelang_dependency_retire_v1(request);
}
