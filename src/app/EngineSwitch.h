// Gridline - K-518 (user approved 2026-12-10): the one engine switch look for editors that draw their own (a dim "Engine"
// caption, then the older engine | the reference engine), until every engine switch moves to the plugin
// header (pui::choiceSwitch). `ref` is the reference engine's side (the parameter's value 1).
#pragma once
#include "App.h"
#include "DuskGridUi.h"
#include "PluginUI.h"

namespace gl {
void modEngineSwitch(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, bool ref,
                     const char* refHint, const char* legHint, bool caption = true, const char* oldLabel = "Legacy",
                     const char* refLabel = "Reference");
}  // namespace gl
