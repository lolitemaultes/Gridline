// Gridline — c080 notes: references to anything in the project, for the Notes page and the Logic
// layout's notes panel. A reference is note text "[label](gl:<kind>/<id...>)" (core/NoteText.h); this
// module resolves it against the song (live name, colour, deleted state), opens it (in every layout,
// through layoutui::reveal), lists what "@" offers, and turns whatever is dragged onto a page into
// references: ImGui drag payloads, the app's own drags that a view carries to a page, and items
// dragged out of a plugin's editor (their origin is the editor that was drawn when the drag began).
#pragma once
#include <string>
#include <vector>

#include "../../third_party/imgui/imgui.h"
#include "../core/NoteText.h"
#include "../core/Params.h"
#include "NoteEdit.h"

namespace gl {
class App;
struct PluginTarget;
}  // namespace gl

namespace gl::noteref {

namespace nt = gl::notetext;

// The chip as it looks now: live name and colour, or "gone" (struck, last name) when the target was deleted.
noteedit::ChipView chip(App& a, const nt::Ref& r);
// A click on a chip, link or time stamp (clicks: 1, or 2 for a double-click).
void open(App& a, const nt::Ref& r, int clicks);
// What "@" offers for a typed filter: channels, patterns, mixer tracks, markers, playlist tracks, scenes, LFOs.
std::vector<nt::Ref> mentions(App& a, const std::string& filter);
// A reference about to be inserted: items that get their id on first use (markers, playlist tracks,
// scenes; targets "gl:<kind>/+<index>") get it now. Returns the final reference.
nt::Ref materialize(App& a, const nt::Ref& r);
// The page's drop handling (NoteEdit Host::drop): `target` while the page is the ImGui drop target.
noteedit::DropInfo drop(App& a, ImVec2 p0, ImVec2 p1, bool target);
// The pages' editors hook every Host callback above to `a` in one go.
void hook(App& a, noteedit::Host& h);

// ---- the app's own drags (clip moves, track headers, mixer strips, markers) ----
// True while the pointer is over a notes page (as drawn last frame): a view with its own drag checks it
// on release, cancels its own move and carries the item as a reference instead.
bool overPage(ImVec2 screen);
// The view hands the reference over on the release; the page under the pointer inserts it next frame.
void carry(const nt::Ref& r);
// While a view's own drag is over a page: the page shows its drop caret (call each frame of the drag).
void hoverCarry(const nt::Ref& r);
// References for items of the app's own drags.
nt::Ref clipRef(App& a, ObjectId clip);
nt::Ref trackRef(App& a, int trackIndex);
nt::Ref mixerRef(App& a, ObjectId track);
nt::Ref markerRef(App& a, int markerIndex);
// Piano roll notes: that pattern and channel, ticks t0..t1 of the pattern (`count` notes).
nt::Ref regionRef(App& a, ObjectId pattern, ObjectId channel, Tick t0, Tick t1, int count);
// A chord of the chord lane (core/Harmony.h); the lane's drag hands its id over as "GL_CHORD" (ObjectId).
nt::Ref chordRef(App& a, ObjectId chord);

// ---- plugin editors ----
// Called after a plugin's editor was drawn: a drag that started in it this frame records it as the
// origin of the plugin-internal payloads (Plasma, Terrace, Seltmann).
void editorDrawn(const PluginTarget& t);
// A parameter reference ("Copy note reference" in a knob's menu): the note text, also put on the clipboard.
std::string copyParamRef(App& a, ParamId pid);

}  // namespace gl::noteref
