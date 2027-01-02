#pragma once
#include "PixelStorage.h"
#include <string>

namespace pipelang::native { class JsonDocument; }
struct Scene;
extern "C" {
int pv_SessionInput(unsigned long, Scene*, int, int, int, int) noexcept;
int UiTarget(Scene* ui, int index, int hit);
void UiShift(Scene* ui, int distance);
int UiCaption(Scene* ui, int id);
void UiPresent(Scene* ui, int title, int summary, int evidence);
int UiStatus(Scene* ui);
void UiResetScroll(Scene* ui);
int UiContains(Scene* ui, int value, int query);
void UiSend(Scene* ui, int request);
void UiMessage(Scene* ui, int message);
void UiDescribe(Scene* ui, int label);
int UiFieldText(Scene* ui, int id);
void UiWriteField(Scene* ui, int id, int value);
void UiEdit(Scene* ui, int id, int limit);
void UiFocus(Scene* ui, int id);
void UiOverlay(Scene* ui);
void UiPanel(Scene* ui, int x, int y, int width, int height, int role);
void UiLabel(Scene* ui, int x, int y, int width, int size, int face, int ink, int value);
void UiButton(Scene* ui, int id, int x, int y, int width, int style, int label, int active);
void UiTree(Scene* ui, int id, int x, int y, int width, int label, int detail, int branch, int active, int tone);
void UiLog(Scene* ui, int x, int y, int width, int height, int before, int after, int compare);
int UiScroll(Scene* ui, int x, int y, int width, int height, int count, int pitch);
int UiDifference(int left, int right);
int UiRatio(int value, int divisor);
int UiCall(Scene* ui, int method, int first, int second);
int app_Workbench(unsigned long, Scene*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;
int app_WorkbenchData(unsigned long, Scene*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;
int app_WorkbenchQueue(unsigned long, Scene*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;
int app_WorkbenchLayout(unsigned long, Scene*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;
int app_WorkbenchLog(unsigned long, Scene*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;
int app_WorkbenchList(unsigned long, Scene*, pipelang::native::JsonDocument*, int, int, int, int) noexcept;
}

class SessionView {
public:
    explicit SessionView(const std::string& filter);
    ~SessionView();
    void receive(const std::string& json);
    void fail(const std::string& reason);
    const Pixels& paint(int width, int height, int scale);
    void pointer(int x, int y, bool pressed);
    void scroll(int delta);
    void key(int code);
    void input(const std::string& text);
    std::string request();
    std::string description() const;
    bool busy() const;
    void stop();
private:
    std::unique_ptr<Scene> ui;
};
