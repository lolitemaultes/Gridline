// Gridline - K-472 V3: the live copy's view sidecar, app side (core/SessionView.h holds the data and the file).
// capture() reads the view from the app (UI thread); forRescue skips everything that asks Dear ImGui (the fork
// rescue's child reads only App memory and keeps those parts from the last capture). apply() puts a recovered
// view back: the layout, the windows, selections (only those that still exist), scroll and zoom, the Tracker
// page and cursor, and the transport's mode, position and loop.
#pragma once
#include "../core/SessionView.h"

namespace gl {
class App;
}

namespace gl::sessionviewui {

sessionview::SessionView capture(App& a, int64_t nowUtc, const sessionview::SessionView* last = nullptr, bool forRescue = false);
void apply(App& a, const sessionview::SessionView& v);

}  // namespace gl::sessionviewui
