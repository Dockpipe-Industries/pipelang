#include "Scene.h"
#include "Canvas.h"
#include "SessionForms.h"
#include <algorithm>
#include <pipelang/native_document.hpp>
#include <utility>
#include "FieldEdit.h"
#include "LogBuffer.h"
#include <nlohmann/json.hpp>

extern "C" unsigned long FormOwner();
using Value = nlohmann::json;

namespace {
struct Target {
    Rect bounds;
    int id;
};

std::string folded(std::string text) {
    for (char& ch : text)
        if (ch >= 'A' && ch <= 'Z')
            ch += 'a' - 'A';
    return text;
}
}

struct Scene : pipelang::native::JsonDocument {
    Scene() : JsonDocument(NullPolicy::AsMissing) {}

    explorer::PipeViewForm commands;
    static constexpr int controls = explorer::PipeViewForm::count;
    static_assert(controls == 25, "Check the PipeView slot bindings");

    Pixels surface;
    // Retain the two roots across events. All later handles are temporary.
    const int model = Object();
    const int document = Object();
    std::vector<Target> targets;
    std::string message, pending, typed, description;
    int focus = 0;
    int mouseX = -1;
    int mouseY = -1;
    int offset = 0;
    int line = 0;
    int depth = 0;
    Rect viewport{}, log{};
    bool waiting = false;
    bool stopped = false;
    bool failed = false;

    std::string text(int handle) const {
        const auto& value = values.at(handle);
        if (value.is_string())
            return value.get<std::string>();
        if (value.is_number_integer())
            return value.dump();
        return {};
    }

    std::string serialized(int handle) const {
        return values.at(handle).dump();
    }

    void receive(Value reply) {
        values.at(document) = std::move(reply);
    }

    void begin() {
        values.resize(document + 1);
        failed = false;
    }

    void gesture(int code) {
        const int action = pv_SessionInput(FormOwner(), this, code, focus, int(targets.size()),
                                           log.contains(mouseX, mouseY));
        if (action == -5) {
            typed = "\b";
            event(action, focus);
        } else if (action != 0) {
            event(action);
        }
    }

    int invoke(int slot) {
        if (slot <= 0 || slot >= controls)
            return slot;
        if (explorer::explorer_FormKind(slot) == 1)
            return slot;
        if (!explorer::explorer_FormChange(&commands, slot, 0))
            return commands.model.snapshot().Intent;
        failed = true;
        return 0;
    }

    void event(int action, int detail = 0) {
        begin();
        if (app_Workbench(FormOwner(), this, this, model, document, invoke(action), detail) || failed) {
            message = "Unable to process this input";
            pending.clear();
            waiting = false;
        }
    }
};

int UiTarget(Scene* ui, int index, int hit) {
    const auto& target = ui->targets.at(index);
    if (hit == 1 && !target.bounds.contains(ui->mouseX, ui->mouseY))
        return 0;
    return target.id;
}

void UiShift(Scene* ui, int distance) {
    auto& offset = ui->log.contains(ui->mouseX, ui->mouseY) ? ui->line : ui->offset;
    offset += distance;
}

static int formText(Scene* ui, int id, int value) {
    char text[8192]{};
    if (explorer::explorer_FormText(&ui->commands, id, value, text, sizeof(text)))
        ui->failed = true;
    return ui->put(text);
}

int UiCaption(Scene* ui, int id) {
    return formText(ui, id, 0);
}

int UiFieldText(Scene* ui, int id) {
    return formText(ui, id, 1);
}

void UiWriteField(Scene* ui, int id, int value) {
    if (!ui->commands.model.Edit(id, ui->text(value)).is_success())
        ui->failed = true;
    ui->offset = 0;
}

void UiPresent(Scene* ui, int title, int summary, int evidence) {
    if (!ui->commands.model.Present(ui->text(title), ui->text(summary), ui->text(evidence)).is_success())
        ui->failed = true;
}

int UiContains(Scene* ui, int value, int query) {
    return folded(ui->text(value)).find(folded(ui->text(query))) != std::string::npos;
}

void UiSend(Scene* ui, int request) {
    if (ui->waiting || ui->stopped || ui->failed)
        return;
    ui->pending = ui->serialized(request);
    ui->waiting = true;
}

void UiMessage(Scene* ui, int message) {
    ui->message = ui->text(message);
}

void UiEdit(Scene* ui, int id, int limit) {
    auto text = ui->text(UiFieldText(ui, id));
    const int status = pv_SessionEdit(FormOwner(), &text, &ui->typed, limit);
    if (status == 0)
        UiWriteField(ui, id, ui->put(std::move(text)));
    else if (status != 1)
        ui->failed = true;
}

void UiFocus(Scene* ui, int id) {
    ui->focus = id;
    ui->line = 0;
}

void UiOverlay(Scene* ui) {
    ui->targets.clear();
}

int UiDifference(int left, int right) {
    return left - right;
}

int UiRatio(int value, int divisor) {
    return divisor > 0 ? value / divisor : 0;
}

int UiCall(Scene* ui, int method, int first, int second) {
    static constexpr auto entries = std::array{app_WorkbenchData, app_WorkbenchQueue, app_WorkbenchLog, app_WorkbenchList};
    if (method < 0 || method >= int(entries.size()) || ui->depth > 5) {
        ui->failed = true;
        return 0;
    }
    ++ui->depth;
    int result = entries[method](FormOwner(), ui, ui, ui->model, ui->document, first, second);
    --ui->depth;
    if (result < 0)
        ui->failed = true;
    return std::max(0, result);
}

