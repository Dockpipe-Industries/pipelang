// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/tls/TlsStream.hpp>
#include "RustlsApi.hpp"

namespace pipelang::tls {

enum class RustlsRole { Client, MutualServer, ServerOnly };

Status configureRustls(const Credentials&, const char* serverIp, RustlsRole, KeyExchange,
                       rustls_connection**);

}
