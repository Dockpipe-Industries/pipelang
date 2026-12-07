// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "manifest.hpp"
#include "../model-compiler/ScopedResourceBudget.hpp"
namespace pipelang::tools {
models::ScopedResourceBudget selectResourceBudget(const fs::path& path);
Json resourceBudgetReceipt(const models::ResourceBudget& budget = models::resourceBudget());
void verifyResourceBudgetUnchanged();
}
