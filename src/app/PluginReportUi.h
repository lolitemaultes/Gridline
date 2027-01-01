// Gridline - the Performance window's Plugins tab and the live plugin report (K-473 S4).
#pragma once
#include "../core/Json.h"
#include "../host/PluginReport.h"

namespace gl {
class App;
namespace pluginreportui {
// The report of the running engine with live CPU readings (hosted plugins: their own timing; built-in
// ones while the engine's counters run: the Performance window or the mixer open).
host::report::Report live(App& a);
Json liveJson(App& a);
// The tab's body: a sortable table, the whole delay, Copy as text, Save as JSON. `compact`: the
// Tracker's narrow panel (plugin, CPU, peak, latency).
void drawTab(App& a, bool compact);
// dev-input "pluginreport": the live report on stdout.
void devReport(App& a, int frame);
}  // namespace pluginreportui
}  // namespace gl