int UiStatus(Scene* ui) {
    return ui->put(ui->message);
}

void UiResetScroll(Scene* ui) {
    ui->offset = 0;
    ui->line = 0;
}

void UiPanel(Scene* ui, int x, int y, int width, int height, int role) {
    KitCanvas canvas{ui->surface, {x, y, width, height}};
    ui->surface.check(kit_Panel(FormOwner(), &canvas, width, height, 14, role));
}

void UiLabel(Scene* ui, int x, int y, int width, int size, int face, int ink, int value) {
    KitCanvas canvas{ui->surface, {x, y, width, size + 5}};
    canvas.captions[0] = ui->text(value);
    KitCaption(&canvas, 0, 0, 0, width, size, face, ink, 0);
}

void UiButton(Scene* ui, int id, int x, int y, int width, int style, int label, int active) {
    Rect bounds{x, y, width, 36};
    KitCanvas canvas{ui->surface, bounds};
    canvas.captions[0] = ui->text(label);
    ui->surface.check(kit_Control(FormOwner(), &canvas, width, 36, style, active,
                                  bounds.contains(ui->mouseX, ui->mouseY), id == ui->focus));
    ui->targets.push_back({bounds, id});
}

void UiTree(Scene* ui, int id, int x, int y, int width, int label, int detail, int branch, int active, int tone) {
    Rect bounds{x, y, width, 34};
    KitCanvas canvas{ui->surface, bounds};
    canvas.captions[0] = ui->text(label);
    const int trailing = branch ? 0 : 125;
    ui->surface.check(kit_TreeGrid(FormOwner(), &canvas, width - trailing, 34, 0, branch,
                                  active, bounds.contains(ui->mouseX, ui->mouseY), id == ui->focus));
    if (!branch) {
        canvas.captions[1] = ui->text(detail);
        canvas.colors[2] = tone;
        KitCaption(&canvas, 1, width - trailing, 10, trailing - 8, 12, 1, 2, 1);
    }
    ui->targets.push_back({bounds, id});
}

int UiScroll(Scene* ui, int x, int y, int width, int height, int count, int pitch) {
    ui->viewport = {x, y, width, height};
    ui->offset = std::clamp(ui->offset, 0, std::max(0, count - height / pitch));
    return ui->offset;
}

int KitMetric(KitCanvas* canvas, int row, int column) {
    return canvas->metric(row, column);
}

void KitEmit(KitCanvas* canvas, int row, int kind) {
    canvas->emitLine(row, kind);
}

void UiLog(Scene* ui, int x, int y, int width, int height, int before, int after, int compare) {
    ui->log = {x, y, width, height};
    const auto current = ui->text(after);
    const auto previous = compare ? ui->text(before) : std::string{};
    LogBuffer buffer{ui->surface, ui->log, ui->line, current, previous};
    buffer.draw(ui->log, compare, 0);
}

SessionView::SessionView(const std::string& filter) : ui(std::make_unique<Scene>()) {
    ui->typed = filter;
    ui->event(-1);
}

SessionView::~SessionView() = default;

void SessionView::receive(const std::string& json) {
    auto next = Value::parse(json, nullptr, false);
    if (!next.is_object() || next.contains("error")) {
        fail(next.is_object() && next["error"].is_string() ? next["error"].get<std::string>() : "Invalid response");
        return;
    }
    ui->waiting = false;
    ui->receive(std::move(next));
    ui->event(-2);
}

void SessionView::fail(const std::string& reason) {
    ui->waiting = false;
    ui->pending.clear();
    ui->event(-3);
    ui->message = reason;
}

void SessionView::stop() {
    ui->stopped = true;
    ui->pending.clear();
}

const Pixels& SessionView::paint(int width, int height, int scale) {
    ui->surface.begin(FormOwner(), std::max(width, 560), std::max(height, 540), scale);
    ui->targets.clear();
    ui->begin();
    if (app_WorkbenchLayout(FormOwner(), ui.get(), ui.get(), ui->model, ui->document,
                            ui->surface.clip.w, ui->surface.clip.h) ||
        ui->surface.error || ui->failed)
        throw std::runtime_error("PipeView scene layout failed");
    return ui->surface;
}

void SessionView::pointer(int x, int y, bool pressed) {
    ui->mouseX = x;
    ui->mouseY = y;
    if (pressed)
        ui->gesture(1);
}

void SessionView::scroll(int delta) {
    if (delta)
        ui->gesture(delta > 0 ? 2 : -2);
}

void SessionView::key(int code) {
    if (code != 1 && code != 2 && code != -2)
        ui->gesture(code);
}

void SessionView::input(const std::string& text) {
    ui->typed = text;
    ui->event(-5, ui->focus);
}

std::string SessionView::request() {
    return std::exchange(ui->pending, {});
}

std::string SessionView::description() const {
    return ui->message + "\n" + ui->description;
}

bool SessionView::busy() const {
    return ui->waiting;
}

void UiDescribe(Scene* ui, int label) {
    ui->description = ui->text(label);
}
