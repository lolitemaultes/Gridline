// Gridline - K-612 / K-627: the preview's panel: play and stop, the sound's whole name and facts, its waveform with the beats and the
// queued jump, "In the song" / "Original", the options, the volume and the tags. One element with two arrangements: narrow under the
// Browser's list, and wide in the file dialog and in a wide Browser; which one is the width's, never the caller's, choice.
#pragma once
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../core/PreviewSource.h"

namespace gl {
class App;

namespace preview {

struct PanelView {
  Source shown;            // what it is about (none: the wide one says so, the narrow one is not there)
  std::string from;        // where it is ("browser", "file dialog"): what it starts was started there
  std::string elsewhere;   // where the shown sound was started, when it is not the selected one ("playlist", ...)
  bool closes = false;     // the selection can be cleared here
  bool selected = true;    // there is a selected sound to go back to
  bool tags = false;       // tags can be edited here
};
struct PanelResult {
  bool back = false;   // "Back to selected"
  bool close = false;  // the selection is cleared
};
// Its height at that width (0: nothing to show there). Asked before the list above it is laid out.
float panelHeight(App& a, const PanelView& v, float width);
PanelResult drawPanel(App& a, const PanelView& v, ImVec2 at, float width);

// The mark at the start of a sound's row in a list: stop while it plays, turning while it loads, a warning when its file is gone,
// play under the pointer. False: none (the row draws its own icon).
bool rowMark(App& a, ImDrawList* dl, const Source& s, bool hovered, ImVec2 centre, float size);

// dev ("browser preview", "previewpanel"): what was drawn last, and where its parts are.
std::string devPanel(const std::string& from);
bool devPart(const std::string& from, const std::string& part, ImVec2& centre);
std::string devFacts(const std::string& from);  // the lines under the name
bool devPlayhead(const std::string& from);

}  // namespace preview
}  // namespace gl
