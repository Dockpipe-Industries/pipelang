// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "StandaloneConstants.hpp"

static_assert(headless_fixture::constants::ContactModel::Gravity == 981.0f);
static_assert(headless_fixture::constants::ContactModel::PartId == 7U);
static_assert(headless_fixture::constants::ContactModel::Title == "\"caf\303\251\"");
static_assert(headless_fixture::constants::ContactModel::Empty.empty());

int main() {
    return 0;
}
