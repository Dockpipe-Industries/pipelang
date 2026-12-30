#pragma once
#include <string>
#include <functional>
#include <utility>

namespace pipelang::native { class JsonDocument; }
struct Document;
extern "C" {
int AppRead(Document*, int);
int AppAbsolute(Document*, int);
int app_Arguments(unsigned long, Document*, pipelang::native::JsonDocument*, int) noexcept;
int AppValidArguments(Document*, int);
int AppProcess(Document*, int, int, int);
void AppRoute(Document*, int, const char*, const char*, int);
void AppPublish(Document*, int);
int AppVisit(Document*, int, int);
int AppCall(Document*, const char*, int, int, int);
int AppUnchanged(Document*);
int AppOpen(Document*, const char*, const char*, int);
int AppSave(Document*, int);
int AppTime(Document*);
int AppElapsed(Document*);
int app_Application(unsigned long, Document*, pipelang::native::JsonDocument*, int, int, int) noexcept;
int app_Observation(unsigned long, pipelang::native::JsonDocument*, int, int, int) noexcept;
}
namespace native_app {
using Session = std::function<std::string(const std::string&)>;
Session openSession(const std::string& path);
std::pair<int, std::string> invoke(const std::string& path, const std::string& action,
                                   const std::string& argument, bool allowProcess, std::string* snapshot = nullptr);
}
