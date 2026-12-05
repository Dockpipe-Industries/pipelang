// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Model.hpp"
#include "TlsTransport.hpp"
#include "json.hpp"

#include <charconv>
#include <chrono>
#include <iostream>
#include <memory>
#include <string_view>
#include <thread>
#include <unistd.h>

namespace {

using nlohmann::json;
using namespace pipelang::model;
using namespace widget_api::source::Fixture::Widgets;

pipeserve::HttpResponse response(int status, std::string mediaType, std::string body) {
    return {status, std::move(mediaType), ByteBuffer::FromUtf8(body)};
}

class WidgetApplication final : public pipeserve::IHttpApplication {
public:
    Result<pipeserve::HttpResponse> Handle(pipeserve::HttpRequest request) override {
        return Result<pipeserve::HttpResponse>::Success(update(request));
    }

private:
    pipeserve::HttpResponse update(const pipeserve::HttpRequest& request) {
        constexpr std::string_view prefix = "/widgets/";
        const auto reject = [] { return response(400, "text/plain", ""); };
        auto target = std::string_view(request.path);
        if (request.method != "PUT" || !target.starts_with(prefix))
            return reject();

        const auto mediaType = request.headers.tryGet("content-type");
        if (!mediaType.has_value() || mediaType.value() != "application/json")
            return reject();

        target.remove_prefix(prefix.size());
        const auto queryStart = target.find('?');
        const auto idText = target.substr(0, queryStart);
        std::int64_t id = 0;
        const auto parsed = std::from_chars(idText.begin(), idText.end(), id);
        if (parsed.ec != std::errc{} || parsed.ptr != idText.end())
            return reject();

        Optional<bool> expand;
        if (queryStart != std::string_view::npos) {
            const auto query = target.substr(queryStart + 1);
            if (query == "expand=true") {
                expand = Optional<bool>::Some(true);
            } else if (query == "expand=false") {
                expand = Optional<bool>::Some(false);
            } else {
                return reject();
            }
        }

        json body;
        try {
            body = json::parse(request.body.decodeUtf8(), nullptr, false);
        } catch (const ExecutionFailure&) {
            return reject();
        }
        if (!body.is_object() || body.size() != 2 || !body.contains("title") || !body.contains("note")
                || !body.at("title").is_string() || !(body.at("note").is_null() || body.at("note").is_string()))
            return reject();

        if (id != 7) {
            const WidgetError missing{"Widget does not exist."};
            return response(404, "application/json", json{{"message", missing.message}}.dump());
        }

        WidgetDetails details{body.at("title").get<std::string>()};
        if (body.at("note").is_string())
            details.note = Optional<std::string>::Some(body.at("note").get<std::string>());
        const auto widget = api_.UpdateWidget(id, expand, std::move(details));
        json note;
        if (widget.details.note.has_value())
            note = widget.details.note.value();
        const json result{{"id", widget.id}, {"expanded", widget.expanded},
                          {"details", {{"title", widget.details.title}, {"note", std::move(note)}}}};
        return response(200, "application/json", result.dump());
    }

    WidgetApi api_;
};

}

int main(int argc, char** argv) {
    if (argc != 5)
        return 2;
    // Bound an abandoned fixture even when its parent is forcibly terminated.
    ::alarm(30);
    try {
        pipeserve::TlsConfiguration configuration;
        configuration.port = 0;
        configuration.certificateFile = argv[1];
        configuration.privateKeyFile = argv[2];
        configuration.clientAuthorityFile = argv[3];
        auto transport = std::make_shared<pipeserve::TlsTransport>(configuration);
        auto grants = List<std::string>::Empty();
        grants.add(argv[4]);
        pipeserve::Server server(transport, std::make_shared<WidgetApplication>(), grants);
        std::cout << transport->port() << std::endl;
        for (int request = 0; request < 5; ++request) {
            auto task = server.ProcessNext(CancellationToken{});
            while (!task.completed()) {
                server.poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "widget fixture: " << error.what() << '\n';
        return 1;
    }
}
