// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <nlohmann/json.hpp>
#include "styles.hpp"
#include <string>
#include <vector>

namespace pipelang::model_view {
using Json = nlohmann::json;
inline constexpr std::size_t messageByteLimit = 1U << 20;
inline constexpr const char *styleDescriptorProtocol = "pipelang.native-style-descriptor.v1";
struct Binding {
    std::string expression;
    std::string sourceExpression;
    std::string type;
    std::string identity;
};
struct Action {
    std::string method;
    std::string returnType;
    std::string payloadType;
    bool asynchronous = false;
    bool cancellation = false;
    std::vector<bool> cancellationParameters;
};
struct Node {
    std::string kind;
    std::string identity;
    std::string label;
    std::string enabledExpression = "true";
    std::string enabledSource = "true";
    Binding value;
    Action action;
    bool sensitive = false;
    bool secondary = false;
    int maxLength = 40;
    std::string target;
    std::string description;
    int width = 0;
    int height = 0;
    std::vector<Node> children;
};
struct FormTheme {
    styles::ResolvedStyle light;
    styles::ResolvedStyle dark;
};
struct View {
    std::string name;
    std::string model;
    std::string nameSpace;
    std::string modelHeader;
    Node root;
    std::optional<styles::ResolvedStyle> style;
    std::optional<FormTheme> theme;
};
Json styleDescriptor(const View &view);
Json compile(const Json &request);
/// Lower a resolved button to standalone drawing and typed input operations.
std::string emitButton(const View &view, const std::string &backend, const Json &manifest);
/// Emit an ordinary PipeLang binding for an admitted HTML button.
std::string emitHtmlSource(const View &view);
std::string emit(const View &view);
Json decode(const std::string &input);
}
