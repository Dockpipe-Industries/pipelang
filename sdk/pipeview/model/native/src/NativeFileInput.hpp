// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_buffer.hpp>
#include <pipelang/model/cancellation.hpp>

namespace pipelang::native_app_v19 {

model::Result<model::ByteBuffer> readFileBytes(
    std::string_view path, std::int64_t maximumBytes, const model::CancellationToken& cancellation);

}
