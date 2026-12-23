// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "OwnedFd.hpp"
#include <sys/stat.h>
#include <string>
#include <vector>

namespace pipelang::workspace {
class WorkspacePath final {
public:
    static std::vector<std::string> components(const std::string& relative, bool allowRoot = false);
    static OwnedFd openAbsoluteDirectory(const std::string& absolute);
    static std::string identity(const Metadata& info);
    static bool sameFile(const Metadata& left, const Metadata& right);
    static bool unchanged(const Metadata& left, const Metadata& right);
    static Metadata metadata(Descriptor file);
    static std::string revision(const Metadata& info);
    static void validateText(const std::string& text);
};
}
