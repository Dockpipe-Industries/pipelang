#include "Loopback.h"
#include "WebAssets.inc"
#include <httplib.h>
#include <iostream>
#include <nlohmann/json.hpp>

namespace native_app {
std::string render(int page, const std::string& data) {
    auto html = std::string(pages.at(page));
    auto slot = html.find(payloadMarker);
    if (slot == std::string::npos)
        return html;
    auto payload = nlohmann::json::parse(data).dump(-1, ' ', true);
    std::string escaped;
    for (char value : payload) {
        if (value == '<')
            escaped += "\\u003c";
        else
            escaped += value;
    }
    html.replace(slot, std::char_traits<char>::length(payloadMarker), escaped);
    return html;
}

void serve(const Route& route, const std::string& page, const RequestHandler& handler) {
    httplib::Server server;
    server.new_task_queue = [] { return new httplib::ThreadPool(1, 16); };
    server.set_payload_max_length(route.streaming ? 1024 * 1024 : 4096);
    server.set_default_headers({
        {"Cache-Control", "no-store"},
        {"Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline'; "
         "style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'"}
    });
    int port = server.bind_to_any_port("127.0.0.1");
    if (port <= 0)
        throw std::runtime_error("Cannot listen on loopback");
    const auto host = "127.0.0.1:" + std::to_string(port);
    server.Get("/", [&](const httplib::Request& request, httplib::Response& response) {
        if (request.get_header_value("Host") != host) {
            response.status = 403;
            return;
        }
        response.set_content(page, "text/html; charset=utf-8");
    });
    server.Post(".*", [&](const httplib::Request& request, httplib::Response& response) {
        if (route.endpoint.empty() || request.path != route.endpoint || request.body.empty() ||
            request.get_header_value("Host") != host ||
            request.get_header_value("Origin") != "http://" + host ||
            request.get_header_value(requestHeader) != route.action) {
            response.status = 403;
            return;
        }
        try {
            auto reply = handler(request.body);
            if (nlohmann::json::parse(reply).contains("error"))
                response.status = 400;
            response.set_content(reply, "application/json");
        } catch (const std::exception&) {
            response.status = 400;
            response.set_content(R"({"error":"Request rejected"})", "application/json");
        }
    });
    std::cout << "http://" << host << "/" << std::endl;
    if (!server.listen_after_bind())
        throw std::runtime_error("Loopback server stopped unexpectedly");
}
}
