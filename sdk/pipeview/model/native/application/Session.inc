// Only the application session document survives successful requests.
// The scratch scope and its arena indices always expire at return.
using Handler = int (*)(unsigned long, Document*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;
#include "Handlers.inc"

int AppCall(Document* doc, const char* name, int a, int b, int c) {
    auto found = handlers.find(name);
    if (found == handlers.end() || doc->depth >= 16 || ++doc->calls > 4096) {
        doc->failed = true;
        return 0;
    }
    if (!doc->scope)
        doc->scope = doc->Object();
    ++doc->depth;
    int result = found->second(owner(), doc, doc, doc->scope, a, b, c);
    --doc->depth;
    if (result < 0)
        doc->failed = true;
    return doc->failed ? 0 : result;
}

int AppUnchanged(Document* doc) {
    try {
        return readFile(doc->file) == doc->values.at(1);
    } catch (const std::exception&) {
        return 0;
    }
}

int AppOpen(Document* doc, const char* suffix, const char* filename, int write) {
    try {
        auto directory = doc->file;
        directory += suffix;
        doc->storage = directory / filename;
        if (fs::is_symlink(directory) || fs::is_symlink(doc->storage))
            return 0;
        if (write) {
            fs::create_directory(directory);
            auto writer = directory / "writer";
            if (!fs::create_directory(writer))
                return 0;
            doc->lock = writer;
        }
        if (!fs::exists(doc->storage))
            return doc->Object();
        auto value = readFile(doc->storage);
        if (!value.is_object() || value.empty())
            return 0;
        return doc->put(std::move(value));
    } catch (const std::exception&) {
        return 0;
    }
}

int AppSave(Document* doc, int index) {
    if (doc->failed || doc->lock.empty())
        return 0;
    try {
        auto text = doc->values.at(index).dump(-1, ' ', false, Json::error_handler_t::replace);
        if (text.size() > 24 * 1024 * 1024)
            return 0;
        auto temporary = doc->lock / "next";
        if (!fs::is_directory(fs::symlink_status(doc->lock)) || fs::exists(temporary) || fs::is_symlink(temporary))
            return 0;
        std::ofstream output(temporary, std::ios::binary);
        output << text;
        output.close();
        if (!output)
            return 0;
        fs::rename(temporary, doc->storage);
        return 1;
    } catch (const std::exception&) {
        return 0;
    }
}

int AppTime(Document* doc) {
    using namespace std::chrono;
    doc->start = steady_clock::now();
    return doc->put(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

int AppElapsed(Document* doc) {
    using namespace std::chrono;
    return doc->put(duration_cast<milliseconds>(steady_clock::now() - doc->start).count());
}

static Json dispatch(const fs::path& file,
    const Json& config,
    Json& session,
    const std::string& line,
    bool allowProcess) {
    if (line.size() > 1024 * 1024)
        return {{"error", "Request exceeds 1 MiB"}};
    Json request;
    try {
        request = Json::parse(line, checkDepth, false);
    } catch (const std::length_error& error) {
        return {{"error", error.what()}};
    }

    if (!request.is_object())
        return {{"error", "Expected a JSON object"}};
    Document doc;
    doc.directory = file.parent_path();
    doc.file = file;
    doc.mayExecute = allowProcess;
    doc.remaining = 16;
    int root = doc.put(config);
    int input = doc.put(std::move(request));
    doc.scope = doc.Object();
    const int staged = doc.put(session);
    int result = sessionEntry(owner(), &doc, &doc, doc.scope, staged, root, input);
    if (result || doc.failed || doc.response.empty()) {
        std::string message = "Request rejected (" + std::to_string(result) + ")";
        if (result == 10)
            message = "Revision changed. Reload configuration.";
        return {{"error", message}};
    }
    auto response = Json::parse(doc.response);
    session = std::move(doc.values.at(staged));
    return response;
}

static int runSession(const fs::path& file, const Json& config) {
    Json session = Json::object();
    while (std::cin.peek() != std::char_traits<char>::eof()) {
        std::string line;
        for (char c; std::cin.get(c) && c != '\n';) {
            if (line.size() >= 1024 * 1024)
                return 2;
            line += c;
        }
        std::cout << dispatch(file, config, session, line, true) << std::endl;
    }
    return 0;
}
