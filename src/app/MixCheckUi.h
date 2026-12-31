// Gridline — Mix check: the window (engine/MixCheck.h measures).
#pragma once
#include <string>

namespace gl {
class App;

namespace mixcheckui {
void draw(App& a);    // every frame: the window while App::showMixCheck, and the end of a measurement
void shutdown(const App* a = nullptr);  // a running measurement (of `a`; null: any) is cancelled and joined
// Dev and tests: "measure", "wide", "narrow", "advanced", "main", "open <n>", "intended <n>", "report".
void dev(App& a, const std::string& what);
}  // namespace mixcheckui
}  // namespace gl
