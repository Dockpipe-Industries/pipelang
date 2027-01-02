// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Document.cpp"
#include <thread>

namespace {
int streaming = 0;
std::string reply;

void check(bool passed, const char* reason) {
    if (!passed)
        throw std::runtime_error(reason);
}

std::string nested(unsigned levels) {
    // One enclosing object and the remaining nested array containers.
    return R"({"value":)" + std::string(levels - 1, '[') + "0" + std::string(levels - 1, ']') + "}";
}
}

std::string native_app::render(int, const std::string&) {
    return {};
}

void native_app::serve(const Route&, const std::string&, const RequestHandler& handler) {
    reply = handler("{}");
}

int app_Application(unsigned long, Document* doc, pipelang::native::JsonDocument*,
    int, int operation, int) noexcept {
    if (doc->values.at(operation) == "page")
        AppRoute(doc, 1, "/", "event", streaming);
    else
        doc->response = doc->mayExecute ? "true" : "false";
    return 0;
}

int app_Arguments(unsigned long, Document*, pipelang::native::JsonDocument*, int) noexcept {
    return 0;
}

int app_Observation(unsigned long, pipelang::native::JsonDocument*, int, int, int) noexcept {
    return 0;
}

int main(int argc, char** argv) {
    using namespace native_app;
    if (argc == 2 && std::string_view(argv[1]) == "--child") {
#ifdef _WIN32
        std::cout << GetCurrentProcessId() << std::endl;
#else
        std::cout << "started" << std::endl;
#endif
        std::this_thread::sleep_for(std::chrono::seconds(15));
        return 1;
    }

    const auto file = fs::absolute("native-host-input.json");
    std::ofstream(file) << nested(65);
    bool rejected = false;
    try {
        openSession(file.string());
    } catch (const std::length_error&) {
        rejected = true;
    }
    check(rejected, "configuration nesting");
    std::ofstream(file) << nested(64);
    auto session = openSession(file.string());
    check(Json::parse(session(nested(65))).contains("error"), "request nesting");
    check(Json::parse(session("bad")).contains("error"), "invalid JSON");
    check(session(nested(64)) == "true", "session recovery");

    for (int mode : {0, 1}) {
        streaming = mode;
        for (bool allowed : {false, true}) {
            reply.clear();
            invoke(file.string(), "page", "", allowed);
            check(reply == (allowed ? "true" : "false"), "route changed execution permission");
        }
    }

    const Request request{{fs::absolute(argv[0]).string(), "--child"}, 1};
    const auto completion = execute(fs::current_path(), request);
    check(completion.state == Exit::timeout && !completion.output.empty(), "expected child timeout");
#ifdef _WIN32
    HANDLE child = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(std::stoul(completion.output)));
    if (child) {
        const auto status = WaitForSingleObject(child, 0);
        CloseHandle(child);
        check(status == WAIT_OBJECT_0, "timeout returned with a running child");
    } else {
        check(GetLastError() == ERROR_INVALID_PARAMETER, "cannot verify child termination");
    }
#endif
    fs::remove(file);
}
