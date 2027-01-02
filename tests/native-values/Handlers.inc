// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Stand in for the exported application table. Only session dispatch is used.
static const std::map<std::string, Handler> handlers;

static int sessionEntry(unsigned long, Document* doc, pipelang::native::JsonDocument*,
    int, int, int, int) noexcept {
    doc->response = doc->mayExecute ? "true" : "false";
    return 0;
}
