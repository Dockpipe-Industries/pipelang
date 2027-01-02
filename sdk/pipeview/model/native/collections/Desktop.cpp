#include "Screen.h"
#include "Scene.h"
#include "Collection.h"
#include "Document.h"
#include <filesystem>
#include <future>
#include <iostream>
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "NavigationKey.h"
#ifdef PIPEVIEW_DESKTOP_AUTOMATION
#include "MatrixDriver.h"
#endif

namespace {
int desktop(const std::string& config, const std::string& widget) {
    const bool compact = !widget.empty() && widget != projection().session;
    const bool streaming = widget == projection().session;
    const auto action = compact ? projection().widgets.at(widget) : projection().load;
    Screen report(config);
    std::unique_ptr<SessionView> scene;
    native_app::Session session;
    std::string snapshot;
    if (streaming) {
        scene = std::make_unique<SessionView>("");
        session = native_app::openSession(config);
    } else {
        report.load(native_app::invoke(config, action, "", false, &snapshot).second);
    }
    if (SDL_Init(SDL_INIT_VIDEO))
        throw std::runtime_error(SDL_GetError());
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow(projection().title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                         compact ? 370 : 1180, compact ? 270 : 740, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI), SDL_DestroyWindow);
    if (!window)
        throw std::runtime_error(SDL_GetError());
    SDL_SetWindowMinimumSize(window.get(), compact ? 220 : 560, compact ? 110 : 540);
    SDL_StartTextInput();
    bool dirty = true;
    std::future<std::string> task;
    for (;;) {
        if (task.valid() && task.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                auto response = task.get();
                if (scene)
                    scene->receive(response);
                else
                    report.load(response);
            } catch (const std::exception& error) {
                if (scene)
                    scene->fail(error.what());
                else
                    report.failed(error.what());
            }
            dirty = true;
        }
        if (scene && !task.valid()) {
            auto request = scene->request();
            if (!request.empty())
                task = std::async(std::launch::async, [&, request] { return session(request); });
        }
        if (dirty) {
            int width, height;
            SDL_GetWindowSize(window.get(), &width, &height);
            auto* target = SDL_GetWindowSurface(window.get());
            if (!target)
                throw std::runtime_error(SDL_GetError());
            const int density = target->w > width ? 2 : 1;
            const auto& buffer = scene ? scene->paint(width, height, density) : report.paint(width, height, density);
            std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> source(
                SDL_CreateRGBSurfaceWithFormatFrom(const_cast<Ink*>(buffer.pixels.data()), buffer.width,
                    buffer.height, 32, buffer.width * 4, SDL_PIXELFORMAT_ARGB8888), SDL_FreeSurface);
            if (!source || SDL_BlitScaled(source.get(), nullptr, target, nullptr) || SDL_UpdateWindowSurface(window.get()))
                throw std::runtime_error(SDL_GetError());
#ifdef PIPEVIEW_DESKTOP_AUTOMATION
            if (compact)
                return captureActivity(report, window.get(), widget);
            if (scene && sessionCheck(*scene, window.get(), task.valid()))
                return 0;
            if (!scene && matrixCheck(report, window.get(), task.valid()))
                return 0;
#endif
            dirty = false;
        }
        SDL_Event event{};
        if (!SDL_WaitEventTimeout(&event, task.valid() ? 30 : 500))
            continue;
        if (scene) {
            if (event.type == SDL_QUIT) {
                if (!scene->busy())
                    return 0;
                scene->key(27);
            } else if (event.type == SDL_MOUSEMOTION) {
                scene->pointer(event.motion.x, event.motion.y, false);
            } else if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) {
                scene->pointer(event.button.x, event.button.y, true);
            } else if (event.type == SDL_MOUSEWHEEL) {
                scene->scroll(-event.wheel.y);
            } else if (event.type == SDL_TEXTINPUT) {
                scene->input(event.text.text);
            } else if (event.type == SDL_KEYDOWN) {
                const auto key = pipeview::navigation::translate(event.key.keysym.sym, event.key.keysym.mod);
                if (key == SDLK_UP || key == SDLK_DOWN)
                    scene->scroll(key == SDLK_UP ? -1 : 1);
                else
                    scene->key(key);
            }
            dirty = true;
            continue;
        }
        switch (event.type) {
        case SDL_QUIT:
            return 0;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_LEAVE)
                report.pointer(-1, -1, false);
            break;
        case SDL_MOUSEMOTION:
            report.pointer(event.motion.x, event.motion.y, false);
            break;
        case SDL_MOUSEBUTTONDOWN:
            if (event.button.button == SDL_BUTTON_LEFT)
                report.pointer(event.button.x, event.button.y, true);
            break;
        case SDL_MOUSEWHEEL:
            if (SDL_GetModState() & KMOD_SHIFT)
                report.scroll(-30 * event.wheel.y, 0);
            else
                report.scroll(-30 * event.wheel.x, -34 * event.wheel.y);
            break;
        case SDL_TEXTINPUT:
            report.input(event.text.text);
            break;
        case SDL_KEYDOWN:
            report.key(pipeview::navigation::translate(event.key.keysym.sym, event.key.keysym.mod));
            break;
        default:
            continue;
        }
        dirty = true;
        auto action = report.intent();
        if (action == "copy")
            SDL_SetClipboardText(report.evidence().c_str());
        else if (!task.valid() && (action == projection().execute || action == projection().load)) {
            task = std::async(std::launch::async, [&, action] {
                return native_app::invoke(config, action, "", action == projection().execute, &snapshot).second;
            });
        }
    }
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 2 && argc != 3) {
        std::cerr << "Expected a project configuration path\n";
        return 2;
    }
    const auto path = std::filesystem::path(argv[argc - 1]).u8string();
    std::string widget;
    if (argc == 3) {
        widget = std::filesystem::path(argv[1]).u8string();
        if (widget != projection().session && !projection().widgets.count(widget))
            return 2;
    }
    return runPipeView([&] { return desktop(path, widget); });
}
