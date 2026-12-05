// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/model/byte_buffer.hpp>
#include <pipelang/model/cancellation.hpp>

namespace pipelang::native_app_v19 {

model::Result<void> writeFileBytesAtomic(std::string_view path, std::span<const std::uint8_t> bytes,
                                        std::int64_t maximumBytes, const model::CancellationToken& cancellation);

}
