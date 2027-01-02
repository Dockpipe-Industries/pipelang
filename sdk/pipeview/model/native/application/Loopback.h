#pragma once

#include <functional>
#include <string>

namespace native_app {
struct Route {
    int page = 0;
    std::string endpoint;
    std::string action;
    int streaming = 0;
};

using RequestHandler = std::function<std::string(const std::string&)>;
std::string render(int page, const std::string& data);
void serve(const Route& route, const std::string& page, const RequestHandler& handler);
}
