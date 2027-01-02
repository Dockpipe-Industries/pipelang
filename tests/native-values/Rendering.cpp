// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Collection.h"
#include "Screen.h"
#include "NavigationKey.h"
#include <nlohmann/json.hpp>
#include <climits>
#include <stdexcept>

namespace {
void require(bool condition, const char* reason) {
    if (!condition)
        throw std::runtime_error(reason);
}

void verifySpans(unsigned long owner) {
    Pixels surface;
    surface.begin(owner, 4, 2, 1);
    PVStore(&surface, -2, 0, 4, 1);
    PVStore(&surface, 2, 0, INT_MAX, 2);
    require(surface.pixels == std::vector<Ink>{
        0xff000001, 0xff000001, 0xff000002, 0xff000002, 0, 0, 0, 0
    }, "partial stores must clip to one row");

    const auto before = surface.pixels;
    require(PVBand(&surface, 0, 0, 4, 2, 0, 0, 1, 2, 3, 4, 1, 0, 0, 4, 2) == 0,
        "zero snap must succeed");
    require(surface.pixels == before, "zero snap must preserve pixels");

    require(pv_Span(owner, &surface, -1, 1, 512, 0, 0, 512, 0, 0xffffff, 1) == 0,
        "gradient span failed");
    for (int i = 4; i < 8; ++i)
        require(surface.pixels[i] >> 24 == 255, "clipped gradient lost a pixel");
}

void verifyReportNavigation() {
    using namespace pipeview::navigation;
    static_assert(translate(SDLK_TAB, KMOD_NONE) == 9);
    static_assert(translate(SDLK_TAB, KMOD_LSHIFT) == -9);
    static_assert(translate(SDLK_TAB, KMOD_RSHIFT) == -9);
    static_assert(translate(SDLK_RETURN, KMOD_SHIFT) == SDLK_RETURN);

    Screen report("project");
    const auto& fields = projection().fields;
    const nlohmann::json data = {
        {"schema", 1}, {fields[0], "Navigation"}, {fields[1], nlohmann::json::array()}
    };
    report.load(data.dump());

    const auto paint = [&] { return report.paint(1200, 800, 1).pixels; };
    const auto initial = paint();
    report.key(translate(SDLK_TAB, KMOD_NONE));
    const auto first = paint();
    require(first != initial, "Tab must focus the first control");

    report.key(translate(SDLK_TAB, KMOD_LSHIFT));
    const auto last = paint();
    require(last != first && last != initial, "Shift+Tab must wrap to the last control");

    // Embedded hosts pass signed navigation codes directly.
    report.key(9);
    require(paint() == first, "forward wrap did not restore first focus");
    report.key(9);
    require(paint() != first, "Tab did not advance focus");
    report.key(-9);
    require(paint() == first, "embedded reverse Tab did not restore first focus");
}

int verifyRendering() {
    verifyReportNavigation();

    Screen screen("project");
    const auto& fields = projection().fields;
    nlohmann::json report = {
        {"schema", 1}, {fields[0], "First"}, {fields[1], nlohmann::json::array()},
        {"heading", "Original"}, {"emptyCaption", "Empty"}
    };
    screen.load(report.dump());
    const auto before = screen.summary();
    require(before == "Original\nEmpty", "missing initial report");
    report[fields[0]] = "Second";
    report["heading"] = "Changed";
    report["emptyCaption"] = 3;
    bool rejected = false;
    try {
        screen.load(report.dump());
    } catch (const nlohmann::json::type_error&) {
        rejected = true;
    }
    require(rejected && screen.summary() == before, "invalid report changed the screen");
    verifySpans(screen.paint(800, 600, 1).owner);
    return 0;
}
}

int main() {
    return runPipeView(verifyRendering);
}
