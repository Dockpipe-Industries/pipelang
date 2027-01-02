#include "Document.h"
#include "Loopback.h"
#include "BoundedProcess.h"
#include <chrono>
#include <iostream>
#include <pipelang/native_document.hpp>
#include <climits>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

using Json = nlohmann::json;
namespace fs = std::filesystem;

namespace {
unsigned long owner() {
#ifdef _WIN32
    return GetCurrentThreadId();
#elif defined(__APPLE__)
    return reinterpret_cast<unsigned long>(pthread_self());
#else
    return pthread_self();
#endif
}

// Stop during parsing, before any deeply nested value enters the session arena.
bool checkDepth(int depth, Json::parse_event_t event, Json&) {
    const bool container = event == Json::parse_event_t::object_start ||
                           event == Json::parse_event_t::array_start;
    if (container && depth >= 64)
        throw std::length_error("Application JSON exceeds 64 levels");
    return true;
}

Json readFile(const fs::path& path) {
    if (!fs::is_regular_file(path) || fs::file_size(path) > 32 * 1024 * 1024)
        throw std::runtime_error("Expected a regular JSON file up to 32 MiB");
    std::ifstream input(path, std::ios::binary);
    return Json::parse(input, checkDepth);
}
}

struct Document : pipelang::native::JsonDocument {
    fs::path directory;
    native_app::Route route;
    bool mayExecute = false;
    int remaining = 1;
    fs::path file;
    fs::path storage;
    fs::path lock;
    std::chrono::steady_clock::time_point start;
    int scope = 0;
    int depth = 0;
    int calls = 0;
    bool failed = false;

    ~Document() {
        if (lock.empty())
            return;
        std::error_code ignored;
        fs::remove(lock / "next", ignored);
        fs::remove(lock, ignored);
    }

    using JsonDocument::values;
    std::string response;
};

int AppRead(Document* doc, int path) {
    if (doc->ByteLength(path) < 1)
        return 0;
    try {
        return doc->put(readFile(doc->directory / fs::u8path(doc->values.at(path).get<std::string>())));
    } catch (const std::exception&) {
        return 0;
    }
}

int AppAbsolute(Document* doc, int path) {
    try {
        return fs::u8path(doc->values.at(path).get_ref<const std::string&>()).is_absolute();
    } catch (const std::exception&) {
        return 0;
    }
}

int AppValidArguments(Document* doc, int argv) {
    const auto mark = doc->values.size();
    const int status = app_Arguments(owner(), doc, doc, argv);
    doc->values.resize(mark);
    return status == 0;
}

int AppProcess(Document* doc, int argv, int seconds, int completion) {
    if (!doc->mayExecute || seconds < 1 || seconds > 300 || !AppValidArguments(doc, argv))
        return -1;
    if (doc->failed || doc->remaining <= 0)
        return -1;
    --doc->remaining;
    try {
        auto args = doc->values.at(argv).get<std::vector<std::string>>();
        auto result = native_app::execute(doc->directory, {std::move(args), seconds});
        doc->SetField(completion, "output", doc->put(std::move(result.output)));
        doc->SetField(completion, "message", doc->put(std::move(result.message)));
        return int(result.state);
    } catch (const std::exception&) {
        return -1;
    }
}

void AppRoute(Document* doc, int page, const char* endpoint, const char* action, int streaming) {
    doc->route = {page, endpoint, action, streaming};
}

void AppPublish(Document* doc, int value) {
    doc->response = doc->values.at(value).dump(-1, ' ', false, Json::error_handler_t::replace);
}

int AppVisit(Document* doc, int array, int positions) {
    int count = doc->Count(array);
    if (count < 0)
        return -1;
    for (int i = 0; i < count; ++i) {
        auto mark = doc->values.size();
        int item = doc->Item(array, i);
        int status = app_Observation(owner(), doc, positions, item, i);
        doc->values.resize(mark);
        if (status)
            return status;
    }
    return 0;
}

#include "Session.inc"

std::pair<int, std::string> native_app::invoke(const std::string& path, const std::string& action,
                                               const std::string& argument, bool allowProcess, std::string* snapshot) {
    auto file = fs::absolute(fs::u8path(path));
    Document document;
    document.directory = file.parent_path();
    document.file = file;
    document.mayExecute = allowProcess;
    Json data = readFile(file);
    if (allowProcess && snapshot && data.dump() != *snapshot)
        throw std::runtime_error("Configuration changed. Reload before launching.");
    int config = document.put(std::move(data));
    const int operation = document.put(action);
    const int selection = document.put(argument);
    int status = app_Application(owner(), &document, &document, config, operation, selection);
    if (status == 90 && allowProcess && !snapshot && argument.empty())
        return {runSession(file, document.values.at(config)), {}};
    if (status == 0 && !document.failed && document.route.page && !snapshot && argument.empty()) {
        auto& route = document.route;
        const auto& configData = document.values.at(config);
        std::string page = render(route.page, document.response);
        if (route.streaming < 0)
            return {0, std::move(page)};
        Json session = Json::object();
        serve(route, page, [&](const std::string& request) -> std::string {
            if (route.streaming)
                return dispatch(file, configData, session, request, allowProcess).dump();
            if (request.empty() || readFile(file) != configData)
                throw std::runtime_error("Invalid request or changed configuration");
            Document event;
            event.directory = file.parent_path();
            event.mayExecute = allowProcess;
            int model = event.put(configData);
            const int operation = event.put(route.action);
            const int selection = event.put(request);
            int result = app_Application(owner(), &event, &event, model, operation, selection);
            if (event.failed || event.response.empty() || (result != 0 && result != 1))
                throw std::runtime_error("Application rejected request");
            return event.response;
        });
        return {0, {}};
    }
    if (document.failed || document.response.empty() || (status != 0 && status != 1))
        throw std::runtime_error("Application request rejected (" + std::to_string(status) + ")");
    if (!allowProcess && snapshot)
        *snapshot = document.values.at(config).dump();
    return {status, std::move(document.response)};
}

native_app::Session native_app::openSession(const std::string& path) {
    const auto file = fs::absolute(fs::u8path(path));
    return [file, config = readFile(file), session = Json::object()](const std::string& request) mutable {
        return dispatch(file, config, session, request, true).dump();
    };
}
