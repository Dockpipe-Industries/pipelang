// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../support/support.hpp"
#include <algorithm>
#include <iostream>

namespace {
using namespace pipelang::tools;

constexpr std::size_t maximumBytes = 1U << 20;
constexpr std::size_t maximumEntries = 4096;

std::string portablePath(const fs::path& path)
{
    const auto encoded = path.generic_u8string();
    return {reinterpret_cast<const char*>(encoded.data()), encoded.size()};
}

Json inspect(const fs::path& path, const fs::path& root)
{
    regularFile(path);
    const auto size = fs::file_size(path);
    const auto modified = fs::last_write_time(path);
    const auto digest = fileHash(path);
    require(size == fs::file_size(path) && modified == fs::last_write_time(path),
        "file changed during inventory");
    return {{"source", portablePath(path)}, {"relative", portablePath(path.lexically_relative(root))},
        {"size", size}, {"sha256", digest}};
}

Json inventory(const fs::path& root, bool recursive)
{
    require(!symbolicPath(root) && fs::is_directory(root), "expected a directory");
    std::vector<fs::path> paths;
    std::size_t count = 0;
    for (fs::recursive_directory_iterator item(root), end; item != end; ++item) {
        require(++count <= maximumEntries && item.depth() < 64, "directory inventory limit");
        require(!symbolicPath(item->path()), "refusing symbolic entry");
        if (item->is_directory()) {
            if (!recursive)
                item.disable_recursion_pending();
            continue;
        }
        regularFile(item->path());
        paths.push_back(item->path());
    }
    std::sort(paths.begin(), paths.end());
    Json files = Json::array();
    for (const auto& path : paths)
        files.push_back(inspect(path, root));
    return {{"files", files}};
}

void omitNullMembers(Json& node)
{
    if (node.is_object()) {
        for (auto it = node.begin(); it != node.end();) {
            if (it->is_null()) {
                it = node.erase(it);
            } else {
                omitNullMembers(*it);
                ++it;
            }
        }
    } else if (node.is_array()) {
        for (auto& child : node)
            omitNullMembers(child);
    }
}

#ifdef _WIN32
using Argument = wchar_t;
#else
using Argument = char;
#endif

void run(int argc, Argument** argv)
{
    require(argc == 3, "expected files|tree|inspect|compact-json|json-sha256 and an absolute path");
    const std::string operation = portablePath(argv[1]);
    const fs::path path(argv[2]);
    require(path.is_absolute() && !symbolicPath(path), "expected absolute nonsymbolic path");
    Json result;
    if (operation == "files" || operation == "tree") {
        result = inventory(fs::canonical(path), operation == "tree");
    } else if (operation == "inspect") {
        result = inspect(path, path.parent_path());
    } else {
        require(operation == "compact-json" || operation == "json-sha256", "unknown data operation");
        result = parseJson(readFile(path, maximumBytes), maximumBytes);
        omitNullMembers(result);
    }
    const auto encoded = result.dump(-1, ' ', true);
    if (operation == "json-sha256") {
        std::cout << sha256(encoded);
    } else {
        require(encoded.size() <= maximumBytes, "data output exceeds limit");
        std::cout << encoded;
    }
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    try {
        run(argc, argv);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
