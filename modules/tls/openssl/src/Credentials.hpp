// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pipelang/tls/TlsStream.hpp>
#include <openssl/ssl.h>

namespace pipelang::tls {

bool loadCredentials(SSL_CTX&, const Credentials&, bool requireIdentity, bool verifyPeer);

}
