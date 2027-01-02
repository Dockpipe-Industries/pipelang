#pragma once

#include <algorithm>
#include <cstring>
#include <pipelang/pipeview/palette.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <explorer/Model.hpp>

// The portable SDK exports one global C ABI per standalone form. Scope the
// explorer separately from the report and keep the application's single event loop.
#define PIPELANG_NATIVE_FORM_MAIN
#define PIPELANG_FORM_PORTABLE
#define main unused_form_entry
#define PIPEVIEW_SYMBOL(name) explorer_##name
namespace explorer {
namespace explorer_view { using ::explorer_view::ExplorerForm; }
#include "EmbeddedForm.inc"
#include <explorer/ModelView.hpp>
extern "C" int pipelang_wayland_run(unsigned long, PipeViewForm*) noexcept { return 1; }
}
#include "EndEmbeddedForm.inc"
#undef PIPEVIEW_SYMBOL
#undef main
#undef PIPELANG_FORM_PORTABLE
#undef PIPELANG_NATIVE_FORM_MAIN
