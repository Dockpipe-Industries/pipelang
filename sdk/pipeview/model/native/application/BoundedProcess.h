#pragma once
#include <filesystem>
#include "Request.h"
#include "Completion.h"

namespace native_app {
namespace fs = std::filesystem;
Completion execute(const fs::path&, const Request&);
}
