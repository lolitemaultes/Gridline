// Gridline - K-476 M3: touch to link, and the "next control moved" step macro learn shares.
//
// - nextTouched(): the next control moved since a serial (Document::touchSerial), the one primitive
//   macro learn ("Map: move a control") and touch to link both wait on.
// - Touch to link: a modulation source (GL_MODSRC: a board card's handle, a macro, a controller's
//   output) dropped on an installed plugin's own window (its Gridline bar, the plugin's interface, or
//   the window's title bar) arms it. The plugin's bar then reads "Move a control in the plugin to link
//   <source> (Esc to cancel)", and the next parameter of that plugin that moves (in its own interface,
//   or in Gridline's panel for it) gets the link (mod::add, one undo step "Touch-link <source>"). It
//   ends after 20 s, on Esc, or when the person goes back to Gridline's main window.
// UI thread only.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/ModLayer.h"
#include "PluginUI.h"

namespace gl {
class App;
}

namespace gl::modlearn {

inline constexpr double kTimeoutS = 20.0;

// The next control moved since `serial` (an owner other than none or the song): true once with `out`,
// `serial` moved on (a touch of nothing moves it on too, and returns false).
bool nextTouched(App& a, uint64_t& serial, ParamId& out);

// Touch to link: armed for `src`, taking only parameters of plugin `scope`.
void arm(App& a, const mod::ModSourceRef& src, const PluginTarget& scope);
void cancel();
bool armed();
bool armedFor(const PluginTarget& t);
// The bar's line while armed for its plugin ("Move a control in the plugin to link LFO 1 (Esc to
// cancel)"), or while a source is dragged ("Drop here to link LFO 1, then move a control"); "" none.
std::string barLine(const PluginTarget& t);

// Every main frame, after the frame's widgets (before modring::flush): the drag state, a source
// released over a plugin window (it arms), Esc, the time-out, going back to Gridline, the link.
void frame(App& a);

// Dev input "modlearn": "modlearn frame F: main at X Y armed 0|1 source <name> scope <owner>/<slot> left <s> links N undo U label <l>";
// "modlearn arm <lfo n> <mixer index> <slot>": armed as a drop would; "modlearn advance <s>": as if <s> seconds
// had passed (the time-out); "modlearn cancel".
void devCommand(App& a, int frame, const std::vector<std::string>& args);

}  // namespace gl::modlearn
