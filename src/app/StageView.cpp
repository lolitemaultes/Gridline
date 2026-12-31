// Gridline - the Stage (see StageView.h): the stage, its tokens and groups, the gestures and the toolbar.
// The control panel, Arrange and the popovers are in StagePanel.cpp.
#include "ButtonFace.h"
#include "GsfLive.h"
#include "StageView.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/MixerOps.h"
#include "../core/StageArrange.h"
#include "../core/StageMap.h"
#include "../core/StageRoomOps.h"
#include "../core/StageSelect.h"
#include "../core/StageRooms.h"
#include "../core/SurroundOps.h"
#include "../core/TrackerGrid.h"
#include "../engine/Binaural.h"
#include "../engine/Spatial.h"
#include "App.h"
#include "CollabUi.h"
#include "ContextMenus.h"
#include "CursorAnchor.h"
#include "Keys.h"
#include "StageViewInternal.h"
#include "Theme.h"
#include "TrackIcons.h"
#include "TrackerLook.h"
#include "TrackerPages.h"
#include "TrackerView.h"
#include "Widgets.h"
#include "Windows.h"
#include "../core/ClampSafe.h"

namespace gl::stageui {

using theme::pal;
using namespace detail;

namespace detail {

namespace {
View gView;
}
View& view() { return gView; }


std::vector<ObjectId> selection(App& a) { return mixerSelection(a); }

bool isSelected(App& a, ObjectId id) { return id == a.selMixer || a.mixerView.sel.count(id) > 0; }

void selectOnly(App& a, ObjectId id) {
  a.mixerView.sel = {id};
  a.selMixer = id;
  a.editFocus = App::EditFocus::Mixer;
}

const Tok* tokOf(ObjectId id) {
  for (const Tok& t : gView.toks)
    if (t.id == id) return &t;
  return nullptr;
}

std::vector<size_t> shownTracks(App& a) { return shownTracksOf(a, shownRoom(a)); }

std::vector<size_t> shownTracksOf(App& a, int room) {
  const Song& s = a.doc.song();
  std::vector<size_t> out;
  const bool all = a.settings.getNumber("ui.stage.tracks") >= 0.5;
  std::vector<bool> used(s.mixer.size(), all);
  if (!all)  // only tracks in use (core/StageRoomOps.h: a channel, effects, an input, a name, routing or a place)
    for (size_t i = 1; i < s.mixer.size(); ++i) used[i] = roomops::trackInUse(s, s.mixer[i]);
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (used[i] && !roomops::isSpaceTrack(s, s.mixer[i].id) && roomops::trackRoom(s, s.mixer[i]) == room) out.push_back(i);
  return out;
}

int shownRoom(App& a) {
  const Song& s = a.doc.song();
  const int i = roomops::roomIndex(s, gView.room);
  if (i < 0) gView.room = kNoId;  // that room is gone (deleted here or by a collaborator): the first
  const int r = std::max(0, i);
  // New tracks stand in the room shown (session state, set each frame: undo and collaborators replace the song).
  const ObjectId want = roomops::roomCount(s) > 1 ? roomops::roomIdAt(s, r) : kNoId;
  if (s.newTrackRoom != want) a.doc.setNewTrackRoom(want);
  return r;
}

const StageSettings& shownStage(App& a) { return roomops::roomAt(a.doc.song(), shownRoom(a)); }

void showRoom(App& a, int room) {
  const Song& s = a.doc.song();
  room = gl::clampSafe(room, 0, roomops::roomCount(s) - 1);
  if (room == shownRoom(a)) return;
  gView.room = roomops::roomIdAt(s, room);
  a.mixerView.sel.clear();  // the choice was on the other room's stage
  a.selMixer = s.masterId();
  gView.preview = Preview{};
  shownRoom(a);
}

bool moveRoomKeepShown(App& a, int from, int to) {
  int cur = shownRoom(a);
  if (!roomops::moveRoom(a.doc, from, to)) return false;
  if (cur == from) cur = to;  // where the shown room is now
  else if (from < cur && cur <= to) --cur;
  else if (to <= cur && cur < from) ++cur;
  gView.room = roomops::roomIdAt(a.doc.song(), cur);  // by its id: the first room changes with a move
  shownRoom(a);
  return true;
}

void dashedRect(ImDrawList* dl, ImVec2 mn, ImVec2 mx, ImU32 col, float thick, float dash, float gap) {
  auto line = [&](ImVec2 p, ImVec2 q) {
    const float len = std::hypot(q.x - p.x, q.y - p.y);
    if (len <= 0) return;
    const ImVec2 u((q.x - p.x) / len, (q.y - p.y) / len);
    for (float t = 0; t < len; t += dash + gap) {
      const float e = std::min(len, t + dash);
      dl->AddLine(ImVec2(p.x + u.x * t, p.y + u.y * t), ImVec2(p.x + u.x * e, p.y + u.y * e), col, thick);
    }
  };
  const float r = std::min(4.0f, (mx.x - mn.x) * 0.2f);
  line(ImVec2(mn.x + r, mn.y), ImVec2(mx.x - r, mn.y));
  line(ImVec2(mx.x, mn.y + r), ImVec2(mx.x, mx.y - r));
  line(ImVec2(mx.x - r, mx.y), ImVec2(mn.x + r, mx.y));
  line(ImVec2(mn.x, mx.y - r), ImVec2(mn.x, mn.y + r));
}

ImU32 faceOf(const MixerTrack& t, double depth, ImU32 stageCol) {
  const ImU32 slate = IM_COL32(0x2A, 0x31, 0x37, 0xFF);
  const ImU32 f = theme::mix(theme::content(t.color), slate, 0.30f);
  return theme::mix(f, stageCol, 0.22f * static_cast<float>(std::clamp(depth, 0.0, 1.0)));
}

void drawFace(App& a, ImDrawList* dl, const Tok& t, ImVec2 mn, float side, float alpha) {
  const auto& P = pal();
  const View& v = gView;
  const MixerTrack& m = a.doc.song().mixer[t.index];
  const ImVec2 mx(mn.x + side, mn.y + side), c(mn.x + side * 0.5f, mn.y + side * 0.5f);
  const float rad = corner(side * 0.25f);
  const float back = static_cast<float>(std::clamp(t.depth, 0.0, 1.0));
  if (t.muted) {
    dl->AddRect(mn, mx, theme::withAlpha(P.textFaint, alpha), rad, 0, 1.5f);
  } else {
    ImU32 f = faceOf(m, t.depth, v.stage);
    if (t.dim) f = theme::mix(f, v.stage, 0.62f);
    dl->AddRectFilled(mn, mx, theme::withAlpha(f, alpha), rad);
    if (v.trk && alpha > 0.5f) trackerBevel(dl, mn, mx);  // the Tracker look: a raised tile, as its buttons
  }
  float ia = (1.0f - 0.25f * back) * alpha;
  if (t.dim) ia *= 0.4f;
  const ImU32 ink = t.muted ? theme::withAlpha(P.textFaint, alpha) : IM_COL32(255, 255, 255, static_cast<int>(255.0f * std::clamp(ia, 0.0f, 1.0f)));
  if (t.icon > 0) {
    trackicons::draw(dl, t.icon, c, std::round(side * 24.0f / 52.0f), ink);
  } else {
    const std::string ini = st::initials(t.name);
    const float fs = std::round(side * 0.34f);
    const ImVec2 ts = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, ini.c_str());
    dl->AddText(a.fontBold, fs, ImVec2(std::round(c.x - ts.x * 0.5f), std::round(c.y - ts.y * 0.5f)), ink, ini.c_str());
  }
}

}  // namespace detail

namespace {

using Clock = std::chrono::steady_clock;
double now() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

constexpr float kHandleR = 5.0f;
constexpr double kEase = 0.15;  // seconds a nudged drop eases into its place

struct Drag {
  enum Mode { None, Press, Move, Width, Band } mode = None;
  ObjectId anchor = kNoId;
  ImVec2 press{0, 0}, grab{0, 0};  // the pointer at the press; the pointer minus the token's centre
  ImVec2 virt{0, 0};               // the pointer's travel (slower with Shift)
  bool moved = false;
  std::vector<ObjectId> ids;       // the tracks it moves
  std::vector<double> pan0, depth0, sep0;
  double aPan0 = 0, aDepth0 = 0, aSep0 = 0;
  st::Rect from;                   // the anchor's token at the press ("was here")
  bool fromTray = false;
  // While moving: the anchor's place (before the drop's rule), the join target, outside the stage.
  double pan = 0, depth = 0;
  int target = -1;
  bool outside = false;
  std::vector<st::Obstacle> obs;
  std::vector<std::string> obsName;  // a token's track name, "" for a tray
  std::vector<int> obsCount;         // tracks behind the obstacle
  std::vector<st::Rect> obsRing;     // a tray's ring (to light up)
  std::vector<ObjectId> obsMember;   // compact groups: a member of the group behind the obstacle (kNoId: a token)
  std::vector<char> obsOpen;         // a group's obstacle is its open tray (else, compact groups, its chip)
  int chipGroup = -1;  // compact groups: the press was on this group's chip (a click opens it, a drag moves them all)
  bool lifted = false;  // the drag's first move frame was handled (compact groups: the tray it left)
  bool toggleOnRelease = false;
  ObjectId widthTrack = kNoId;
  // K-224: a box on the empty stage (Band): the choice before it, how it combines, the tracks it holds now.
  std::vector<ObjectId> bandBefore;
  stagesel::BandMode bandMode = stagesel::BandMode::Replace;
  bool bandLive = false;  // the box is big enough to choose with
  // K-224: the room in the rooms list under the pointer while moving (-1: none): a drop moves the tracks there.
  int dropRoom = -1;
};

struct Ease {
  ImVec2 off{0, 0};
  double t0 = 0;
};

struct Local {
  Drag drag;
  std::map<ObjectId, Ease> ease;
  ObjectId menuTrack = kNoId;
  ObjectId openToken = kNoId;  // K-480 S6a (dev "stage open token <i>"): open this track's token menu next frame
  int menuGroup = -1;   // the "+N" list
  uint64_t keySerial = 0;
  bool focused = false;
  int hoverHandle = 0;  // 1 left, 2 right
  int hoverGroup = -1;  // the tray under the pointer
  bool openPresets = false, openRoom = false;  // dev: open a toolbar popover
  int escFrame = -1;  // K-224: Esc ended a drag or a box this frame (it does not also clear the selection)
  double roomHintUntil = 0;  // "Pick a room to hear depth" under the Room button until then
  // Compact groups (core/StageCompact.h).
  st::GroupFocus focus;
  ObjectId dragOver = kNoId;  // a member of the group under a moving drag (its chip, or its tray when open)
  ObjectId liftFrom = kNoId;  // a tile was just lifted out of this member's tray (consumed by the next update)
  float freezeAnim = -1;      // dev: the open group's animation held at this value (screenshots), -1 off
  int hoverChip = -1;         // the closed group whose chip is under the pointer
  int peekChip = -1;
  double peekSince = 0;       // when the pointer came to rest on that chip (its peek after a moment)
  bool menuAll = false;       // the "+N" list shows every member (a chip's right-click)
  st::Rect layoutSw;          // K-480 dev report: the toolbar's surround switch this frame (empty: not shown)
};
Local L;

// Compact groups (the setting ui.stage.compactGroups, on by default); GRIDLINE_STAGE_COMPACT=0 or 1 overrides it.
bool compactOn(App& a) {
  static const int env = [] {
    const char* e = std::getenv("GRIDLINE_STAGE_COMPACT");
    return e && *e ? (*e == '0' ? 0 : 1) : -1;
  }();
  return env >= 0 ? env == 1 : a.settings.getBool("ui.stage.compactGroups");
}

const Song& song(App& a) { return a.doc.song(); }

double liveOr(App& a, ParamId pid, double stored, bool& live) {
  double v = 0;
  if (a.engine.playing() && a.builder.modulatedValue(pid, v)) {
    live = live || std::fabs(v - stored) > 1e-6;
    return v;
  }
  return stored;
}

bool locked(App& a, ObjectId id) {
  const MixerTrack* t = song(a).mixerTrack(id);
  return !t || t->locked;
}

bool dragging(ObjectId id) {
  const Drag& d = L.drag;
  return (d.mode == Drag::Move) && std::find(d.ids.begin(), d.ids.end(), id) != d.ids.end();
}

void setIfChanged(App& a, ParamId pid, double v) {
  const auto cur = getParam(a.doc.song(), pid);
  if (cur && std::fabs(*cur - v) > 1e-9) a.doc.setParam(pid, v, true);
}

std::vector<ObjectId> scopeOf(App& a, ObjectId id) {
  std::vector<ObjectId> out;
  if (isSelected(a, id))
    for (ObjectId t : selection(a))
      if (tokOf(t)) out.push_back(t);
  if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
  return out;
}

// K-224: the choice is exactly `ids` (the box while it is dragged): the tokens show it at once.
void setChoice(App& a, const std::vector<ObjectId>& ids) {
  a.mixerView.sel = std::set<ObjectId>(ids.begin(), ids.end());
  if (ids.empty()) a.selMixer = song(a).masterId();
  else if (!a.mixerView.sel.count(a.selMixer)) a.selMixer = ids.front();
  for (Tok& t : gView.toks) t.selected = a.mixerView.sel.count(t.id) > 0;
}

void clickSelect(App& a, ObjectId id) {
  const ImGuiIO& io = ImGui::GetIO();
  MixerViewState& v = a.mixerView;
  if (io.KeyCtrl || io.KeySuper) {
    if (v.sel.empty() && a.selMixer != kNoId) v.sel.insert(a.selMixer);
    if (!v.sel.erase(id)) v.sel.insert(id);
    a.selMixer = id;
  } else if (io.KeyShift && a.selMixer != kNoId) {
    const Song& s = song(a);
    const int i0 = s.mixerIndex(a.selMixer), i1 = s.mixerIndex(id);
    if (i0 >= 0 && i1 >= 0)
      for (const Tok& t : gView.toks)
        if (static_cast<int>(t.index) >= std::min(i0, i1) && static_cast<int>(t.index) <= std::max(i0, i1)) v.sel.insert(t.id);
    v.sel.insert(a.selMixer);
    a.selMixer = id;
  } else if (!isSelected(a, id)) {
    selectOnly(a, id);
  } else {
    a.selMixer = id;
  }
  a.editFocus = App::EditFocus::Mixer;
}

// ---------------------------------------------------------------- the frame's model
void buildToks(App& a, const std::vector<size_t>& shown) {
  View& v = gView;
  const Song& s = song(a);
  bool anySolo = false;
  for (size_t i = 1; i < s.mixer.size(); ++i) anySolo = anySolo || s.mixer[i].solo;
  std::map<std::string, int> names;
  v.toks.clear();
  for (size_t i : shown) {
    const MixerTrack& m = s.mixer[i];
    Tok t;
    t.id = m.id;
    t.index = i;
    t.sPan = m.pan, t.sDepth = m.depth;
    t.pan = liveOr(a, mixerParam(m.id, MixerParam::Pan), m.pan, t.live);
    t.depth = liveOr(a, mixerParam(m.id, MixerParam::Depth), m.depth, t.live);
    t.sep = liveOr(a, mixerParam(m.id, MixerParam::StereoSep), m.stereoSep, t.live);
    t.focus = liveOr(a, mixerParam(m.id, MixerParam::Focus), m.focus, t.live);
    t.volume = liveOr(a, mixerParam(m.id, MixerParam::Volume), m.volume, t.live);
    if (dragging(m.id)) {  // a dragged track keeps its place in the groups until the drop
      const Drag& d = L.drag;
      const size_t k = static_cast<size_t>(std::find(d.ids.begin(), d.ids.end(), m.id) - d.ids.begin());
      t.pan = d.pan0[k], t.depth = d.depth0[k];
    }
    t.icon = m.icon > 0 ? m.icon : autoIcon(a, i);
    t.name = mixerTrackName(s, i);
    ++names[t.name];
    t.muted = m.muted;
    t.solo = m.solo;
    t.dim = anySolo && !m.solo;
    t.selected = isSelected(a, m.id);
    v.toks.push_back(std::move(t));
  }
}

float stageMinX(const st::Geo& g, float y) { return g.cx - g.halfAt(std::min(y, g.frontY)); }
float stageMaxX(const st::Geo& g, float y) { return g.cx + g.halfAt(std::min(y, g.frontY)); }

st::Pt ringOf(const st::Geo& g, double pan, double depth) {
  const st::Pt p = g.at(pan, depth);
  return {p.x, p.y + g.side(depth) * 0.5f};
}

// A tray keeps clear of the tracks standing alone near it (their tokens and name labels): of the
// places that still point at its spot (above or below it, slid sideways while the stem reaches the
// spot), the one covering the least of them, the nearest when several are clear.
void clearTray(st::Tray& tr, st::Pt ring, const std::vector<size_t>& members, float minX, float maxX, float minY, float maxY) {
  const View& v = gView;
  const st::Geo& g = v.g;
  const float s = g.scale;
  std::vector<st::Rect> obs;
  for (size_t i = 0; i < v.toks.size(); ++i) {
    if (std::find(members.begin(), members.end(), i) != members.end()) continue;
    const st::Rect r = g.token(v.toks[i].pan, v.toks[i].depth);
    const float lw = std::max(r.w(), 70.0f * s);  // the name under it
    obs.push_back({std::min(r.x0, (r.x0 + r.x1 - lw) * 0.5f), r.y0, std::max(r.x1, (r.x0 + r.x1 + lw) * 0.5f), r.y1 + 22.0f * s});
  }
  if (obs.empty()) return;
  const float w = tr.box.w(), h = tr.box.h();
  auto cost = [&](float x0, float y0) {
    const st::Rect b{x0, y0, x0 + w, y0 + h};
    float c = 0;
    for (const st::Rect& o : obs) c += st::overlapArea(b, o);
    return c;
  };
  const float bestY0 = tr.box.y0;
  float bx = tr.box.x0, by = tr.box.y0, best = cost(bx, by), dist = 0;
  if (best <= 0) return;
  std::vector<float> ys{tr.box.y0};
  const float above = ring.y - 22.0f * s - h, below = ring.y + 22.0f * s;
  if (above >= minY) ys.push_back(std::round(above));
  if (below + h <= maxY) ys.push_back(std::round(below));
  // Sideways: the stem stays inside the tray (20 px from its ends), the tray inside the stage.
  const float lo = std::max(minX, ring.x - w + 20.0f * s), hi = std::min(maxX - w, ring.x - 20.0f * s);
  std::vector<float> xs{tr.box.x0};
  if (lo <= hi) {
    xs.push_back(lo), xs.push_back(hi);
    for (const st::Rect& o : obs) xs.push_back(o.x0 - w - 2), xs.push_back(o.x1 + 2);
  }
  for (float y : ys)
    for (float x : xs) {
      if (lo <= hi) x = gl::clampSafe(x, lo, hi);
      x = std::round(x);
      const float c = cost(x, y), d = std::fabs(x - tr.box.x0) + std::fabs(y - bestY0);
      if (c < best - 1.0f || (std::fabs(c - best) <= 1.0f && d < dist)) best = c, dist = d, bx = x, by = y;
    }
  const float dx = bx - tr.box.x0, dy = by - tr.box.y0;
  if (dx == 0 && dy == 0) return;
  tr.box = {tr.box.x0 + dx, tr.box.y0 + dy, tr.box.x1 + dx, tr.box.y1 + dy};
  for (st::Rect& c : tr.cells) c = {c.x0 + dx, c.y0 + dy, c.x1 + dx, c.y1 + dy};
  tr.above = tr.box.y1 <= ring.y;
}

// K-270: a tray that hangs over the floor's front edge or onto the listener (a short stage, where the
// room above a front-row group is taken by the next row): the stage is laid out a little smaller.
bool traysCrowdListener() {
  const View& v = gView;
  const st::Geo& g = v.g;
  const st::Rect l = listenerRect(g).grown(4.0f * g.scale);
  for (const Grp& gr : v.groups)
    if (gr.open > 0 && (gr.tray.box.y1 > g.frontY + st::kBulge * g.scale * 0.5f || st::overlapArea(gr.tray.box, l) > 0)) return true;
  return false;
}

// The lowest a tray may reach: the panel's top, or on a stage too short even laid out smaller, the
// floor's front edge (so it never hangs over the listener).
float trayMaxY() {
  const View& v = gView;
  return v.trayOnFloor ? std::min(v.panel0.y - 4, v.g.frontY + st::kBulge * v.g.scale * 0.5f) : v.panel0.y - 4;
}

// K-270: a tray over another track's tile or its name (the stage too short for the tray to find a clear
// place): the stage is laid out smaller too.
bool traysCoverTiles() {
  const View& v = gView;
  const st::Geo& g = v.g;
  const float s = g.scale;
  for (size_t gi = 0; gi < v.groups.size(); ++gi) {
    const st::Rect& box = v.groups[gi].tray.box;
    for (const Tok& t : v.toks) {
      if (t.group == static_cast<int>(gi) || dragging(t.id)) continue;
      const st::Rect r = g.token(t.pan, t.depth);
      const float lw = std::max(r.w(), 70.0f * s);  // the name under it
      const st::Rect tile{std::min(r.x0, (r.x0 + r.x1 - lw) * 0.5f), r.y0, std::max(r.x1, (r.x0 + r.x1 + lw) * 0.5f), r.y1 + 18.0f * s};
      if (st::overlapArea(box, tile) > 0) return true;
    }
  }
  return false;
}

void buildGroups(App& a) {
  (void)a;
  View& v = gView;
  std::vector<st::Pos> pts;
  for (const Tok& t : v.toks) pts.push_back({t.id, t.pan, t.depth});
  const auto gs = st::groups(pts, &v.prevGroup);
  v.groups.clear();
  v.prevGroup.clear();
  for (const auto& members : gs) {
    Grp gr;
    gr.toks = members;
    gr.spot = st::spotOf(pts, members);
    gr.ring = ringOf(v.g, gr.spot.pan, gr.spot.depth);
    const st::Geo& g = v.g;
    gr.tray = st::trayLayout(g, gr.ring, static_cast<int>(members.size()), stageMinX(g, g.backY) + 4, stageMaxX(g, g.backY) - 4, v.body0.y + 4,
                             trayMaxY());
    clearTray(gr.tray, gr.ring, members, stageMinX(g, g.backY) + 4, stageMaxX(g, g.backY) - 4, v.body0.y + 4, trayMaxY());
    if (v.compact) gr.chip = st::chipLayout(g, gr.spot.pan, gr.spot.depth, static_cast<int>(members.size()));
    const int gi = static_cast<int>(v.groups.size());
    for (size_t k = 0; k < members.size(); ++k) {
      Tok& t = v.toks[members[k]];
      t.group = gi;
      t.cell = static_cast<int>(k) < gr.tray.shown ? static_cast<int>(k) : -1;
      if (t.cell >= 0) {
        const st::Rect& c = gr.tray.cells[static_cast<size_t>(t.cell)];
        const float ts = gr.tray.token, cx = (c.x0 + c.x1) * 0.5f, y0 = c.y0 + 6.0f * g.scale;
        t.r = {std::round(cx - ts * 0.5f), std::round(y0), std::round(cx - ts * 0.5f) + ts, std::round(y0) + ts};
      }
      t.cellR = t.r;
      v.prevGroup[t.id] = v.toks[members.front()].id;
    }
    v.groups.push_back(std::move(gr));
  }
  // Tracks on their own: their tokens, kept apart on screen when their places are close. Compact groups'
  // chips take part as tokens do, so a chip never covers a track beside it.
  std::vector<size_t> singles;
  std::vector<st::Rect> rects;
  for (size_t i = 0; i < v.toks.size(); ++i)
    if (v.toks[i].group < 0) singles.push_back(i), rects.push_back(v.g.token(v.toks[i].pan, v.toks[i].depth));
  if (v.compact)
    for (const Grp& gr : v.groups) rects.push_back(gr.chip.hit);
  const std::vector<float> off = st::separate(rects, st::kGap * v.g.scale);
  if (v.compact)
    for (size_t k = 0; k < v.groups.size(); ++k) v.groups[k].chip = st::shifted(v.groups[k].chip, std::round(off[singles.size() + k]), 0);
  const double t = now();
  for (size_t k = 0; k < singles.size(); ++k) {
    Tok& tk = v.toks[singles[k]];
    st::Rect r = rects[k];
    float dx = off[k], dy = 0;
    if (auto e = L.ease.find(tk.id); e != L.ease.end()) {
      const double f = std::clamp((t - e->second.t0) / kEase, 0.0, 1.0);
      const float k2 = static_cast<float>((1.0 - f) * (1.0 - f));
      dx += e->second.off.x * k2, dy += e->second.off.y * k2;
      if (f >= 1.0) L.ease.erase(e);
    }
    tk.r = {std::round(r.x0 + dx), std::round(r.y0 + dy), std::round(r.x1 + dx), std::round(r.y1 + dy)};
  }
}

// Compact groups: which group is open this frame (core/StageCompact.h). Once per frame, after the groups.
void updateFocus(App& a) {
  View& v = gView;
  if (!v.compact) return;
  st::FocusIn in;
  for (const Grp& gr : v.groups) {
    std::vector<ObjectId> m;
    for (size_t k : gr.toks) m.push_back(v.toks[k].id);
    in.groups.push_back(std::move(m));
  }
  for (ObjectId id : selection(a))
    if (tokOf(id)) in.selection.push_back(id);
  const Drag& d = L.drag;
  in.dragging = d.mode == Drag::Move && d.moved;
  in.dragOver = in.dragging ? L.dragOver : kNoId;
  in.dragFrom = L.liftFrom;
  L.liftFrom = kNoId;
  in.dt = ImGui::GetIO().DeltaTime;
  L.focus.update(in);
}

// ... and how far each group is open: a closed group's tracks answer the pointer (and a box) at its chip.
void applyOpen() {
  View& v = gView;
  if (!v.compact) return;
  for (size_t gi = 0; gi < v.groups.size(); ++gi) {
    Grp& gr = v.groups[gi];
    gr.open = L.focus.openness(gi);
    if (L.freezeAnim >= 0 && static_cast<int>(gi) == L.focus.open()) gr.open = L.freezeAnim;
    if (gr.open < 0.5f)
      for (size_t k : gr.toks) v.toks[k].r = gr.chip.face;
  }
}

// ---------------------------------------------------------------- drawing
void drawFloor(App& a, ImDrawList* dl) {
  const auto& P = pal();
  const View& v = gView;
  const st::Geo& g = v.g;
  const float s = g.scale, bulge = st::kBulge * s;
  const ImVec2 tl(g.cx - g.backHalf, g.backY), trr(g.cx + g.backHalf, g.backY), br(g.cx + g.frontHalf, g.frontY), bl(g.cx - g.frontHalf, g.frontY);
  const ImVec2 ctrl(g.cx, g.frontY + 2.0f * bulge);
  const bool open = !shownStage(a).hasRoom();  // No space: a faint open floor, no edge
  dl->PathLineTo(tl);
  dl->PathLineTo(trr);
  dl->PathLineTo(br);
  dl->PathBezierQuadraticCurveTo(ctrl, bl, 32);
  dl->PathFillConvex(open ? theme::mix(v.stage, v.bg, 0.55f) : v.stage);
  if (!open) {
    dl->PathLineTo(br);
    dl->PathBezierQuadraticCurveTo(ctrl, bl, 32);
    dl->PathStroke(P.lineStrong, 0, 1.5f);
  }
  dl->AddLine(ImVec2(g.cx + 0.5f, g.backY + 4 * s), ImVec2(g.cx + 0.5f, g.frontY + bulge), theme::withAlpha(P.text, 0.07f), 1.0f);
  if (v.roomOpen) {  // the room popover is open: the room's outline around the stage
    const float o = 10.0f * s;
    dl->PathLineTo(ImVec2(tl.x - o * 0.6f, tl.y - o));
    dl->PathLineTo(ImVec2(trr.x + o * 0.6f, trr.y - o));
    dl->PathLineTo(ImVec2(br.x + o, br.y + o));
    dl->PathBezierQuadraticCurveTo(ImVec2(ctrl.x, ctrl.y + o), ImVec2(bl.x - o, bl.y + o), 32);
    dl->PathStroke(P.hot, ImDrawFlags_Closed, 1.5f);
  }
}

void drawListener(App& a, ImDrawList* dl) {
  const auto& P = pal();
  const st::Geo& g = gView.g;
  const float s = g.scale;
  const ImVec2 c(g.cx, g.listenerY);
  const float r = 15.0f * s;
  const ImU32 cup = theme::mix(P.text, gView.bg, 0.12f);
  // K-480 (Q8): the headset seen from above, a round head and a cup on each side, no beak: where the
  // listener faces is the stage (or, round, the "Front" word and the speaker marks).
  dl->AddCircleFilled(c, r, P.accent, 32);
  for (float sx : {-1.0f, 1.0f}) {
    const ImVec2 mn(c.x + sx * (r + 1 * s) - (sx < 0 ? 7 * s : 0), c.y - 8 * s);
    dl->AddRectFilled(mn, ImVec2(mn.x + 7 * s, mn.y + 16 * s), cup, 3 * s);
  }
  (void)a;
}


// Where a track's footprint (and width handles) is: under its token, or at its group's spot.
struct Foot {
  float cx = 0, y = 0, rx = 0;
  double depth = 0;
};
Foot footOf(const Tok& t) {
  const View& v = gView;
  const st::Geo& g = v.g;
  Foot f;
  if (t.group >= 0) {
    const Grp& gr = v.groups[static_cast<size_t>(t.group)];
    f.cx = gr.ring.x, f.y = gr.ring.y, f.depth = gr.spot.depth;
  } else {
    f.cx = (t.r.x0 + t.r.x1) * 0.5f, f.y = t.r.y1, f.depth = t.depth;
  }
  const float half = g.halfAt(std::min(f.y, g.frontY));
  f.rx = std::min(g.footRx(f.depth, t.sep), std::max(g.side(f.depth) * 0.5f + 10 * g.scale, std::min(g.cx + half - f.cx, f.cx - (g.cx - half))));
  return f;
}

bool onlyOneSelected(App& a) { return selection(a).size() <= 1; }

// A flat tooltip beside a point (no delay: it follows a drag or a hover on the stage).
// Its size, and drawn with its top left corner exactly at mn (floatTip keeps it on screen).
ImVec2 floatTipSize(App& a, const std::string& l1, const std::string& l2) {
  const float fs = theme::kFontCaption, pad = 10;
  const ImVec2 s1 = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, l1.c_str());
  const ImVec2 s2 = l2.empty() ? ImVec2(0, 0) : a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, l2.c_str());
  return ImVec2(std::max(s1.x, s2.x) + pad * 2, s1.y + (l2.empty() ? 0 : s2.y + 3) + 14);
}
void floatTipAt(App& a, ImVec2 mn, const std::string& l1, const std::string& l2) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float fs = theme::kFontCaption, pad = 10;
  const ImVec2 sz = floatTipSize(a, l1, l2);
  const float h1 = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, l1.c_str()).y;
  dl->AddRectFilled(mn, ImVec2(mn.x + sz.x, mn.y + sz.y), theme::popupBg(P), 6);
  dl->AddRect(mn, ImVec2(mn.x + sz.x, mn.y + sz.y), P.lineStrong, 6);
  dl->AddText(a.fontRegular, fs, ImVec2(mn.x + pad, mn.y + 7), P.text, l1.c_str());
  if (!l2.empty()) dl->AddText(a.fontRegular, fs, ImVec2(mn.x + pad, mn.y + 10 + h1), P.textDim, l2.c_str());
}
void floatTip(App& a, ImVec2 at, const std::string& l1, const std::string& l2) {
  const ImVec2 sz = floatTipSize(a, l1, l2);
  ImVec2 mn(std::round(at.x), std::round(at.y));
  const ImVec2 vp = ImGui::GetMainViewport()->Pos, vs = ImGui::GetMainViewport()->Size;
  if (mn.x + sz.x > vp.x + vs.x - 4) mn.x = std::round(vp.x + vs.x - 4 - sz.x);
  if (mn.y + sz.y > vp.y + vs.y - 4) mn.y = std::round(vp.y + vs.y - 4 - sz.y);
  floatTipAt(a, mn, l1, l2);
}

// Lower-case place words for the join tooltip: "centre, near", "40% left, far".
std::string placeWords(double pan, double depth) {
  static const char* kD[] = {i18n::N_("front"), i18n::N_("near"), i18n::N_("middle"), i18n::N_("far"), i18n::N_("back")};
  const int k = std::clamp(static_cast<int>(std::lround(depth * 4.0)), 0, 4);
  std::string p;
  const int pc = static_cast<int>(std::lround(std::fabs(pan) * 100.0));
  char b[48];
  if (pc == 0) p = i18n::tr("centre");
  else std::snprintf(b, sizeof b, pan < 0 ? i18n::tr("%d%% left") : i18n::tr("%d%% right"), pc), p = b;
  return p + ", " + i18n::tr(kD[k]);
}

// K-480: the same for the round stage: "in front, near", "40° right, far", "behind, back".
std::string roundPlaceWords(double az, double depth) {
  static const char* kD[] = {i18n::N_("front"), i18n::N_("near"), i18n::N_("middle"), i18n::N_("far"), i18n::N_("back")};
  const int k = std::clamp(static_cast<int>(std::lround(depth * 4.0)), 0, 4);
  return std::string(i18n::tr(surround::directionWords(az).c_str())) + ", " + i18n::tr(kD[k]);
}

void drawTile(App& a, ImDrawList* dl, const Tok& t, const st::Rect& r, bool hovered, bool focused) {
  const auto& P = pal();
  const MixerTrack& m = song(a).mixer[t.index];
  const float side = r.w();
  const ImVec2 mn(r.x0, r.y0), mx(r.x1, r.y1);
  drawFace(a, dl, t, mn, side, 1.0f);
  const float rad = corner(side * 0.25f);
  if (hovered && !t.muted) dl->AddRectFilled(mn, mx, IM_COL32(255, 255, 255, 18), rad);
  if (t.selected) dl->AddRect(ImVec2(mn.x - 3, mn.y - 3), ImVec2(mx.x + 3, mx.y + 3), theme::withAlpha(P.hot, focused || !t.dim ? 1.0f : 0.8f), corner(rad + 3), 0, 2.0f);
  if (t.solo) {
    const ImVec2 c(mx.x - 1, mn.y + 1);
    dl->AddCircleFilled(c, 7.5f, P.solo, 16);
    const float fs = 9.0f;
    const ImVec2 ts = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, "S");
    dl->AddText(a.fontBold, fs, ImVec2(std::round(c.x - ts.x * 0.5f), std::round(c.y - ts.y * 0.5f)), theme::contrastText(P.solo), "S");
  }
  if (t.live) dl->AddCircleFilled(ImVec2(mn.x + 4, mn.y + 4), 2.5f, P.accent, 10);  // automation plays it
  if (m.locked) ui::drawIcon(dl, ui::Icon::Lock, ImVec2(mn.x + 7, mx.y - 7), 9, P.textDim);
  if (ImU32 fc = 0; const float fl = collabui::flash(a, "mixer/#" + std::to_string(m.id), &fc))  // a collaborator's change
    dl->AddRect(ImVec2(mn.x - 4, mn.y - 4), ImVec2(mx.x + 4, mx.y + 4), theme::withAlpha(fc, fl), corner(rad + 4), 0, 2.0f);
  canchor::publishRect(canchor::StageTrack, m.id, 0, mn, mx);  // collaborators' pointers over the stage
}

// A label chip: the full name, boxed (hovered, selected or dragged).
void drawChip(App& a, ImDrawList* dl, const std::string& name, float cx, float y, float fs, float minX, float maxX) {
  const auto& P = pal();
  const View& v = gView;
  const ImVec2 ts = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, name.c_str());
  const float w = ts.x + 12, h = ts.y + 4;
  float x = std::round(cx - w * 0.5f);
  x = gl::clampSafe(x, minX, std::max(minX, maxX - w));
  const ImVec2 mn(x, std::round(y - 2)), mx(x + w, std::round(y - 2) + h);
  dl->AddRectFilled(mn, mx, v.bg, corner(3));
  dl->AddRect(mn, mx, P.lineStrong, corner(3));
  dl->AddText(a.fontBold, fs, ImVec2(mn.x + 6, mn.y + 2), P.text, name.c_str());
}

float labelSize(double depth) { return 12.0f - 0.5f * static_cast<float>(std::clamp(depth, 0.0, 1.0)); }

void drawSingles(App& a, ImDrawList* dl) {
  const auto& P = pal();
  View& v = gView;
  const st::Geo& g = v.g;
  const Drag& d = L.drag;
  const bool one = onlyOneSelected(a);
  std::vector<size_t> order;
  for (size_t i = 0; i < v.toks.size(); ++i)
    if (v.toks[i].group < 0) order.push_back(i);
  std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return v.toks[x].depth > v.toks[y].depth; });  // far first
  for (size_t i : order) {
    const Tok& t = v.toks[i];
    if (dragging(t.id) && d.moved) continue;
    const Foot f = footOf(t);
    const ImU32 col = t.muted ? theme::withAlpha(P.textFaint, 0.07f)
                              : theme::withAlpha(theme::content(song(a).mixer[t.index].color), (P.dark ? 0.20f : 0.24f) * (t.dim ? 0.5f : 1.0f));
    if (v.trk) trackerFoot(dl, ImVec2(f.cx, f.y), f.rx, g.footRy(f.depth), col);  // the Tracker look: a flat diamond
    else dl->AddEllipseFilled(ImVec2(f.cx, f.y), ImVec2(f.rx, g.footRy(f.depth)), col);
  }
  for (size_t i : order) {
    const Tok& t = v.toks[i];
    if (dragging(t.id) && d.moved) {  // "was here"
      dl->AddRect(ImVec2(t.r.x0, t.r.y0), ImVec2(t.r.x1, t.r.y1), P.lineStrong, corner(t.r.w() * 0.25f), 0, 1.5f);
      const char* w = i18n::tr("was here");
      const ImVec2 ts = a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, w);
      dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(std::round((t.r.x0 + t.r.x1 - ts.x) * 0.5f), t.r.y1 + 7), P.textFaint, w);
      continue;
    }
    drawTile(a, dl, t, t.r, v.hovered == t.id, t.id == a.selMixer);
  }
  // The selected track's width handles (one track selected).
  if (one && d.mode != Drag::Move)
    if (const Tok* t = tokOf(a.selMixer); t && t->group < 0) {
      const Foot f = footOf(*t);
      for (float sx : {-1.0f, 1.0f}) {
        const bool hot = L.hoverHandle == (sx < 0 ? 1 : 2) || (d.mode == Drag::Width);
        if (v.trk) {  // the Tracker look: a small square (the same place and reach)
          trackerHandle(dl, ImVec2(f.cx + sx * f.rx, f.y), (kHandleR + (hot ? 1.0f : 0.0f)) * g.scale, P.hot, v.stage);
          continue;
        }
        dl->AddCircleFilled(ImVec2(f.cx + sx * f.rx, f.y), kHandleR * g.scale + 2, v.stage, 16);
        dl->AddCircleFilled(ImVec2(f.cx + sx * f.rx, f.y), (kHandleR + (hot ? 1.0f : 0.0f)) * g.scale, P.hot, 16);
      }
    }
}

void drawLabels(App& a, ImDrawList* dl) {
  if (!a.settings.getBool("ui.stage.labels")) return;
  const auto& P = pal();
  View& v = gView;
  const st::Geo& g = v.g;
  const Drag& d = L.drag;
  std::vector<st::LabelIn> in;
  std::vector<size_t> who;
  std::map<std::string, int> count;
  for (const Tok& t : v.toks)
    if (t.group < 0) ++count[t.name];
  for (size_t i = 0; i < v.toks.size(); ++i) {
    const Tok& t = v.toks[i];
    if (t.group >= 0 || (dragging(t.id) && d.moved)) continue;
    st::LabelIn l;
    l.name = count[t.name] > 1 ? t.name + " " + std::to_string(t.index) : t.name;  // twins: the faint mixer number
    l.cx = (t.r.x0 + t.r.x1) * 0.5f;
    l.y = t.r.y1 + 7.0f * g.scale;
    l.token = t.r.w();
    l.minX = stageMinX(g, l.y) + 8, l.maxX = stageMaxX(g, l.y) - 8;
    l.chip = t.selected || v.hovered == t.id;
    in.push_back(l);
    who.push_back(i);
  }
  // Compact groups: a closed chip's label is its first track's name and how many more stand there.
  const size_t nTok = in.size();
  std::vector<size_t> chipOf;
  if (v.compact)
    for (size_t gi = 0; gi < v.groups.size(); ++gi) {
      const Grp& gr = v.groups[gi];
      if (gr.open > 0) continue;
      st::LabelIn l;
      l.name = v.toks[gr.toks.front()].name + " +" + std::to_string(gr.toks.size() - 1);
      l.cx = (gr.chip.face.x0 + gr.chip.face.x1) * 0.5f;
      l.y = gr.chip.face.y1 + 7.0f * g.scale;
      l.token = gr.chip.face.w();
      l.minX = stageMinX(g, l.y) + 8, l.maxX = stageMaxX(g, l.y) - 8;
      in.push_back(l);
      who.push_back(gr.toks.front());
      chipOf.push_back(gi);
    }
  const float fs = 12.0f;
  auto measure = [&](const std::string& s) { return a.fontBold->CalcTextSizeA(fs, 1e9f, 0, s.c_str()).x; };
  const std::vector<st::LabelOut> out = st::layoutLabels(in, measure, g.scale);
  for (size_t k = 0; k < out.size(); ++k) {
    const Tok& t = v.toks[who[k]];
    const float lfs = labelSize(t.depth);
    if (in[k].chip) continue;  // drawn after, over the others
    if (!out[k].visible) continue;
    if (k >= nTok) {  // a closed group's chip: the name, then the count fainter
      const Grp& gr = v.groups[chipOf[k - nTok]];
      const std::string& text = out[k].text;
      const std::string tail = " +" + std::to_string(gr.toks.size() - 1);
      bool any = false;
      for (size_t m : gr.toks) any = any || v.toks[m].selected;
      const ImU32 col = any ? P.hot : P.text;
      if (text.size() > tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0) {
        const std::string head = text.substr(0, text.size() - tail.size());
        dl->AddText(a.fontBold, lfs, ImVec2(out[k].x, out[k].y), col, head.c_str());
        const float hw = a.fontBold->CalcTextSizeA(lfs, 1e9f, 0, head.c_str()).x;
        dl->AddText(a.fontBold, lfs, ImVec2(out[k].x + hw, out[k].y), P.textDim, tail.c_str());
      } else {
        dl->AddText(a.fontBold, lfs, ImVec2(out[k].x, out[k].y), col, text.c_str());
      }
      continue;
    }
    const ImU32 col = t.muted || (t.dim && !t.selected) ? P.textFaint : P.text;
    const std::string& text = out[k].text;
    const std::string suffix = " " + std::to_string(t.index);
    if (in[k].name != t.name && text.size() > suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0) {
      const std::string head = text.substr(0, text.size() - suffix.size());
      dl->AddText(a.fontBold, lfs, ImVec2(out[k].x, out[k].y), col, head.c_str());
      const float hw = a.fontBold->CalcTextSizeA(lfs, 1e9f, 0, head.c_str()).x;
      dl->AddText(a.fontRegular, lfs, ImVec2(out[k].x + hw, out[k].y), P.textFaint, suffix.c_str());
    } else {
      dl->AddText(a.fontBold, lfs, ImVec2(out[k].x, out[k].y), col, text.c_str());
    }
  }
  for (size_t k = 0; k < in.size(); ++k)
    if (in[k].chip) drawChip(a, dl, v.toks[who[k]].name, in[k].cx, in[k].y, labelSize(v.toks[who[k]].depth), in[k].minX - 8, in[k].maxX + 8);
}

// Compact groups: a closed group's chip (cards stacked behind a face with the count and a strip of the
// members' colours), or the tray opening out of it (0 < open < 1): the box grows from the chip and the
// tiles fan out to their cells.
void drawCompactGroup(App& a, ImDrawList* dl, size_t gi, bool target) {
  const auto& P = pal();
  View& v = gView;
  const Grp& gr = v.groups[gi];
  const Song& sg = song(a);
  const float s = v.g.scale;
  const st::Chip& c = gr.chip;
  const float e = st::openEase(gr.open);
  if (e > 0) {
    const st::Rect b = st::lerpRect(c.hit, gr.tray.box, e);
    const float rad = corner(c.face.w() * 0.25f + (14 * s - c.face.w() * 0.25f) * e);
    dl->AddRectFilled(ImVec2(b.x0, b.y0), ImVec2(b.x1, b.y1), v.tray, rad);
    if (v.trk) trackerBevel(dl, ImVec2(b.x0, b.y0), ImVec2(b.x1, b.y1));
    else dl->AddRect(ImVec2(b.x0, b.y0), ImVec2(b.x1, b.y1), theme::withAlpha(P.lineStrong, 0.4f + 0.6f * e), rad);
    for (size_t k : gr.toks) {
      const Tok& t = v.toks[k];
      if (t.cell < 0) continue;
      const st::Rect r = st::lerpRect(c.face, t.cellR, e);
      drawFace(a, dl, t, ImVec2(std::round(r.x0), std::round(r.y0)), std::round(r.w()), std::clamp(0.35f + e, 0.0f, 1.0f));
    }
    return;
  }
  const st::Rect& f = c.face;
  const float side = f.w(), rad = corner(side * 0.25f);
  if (dragging(v.toks[gr.toks.front()].id) && L.drag.moved) {  // the whole group is being moved: where it was
    dashedRect(dl, ImVec2(c.hit.x0, c.hit.y0), ImVec2(c.hit.x1, c.hit.y1), P.textFaint, 1.2f);
    return;
  }
  // The cards behind: the next members' colours, each a step up and to the right, parted by a hairline.
  for (int k = c.cards; k >= 1; --k) {
    const float o = st::kStackStep * s * static_cast<float>(k);
    const Tok& m = v.toks[gr.toks[std::min(static_cast<size_t>(k), gr.toks.size() - 1)]];
    const ImU32 col = theme::mix(faceOf(sg.mixer[m.index], gr.spot.depth, v.stage), v.stage, 0.08f * static_cast<float>(k));
    const ImVec2 mn(f.x0 + o, f.y0 - o), mx(f.x1 + o, f.y1 - o);
    dl->AddRectFilled(mn, mx, col, rad);
    dl->AddRect(mn, mx, v.stage, rad, 0, 1.5f);
  }
  // The face: the count, and a strip of up to six members' colours along its foot.
  const ImVec2 mn(f.x0, f.y0), mx(f.x1, f.y1);
  bool anySel = false, live = false, allMuted = true, anySolo = false;
  for (size_t k : gr.toks) {
    const Tok& t = v.toks[k];
    anySel = anySel || t.selected, live = live || t.live, allMuted = allMuted && t.muted, anySolo = anySolo || t.solo;
  }
  const ImU32 face = theme::mix(v.tray, P.text, P.dark ? 0.13f : 0.10f);
  dl->AddRectFilled(mn, mx, face, rad);
  if (v.trk) trackerBevel(dl, mn, mx);
  else dl->AddRect(mn, mx, theme::withAlpha(P.lineStrong, 0.9f), rad, 0, 1.0f);
  if (L.hoverChip == static_cast<int>(gi) || target) dl->AddRectFilled(mn, mx, IM_COL32(255, 255, 255, 18), rad);
  char b[24];
  std::snprintf(b, sizeof b, "%zu", gr.toks.size());
  const float fs = std::round(side * 0.36f);
  const ImVec2 ts = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, b);
  const float stripH = std::max(4.0f, std::round(side * 0.11f)), inset = std::round(side * 0.18f);
  const float cy = (f.y0 + f.y1 - stripH - 4 * s) * 0.5f;
  dl->AddText(a.fontBold, fs, ImVec2(std::round((f.x0 + f.x1 - ts.x) * 0.5f), std::round(cy - ts.y * 0.5f)), allMuted ? P.textFaint : P.text, b);
  const size_t n = std::min<size_t>(gr.toks.size(), 6);
  const float sx0 = f.x0 + inset, sx1 = f.x1 - inset, sy1 = std::round(f.y1 - side * 0.16f), sy0 = sy1 - stripH;
  const float seg = (sx1 - sx0) / static_cast<float>(n);
  for (size_t k = 0; k < n; ++k) {
    const bool more = k + 1 == n && gr.toks.size() > n;
    const Tok& t = v.toks[gr.toks[k]];
    const ImU32 col = more ? P.textFaint : t.muted ? theme::withAlpha(P.textFaint, 0.6f) : theme::content(sg.mixer[t.index].color);
    const ImDrawFlags fl = k == 0 && n == 1 ? ImDrawFlags_RoundCornersAll : k == 0 ? ImDrawFlags_RoundCornersLeft : k + 1 == n ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersNone;
    dl->AddRectFilled(ImVec2(std::round(sx0 + seg * static_cast<float>(k)), sy0), ImVec2(std::round(sx0 + seg * static_cast<float>(k + 1)) - (k + 1 < n ? 1.0f : 0.0f), sy1), col,
                      corner(stripH * 0.5f), fl);
  }
  if (live) dl->AddCircleFilled(ImVec2(mn.x + 4, mn.y + 4), 2.5f, P.accent, 10);  // automation plays a member
  if (anySolo) {
    const ImVec2 sc(mx.x - 1, mn.y + 1);
    dl->AddCircleFilled(sc, 7.5f, P.solo, 16);
    const ImVec2 t2 = a.fontBold->CalcTextSizeA(9.0f, 1e9f, 0, "S");
    dl->AddText(a.fontBold, 9.0f, ImVec2(std::round(sc.x - t2.x * 0.5f), std::round(sc.y - t2.y * 0.5f)), theme::contrastText(P.solo), "S");
  }
  if (anySel || target) {
    const float g3 = 3.0f;
    dl->AddRect(ImVec2(c.hit.x0 - g3, c.hit.y0 - g3), ImVec2(c.hit.x1 + g3, c.hit.y1 + g3), P.hot, corner(rad + g3), 0, 2.0f);
  }
}

// The peek over a closed group's chip: who is there, and that a click opens it.
void drawPeek(App& a, size_t gi) {
  const auto& P = pal();
  const View& v = gView;
  const Grp& gr = v.groups[gi];
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float fs = theme::kFontCaption, pad = 10, row = fs + 7, sw = 9;
  char title[64];
  std::snprintf(title, sizeof title, "%s", i18n::plural(static_cast<long>(gr.toks.size()), "%d track at this spot", "%d tracks at this spot").c_str());
  const char* foot = i18n::tr("Click to open \xC2\xB7 drag to move them all");
  const size_t cap = gr.toks.size() > 8 ? 7 : gr.toks.size();
  float w = std::max(a.fontBold->CalcTextSizeA(fs, 1e9f, 0, title).x, a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, foot).x);
  for (size_t k = 0; k < cap; ++k) w = std::max(w, sw + 7 + a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, v.toks[gr.toks[k]].name.c_str()).x);
  w = std::round(w + pad * 2);
  const size_t rows = cap + (gr.toks.size() > cap ? 1 : 0);
  const float h = std::round(pad + row + 4 + static_cast<float>(rows) * row + 6 + row + pad - 6);
  ImVec2 mn(std::round(gr.chip.hit.x1 + 12), std::round(gr.chip.hit.y0 - 4));
  const ImVec2 vp = ImGui::GetMainViewport()->Pos, vs = ImGui::GetMainViewport()->Size;
  if (mn.x + w > vp.x + vs.x - 4) mn.x = std::round(gr.chip.hit.x0 - 12 - w);
  if (mn.y + h > vp.y + vs.y - 4) mn.y = std::round(vp.y + vs.y - 4 - h);
  mn.y = std::max(mn.y, vp.y + 4);
  dl->AddRectFilled(mn, ImVec2(mn.x + w, mn.y + h), theme::popupBg(P), 6);
  dl->AddRect(mn, ImVec2(mn.x + w, mn.y + h), P.lineStrong, 6);
  float y = mn.y + pad - 2;
  dl->AddText(a.fontBold, fs, ImVec2(mn.x + pad, y), P.text, title);
  y += row + 4;
  for (size_t k = 0; k < cap; ++k) {
    const Tok& t = v.toks[gr.toks[k]];
    const ImU32 col = theme::content(song(a).mixer[t.index].color);
    const float cy = std::round(y + fs * 0.5f + 1);
    dl->AddRectFilled(ImVec2(mn.x + pad, cy - sw * 0.5f), ImVec2(mn.x + pad + sw, cy + sw * 0.5f), t.muted ? P.textFaint : col, 2.5f);
    dl->AddText(a.fontRegular, fs, ImVec2(mn.x + pad + sw + 7, y), t.muted ? P.textFaint : P.text, t.name.c_str());
    y += row;
  }
  if (gr.toks.size() > cap) {
    char b[48];
    std::snprintf(b, sizeof b, "%s", i18n::plural(static_cast<long>(gr.toks.size() - cap), "and %d more", "and %d more").c_str());
    dl->AddText(a.fontRegular, fs, ImVec2(mn.x + pad + sw + 7, y), P.textDim, b);
    y += row;
  }
  y += 2;
  dl->AddLine(ImVec2(mn.x + 1, std::round(y) + 0.5f), ImVec2(mn.x + w - 1, std::round(y) + 0.5f), P.line);
  dl->AddText(a.fontRegular, fs, ImVec2(mn.x + pad, y + 5), P.textDim, foot);
}

// The groups: `closedOnly` (compact groups, before the names, so a name behind a chip stays readable)
// the closed chips; else every other group (every group without compact groups).
void drawTrays(App& a, ImDrawList* dl, bool closedOnly) {
  const auto& P = pal();
  View& v = gView;
  const st::Geo& g = v.g;
  const Drag& d = L.drag;
  const float s = g.scale;
  const bool one = onlyOneSelected(a);
  std::vector<size_t> order(v.groups.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return v.groups[x].ring.y < v.groups[y].ring.y; });
  if (v.compact)  // closed chips first (far to near), an opening or open tray over them all
    std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return v.groups[x].open < v.groups[y].open; });
  auto measure = [&](const std::string& t) { return a.fontBold->CalcTextSizeA(12.0f, 1e9f, 0, t.c_str()).x; };
  for (size_t gi : order) {
    const Grp& gr = v.groups[gi];
    const st::Tray& tr = gr.tray;
    if (closedOnly != (v.compact && gr.open <= 0)) continue;
    // The footprint at the real spot: the selected member's, else the first one's.
    const Tok* shown = &v.toks[gr.toks.front()];
    for (size_t k : gr.toks)
      if (v.toks[k].selected) {
        shown = &v.toks[k];
        break;
      }
    {
      const Foot f = footOf(*shown);
      const ImU32 col = theme::withAlpha(theme::content(song(a).mixer[shown->index].color), P.dark ? 0.20f : 0.24f);
      if (v.trk) trackerFoot(dl, ImVec2(f.cx, f.y), f.rx, g.footRy(f.depth), col);
      else dl->AddEllipseFilled(ImVec2(f.cx, f.y), ImVec2(f.rx, g.footRy(f.depth)), col);
      if (one && shown->id == a.selMixer && d.mode != Drag::Move)
        for (float sx : {-1.0f, 1.0f}) {
          if (v.trk) {
            trackerHandle(dl, ImVec2(f.cx + sx * f.rx, f.y), kHandleR * s, P.hot, v.stage);
            continue;
          }
          dl->AddCircleFilled(ImVec2(f.cx + sx * f.rx, f.y), kHandleR * s + 2, v.stage, 16);
          dl->AddCircleFilled(ImVec2(f.cx + sx * f.rx, f.y), kHandleR * s, P.hot, 16);
        }
    }
    if (v.compact && gr.open < 1.0f) {
      bool target = false;
      if (d.mode == Drag::Move && d.target >= 0 && static_cast<size_t>(d.target) < d.obsMember.size())
        if (const ObjectId om = d.obsMember[static_cast<size_t>(d.target)]; om != kNoId)
          for (size_t k : gr.toks) target = target || v.toks[k].id == om;
      drawCompactGroup(a, dl, gi, target);
      continue;
    }
    // The ring with its dot: the only thing at the true place.
    const ImVec2 rc(gr.ring.x, gr.ring.y);
    dl->AddEllipse(rc, ImVec2(16 * s, 5 * s), P.textDim, 0, 24, 1.5f);
    dl->AddCircleFilled(rc, 2.0f * s, P.textDim, 8);
    // The tray and its stem.
    const ImVec2 b0(tr.box.x0, tr.box.y0), b1(tr.box.x1, tr.box.y1);
    const float sx = gl::clampSafe(gr.ring.x, b0.x + 20 * s, b1.x - 20 * s);
    const float rad = corner(14 * s);
    dl->AddRectFilled(b0, b1, v.tray, rad);
    if (v.trk) trackerBevel(dl, b0, b1);
    else dl->AddRect(b0, b1, P.lineStrong, rad);
    if (tr.above) {
      dl->AddTriangleFilled(ImVec2(sx - 7 * s, b1.y - 1), ImVec2(sx + 7 * s, b1.y - 1), ImVec2(sx, b1.y + 8 * s), v.tray);
      dl->AddLine(ImVec2(sx - 7 * s, b1.y), ImVec2(sx, b1.y + 8 * s), P.lineStrong);
      dl->AddLine(ImVec2(sx + 7 * s, b1.y), ImVec2(sx, b1.y + 8 * s), P.lineStrong);
    } else {
      dl->AddTriangleFilled(ImVec2(sx + 7 * s, b0.y + 1), ImVec2(sx - 7 * s, b0.y + 1), ImVec2(sx, b0.y - 8 * s), v.tray);
      dl->AddLine(ImVec2(sx - 7 * s, b0.y), ImVec2(sx, b0.y - 8 * s), P.lineStrong);
      dl->AddLine(ImVec2(sx + 7 * s, b0.y), ImVec2(sx, b0.y - 8 * s), P.lineStrong);
    }
    std::vector<std::string> names;
    for (size_t k : gr.toks) names.push_back(v.toks[k].name);
    const Tok* chip = nullptr;
    for (size_t k : gr.toks) {
      const Tok& t = v.toks[k];
      if (t.cell < 0) continue;
      const st::Rect& c = tr.cells[static_cast<size_t>(t.cell)];
      if (dragging(t.id) && d.moved) {  // lifted out: its cell stays until the drop
        dashedRect(dl, ImVec2(t.r.x0, t.r.y0), ImVec2(t.r.x1, t.r.y1), P.textFaint, 1.2f);
        continue;
      }
      drawTile(a, dl, t, t.r, v.hovered == t.id, t.id == a.selMixer);
      if (!a.settings.getBool("ui.stage.labels")) continue;
      if (t.selected || v.hovered == t.id) {
        if (!chip || v.hovered == t.id) chip = &t;
        continue;
      }
      std::vector<std::string> others;
      for (const std::string& n : names)
        if (n != t.name) others.push_back(n);
      const std::string lab = st::cutLabel(t.name, 86.0f * s, measure, others);
      const float lw = measure(lab);
      dl->AddText(a.fontBold, 12.0f, ImVec2(std::round((c.x0 + c.x1 - lw) * 0.5f), std::round(t.r.y1 + 4 * s)),
                  t.muted || (t.dim && !t.selected) ? P.textFaint : P.text, lab.c_str());
    }
    for (size_t k : gr.toks) {  // every selected member's full name (the hovered one last)
      const Tok& t = v.toks[k];
      if (t.cell < 0 || &t == chip || !(t.selected || v.hovered == t.id) || (dragging(t.id) && d.moved) || !a.settings.getBool("ui.stage.labels")) continue;
      drawChip(a, dl, t.name, (t.r.x0 + t.r.x1) * 0.5f, t.r.y1 + 4 * s, 12.0f, b0.x + 2, b1.x - 2);
    }
    if (chip) drawChip(a, dl, chip->name, (chip->r.x0 + chip->r.x1) * 0.5f, chip->r.y1 + 4 * s, 12.0f, b0.x + 2, b1.x - 2);
    if (tr.more > 0) {  // "+N": the rest in a list
      const st::Rect& c = tr.cells.back();
      const float ts = tr.token, cx = (c.x0 + c.x1) * 0.5f;
      const ImVec2 mn(std::round(cx - ts * 0.5f), std::round(c.y0 + 6 * s));
      dl->AddRectFilled(mn, ImVec2(mn.x + ts, mn.y + ts), L.menuGroup == static_cast<int>(gi) ? P.surface600 : P.surface700, corner(ts * 0.25f));
      char b[16];
      std::snprintf(b, sizeof b, "+%d", tr.more);
      const ImVec2 tsz = a.fontBold->CalcTextSizeA(13.0f, 1e9f, 0, b);
      dl->AddText(a.fontBold, 13.0f, ImVec2(std::round(cx - tsz.x * 0.5f), std::round(mn.y + (ts - tsz.y) * 0.5f)), P.text, b);
    }
    // The count chip on the tray's corner.
    char b[24];
    std::snprintf(b, sizeof b, "%zu", gr.toks.size());
    const ImVec2 tsz = a.fontRegular->CalcTextSizeA(10.0f, 1e9f, 0, b);
    const float cw = std::max(16.0f, tsz.x + 9), cx = b1.x - 22 * s;
    dl->AddRectFilled(ImVec2(cx - cw * 0.5f, b0.y - 8), ImVec2(cx + cw * 0.5f, b0.y + 8), P.surface700, corner(8));
    dl->AddText(a.fontRegular, 10.0f, ImVec2(std::round(cx - tsz.x * 0.5f), std::round(b0.y - tsz.y * 0.5f)), P.textDim, b);
  }
}

// The drag on the stage: the target lit, the place it will take, the lifted tokens and the tooltip.
void drawDrag(App& a, ImDrawList* dl) {
  const auto& P = pal();
  View& v = gView;
  const st::Geo& g = v.g;
  const Drag& d = L.drag;
  if (d.mode != Drag::Move || !d.moved) return;
  const float s = g.scale;
  const ImVec2 m = ImGui::GetIO().MousePos;
  v.dropRoom = d.dropRoom;
  v.dragCount = static_cast<int>(d.ids.size());
  if (d.dropRoom >= 0) {  // K-224: over a room in the rooms list: the tracks ride along under the pointer
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    const int n = static_cast<int>(std::min<size_t>(d.ids.size(), 4));
    const float side = 30.0f;
    for (int k = n; k-- > 0;) {
      const Tok* t = tokOf(d.ids[static_cast<size_t>(k)]);
      if (!t) continue;
      const ImVec2 mn(std::round(m.x + 14 + 5.0f * static_cast<float>(k)), std::round(m.y + 8 + 4.0f * static_cast<float>(k)));
      fg->AddRectFilled(ImVec2(mn.x + 2, mn.y + 4), ImVec2(mn.x + side + 2, mn.y + side + 4), IM_COL32(0, 0, 0, 60), side * 0.25f);
      Tok lifted = *t;
      lifted.dim = false;
      drawFace(a, fg, lifted, mn, side, 1.0f);
    }
    if (d.ids.size() > 1) {  // the count on the stack
      char b[24];
      std::snprintf(b, sizeof b, "%zu", d.ids.size());
      const ImVec2 tsz = a.fontBold->CalcTextSizeA(10.0f, 1e9f, 0, b);
      const float cw = std::max(16.0f, tsz.x + 9), cx = m.x + 14 + side + 5.0f * static_cast<float>(n - 1), cy = m.y + 8;
      fg->AddRectFilled(ImVec2(cx - cw * 0.5f, cy - 8), ImVec2(cx + cw * 0.5f, cy + 8), P.hot, 8);
      fg->AddText(a.fontBold, 10.0f, ImVec2(std::round(cx - tsz.x * 0.5f), std::round(cy - tsz.y * 0.5f)), P.surface950, b);
    }
    const Song& sg = song(a);
    char b[200];
    if (d.dropRoom == shownRoom(a)) {
      const float tipX = railRows().empty() ? m.x + 28 : std::max(m.x + 28, railRows().front().x1 + 10);
      floatTip(a, ImVec2(tipX, m.y + 8), i18n::tr("Already in this room"), i18n::tr("Drop on another room to move them there"));
    } else {
      if (d.ids.size() == 1) std::snprintf(b, sizeof b, i18n::tr("Move 1 track to %s"), roomops::roomName(sg, d.dropRoom).c_str());
      else std::snprintf(b, sizeof b, "%s", i18n::plural(static_cast<long>(d.ids.size()), "Move %d track to %s", "Move %d tracks to %s", roomops::roomName(sg, d.dropRoom)).c_str());
      const float tipX = railRows().empty() ? m.x + 28 : std::max(m.x + 28, railRows().front().x1 + 10);  // beside the list, not over the next room
      floatTip(a, ImVec2(tipX, m.y + 8), b, i18n::tr("They keep their places and take on its sound"));
    }
    return;
  }
  // The join target.
  if (d.target >= 0) {
    const st::Obstacle& o = d.obs[static_cast<size_t>(d.target)];
    if (d.obsName[static_cast<size_t>(d.target)].empty() && !d.obsOpen[static_cast<size_t>(d.target)]) {
      // compact groups: a closed chip lights up itself (drawCompactGroup)
    } else if (d.obsName[static_cast<size_t>(d.target)].empty()) {  // a tray
      st::Rect hl = o.r;  // compact groups: the open tray itself (its obstacle also takes in the chip under it)
      if (v.compact)
        for (const Grp& gr : v.groups)
          for (size_t t : gr.toks)
            if (v.toks[t].id == d.obsMember[static_cast<size_t>(d.target)]) hl = gr.tray.box;
      dl->AddRect(ImVec2(hl.x0, hl.y0), ImVec2(hl.x1, hl.y1), P.hot, 14 * s, 0, 1.5f);
      {  // its count chip lights up too
        char b[16];
        std::snprintf(b, sizeof b, "%d", d.obsCount[static_cast<size_t>(d.target)]);
        const ImVec2 tsz = a.fontBold->CalcTextSizeA(10.0f, 1e9f, 0, b);
        const float cw = std::max(16.0f, tsz.x + 9), cx = hl.x1 - 22 * s;
        dl->AddRectFilled(ImVec2(cx - cw * 0.5f, hl.y0 - 8), ImVec2(cx + cw * 0.5f, hl.y0 + 8), P.hot, 8);
        dl->AddText(a.fontBold, 10.0f, ImVec2(std::round(cx - tsz.x * 0.5f), std::round(hl.y0 - tsz.y * 0.5f)), P.surface950, b);
      }
      const st::Rect& rg = d.obsRing[static_cast<size_t>(d.target)];
      dl->AddEllipse(ImVec2((rg.x0 + rg.x1) * 0.5f, (rg.y0 + rg.y1) * 0.5f), ImVec2(16 * s, 5 * s), P.hot, 0, 24, 1.5f);
      if (!v.compact) {  // the cell it will take (compact groups: only the lit tray, no placeholder)
        const st::Pt ring{(rg.x0 + rg.x1) * 0.5f, (rg.y0 + rg.y1) * 0.5f};
        const int n = d.obsCount[static_cast<size_t>(d.target)];
        const st::Tray nt = st::trayLayout(g, ring, n + 1, stageMinX(g, g.backY) + 4, stageMaxX(g, g.backY) - 4, v.body0.y + 4, trayMaxY());
        const st::Rect& c = nt.cells[std::min(static_cast<size_t>(n), nt.cells.size() - 1)];
        const float ts = nt.token, cx = (c.x0 + c.x1) * 0.5f;
        dashedRect(dl, ImVec2(cx - ts * 0.5f, c.y0 + 6 * s), ImVec2(cx + ts * 0.5f, c.y0 + 6 * s + ts), P.hot, 1.5f);
      }
    } else {
      dl->AddRect(ImVec2(o.r.x0 - 3, o.r.y0 - 3), ImVec2(o.r.x1 + 3, o.r.y1 + 3), P.hot, corner(o.r.w() * 0.25f + 3), 0, 2.0f);
    }
  } else if (!d.outside) {  // the place it will take, and how wide it is
    if (const Tok* t = tokOf(d.anchor)) {
      Tok f = *t;
      const st::Rect r = g.token(d.pan, d.depth);
      f.r = r, f.group = -1, f.depth = d.depth;
      const Foot ft = footOf(f);
      const int n = v.trk ? 0 : 40;  // the Tracker look: the diamond's outline, dashed
      if (v.trk) trackerFootDashed(dl, ImVec2(ft.cx, ft.y), ft.rx, g.footRy(d.depth), theme::withAlpha(P.text, 0.45f));
      for (int k = 0; k < n; k += 2) {
        const float a0 = 6.2831853f * static_cast<float>(k) / n, a1 = 6.2831853f * static_cast<float>(k + 1) / n;
        dl->AddLine(ImVec2(ft.cx + ft.rx * std::cos(a0), ft.y + g.footRy(d.depth) * std::sin(a0)),
                    ImVec2(ft.cx + ft.rx * std::cos(a1), ft.y + g.footRy(d.depth) * std::sin(a1)), theme::withAlpha(P.text, 0.45f), 1.2f);
      }
    }
  }
  // The lifted tokens: the anchor under the pointer, the others keeping their offsets.
  const ImVec2 ac(m.x - d.grab.x, m.y - d.grab.y);
  const st::Pt ap = g.at(d.pan, d.depth);
  for (size_t k = 0; k < d.ids.size(); ++k) {
    const Tok* t = tokOf(d.ids[k]);
    if (!t) continue;
    const double pk = std::clamp(d.pan0[k] + (d.pan - d.aPan0), -1.0, 1.0), dk = std::clamp(d.depth0[k] + (d.depth - d.aDepth0), 0.0, 1.0);
    const st::Pt pp = g.at(pk, dk);
    const ImVec2 c = d.ids[k] == d.anchor ? ac : ImVec2(ac.x + pp.x - ap.x, ac.y + pp.y - ap.y);
    const float side = g.side(dk);
    const ImVec2 mn(std::round(c.x - side * 0.5f), std::round(c.y - side * 0.5f - 8 * s));
    for (int sh = 0; sh < 3; ++sh) {  // one soft shadow: three stacked translucent shapes
      const float gw = 3.0f + 4.0f * static_cast<float>(sh);
      dl->AddRectFilled(ImVec2(mn.x - gw * 0.5f, mn.y + 14 * s - gw * 0.3f), ImVec2(mn.x + side + gw * 0.5f, mn.y + side + 14 * s + gw * 0.5f),
                        IM_COL32(0, 0, 0, 30), side * 0.25f + gw * 0.5f);
    }
    Tok lifted = *t;
    lifted.depth = dk;
    lifted.dim = false;
    drawTile(a, dl, lifted, st::Rect{mn.x, mn.y, mn.x + side, mn.y + side}, false, true);
    if (d.ids[k] == d.anchor) drawChip(a, dl, t->name, c.x, mn.y + side + 6, 12.0f, v.body0.x + 4, v.body1.x - 4);
  }
  // The tooltip: what the drop does.
  std::string l1, l2;
  const Tok* at = tokOf(d.anchor);
  if (!d.outside) {
    gView.dragId = d.anchor;
    gView.dragPan = d.target >= 0 ? d.obs[static_cast<size_t>(d.target)].pan : d.pan;
    gView.dragDepth = d.target >= 0 ? d.obs[static_cast<size_t>(d.target)].depth : d.depth;
  }
  if (d.outside) {
    l1 = i18n::tr("Off the stage");
    l2 = i18n::tr("Let go here and it goes back");
  } else if (d.target >= 0) {
    const size_t k = static_cast<size_t>(d.target);
    const st::Obstacle& o = d.obs[k];
    char b[160];
    if (d.obsName[k].empty()) {
      std::snprintf(b, sizeof b, i18n::tr("Join the group: %s"), placeWords(o.pan, o.depth).c_str());
      l1 = b;
      if (d.obsOpen[k]) std::snprintf(b, sizeof b, i18n::tr("Same spot as the other %d. Drop to join."), d.obsCount[k]);
      else std::snprintf(b, sizeof b, i18n::tr("Same spot as the other %d. Drop to join, or hold to open it."), d.obsCount[k]);
      l2 = b;
    } else {
      std::snprintf(b, sizeof b, i18n::tr("Join %s: %s"), d.obsName[k].c_str(), placeWords(o.pan, o.depth).c_str());
      l1 = b;
      l2 = i18n::tr("Takes its exact spot. Drop to join.");
    }
  } else if (at && d.fromTray) {
    // Out of a group: where it goes, and that only this track moves.
    const char* back = d.depth > d.aDepth0 + 0.02 ? i18n::tr("further back") : d.depth < d.aDepth0 - 0.02 ? i18n::tr("nearer") : "";
    const char* side = d.pan > d.aPan0 + 0.02 ? i18n::tr("more to the right") : d.pan < d.aPan0 - 0.02 ? i18n::tr("more to the left") : "";
    std::string where = std::string(back) + (*back && *side ? ", " : "") + side;
    l1 = where.empty() ? std::string(i18n::tr("Out of the group")) : std::string(i18n::tr("Out of the group:")) + " " + where;
    char b[160];
    std::snprintf(b, sizeof b, i18n::tr("Only %s moves. Drop it back on the group to rejoin."), at->name.c_str());
    l2 = b;
  } else if (at) {
    l1 = i18n::tr(st::moveDepthLine(d.aDepth0, d.depth));
    const char* side = st::moveSideLine(d.aPan0, d.pan);
    l2 = side && *side ? i18n::tr(side) : "";
  }
  if (!l1.empty()) floatTip(a, ImVec2(m.x + 28, m.y + 6), l1, l2);
}

// K-224: the box being dragged on the empty stage, over the tokens: a clear outline, a faint fill and how
// many tracks it holds.
void drawBand(App& a, ImDrawList* dl) {
  const Drag& d = L.drag;
  if (d.mode != Drag::Band || !d.bandLive || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
  const auto& P = pal();
  const ImVec2 m = ImGui::GetIO().MousePos;
  const stagesel::Box b = stagesel::Box::of(d.press.x, d.press.y, m.x, m.y);
  const ImVec2 b0(std::floor(b.x0) + 0.5f, std::floor(b.y0) + 0.5f), b1(std::floor(b.x1) + 0.5f, std::floor(b.y1) + 0.5f);
  dl->AddRectFilled(b0, b1, theme::withAlpha(P.accent, 0.13f), 2.0f);
  dl->AddRect(b0, b1, P.accent, 2.0f, 0, 1.5f);
  size_t n = 0;
  for (const Tok& t : gView.toks) n += t.selected ? 1 : 0;
  char c[48];
  const char* how = d.bandMode == stagesel::BandMode::Add ? "+ " : d.bandMode == stagesel::BandMode::Toggle ? "\xC2\xB1 " : "";
  if (n == 1) std::snprintf(c, sizeof c, "%s%s", how, i18n::tr("1 track"));
  else std::snprintf(c, sizeof c, "%s", i18n::pluralf(static_cast<long>(n), "%s%zu track", "%s%zu tracks", how, n).c_str());
  const float fs = theme::kFontCaption;
  const ImVec2 ts = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, c);
  // The count sits by the pointer's corner, inside the stage.
  float x = m.x + 12, y = m.y + 14;
  if (x + ts.x + 12 > gView.body1.x - 4) x = m.x - ts.x - 20;
  if (y + ts.y + 6 > gView.panel0.y - 4) y = m.y - ts.y - 18;
  dl->AddRectFilled(ImVec2(x, y), ImVec2(x + ts.x + 12, y + ts.y + 6), P.accent, 4.0f);
  dl->AddText(a.fontBold, fs, ImVec2(std::round(x + 6), std::round(y + 3)), theme::contrastText(P.accent), c);
}

// Spread out, Arrange by sound or a preset, before Apply: dashed outlines where every track would go.
std::vector<st::Rect> gPreviewRects;
void drawPreview(App& a, ImDrawList* dl, const Preview& pv, bool hoverOnly) {
  const auto& P = pal();
  View& v = gView;
  const st::Geo& g = v.g;
  std::vector<st::Rect> rects;
  for (size_t k = 0; k < pv.ids.size(); ++k) rects.push_back(g.token(pv.to[k].pan, pv.to[k].depth));
  const std::vector<float> off = st::separate(rects, st::kGap * g.scale);
  for (size_t k = 0; k < rects.size(); ++k) rects[k].x0 += off[k], rects[k].x1 += off[k];
  if (!hoverOnly) gPreviewRects = rects;
  auto measure = [&](const std::string& t) { return a.fontBold->CalcTextSizeA(12.0f, 1e9f, 0, t.c_str()).x; };
  for (size_t k = 0; k < pv.ids.size(); ++k) {
    const Tok* t = tokOf(pv.ids[k]);
    if (!t) continue;
    const st::Rect& r = rects[k];
    const ImU32 col = theme::content(song(a).mixer[t->index].color);
    dashedRect(dl, ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), theme::withAlpha(col, hoverOnly ? 0.7f : 0.9f), 1.2f);
    if (!hoverOnly) {
      const ImVec2 c((r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f);
      if (t->icon > 0) trackicons::draw(dl, t->icon, c, std::round(r.w() * 0.4f), col);
      const std::string lab = st::cutLabel(t->name, r.w() * 2.6f, measure);
      const float lw = measure(lab);
      dl->AddText(a.fontBold, 12.0f, ImVec2(std::round(c.x - lw * 0.5f), std::round(r.y1 + 7)), P.textDim, lab.c_str());
      if (k < pv.why.size() && pv.why[k].source == 0) {  // not sure: "?" on the tile's corner
        const ImVec2 q(r.x1 - 1, r.y0 + 1);
        dl->AddCircleFilled(q, 7.0f, P.surface600, 16);
        const ImVec2 ts = a.fontBold->CalcTextSizeA(10.0f, 1e9f, 0, "?");
        dl->AddText(a.fontBold, 10.0f, ImVec2(std::round(q.x - ts.x * 0.5f), std::round(q.y - ts.y * 0.5f)), P.text, "?");
      }
    }
  }
}

// ---------------------------------------------------------------- dragging
// What a dropped token must not rest on: the tokens and trays of every track it does not move, at the
// places they will have once it is gone (a group it leaves may become a single token).
void buildObstacles(App& a) {
  (void)a;
  Drag& d = L.drag;
  View& v = gView;
  const st::Geo& g = v.g;
  d.obs.clear(), d.obsName.clear(), d.obsCount.clear(), d.obsRing.clear(), d.obsMember.clear(), d.obsOpen.clear();
  std::vector<st::Pos> pts;
  std::vector<size_t> who;
  for (size_t i = 0; i < v.toks.size(); ++i)
    if (!dragging(v.toks[i].id)) pts.push_back({v.toks[i].id, v.toks[i].pan, v.toks[i].depth}), who.push_back(i);
  std::vector<bool> grouped(pts.size(), false);
  for (const auto& mem : st::groups(pts)) {
    const st::Pos sp = st::spotOf(pts, mem);
    const st::Pt ring = ringOf(g, sp.pan, sp.depth);
    const st::Tray tr = st::trayLayout(g, ring, static_cast<int>(mem.size()), stageMinX(g, g.backY) + 4, stageMaxX(g, g.backY) - 4, v.body0.y + 4,
                                       trayMaxY());
    st::Obstacle o;
    o.r = v.compact ? st::chipLayout(g, sp.pan, sp.depth, static_cast<int>(mem.size())).hit : tr.box;  // compact: moveFrame keeps it current
    o.pan = sp.pan, o.depth = sp.depth, o.key = static_cast<int>(d.obs.size());
    d.obs.push_back(o);
    d.obsMember.push_back(pts[mem.front()].id);
    d.obsOpen.push_back(v.compact ? 0 : 1);
    d.obsName.push_back("");
    d.obsCount.push_back(static_cast<int>(mem.size()));
    d.obsRing.push_back({ring.x - 16 * g.scale, ring.y - 5 * g.scale, ring.x + 16 * g.scale, ring.y + 5 * g.scale});
    for (size_t k : mem) grouped[k] = true;
  }
  for (size_t k = 0; k < pts.size(); ++k) {
    if (grouped[k]) continue;
    const Tok& t = v.toks[who[k]];
    st::Obstacle o;
    o.r = g.token(t.pan, t.depth);
    o.pan = t.pan, o.depth = t.depth, o.key = static_cast<int>(d.obs.size());
    d.obs.push_back(o);
    d.obsMember.push_back(kNoId);
    d.obsOpen.push_back(0);
    d.obsName.push_back(t.name);
    d.obsCount.push_back(1);
    d.obsRing.push_back({});
  }
}

bool snapOn(App& a) { return a.settings.getBool("ui.stage.snap") && !(ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper); }

void beginPress(App& a, ObjectId anchor, ImVec2 m, const st::Rect& r, bool fromTray) {
  Drag& d = L.drag;
  d = Drag{};
  d.mode = Drag::Press;
  d.anchor = anchor;
  d.press = m;
  d.grab = ImVec2(m.x - (r.x0 + r.x1) * 0.5f, m.y - (r.y0 + r.y1) * 0.5f);
  d.from = r;
  d.fromTray = fromTray;
  for (ObjectId id : scopeOf(a, anchor)) {
    if (locked(a, id)) continue;
    const MixerTrack* t = song(a).mixerTrack(id);
    if (!t) continue;
    d.ids.push_back(id);
    d.pan0.push_back(t->pan);
    d.depth0.push_back(t->depth);
    d.sep0.push_back(t->stereoSep);
    if (id == anchor) d.aPan0 = t->pan, d.aDepth0 = t->depth, d.aSep0 = t->stereoSep;
  }
  d.pan = d.aPan0, d.depth = d.aDepth0;
  // The grab point on the floor: a token lifted from a tray keeps the pointer at the tray token's centre.
  if (fromTray) d.grab = ImVec2(0, 0);
}

void moveFrame(App& a) {
  Drag& d = L.drag;
  View& v = gView;
  const st::Geo& g = v.g;
  const ImGuiIO& io = ImGui::GetIO();
  const float speed = io.KeyShift ? 0.25f : 1.0f;
  d.virt.x += io.MouseDelta.x * speed;
  d.virt.y += io.MouseDelta.y * speed;
  if (d.mode == Drag::Press) {
    if (std::fabs(io.MousePos.x - d.press.x) + std::fabs(io.MousePos.y - d.press.y) < 4.0f || d.ids.empty()) return;
    d.mode = Drag::Move;
    d.moved = true;
    buildObstacles(a);
  }
  if (v.compact && !d.lifted) {  // the tray a tile was lifted out of stays open a moment
    d.lifted = true;
    if (d.fromTray) L.liftFrom = d.anchor;
  }
  // The token's centre: where it was grabbed plus the pointer's (fine) travel.
  const ImVec2 c((d.from.x0 + d.from.x1) * 0.5f + d.virt.x, (d.from.y0 + d.from.y1) * 0.5f + d.virt.y);
  const ImVec2 cc = d.fromTray ? ImVec2(io.MousePos.x, io.MousePos.y) : c;
  double dep = std::clamp(g.dOfY(cc.y), 0.0, 1.0);
  const bool snap = snapOn(a);
  if (snap) dep = st::snapDepth(dep);
  double pan = g.panOfX(cc.x, dep);
  if (snap) pan = st::snapPan(pan, 0.03);
  d.pan = pan, d.depth = dep;
  const ImVec2 m = io.MousePos;
  // Compact groups: a group answers the drag at its chip while closed, at its whole tray while open; the
  // group under the pointer opens after a moment (core/StageCompact.h).
  if (v.compact) {
    L.dragOver = kNoId;
    for (size_t k = 0; k < d.obs.size(); ++k) {
      if (d.obsMember[k] == kNoId) continue;
      for (const Grp& gr : v.groups) {
        bool has = false;
        for (size_t t : gr.toks) has = has || v.toks[t].id == d.obsMember[k];
        if (!has) continue;
        // Open: the tray, its chip and the stem between them (the pointer resting on the chip keeps it open).
        const st::Rect& tb = gr.tray.box;
        const st::Rect& ch = gr.chip.hit;
        d.obs[k].r = gr.open >= 0.5f ? st::Rect{std::min(tb.x0, ch.x0), std::min(tb.y0, ch.y0), std::max(tb.x1, ch.x1), std::max(tb.y1, ch.y1)} : ch;
        d.obsOpen[k] = gr.open >= 0.5f ? 1 : 0;
        break;
      }
      if (d.obs[k].r.contains(m.x, m.y)) L.dragOver = d.obsMember[k];
    }
  }
  bool overTray = false;
  for (size_t k = 0; k < d.obs.size(); ++k) overTray = overTray || (d.obsName[k].empty() && d.obs[k].r.contains(m.x, m.y));
  d.outside = !g.inside(m.x, m.y) && !overTray;
  // K-224: over a room in the rooms list: the tracks go back to their places and move there on the drop.
  d.dropRoom = railRowAt(m);
  if (d.dropRoom >= 0) d.outside = true;
  d.target = d.outside ? -1 : st::joinTarget(g, pan, dep, {m.x, m.y}, d.obs, io.KeyAlt);
  // The sound follows the drag.
  for (size_t k = 0; k < d.ids.size(); ++k) {
    const double pk = d.outside ? d.pan0[k] : std::clamp(d.pan0[k] + (pan - d.aPan0), -1.0, 1.0);
    const double dk = d.outside ? d.depth0[k] : std::clamp(d.depth0[k] + (dep - d.aDepth0), 0.0, 1.0);
    setIfChanged(a, mixerParam(d.ids[k], MixerParam::Pan), pk);
    setIfChanged(a, mixerParam(d.ids[k], MixerParam::Depth), dk);
  }
}

// The drop: join the target, stay where it was dropped when nothing is in the way, else ease to the
// nearest free place. Off the stage (or Esc) puts everything back. The whole drag is one undo step.
void finishMove(App& a, bool cancel) {
  Drag& d = L.drag;
  View& v = gView;
  const st::Geo& g = v.g;
  if (cancel || d.outside) {
    for (size_t k = 0; k < d.ids.size(); ++k) {
      setIfChanged(a, mixerParam(d.ids[k], MixerParam::Pan), d.pan0[k]);
      setIfChanged(a, mixerParam(d.ids[k], MixerParam::Depth), d.depth0[k]);
    }
    return;
  }
  const ImGuiIO& io = ImGui::GetIO();
  const st::Pt pointer{io.MousePos.x, io.MousePos.y};
  std::vector<st::Obstacle> obs = d.obs;
  const st::Drop dr = st::resolveDrop(g, d.pan, d.depth, pointer, obs, io.KeyAlt);
  std::map<ObjectId, st::Pos> to;
  to[d.anchor] = {d.anchor, dr.pan, dr.depth};
  if (dr.kind != st::Drop::Join) {
    st::Obstacle o;
    o.r = g.token(dr.pan, dr.depth), o.pan = dr.pan, o.depth = dr.depth, o.key = static_cast<int>(obs.size());
    obs.push_back(o);
  }
  const double t0 = now();
  auto ease = [&](ObjectId id, double fromPan, double fromDepth, double toPan, double toDepth) {
    const st::Pt p = g.at(fromPan, fromDepth), q = g.at(toPan, toDepth);
    if (std::fabs(p.x - q.x) + std::fabs(p.y - q.y) > 1.0f) L.ease[id] = Ease{ImVec2(p.x - q.x, p.y - q.y), t0};
  };
  if (dr.kind == st::Drop::Nudged) ease(d.anchor, d.pan, d.depth, dr.pan, dr.depth);
  for (size_t k = 0; k < d.ids.size(); ++k) {
    const ObjectId id = d.ids[k];
    if (id == d.anchor) continue;
    if (std::fabs(d.pan0[k] - d.aPan0) <= st::kJoin && std::fabs(d.depth0[k] - d.aDepth0) <= st::kJoin) {  // it shared the anchor's spot: it still does
      to[id] = {id, dr.pan, dr.depth};
      continue;
    }
    const double pk = std::clamp(d.pan0[k] + (dr.pan - d.aPan0), -1.0, 1.0), dk = std::clamp(d.depth0[k] + (dr.depth - d.aDepth0), 0.0, 1.0);
    const st::Drop o = st::resolveDrop(g, pk, dk, {-1e9f, -1e9f}, obs, false);
    to[id] = {id, o.pan, o.depth};
    if (o.kind == st::Drop::Nudged) ease(id, pk, dk, o.pan, o.depth);
    if (o.kind != st::Drop::Join) {
      st::Obstacle ob;
      ob.r = g.token(o.pan, o.depth), ob.pan = o.pan, ob.depth = o.depth, ob.key = static_cast<int>(obs.size());
      obs.push_back(ob);
    }
  }
  bool back = false;
  for (const auto& [id, p] : to) {
    if (const MixerTrack* m = a.doc.song().mixerTrack(id); m && p.depth > m->depth + 0.01) back = true;
    setIfChanged(a, mixerParam(id, MixerParam::Pan), p.pan);
    setIfChanged(a, mixerParam(id, MixerParam::Depth), p.depth);
  }
  if (back && !shownStage(a).hasRoom() && !a.settings.getBool("ui.stage.roomHinted")) {
    a.settings.set("ui.stage.roomHinted", true);
    L.roomHintUntil = now() + 6.0;
  }
}

void widthFrame(App& a) {
  Drag& d = L.drag;
  const Tok* t = tokOf(d.anchor);
  if (!t) return;
  const ImGuiIO& io = ImGui::GetIO();
  if (!d.moved && std::fabs(io.MousePos.x - d.press.x) < 2.0f) return;
  d.moved = true;
  const Foot f = footOf(*t);
  const double sep = gView.g.sepOfFootRx(f.depth, std::fabs(io.MousePos.x - f.cx));
  const double delta = sep - d.aSep0;
  for (size_t k = 0; k < d.ids.size(); ++k) setIfChanged(a, mixerParam(d.ids[k], MixerParam::StereoSep), std::clamp(d.sep0[k] + delta, -1.0, 1.0));
}

// ---------------------------------------------------------------- edits
void keyEdit(App& a, const char* label, const std::function<void()>& fn) {
  a.doc.amendStep(L.keySerial, [&] {
    a.doc.beginGroup(label);
    fn();
    a.doc.endGroup(false);
  });
  L.keySerial = a.doc.history().stateSerial();
}

void nudge(App& a, const std::vector<ObjectId>& ids, MixerParam p, const std::function<double(double)>& f, const char* label) {
  keyEdit(a, label, [&] {
    for (ObjectId id : ids) {
      if (locked(a, id)) continue;
      const ParamId pid = mixerParam(id, p);
      if (const auto cur = getParam(a.doc.song(), pid)) {
        const double v = f(*cur);
        if (std::fabs(v - *cur) > 1e-9) a.doc.setParam(pid, v, false);
      }
    }
  });
}

void levelStep(App& a, const std::vector<ObjectId>& ids, double notches) {
  nudge(a, ids, MixerParam::Volume, [&](double v) {
    const auto dsc = describeParam(a.doc.song(), mixerParam(ids.front(), MixerParam::Volume));
    if (!dsc) return v;
    return dsc->fromNormalized(std::clamp(dsc->toNormalized(v) + 0.02 * notches, 0.0, 1.0));
  }, "level on stage");
}

void toggleMute(App& a, const std::vector<ObjectId>& ids) {
  const MixerTrack* first = ids.empty() ? nullptr : song(a).mixerTrack(ids.front());
  if (!first) return;
  const bool mute = !first->muted;
  a.doc.beginGroup(mute ? "mute mixer tracks" : "unmute mixer tracks");
  for (ObjectId id : ids) a.doc.setParam(mixerParam(id, MixerParam::Mute), mute ? 1.0 : 0.0, false);
  a.doc.endGroup();
}

void toggleSolo(App& a, const std::vector<ObjectId>& ids) {
  const MixerTrack* first = ids.empty() ? nullptr : song(a).mixerTrack(ids.front());
  if (!first) return;
  const bool solo = !first->solo;
  a.doc.beginGroup("solo mixer track");
  for (ObjectId id : ids) a.doc.editMixerTrack(id, "solo mixer track", [solo](MixerTrack& m) { m.solo = solo; });
  a.doc.endGroup();
}

void renameTrack(App& a, ObjectId id) {
  const Song& s = song(a);
  const int i = s.mixerIndex(id);
  if (i <= 0) return;
  menus::openPrompt(i18n::tr("Rename mixer track"), mixerTrackName(s, static_cast<size_t>(i)), [&a, id](const std::string& n) {
    a.doc.editMixerTrack(id, "rename mixer track", [&](MixerTrack& m) { m.name = n; });
  });
}

void setPlace(App& a, const std::vector<ObjectId>& ids, const std::function<void(double&, double&)>& f, const char* label) {
  a.doc.endGesture();
  a.doc.beginGroup(label);
  for (ObjectId id : ids) {
    const MixerTrack* t = song(a).mixerTrack(id);
    if (!t || t->locked) continue;
    double p = t->pan, d = t->depth;
    f(p, d);
    a.doc.setParam(mixerParam(id, MixerParam::Pan), p, false);
    a.doc.setParam(mixerParam(id, MixerParam::Depth), d, false);
  }
  a.doc.endGroup();
  a.doc.endGesture();
}

// ---------------------------------------------------------------- menus
// K-480 S6a (dev rows): a rect in the main viewport's coordinates, as the mixer's rows give them.
std::string devRect(ImVec2 p0, ImVec2 p1) {
  const ImVec2 o = ImGui::GetMainViewport()->Pos;
  char b[64];
  std::snprintf(b, sizeof b, "%.0f %.0f %.0f %.0f", static_cast<double>(p0.x - o.x), static_cast<double>(p0.y - o.y), static_cast<double>(p1.x - o.x),
                static_cast<double>(p1.y - o.y));
  return b;
}

void tokenMenu(App& a, ObjectId id) {
  const Song& s = song(a);
  const int i = s.mixerIndex(id);
  if (i <= 0) return;
  const MixerTrack& t = s.mixer[static_cast<size_t>(i)];
  const std::vector<ObjectId> scope = scopeOf(a, id);
  ImGui::TextDisabled("%s", mixerTrackName(s, static_cast<size_t>(i)).c_str());
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Effects..."))) openEffects(a, id);
  const char* renameKey = keys::label("stage.rename");  // K-297 (round 9): else F2, which renames it (edit.rename)
  if (ImGui::MenuItem(i18n::tr("Rename..."), renameKey ? renameKey : keys::label("edit.rename"))) renameTrack(a, id);
  if (ImGui::BeginMenu(i18n::tr("Colour"))) {
    uint32_t c = 0;
    if (menus::colorGrid(&c)) mixops::setColor(a.doc, scope, c);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Icon"))) {
    const int autoId = st::roleIcon(guessOf(a, static_cast<size_t>(i)).role);
    char b[96];
    std::snprintf(b, sizeof b, i18n::tr("Automatic (%s)"), autoId > 0 ? trackicons::name(autoId) : i18n::tr("initials"));
    if (ImGui::MenuItem(b, nullptr, t.icon == 0)) mixops::setIcon(a.doc, scope, 0);
    ImGui::Separator();
    int pick = 0;
    if (trackicons::picker(t.icon, &pick)) mixops::setIcon(a.doc, scope, pick);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Mute"), keys::label("stage.mute"), t.muted)) toggleMute(a, scope);
  if (ImGui::MenuItem(i18n::tr("Solo"), keys::label("stage.solo"), t.solo)) toggleSolo(a, scope);
  if (s.surround.on()) {  // K-480 S6a: the Sub send (as the mixer puck's menu), for every track it acts on
    const bool open = ImGui::BeginMenu(i18n::tr("Sub send"));
    mixerSurroundDevRow("stagetoken subsend " + devRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
    ui::Hint("How much of the track also goes to the LFE (the subwoofer), through its low-pass");
    if (open) {
      const struct {
        const char* name;
        double v;
      } subs[] = {{i18n::N_("Off"), 0.0}, {"-12 dB", 0.25}, {"-6 dB", 0.5}, {"0 dB", 1.0}};
      for (const auto& sb : subs) {
        if (ImGui::MenuItem(i18n::tr(sb.name), nullptr, std::fabs(t.sub - sb.v) < 1e-3)) {
          a.doc.beginGroup("Sub send");
          for (ObjectId x : scope) surround::setSubSend(a.doc, x, sb.v);
          a.doc.endGroup();
        }
        mixerSurroundDevRow(std::string("stagetoken sub ") + (sb.v == 0.0 ? "off" : sb.name) + " " + devRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()));
      }
      ImGui::EndMenu();
    }
  }
  {
    const int r = shownRoom(a);
    const MixerTrack* room = mixops::stageRoom(s, r);
    bool inRoom = false;
    if (room)
      for (const auto& sd : t.sends) inRoom = inRoom || (sd.to == room->id && sd.stageRoom);
    if (ImGui::MenuItem(i18n::tr("Send to the space"), nullptr, inRoom)) {
      if (!room) mixops::ensureStageRoom(a.doc, scope, "add the room", r);
      else if (!inRoom) {
        a.doc.beginGroup("send to the room");
        mixops::addRoomSends(a.doc, scope, r);
        a.doc.endGroup();
      } else {
        a.doc.beginGroup("leave the room");
        for (ObjectId x : scope) mixops::setSendRoom(a.doc, x, room->id, false);
        a.doc.endGroup();
      }
    }
    ui::Hint("A send into this room's space track (made the first time): further back sounds further away");
  }
  // K-224: the same as dragging them onto a room in the rooms list.
  if (roomops::roomCount(s) > 1 && ImGui::BeginMenu(i18n::tr("Move to room"))) {
    for (int k = 0; k < roomops::roomCount(s); ++k) {
      if (k == shownRoom(a)) continue;
      ImGui::PushID(k);
      if (ImGui::MenuItem(roomops::roomName(s, k).c_str())) moveToRoom(a, scope, k);
      ImGui::PopID();
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Reset"))) {
    using P = MixerParam;
    if (ImGui::MenuItem(i18n::tr("Position"), keys::label("stage.reset"))) mixops::resetParams(a.doc, scope, {P::Pan, P::Depth});
    if (ImGui::MenuItem(i18n::tr("Width"))) mixops::resetParams(a.doc, scope, {P::StereoSep});
    if (ImGui::MenuItem(i18n::tr("Focus"))) mixops::resetParams(a.doc, scope, {P::Focus});
    if (ImGui::MenuItem(i18n::tr("All of these"))) mixops::resetParams(a.doc, scope, {P::Pan, P::Depth, P::StereoSep, P::Focus});
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Move to the front"))) setPlace(a, scope, [](double&, double& d) { d = 0; }, "move on stage");
  if (ImGui::MenuItem(i18n::tr("Centre"))) setPlace(a, scope, [](double& p, double&) { p = 0; }, "move on stage");
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Show in the mix"))) {
    selectOnly(a, id);
    setView(a, false);
  }
  if (ImGui::BeginMenu(i18n::tr("Mixer track"))) {
    mixerTrackMenu(a, static_cast<size_t>(i));
    ImGui::EndMenu();
  }
}

// The token's menu (stereo and round stage alike; the dev "stage open token <i>" opens it too).
void tokenPopup(App& a) {
  if (L.openToken != kNoId) {
    L.menuTrack = L.openToken;
    L.openToken = kNoId;
    ImGui::OpenPopup("##stagetoken");
  }
  if (ImGui::BeginPopup("##stagetoken")) {
    tokenMenu(a, L.menuTrack);
    ImGui::EndPopup();
  }
}

void viewItems(App& a) {
  auto toggleSetting = [&](const char* label, const char* key, const char* hint) {
    if (ImGui::MenuItem(i18n::tr(label), nullptr, a.settings.getBool(key))) a.settings.set(key, !a.settings.getBool(key));
    if (hint) ui::Hint(hint);
  };
  toggleSetting(i18n::N_("Snap"), "ui.stage.snap", "Drags land on five distances and stick to the centre (hold Ctrl to place freely)");
  toggleSetting(i18n::N_("Names"), "ui.stage.labels", "Track names under the tokens");
  toggleSetting(i18n::N_("Compact groups"), "ui.stage.compactGroups",
                "On: tracks sharing a spot rest as a small chip that opens when you click it. Off: their trays are always open");
  const bool all = a.settings.getNumber("ui.stage.tracks") >= 0.5;
  if (ImGui::MenuItem(i18n::tr("Every insert track"), nullptr, all)) a.settings.set("ui.stage.tracks", all ? 0 : 1);
  ui::Hint("Off: only tracks in use (with a channel, effects, an input, a name or a place)");
  if (ImGui::MenuItem(i18n::tr("Rooms column"), keys::label("stage.roomsPanel"), roomsPanelOpen(a))) setRoomsPanelOpen(a, !roomsPanelOpen(a));
  ui::Hint("The rooms beside the stage: show, add, solo and manage them (also the tab on its edge)");
}

void floorMenu(App& a) {
  if (ImGui::BeginMenu(i18n::tr("Presets"))) {
    presetsMenu(a);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Spread out"))) startPreview(a, PreviewKind::Spread);
  if (ImGui::MenuItem(i18n::tr("Arrange by sound..."))) startPreview(a, PreviewKind::Sound);
  if (ImGui::BeginMenu(i18n::tr("Tracks from playlist"))) {  // the toolbar's From playlist menu
    pickMenu(a);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  viewItems(a);
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Select all"), keys::label("stage.selectAll"))) {
    a.mixerView.sel.clear();
    for (const Tok& t : gView.toks) a.mixerView.sel.insert(t.id);
    if (!gView.toks.empty() && !a.mixerView.sel.count(a.selMixer)) a.selMixer = gView.toks.front().id;
  }
}

// The ≡ menu's Stage part.
// K-480: the project's surround layout (Off, 5.1, 7.1): the toolbar's switch and the Stage menu's items.
// Each change is one undo step (surround::setLayout: turning on seeds places from the pans; off gives the
// stereo mix back).
const char* const kLayoutHints[3] = {"Stereo: the stage as before", "Surround 5.1: a round stage, the listener in the middle",
                                     "Surround 7.1: a round stage with side and back speakers"};
void setLayoutIndex(App& a, int idx) {
  const SurroundLayout l = idx == 1 ? SurroundLayout::S51 : idx == 2 ? SurroundLayout::S71 : SurroundLayout::Off;
  if (l != song(a).surround.layout) surround::setLayout(a.doc, l);
}

void stageMenu(App& a) {
  if (!ImGui::BeginMenu(i18n::tr("Stage"))) return;
  viewItems(a);
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Presets"))) {  // also on the toolbar when the mixer is wide
    presetsMenu(a);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Tracks from playlist"))) {  // also on the toolbar when the mixer is wide
    pickMenu(a);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Surround"))) {  // K-480: also on the toolbar when it has room
    const char* names[3] = {"Off", "5.1", "7.1"};
    const int cur = static_cast<int>(song(a).surround.layout);
    for (int i = 0; i < 3; ++i) {
      if (ImGui::MenuItem(i == 0 ? i18n::tr(names[i]) : names[i], nullptr, cur == i)) setLayoutIndex(a, i);
      ui::Hint(kLayoutHints[i]);
    }
    ImGui::EndMenu();
  }
  const Song& s = song(a);
  if (ImGui::BeginMenu(i18n::tr("Pan law"))) {
    static const char* names[] = {i18n::N_("Balance"), i18n::N_("Constant power"), i18n::N_("Stage placement")};
    static const char* hints[] = {"Turning the pan quietens the other side (older projects)", "Equal loudness across the stage",
                                  "A stereo track keeps both channels as it moves to the side (new projects)"};
    for (int k = 0; k < 3; ++k) {
      if (ImGui::MenuItem(i18n::tr(names[k]), nullptr, static_cast<int>(s.panLaw) == k)) mixops::setPanLaw(a.doc, static_cast<PanLaw>(k));
      ui::Hint(hints[k]);
    }
    ImGui::EndMenu();
  }
  auto stageFlag = [&](const char* label, bool StageSettings::*f, const char* hint) {
    const int r = shownRoom(a);
    if (ImGui::MenuItem(i18n::tr(label), nullptr, roomops::roomAt(s, r).*f)) {
      const bool on = !(roomops::roomAt(s, r).*f);
      a.doc.editSong(label, [&](Song& x) {
        if (StageSettings* st = roomops::roomAtMut(x, r)) st->*f = on;
      });
    }
    ui::Hint(hint);
  };
  stageFlag(i18n::N_("Space pre-delay"), &StageSettings::preDelay, "Tracks at the front reach the space a little later, as on a real stage");
  stageFlag(i18n::N_("Early reflections"), &StageSettings::early, "The first echoes from the space's walls, by where each track stands");
  stageFlag(i18n::N_("Less space up front"), &StageSettings::frontQuiet, "Tracks at the front send less to the space");
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Show the welcome card"))) a.settings.set("ui.stage.welcomed", false);
  ImGui::EndMenu();
}

// ---------------------------------------------------------------- input
void stageInput(App& a) {
  View& v = gView;
  const st::Geo& g = v.g;
  Drag& d = L.drag;
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 mn = v.body0, mx(v.body1.x, v.panel0.y - 2);
  ImGui::SetCursorScreenPos(mn);
  ImGui::InvisibleButton("##stage", ImVec2(std::max(1.0f, mx.x - mn.x), std::max(1.0f, mx.y - mn.y)),
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  // The stage's own button is active while it is pressed: the window still counts as hovered then.
  const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                   ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !v.cardOpen;
  const bool pressed = ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  const ImVec2 m = io.MousePos;
  // Arrange's preview: only its outlines answer the pointer (why each track went where it did).
  if (v.preview.active()) {
    v.hovered = kNoId;
    if (hov)
      for (size_t k = 0; k < gPreviewRects.size() && k < v.preview.ids.size(); ++k)
        if (gPreviewRects[k].contains(m.x, m.y)) {
          std::string l1, l2;
          if (v.preview.kind == PreviewKind::Sound && k < v.preview.why.size()) {
            const st::Guess& gs = v.preview.why[k];
            char b[160];
            if (gs.source == 0) {
              l1 = i18n::tr("Not sure what this is");
              l2 = i18n::tr("It stays in the middle for you to place");
            } else {
              std::snprintf(b, sizeof b, i18n::tr("Placed as %s: %s"), i18n::tr(st::roleName(gs.role)), i18n::tr(gs.why.c_str()));
              l1 = b;
              l2 = gs.source == 1 ? i18n::tr("From what plays on it") : gs.source == 2 ? i18n::tr("From its sound while the song played") : i18n::tr("From its name only");
            }
          } else {
            l1 = tokOf(v.preview.ids[k]) ? tokOf(v.preview.ids[k])->name : "";
          }
          floatTip(a, ImVec2(gPreviewRects[k].x0, gPreviewRects[k].y1 + 22), l1, l2);
          break;
        }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) cancelPreview();
    return;
  }
  // What is under the pointer: the selected track's width handles, a tray's cells, the tokens on their own.
  ObjectId hit = kNoId;
  st::Rect hitRect;
  bool hitTray = false;
  int handle = 0, moreGroup = -1, trayHover = -1, chipHover = -1;
  if (hov && (d.mode == Drag::None || d.mode == Drag::Press)) {
    if (onlyOneSelected(a))
      if (const Tok* t = tokOf(a.selMixer)) {
        const Foot f = footOf(*t);
        for (int k = 0; k < 2; ++k) {
          const float hx = f.cx + (k ? 1.0f : -1.0f) * f.rx;
          if (std::fabs(m.x - hx) <= kHandleR * g.scale + 3 && std::fabs(m.y - f.y) <= kHandleR * g.scale + 3) handle = k + 1;
        }
      }
    if (!handle)
      for (size_t gi = v.groups.size(); gi-- > 0;) {
        const Grp& gr = v.groups[gi];
        if (gr.open < 0.5f || !gr.tray.box.contains(m.x, m.y)) continue;  // compact groups: only an open tray
        trayHover = static_cast<int>(gi);
        const int c = st::trayCellAt(gr.tray, m.x, m.y);
        if (c >= 0 && c == gr.tray.shown && gr.tray.more > 0) moreGroup = static_cast<int>(gi);
        else if (c >= 0)
          for (size_t k : gr.toks)
            if (v.toks[k].cell == c) hit = v.toks[k].id, hitRect = v.toks[k].r, hitTray = true;
        break;
      }
    if (!handle && trayHover < 0) {
      // The tokens on their own and (compact groups) the closed groups' chips, the nearest first: a point
      // beside a chip is the stage's.
      std::vector<std::pair<double, int>> order;  // (distance, token index; ~group index for a chip)
      for (size_t i = 0; i < v.toks.size(); ++i)
        if (v.toks[i].group < 0) order.push_back({v.toks[i].depth, static_cast<int>(i)});
      if (v.compact)
        for (size_t gi = 0; gi < v.groups.size(); ++gi)
          if (v.groups[gi].open < 0.5f) order.push_back({v.groups[gi].spot.depth, ~static_cast<int>(gi)});
      std::stable_sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.first < y.first; });  // near first
      for (const auto& [dep, k] : order) {
        (void)dep;
        if (k < 0) {
          if (v.groups[static_cast<size_t>(~k)].chip.hit.grown(2).contains(m.x, m.y)) {
            chipHover = ~k;
            break;
          }
        } else if (v.toks[static_cast<size_t>(k)].r.grown(2).contains(m.x, m.y)) {
          hit = v.toks[static_cast<size_t>(k)].id, hitRect = v.toks[static_cast<size_t>(k)].r;
          break;
        }
      }
    }
  }
  L.hoverHandle = handle;
  L.hoverGroup = trayHover;
  // Compact groups: the chip under the pointer, and its peek once the pointer rests there a moment.
  if (chipHover != L.peekChip) L.peekChip = chipHover, L.peekSince = L.focus.clock();
  L.hoverChip = d.mode == Drag::None || d.mode == Drag::Press ? chipHover : -1;
  if (chipHover >= 0 && d.mode == Drag::None && L.focus.clock() - L.peekSince >= 0.35) drawPeek(a, static_cast<size_t>(chipHover));
  v.hovered = d.mode == Drag::Move ? d.anchor : hit;
  // The listener.
  if (hov && hit == kNoId && std::hypot(m.x - g.cx, m.y - g.listenerY) < 20 * g.scale) ui::Tooltip(i18n::N_("You: you hear the stage from here"));
  if (hov && d.mode == Drag::None) {
    if (handle) ui::Hint("Drag: stereo width (both sides move) \xC2\xB7 double-click: reset the width");
    else if (moreGroup >= 0) ui::Hint("The rest of the tracks at this spot");
    else if (chipHover >= 0) ui::Hint("Click: open the group \xC2\xB7 drag: move them all \xC2\xB7 right-click: its tracks");
    else if (hit != kNoId)
      ui::Hint("Drag: move it (onto another track: share its spot) \xC2\xB7 Shift: fine \xC2\xB7 Alt: exact \xC2\xB7 wheel: level \xC2\xB7 double-click: its effects");
    else ui::Hint("Click a track to select it \xC2\xB7 drag on the floor to select several \xC2\xB7 right-click: stage menu");
  }
  if (hov && hit != kNoId && d.mode == Drag::None && io.MouseWheel != 0) {  // the wheel: level (Shift: width)
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const std::vector<ObjectId> scope = scopeOf(a, hit);
    if (io.KeyShift) nudge(a, scope, MixerParam::StereoSep, [&](double x) { return std::clamp(x + io.MouseWheel * 0.05, -1.0, 1.0); }, "width on stage");
    else levelStep(a, scope, io.MouseWheel * ((io.KeyCtrl || io.KeySuper) ? 0.25 : 1.0));
    L.keySerial = 0;
  }
  // Press.
  if (pressed && hov) {
    const bool dbl = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (handle) {
      if (dbl) {
        mixops::resetParams(a.doc, scopeOf(a, a.selMixer), {MixerParam::StereoSep});
        d = Drag{};
      } else {
        beginPress(a, a.selMixer, m, tokOf(a.selMixer)->r, false);
        d.mode = Drag::Width;
      }
    } else if (moreGroup >= 0) {
      L.menuGroup = moreGroup;
      L.menuAll = false;
      ImGui::OpenPopup("##stagemore");
      d = Drag{};
    } else if (chipHover >= 0) {  // compact groups: a click opens it (on release), a drag moves the whole group
      const Grp& gr = v.groups[static_cast<size_t>(chipHover)];
      const ObjectId first = v.toks[gr.toks.front()].id;
      beginPress(a, first, m, gr.chip.face, false);
      d.ids.clear(), d.pan0.clear(), d.depth0.clear(), d.sep0.clear();
      for (size_t k : gr.toks) {
        const ObjectId id = v.toks[k].id;
        const MixerTrack* t = song(a).mixerTrack(id);
        if (!t || t->locked) continue;
        d.ids.push_back(id), d.pan0.push_back(t->pan), d.depth0.push_back(t->depth), d.sep0.push_back(t->stereoSep);
      }
      d.chipGroup = chipHover;
    } else if (hit != kNoId) {
      if (dbl) {  // its effects, staying on the stage (Ctrl/Cmd: its strip in the mix)
        selectOnly(a, hit);
        if (io.KeyCtrl || io.KeySuper) setView(a, false);
        else openEffects(a, hit);
        d = Drag{};
      } else {
        const bool plain = !(io.KeyCtrl || io.KeySuper || io.KeyShift);
        const bool wasSel = isSelected(a, hit) && selection(a).size() > 1;
        clickSelect(a, hit);
        beginPress(a, hit, m, hitRect, hitTray);
        d.toggleOnRelease = plain && wasSel;
      }
    } else {
      d = Drag{};
      d.mode = Drag::Band;
      d.press = m;
      d.bandBefore = selection(a);
      d.bandBefore.erase(std::remove_if(d.bandBefore.begin(), d.bandBefore.end(), [](ObjectId id) { return !tokOf(id); }), d.bandBefore.end());
      d.bandMode = (io.KeyCtrl || io.KeySuper) ? stagesel::BandMode::Toggle : io.KeyShift ? stagesel::BandMode::Add : stagesel::BandMode::Replace;
    }
  }
  const bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left);
  if (held && (d.mode == Drag::Press || d.mode == Drag::Move)) moveFrame(a);
  if (held && d.mode == Drag::Width) widthFrame(a);
  if (d.mode == Drag::Move && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    finishMove(a, true);
    d = Drag{};
    L.escFrame = ImGui::GetFrameCount();
  }
  // K-224: the box: the tracks it touches are chosen as it grows (Shift adds, Ctrl / Cmd flips), drawn over
  // the tokens (drawBand). Esc puts the choice back as it was.
  if (d.mode == Drag::Band && held) {
    const stagesel::Box box = stagesel::Box::of(d.press.x, d.press.y, m.x, m.y);
    d.bandLive = d.bandLive || box.width() >= 3 || box.height() >= 3;
    if (d.bandLive) {
      std::vector<ObjectId> caught;
      const st::Rect band{box.x0, box.y0, box.x1, box.y1};
      for (const Tok& t : v.toks)
        if ((t.group < 0 || t.cell >= 0 || (v.compact && v.groups[static_cast<size_t>(t.group)].open < 0.5f)) && st::overlapArea(band, t.r) > 0)
          caught.push_back(t.id);  // compact groups: a box over a closed chip takes the whole group
      setChoice(a, stagesel::applyBand(d.bandBefore, caught, d.bandMode));
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      setChoice(a, d.bandBefore);
      d = Drag{};
      L.escFrame = ImGui::GetFrameCount();
    }
  }
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && d.mode != Drag::None) {
    if (d.mode == Drag::Band) {
      if (!d.bandLive && d.bandMode == stagesel::BandMode::Replace) {  // a click on the floor: nothing chosen (the panel shows the room)
        a.mixerView.sel.clear();
        a.selMixer = song(a).masterId();
        L.focus.close();  // compact groups: an open group closes up
      }
      a.editFocus = App::EditFocus::Mixer;
    } else if (d.mode == Drag::Move) {
      const int to = d.dropRoom;
      const std::vector<ObjectId> ids = d.ids;
      finishMove(a, false);  // over the rooms list: every track back where it was
      if (to >= 0 && to != shownRoom(a)) moveToRoom(a, ids, to);  // joins the drag's undo step
    } else if (d.mode == Drag::Press && d.chipGroup >= 0) {
      L.focus.pin(d.anchor);  // compact groups: the chip clicked opens its group
    } else if (d.mode == Drag::Press && d.toggleOnRelease) {
      selectOnly(a, d.anchor);
    }
    d = Drag{};
  }
  // Right-click: the token's menu or the floor's.
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && d.mode == Drag::None) {
    if (chipHover >= 0) {  // compact groups: its tracks, and Arrange
      L.menuGroup = chipHover;
      L.menuAll = true;
      ImGui::OpenPopup("##stagemore");
    } else if (hit != kNoId) {
      L.menuTrack = hit;
      if (!isSelected(a, hit)) selectOnly(a, hit);
      a.selMixer = hit;
      ImGui::OpenPopup("##stagetoken");
    } else {
      ImGui::OpenPopup("##stagefloor");
    }
  }
  tokenPopup(a);
  if (ImGui::BeginPopup("##stagefloor")) {
    floorMenu(a);
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##stagemore")) {  // a big group's "+N": the rest, and Arrange
    if (L.menuGroup >= 0 && static_cast<size_t>(L.menuGroup) < v.groups.size()) {
      const Grp& gr = v.groups[static_cast<size_t>(L.menuGroup)];
      for (size_t k : gr.toks) {
        const Tok& t = v.toks[k];
        if (t.cell >= 0 && !L.menuAll) continue;
        if (ImGui::MenuItem(t.name.c_str(), nullptr, t.selected)) selectOnly(a, t.id);
      }
      ImGui::Separator();
      if (L.menuAll && ImGui::MenuItem(i18n::tr("Open the group"))) L.focus.pin(v.toks[gr.toks.front()].id);
      if (ImGui::MenuItem(i18n::tr("Arrange by sound..."))) startPreview(a, PreviewKind::Sound);
      if (ImGui::MenuItem(i18n::tr("Spread out"))) startPreview(a, PreviewKind::Spread);
    }
    ImGui::EndPopup();
  } else {
    L.menuGroup = -1;
  }
}

void keyboard(App& a) {
  if (ImGui::GetIO().WantTextInput || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
  View& v = gView;
  if (v.preview.active()) return;
  const ImGuiIO& io = ImGui::GetIO();
  std::vector<ObjectId> ids;
  for (ObjectId id : selection(a))
    if (tokOf(id)) ids.push_back(id);
  const bool fine = io.KeyShift, coarse = io.KeyCtrl || io.KeySuper;
  bool any = false;
  if (!ids.empty()) {
    // The level keys come first: they share the arrows with the moves, their own modifier (Alt) tells them apart.
    // (K-563: Alt itself was asked for, so the command palette and keys chosen without Alt did nothing.)
    const bool louder = keys::pressedIncluding("stage.levelUp");
    if (louder || keys::pressedIncluding("stage.levelDown")) {
      levelStep(a, ids, louder ? 1.0 : -1.0);
      any = true;
    } else if (!io.KeyAlt && (keys::pressedHeld("stage.up") || keys::pressedHeld("stage.down"))) {
      const double dir = keys::pressedHeld("stage.up") ? 1.0 : -1.0;
      nudge(a, ids, MixerParam::Depth, [&](double x) { return fine ? std::clamp(x + dir * 0.01, 0.0, 1.0) : st::snapDepth(x + dir * 0.25); }, "move on stage");
      any = true;
    }
    if (!io.KeyAlt && (keys::pressedHeld("stage.left") || keys::pressedHeld("stage.right"))) {
      const double dir = keys::pressedHeld("stage.right") ? 1.0 : -1.0, step = fine ? 0.01 : coarse ? 0.25 : 0.05;
      nudge(a, ids, MixerParam::Pan, [&](double x) { return std::clamp(x + dir * step, -1.0, 1.0); }, "move on stage");
      any = true;
    }
    if (keys::pressedHeld("stage.narrower") || keys::pressedHeld("stage.wider")) {
      const double dir = keys::pressedHeld("stage.wider") ? 1.0 : -1.0;
      nudge(a, ids, MixerParam::StereoSep, [&](double x) { return std::clamp(x + dir * 0.05, -1.0, 1.0); }, "width on stage");
      any = true;
    }
    if (keys::pressed("stage.mute")) toggleMute(a, ids);
    if (keys::pressed("stage.solo")) toggleSolo(a, ids);
    if (keys::pressed("stage.reset")) mixops::resetParams(a.doc, ids, {MixerParam::Pan, MixerParam::Depth});
  }
  if (keys::pressed("stage.rename") && a.selMixer != kNoId && tokOf(a.selMixer)) renameTrack(a, a.selMixer);
  if (keys::pressed("stage.roomsPanel")) setRoomsPanelOpen(a, !roomsPanelOpen(a));  // K-270
  if ((keys::pressed("stage.next") || keys::pressed("stage.previous")) && !v.toks.empty()) {
    const bool next = keys::pressed("stage.next");
    int at = -1;
    for (size_t k = 0; k < v.toks.size(); ++k)
      if (v.toks[k].id == a.selMixer) at = static_cast<int>(k);
    const int n = static_cast<int>(v.toks.size());
    const int to = at < 0 ? (next ? 0 : n - 1) : ((at + (next ? 1 : -1)) % n + n) % n;
    selectOnly(a, v.toks[static_cast<size_t>(to)].id);
  }
  if (keys::pressed("stage.selectAll")) {
    a.mixerView.sel.clear();
    for (const Tok& t : v.toks) a.mixerView.sel.insert(t.id);
    if (!v.toks.empty() && !a.mixerView.sel.count(a.selMixer)) a.selMixer = v.toks.front().id;
  }
  if (keys::pressed("stage.deselect")) mixerDeselect(a);
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && L.drag.mode == Drag::None && L.escFrame != ImGui::GetFrameCount()) {
    L.focus.close();  // compact groups: an open group closes up
    if (!a.mixerView.sel.empty()) setChoice(a, {});  // K-224
  }
  if (!any && !keys::keyDown("stage.left") && !keys::keyDown("stage.right") && !keys::keyDown("stage.up") && !keys::keyDown("stage.down") &&
      !keys::keyDown("stage.narrower") && !keys::keyDown("stage.wider") && !keys::keyDown("stage.levelUp") && !keys::keyDown("stage.levelDown"))
    L.keySerial = 0;
}

// ---------------------------------------------------------------- the toolbar
// A toolbar button drawn by hand: an optional icon or lamp, a dim caption, a value, a chevron.
bool toolButton(App& a, const char* id, ui::Icon icon, bool useIcon, int lamp, const char* caption, const char* value, bool chevron, bool on,
                const char* hint) {
  const auto& P = pal();
  const float h = ImGui::GetFrameHeight(), pad = 8, gap = 6;
  const float fs = ImGui::GetFontSize();
  ImFont* f = ImGui::GetFont();
  float w = pad * 2;
  const bool only = useIcon && !caption && !value && !chevron;  // K-673: only its picture
  if (useIcon || lamp >= 0) w += 14 + (only ? 0 : gap);
  const float cw = caption ? f->CalcTextSizeA(fs, 1e9f, 0, caption).x : 0, vw = value ? f->CalcTextSizeA(fs, 1e9f, 0, value).x : 0;
  w += cw + (caption && value ? gap : 0) + vw;
  if (chevron) w += gap + 8;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(id, ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered(), clicked = ImGui::IsItemClicked();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // K-628: the shared lit face while its menu is open; a quiet lift on hover, nothing at rest (a toolbar's button)
  const theme::FaceLook lit = theme::switchLook(P, true, hov, ImGui::IsItemActive());
  if (on) ui::face::segmentFace(dl, p, ImVec2(p.x + w, p.y + h), lit, theme::radius());
  else if (hov) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.surface700, theme::radius());
  float x = p.x + pad;
  const float cy = p.y + h * 0.5f;
  const ImU32 fg = on ? lit.text : P.text;
  if (useIcon) {
    if (only) ui::drawIconFit(dl, icon, ImVec2(p.x + pad, cy - 7), ImVec2(p.x + pad + 14, cy + 7), fg);  // (its ink as wide as Mix and Stage beside it, in the middle)
    else ui::drawIcon(dl, icon, ImVec2(x + 7, cy), 14, fg);
    x += 14 + gap;
  } else if (lamp >= 0) {
    dl->AddCircleFilled(ImVec2(x + 7, cy), 3.5f, lamp ? P.led : P.textFaint, 12);
    x += 14 + gap;
  }
  if (caption) {
    dl->AddText(ImVec2(x, std::round(cy - fs * 0.5f)), value ? (on ? lit.text : P.textDim) : fg, caption);
    x += cw + (value ? gap : 0);
  }
  if (value) {
    dl->AddText(ImVec2(x, std::round(cy - fs * 0.5f)), fg, value);
    x += vw;
  }
  if (chevron) {
    x += gap;
    ui::drawIconFitC(dl, ui::Icon::Down, ImVec2(x + 4, cy), ImVec2(8, 5), on ? lit.text : P.textDim);
  }
  if (hint) ui::Hint(hint);
  (void)a;
  return clicked;
}

bool layoutSwitch(App& a, float roomTo) {
  const char* labels[3] = {"Off", "5.1", "7.1"};  // Segmented translates them, and the hints
  const char* hints[3] = {kLayoutHints[0], kLayoutHints[1], kLayoutHints[2]};
  const float fs = ImGui::GetFontSize(), segW = std::round(fs * 2.6f);
  const char* caption = i18n::tr("Surround");
  const float capW = ImGui::CalcTextSize(caption).x;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  if (p.x + capW + 6 + segW * 3 + 4 > roomTo) return false;  // no room: the Stage menu has it
  const float h = ImGui::GetFrameHeight();
  ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, std::round(p.y + (h - fs) * 0.5f)), pal().textDim, caption);
  ImGui::SetCursorScreenPos(ImVec2(p.x + capW + 6, p.y));
  int idx = static_cast<int>(song(a).surround.layout);
  if (ui::Segmented("##surroundsw", labels, 3, &idx, segW, h, hints)) setLayoutIndex(a, idx);
  L.layoutSw = {p.x + capW + 6, p.y, p.x + capW + 6 + segW * 3 + 4, p.y + h};
  return true;
}

// K-673: the toolbar's right end, the width of the Space button with its name only, and a dev report of the last item.
float toolbarRight() { return ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x; }
float spaceNameWidth(App& a) { return ImGui::CalcTextSize(i18n::tr(mixops::roomTypeName(shownStage(a).roomType))).x + 50; }
std::string barRow(const char* what) {
  const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
  char b[128];
  std::snprintf(b, sizeof b, "%s %.1f %.1f %.1f %.1f %s", what, static_cast<double>(mn.x), static_cast<double>(mn.y), static_cast<double>(mx.x), static_cast<double>(mx.y),
                mx.x <= toolbarRight() + 0.5f ? "whole" : "cut");
  return b;
}

void toolbar(App& a) {
  const auto& P = pal();
  View& v = gView;
  v.barItems.clear();
  ui::BeginToolbar("##stagetb");
  menuButton("stagemenu", "Mixer menu: the stage's options, pan law, room extras, tracks", [&a]() {
    stageMenu(a);
    ImGui::Separator();
    mixerOptionsMenu(a);
  });
  ImGui::SameLine(0, 6);
  viewSwitch(a, 0);
  v.barItems.push_back(barRow("switch"));
  // A narrow mixer (docked as a side column): the presets stay in the menu, the room shows its name only.
  const bool narrow = ImGui::GetWindowWidth() < 46.0f * ImGui::GetFontSize();
  ImGui::SameLine(0, 8);
  ImVec2 pp = ImGui::GetCursorScreenPos();
  if (!narrow) {
    ui::ToolbarDivider();
    ImGui::SameLine(0, 8);
    const bool presetsOpen = ImGui::IsPopupOpen("##stagepresets");
    pp = ImGui::GetCursorScreenPos();
    if (toolButton(a, "##presetsbtn", ui::Icon::Stage, true, -1, i18n::tr("Presets"), nullptr, true, presetsOpen, "Stage presets, Spread out and Arrange by sound") ||
        L.openPresets)
      ImGui::OpenPopup("##stagepresets"), L.openPresets = false;
  } else if (L.openPresets) {
    ImGui::OpenPopup("##stagepresets"), L.openPresets = false;
  }
  ImGui::SetNextWindowPos(ImVec2(std::max(ImGui::GetWindowPos().x, pp.x - 46), pp.y + ImGui::GetFrameHeight() + 4));
  if (ImGui::BeginPopup("##stagepresets")) {
    presetsMenu(a);
    ImGui::EndPopup();
  }
  if (!narrow) ImGui::SameLine(0, 10);
  const MixerTrack* room = mixops::stageRoom(song(a), shownRoom(a));
  const bool roomOn = shownStage(a).hasRoom() && room && !room->muted;
  const std::string type = i18n::tr(mixops::roomTypeName(shownStage(a).roomType));
  pp = ImGui::GetCursorScreenPos();
  // K-673: where its name does not fit, an icon with the same menu (lit while a space is on, its name in the tooltip).
  const bool named = !narrow || pp.x + spaceNameWidth(a) <= toolbarRight() + 0.5f;
  const bool spaceOpen = ImGui::IsPopupOpen("##stageroom");
  if (toolButton(a, "##roombtn", ui::Icon::ReverbTail, !named, named ? (roomOn ? 1 : 0) : -1, narrow ? nullptr : i18n::tr("Space"), named ? type.c_str() : nullptr, named,
                 spaceOpen || (!named && roomOn), "The space this room plays in: distance and focus are heard once a space is picked") ||
      L.openRoom)
    ImGui::OpenPopup("##stageroom"), L.openRoom = false;
  if (!named) ui::Tooltip((std::string(i18n::tr("Space")) + ": " + type).c_str());
  v.barItems.push_back(barRow(named ? "space" : "space-icon"));
  const float usedX = ImGui::GetItemRectMax().x;
  if (L.roomHintUntil > now()) {
    if (ImGui::IsPopupOpen("##stageroom") || roomOn) L.roomHintUntil = 0;
    else floatTip(a, ImVec2(pp.x, pp.y + ImGui::GetFrameHeight() + 8), i18n::tr("Pick a space to hear depth"),
                  i18n::tr("Distance is kept, but with no space it changes nothing yet"));
  }
  {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float most = vp->Pos.x + vp->Size.x - 8 - kRoomPopoverW - 2 * ImGui::GetStyle().WindowPadding.x;  // (whole on the screen)
    ImGui::SetNextWindowPos(ImVec2(std::min(most, std::max(ImGui::GetWindowPos().x, pp.x - 50)), pp.y + ImGui::GetFrameHeight() + 4));
  }
  v.roomOpen = false;
  if (ImGui::BeginPopup("##stageroom")) {
    v.roomOpen = true;
    roomPopover(a);
    const ImVec2 mn = ImGui::GetWindowPos(), mx(mn.x + ImGui::GetWindowWidth(), mn.y + ImGui::GetWindowHeight()), vs = ImGui::GetMainViewport()->Size;
    char b[96];
    std::snprintf(b, sizeof b, "menu %.1f %.1f %.1f %.1f %s", static_cast<double>(mn.x), static_cast<double>(mn.y), static_cast<double>(mx.x), static_cast<double>(mx.y),
                  mn.x >= 0 && mn.y >= 0 && mx.x <= vs.x && mx.y <= vs.y ? "whole" : "cut");
    v.barItems.push_back(b);
    ImGui::EndPopup();
  }
  // Tracks from the playlist (StagePickUi.cpp): the selection's or a marker area's tracks, and what to do with them.
  float usedX2 = usedX;
  if (!narrow) {
    ImGui::SameLine(0, 10);
    pp = ImGui::GetCursorScreenPos();
    if (toolButton(a, "##pickbtn", ui::Icon::Playlist, true, -1, i18n::tr("From playlist"), nullptr, true, ImGui::IsPopupOpen("##stagepickmenu"),
                   i18n::N_("Tracks from the playlist selection or a marker area: select them, add them to the stage, move them to a room or arrange them")) ||
        takeMenuRequest()) {
      ImGui::OpenPopup("##stagepickmenu");
    }
    usedX2 = ImGui::GetItemRectMax().x;
    ImGui::SetNextWindowPos(ImVec2(std::max(ImGui::GetWindowPos().x, pp.x - 20), pp.y + ImGui::GetFrameHeight() + 4));
    if (ImGui::BeginPopup("##stagepickmenu")) {
      pickMenu(a);
      ImGui::EndPopup();
    }
  }
  // K-480: the surround switch, when the toolbar has room for it beside Routing.
  L.layoutSw = {};
  if (!narrow) {
    ImGui::SameLine(0, 14);
    const ImGuiStyle& st0 = ImGui::GetStyle();
    const float roomTo = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - st0.WindowPadding.x -
                         (ImGui::CalcTextSize(i18n::tr("Routing")).x + st0.FramePadding.x * 2) - 12;
    if (layoutSwitch(a, roomTo)) usedX2 = ImGui::GetItemRectMax().x;
  }
  // Right: the solo chip, Routing.
  const Song& s = song(a);
  std::vector<ObjectId> solos;
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (s.mixer[i].solo) solos.push_back(s.mixer[i].id);
  const ImGuiStyle& sty = ImGui::GetStyle();
  const float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - sty.WindowPadding.x;
  const float routeW = ImGui::CalcTextSize(i18n::tr("Routing")).x + sty.FramePadding.x * 2;
  std::string chip;
  if (!solos.empty()) {
    if (solos.size() == 1) chip = mixerTrackName(s, static_cast<size_t>(s.mixerIndex(solos.front())));
    else {
      char b[48];
      std::snprintf(b, sizeof b, "%s", i18n::plural(static_cast<long>(solos.size()), "%d track", "%d tracks").c_str());
      chip = b;
    }
  }
  const float chipW = chip.empty() ? 0 : ImGui::CalcTextSize(chip.c_str()).x + 46;
  float x = right - routeW - (chip.empty() ? 0 : chipW + 6);
  if (x > usedX2 + 12) {
    ImGui::SameLine(0, 0);
    ImGui::SetCursorScreenPos(ImVec2(x, ImGui::GetCursorScreenPos().y));
    if (!chip.empty()) {
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float h = ImGui::GetFrameHeight();
      ImGui::InvisibleButton("##solochip", ImVec2(chipW, h));
      const bool hovc = ImGui::IsItemHovered();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p, ImVec2(p.x + chipW, p.y + h), theme::mix(P.dark ? P.surface700 : P.surface800, P.solo, hovc ? 0.22f : 0.14f), theme::radius());
      const float fs = ImGui::GetFontSize(), cy = p.y + (h - fs) * 0.5f;
      dl->AddText(a.fontBold, fs, ImVec2(p.x + 9, cy), P.solo, "S");
      dl->AddText(ImVec2(p.x + 24, cy), P.solo, chip.c_str());
      ui::drawIcon(dl, ui::Icon::Close, ImVec2(p.x + chipW - 12, p.y + h * 0.5f), 10, P.solo);
      ui::Hint("Solo is on: click to turn it off for every track");
      if (ImGui::IsItemClicked()) {
        a.doc.beginGroup("solo mixer track");
        for (ObjectId id : solos) a.doc.editMixerTrack(id, "solo mixer track", [](MixerTrack& m) { m.solo = false; });
        a.doc.endGroup();
      }
      ImGui::SameLine(0, 6);
    }
    if (ui::TextButton("Routing", a.mixerView.showRouting, 0, "Routing overview: every route between the tracks"))
      a.mixerView.showRouting = !a.mixerView.showRouting;
  }
  ui::EndToolbar();
}

// ---------------------------------------------------------------- the Tracker look's title
// The Tracker layout's Stage page (StageTrackerUi.cpp draws the rest): the page's title bar (Stage, the
// room and its track count in the monospaced face, Exit). The stage's buttons are in the console column
// at the right; the popovers they open come out of its left edge, beside the stage.
void trackerToolbar(App& a) {
  View& v = gView;
  {
    char info[160];
    const std::vector<size_t> shown = shownTracks(a);
    std::snprintf(info, sizeof info, "%s %s  %s %s  %s %s", i18n::tr("Room"), trk::hex2(shownRoom(a) + 1).c_str(), i18n::tr("Tracks"),
                  trk::hex2(static_cast<int>(shown.size())).c_str(), i18n::tr("Space"),
                  shownStage(a).hasRoom() ? i18n::tr(mixops::roomTypeName(shownStage(a).roomType)) : i18n::tr("none"));
    trackerpages::pageTitle(a, i18n::tr("Stage"), info);
  }
  if (L.openPresets) ImGui::OpenPopup("##stagepresets"), L.openPresets = false;
  if (L.openRoom) ImGui::OpenPopup("##stageroom"), L.openRoom = false;
  if (takeMenuRequest()) ImGui::OpenPopup("##stagepickmenu");
  // (last frame's column: the popovers open at its left edge, their right side against it)
  const ImVec2 at(v.side0.x - trackerview::space::kGap, v.side0.y), pivot(1, 0);
  ImGui::SetNextWindowPos(at, ImGuiCond_Always, pivot);
  if (ImGui::BeginPopup("##stagepresets")) {
    presetsMenu(a);
    ImGui::EndPopup();
  }
  ImGui::SetNextWindowPos(at, ImGuiCond_Always, pivot);
  v.roomOpen = false;
  if (ImGui::BeginPopup("##stageroom")) {
    v.roomOpen = true;
    roomPopover(a);
    ImGui::EndPopup();
  }
  ImGui::SetNextWindowPos(at, ImGuiCond_Always, pivot);
  if (ImGui::BeginPopup("##stagepickmenu")) {
    pickMenu(a);
    ImGui::EndPopup();
  }
  ImGui::SetNextWindowPos(at, ImGuiCond_Always, pivot);
  if (ImGui::BeginPopup("##stagetrkmenu")) {
    stageMenu(a);
    ImGui::Separator();
    mixerOptionsMenu(a);
    ImGui::EndPopup();
  }
  // Just after a track was sent deeper with no space picked: the hint under the space button.
  if (L.roomHintUntil > now()) {
    const MixerTrack* room = mixops::stageRoom(song(a), shownRoom(a));
    if (ImGui::IsPopupOpen("##stageroom") || (shownStage(a).hasRoom() && room && !room->muted)) L.roomHintUntil = 0;
    else if (v.spaceAt.x > 0)
      floatTip(a, ImVec2(v.spaceAt.x, v.spaceAt.y + 6), i18n::tr("Pick a space to hear depth"), i18n::tr("Distance is kept, but with no space it changes nothing yet"));
  }
}

}  // namespace

// ---------------------------------------------------------------- shared with the Tracker look
namespace detail {
void nudgeParam(App& a, const std::vector<ObjectId>& ids, int p, double delta, double lo, double hi, const char* label) {
  if (ids.empty()) return;
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) L.keySerial = 0;  // a click or the wheel: its own step
  nudge(a, ids, static_cast<MixerParam>(p), [&](double x) { return gl::clampSafe(x + delta, lo, hi); }, label);
}

void nudgeTurn(App& a, const std::vector<ObjectId>& ids, double deg) {
  if (ids.empty()) return;
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) L.keySerial = 0;
  nudge(a, ids, MixerParam::Azimuth, [&](double x) { return st::turnAzimuth(x, deg); }, "Turn on stage");
}
void stepLevel(App& a, const std::vector<ObjectId>& ids, double notches) {
  if (ids.empty()) return;
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) L.keySerial = 0;
  levelStep(a, ids, notches);
}
void muteTracks(App& a, const std::vector<ObjectId>& ids) { toggleMute(a, ids); }
void soloTracks(App& a, const std::vector<ObjectId>& ids) { toggleSolo(a, ids); }
void openPresetsPopover() { L.openPresets = true; }
void openRoomPopover() { L.openRoom = true; }
void stageMenuItems(App& a) { stageMenu(a); }
}  // namespace detail

// ---------------------------------------------------------------- public
bool active(App& a) { return a.showMixer && a.showStage; }

void setView(App& a, bool stage) {
  a.showStage = stage;
  a.settings.set("ui.mixerView", stage ? 1 : 0);
  if (stage) {
    a.showMixer = true;
    a.focusWindow = "Mixer";
  }
  if (!stage) {
    cancelPreview();
    L.drag = Drag{};
  }
}

void toggle(App& a) { setView(a, !a.showStage); }

int currentRoom(App& a) { return shownRoom(a); }

void sync(App& a) {
  if (a.stageSeen < 0) {  // (kept in the App: a host can hold several Gridline windows)
    const bool asked = a.showStage;  // --show stage, a layout
    if (a.settings.getNumber("ui.mixerView") >= 0.5) a.showStage = true;
    if (asked) a.showMixer = true;
    a.stageSeen = a.showStage;
  }
  if (a.showStage != (a.stageSeen != 0)) {  // asked for elsewhere (View menu, palette, keys): the mixer shows it
    a.stageSeen = a.showStage;
    a.settings.set("ui.mixerView", a.showStage ? 1 : 0);
    if (a.showStage) {
      a.showMixer = true;
      a.focusWindow = "Mixer";
      if (trackerpages::active(a)) trackerview::showPage(a, "Mixer");  // the Tracker: its Stage page comes to the front
    } else {
      cancelPreview();
    }
  }
  if (gView.frame < ImGui::GetFrameCount() - 1) gView.open = false;
}

void viewSwitch(App& a, float keep) {
  const auto& P = pal();
  const float h = ImGui::GetFrameHeight(), fs = ImGui::GetFontSize();
  const char* labels[2] = {i18n::tr("Mix"), i18n::tr("Stage")};
  const ui::Icon icons[2] = {ui::Icon::Mixer, ui::Icon::Stage};
  const char* hints[2] = {"Mix: the mixer's strips", "Stage: place the tracks on a stage (left and right, near and far)"};
  float segW = 0;
  for (const char* l : labels) segW = std::max(segW, ImGui::CalcTextSize(l).x + 14 + 6 + 20);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  // K-673: only the icons (the names in the tooltips) where the words leave no room for the Stage's Space button; the
  // same in both views, so the switch stays as it is while it is used.
  const bool words = p.x + segW * 2 + 4 + std::max(keep, 8 + spaceNameWidth(a)) <= toolbarRight() + 0.5f;
  if (!words) segW = 28;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ui::face::hairBox(dl, p, ImVec2(p.x + segW * 2 + 4, p.y + h), theme::trackFill(P), theme::trackEdge(P), theme::radius());
  const int cur = a.showStage ? 1 : 0;
  for (int i = 0; i < 2; ++i) {
    ImGui::PushID(i);
    const ImVec2 q(p.x + 2 + segW * static_cast<float>(i), p.y + 2);
    ImGui::SetCursorScreenPos(q);
    const bool viewHit = ImGui::InvisibleButton("##view", ImVec2(segW, h - 4));
    gsf::live::item(i == 1 ? "view[#option:stage]" : "view[#option:mix]");  // K-482 H1
    if (viewHit && cur != i) setView(a, i == 1);
    const bool hov = ImGui::IsItemHovered(), on = cur == i;
    ui::Hint(hints[i]);
    if (!words) ui::Tooltip(hints[i]);
    const theme::FaceLook seg = theme::segmentLook(P, on, hov, ImGui::IsItemActive());  // K-628: the shared segment face
    ui::face::segmentFace(dl, q, ImVec2(q.x + segW, q.y + h - 4), seg, std::max(1.0f, theme::radius() - 1));
    const ImU32 fg = seg.text;
    const float tw = ImGui::CalcTextSize(labels[i]).x, x0 = std::round(q.x + (segW - (words ? 14 + 6 + tw : 14)) * 0.5f);
    ui::drawIcon(dl, icons[i], ImVec2(x0 + 7, q.y + (h - 4) * 0.5f), 14, fg);
    if (words) dl->AddText(ImVec2(x0 + 20, std::round(q.y + (h - 4 - fs) * 0.5f)), fg, labels[i]);
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(segW * 2 + 4, h));
}

// ---------------------------------------------------------------- K-480: the round stage
// With surround on, the stage is a circle seen from above, the listener in its middle (core/StageMap.h
// RoundGeo): a track stands at its angle round the listener (MixerTrack::az) and its distance. Calm at
// rest: one circle, three faint rings, the tokens and the listener; the angle, distance and level show
// on hover, select or drag. Drag to place (Shift: fine, Ctrl: 15 degree steps), arrows turn (5 degrees)
// and move near / far, Tab cycles, a double-click opens the track's effects.
namespace {

struct RoundState {
  st::RoundGeo g;
  std::vector<double> az;     // per View::toks: its angle (live while automation plays, or the drag's)
  std::vector<double> shown;  // per View::toks: where its token is drawn (turned apart from close neighbours)
  bool pressed = false, moving = false;
  ObjectId anchor = kNoId;
  ImVec2 press{0, 0};
  double pressAz = 0, pressD = 0;  // the pointer at the press, less the anchor token's shown place (a grab offset)
  bool selectOnRelease = false;
  std::vector<ObjectId> ids;
  std::vector<double> az0, d0;
  double dAz = 0, dD = 0;  // the drag's turn and move (after Shift / Ctrl)
  ObjectId join = kNoId;   // the token under the pointer while moving: the drop takes its exact place
  int joinMates = 0;       // how many tracks already stand on that spot (1: the token alone)
  int tags = 0;            // angle tags drawn beside tokens last frame (dev report)
  std::vector<st::Rect> names;  // the names drawn under the tokens this frame (the join tooltip keeps off them)
  std::vector<int> nameOf;      // and whose (mixer index; dev report)
  st::Rect tip{};               // the join tooltip as last drawn, and how many faces / names it covers (dev report)
  int tipCover = 0;
};
RoundState R;

bool roundStage(App& a) { return song(a).surround.on(); }

spatial::Layout roundLayout(App& a) { return song(a).surround.layout == SurroundLayout::S71 ? spatial::Layout::S71 : spatial::Layout::S51; }

// Where the drag puts track k of R.ids.
void roundDragged(size_t k, double& az, double& d) {
  az = st::wrapAzimuth(R.az0[k] + R.dAz);
  d = std::clamp(R.d0[k] + R.dD, 0.0, 1.0);
}

// K-480 S9: st::fitRound, remembered: the same places, depths, gap and geometry give the same answer, so
// the stage at rest (and the second pass of a frame with nothing moved) does not work it out again. With 128
// tokens a fresh fit is milliseconds; a frame at rest needs it never.
std::vector<double> fitRoundMemo(st::RoundGeo& g, const std::vector<double>& az, const std::vector<double>& depth, float gap) {
  struct Memo {
    bool valid = false;
    std::vector<double> az, depth, out;
    float gap = 0, cx = 0, cy = 0, radius = 0, rNear = 0, rFar = 0, scale = 0, tsIn = 0, tsOut = 0;
    unsigned used = 0;
  };
  static Memo memo[2];  // a frame fits twice (before and after its input), from different token scales
  static unsigned clock = 0;
  ++clock;
  for (Memo& m : memo)
    if (m.valid && m.az == az && m.depth == depth && m.gap == gap && m.cx == g.cx && m.cy == g.cy && m.radius == g.radius && m.rNear == g.rNear &&
        m.rFar == g.rFar && m.scale == g.scale && m.tsIn == g.tokenScale) {
      m.used = clock;
      g.tokenScale = m.tsOut;
      return m.out;
    }
  Memo& m = memo[0].used <= memo[1].used ? memo[0] : memo[1];
  m.az = az, m.depth = depth, m.gap = gap, m.cx = g.cx, m.cy = g.cy, m.radius = g.radius, m.rNear = g.rNear, m.rFar = g.rFar, m.scale = g.scale;
  m.tsIn = g.tokenScale;
  m.out = st::fitRound(g, az, depth, gap);
  m.tsOut = g.tokenScale;
  m.valid = true;
  m.used = clock;
  return m.out;
}

void roundToks(App& a) {
  View& v = gView;
  const Song& s = song(a);
  R.az.assign(v.toks.size(), 0.0);
  for (size_t i = 0; i < v.toks.size(); ++i) {
    Tok& t = v.toks[i];
    const MixerTrack& m = s.mixer[t.index];
    double az = liveOr(a, mixerParam(m.id, MixerParam::Azimuth), m.az, t.live), d = t.depth;
    if (R.moving)
      for (size_t k = 0; k < R.ids.size(); ++k)
        if (R.ids[k] == t.id) roundDragged(k, az, d);
    R.az[i] = az;
    t.az = az;
    t.depth = d;
    t.group = -1;
  }
  // Display only: tokens placed close together are turned apart round their rings. Tokens being moved
  // stay out of it (drawn where the drag puts them), so they never push a join target from under the pointer.
  std::vector<double> depth(v.toks.size()), restAz, restDepth;
  std::vector<size_t> rest;
  for (size_t i = 0; i < v.toks.size(); ++i) {
    depth[i] = v.toks[i].depth;
    if (R.moving && std::find(R.ids.begin(), R.ids.end(), v.toks[i].id) != R.ids.end()) continue;
    rest.push_back(i), restAz.push_back(R.az[i]), restDepth.push_back(depth[i]);
  }
  // At least 4 px between faces, and room for a selection ring (3 px out, 2 px wide: 4 px) beside any of
  // them; a circle too small for that (a narrow mixer, a crowded ring) shrinks the tokens instead.
  const std::vector<double> sep = fitRoundMemo(R.g, restAz, restDepth, 4.0f * R.g.scale + 4.0f);
  R.shown = R.az;
  for (size_t k = 0; k < rest.size(); ++k) R.shown[rest[k]] = sep[k];
  for (size_t i = 0; i < v.toks.size(); ++i) v.toks[i].r = R.g.token(R.shown[i], depth[i]);
}

std::string roundTag(size_t i) {
  const Tok& t = gView.toks[i];
  return i18n::tr(st::aroundShort(R.az[i]).c_str()) + std::string(" \xC2\xB7 ") + i18n::tr(st::distanceWord(t.depth)) + " \xC2\xB7 " + levelText(t.volume);
}

void roundInput(App& a) {
  View& v = gView;
  if (v.preview.active()) {  // Spread out / Arrange by sound / a preset waits for Apply or Cancel (as on the stereo stage)
    v.hovered = kNoId;
    R.pressed = R.moving = false;
    return;
  }
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 m = io.MousePos;
  const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && m.x >= v.body0.x && m.x < v.body1.x && m.y >= v.body0.y && m.y < v.panel0.y;
  v.hovered = kNoId;
  int hit = -1;
  if (over && !R.moving)
    for (size_t i = v.toks.size(); i-- > 0;)
      if (v.toks[i].r.grown(2.0f).contains(m.x, m.y)) {
        hit = static_cast<int>(i);
        break;
      }
  if (hit >= 0) v.hovered = v.toks[static_cast<size_t>(hit)].id;
  if (over && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hit >= 0) {
    v.fxTrack = v.toks[static_cast<size_t>(hit)].id;
    v.wantFx = true;
    R.pressed = false;
    return;
  }
  if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    if (hit < 0) {
      if (!io.KeyCtrl && !io.KeyShift && !R.g.onListener(m.x, m.y)) setChoice(a, {});
    } else {
      const Tok& t = v.toks[static_cast<size_t>(hit)];
      R.selectOnRelease = isSelected(a, t.id) && !io.KeyShift;
      if (!R.selectOnRelease) clickSelect(a, t.id);
      R.pressed = !locked(a, t.id);
      R.anchor = t.id;
      R.press = m;
      R.g.polarOf(m.x, m.y, R.pressAz, R.pressD);
      R.pressAz = surround::arcDelta(R.shown[static_cast<size_t>(hit)], R.pressAz);  // grab offsets: the drop follows the pointer
      R.pressD -= t.depth;
      R.ids.clear(), R.az0.clear(), R.d0.clear();
      const Song& s = song(a);
      for (ObjectId id : scopeOf(a, t.id))
        if (const MixerTrack* mt = s.mixerTrack(id); mt && !mt->locked) {
          R.ids.push_back(id);
          R.az0.push_back(mt->az);
          R.d0.push_back(mt->depth);
        }
      // Tracks that share a spot move together: dragging any of them takes every track on that spot.
      std::vector<double> azs, ds;
      for (size_t i = 0; i < v.toks.size(); ++i) azs.push_back(i < R.az.size() ? R.az[i] : 0.0), ds.push_back(v.toks[i].depth);
      for (size_t n = R.ids.size(), k = 0; k < n; ++k)
        for (size_t i = 0; i < v.toks.size(); ++i) {
          if (v.toks[i].id != R.ids[k]) continue;
          for (size_t j : st::spotMatesRound(azs, ds, i)) {
            const ObjectId id = v.toks[j].id;
            const MixerTrack* mt = s.mixerTrack(id);
            if (!mt || mt->locked || std::find(R.ids.begin(), R.ids.end(), id) != R.ids.end()) continue;
            R.ids.push_back(id);
            R.az0.push_back(mt->az);
            R.d0.push_back(mt->depth);
          }
        }
      R.dAz = R.dD = 0;
      R.join = kNoId;
    }
  }
  if (R.pressed && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (!R.moving && std::hypot(m.x - R.press.x, m.y - R.press.y) > 3.0f) R.moving = true;
    if (R.moving) {
      double az = 0, d = 0;
      R.g.polarOf(m.x, m.y, az, d);
      // The anchor goes where the pointer is (less the grab offsets); the others keep their places to it.
      const auto ai = static_cast<size_t>(std::find(R.ids.begin(), R.ids.end(), R.anchor) - R.ids.begin());
      const double a0 = ai < R.ids.size() ? R.az0[ai] : 0.0, dd0 = ai < R.ids.size() ? R.d0[ai] : 0.0;
      double turn = surround::arcDelta(a0, az - R.pressAz), move = std::clamp(d - R.pressD, 0.0, 1.0) - dd0;
      if (io.KeyShift) turn *= 0.25, move *= 0.25;
      if (io.KeyCtrl && ai < R.ids.size()) {  // the anchor on whole 15 degree steps and the five distances
        turn = surround::arcDelta(R.az0[ai], st::snapAzimuth(R.az0[ai] + turn, 15.0));
        move = st::snapDepth(std::clamp(R.d0[ai] + move, 0.0, 1.0)) - R.d0[ai];
      }
      R.dAz = turn, R.dD = move;
      // Over another token (not one being moved): the drop takes its exact place, as on the stereo stage.
      R.join = kNoId, R.joinMates = 0;
      for (size_t i = v.toks.size(); i-- > 0 && ai < R.ids.size();) {
        const Tok& t = v.toks[i];
        if (std::find(R.ids.begin(), R.ids.end(), t.id) != R.ids.end() || !t.r.grown(2.0f).contains(m.x, m.y)) continue;
        const MixerTrack* mt = song(a).mixerTrack(t.id);
        if (!mt) break;
        R.join = t.id;
        R.dAz = surround::arcDelta(R.az0[ai], mt->az), R.dD = mt->depth - R.d0[ai];
        for (const Tok& o : v.toks)
          if (const MixerTrack* om = song(a).mixerTrack(o.id); om && std::find(R.ids.begin(), R.ids.end(), o.id) == R.ids.end() &&
                                                               st::sameSpotRound(om->az, om->depth, mt->az, mt->depth))
            ++R.joinMates;
        break;
      }
      v.dragId = R.anchor;
    }
  }
  if (R.pressed && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (R.moving && !R.ids.empty()) {
      a.doc.beginGroup(R.ids.size() == 1 ? "Place track" : "Place " + std::to_string(R.ids.size()) + " tracks");
      for (size_t k = 0; k < R.ids.size(); ++k) {
        double az = 0, d = 0;
        roundDragged(k, az, d);
        surround::place(a.doc, R.ids[k], az, d);
      }
      a.doc.endGroup();
    } else if (R.selectOnRelease) {
      clickSelect(a, R.anchor);
    }
    R.pressed = R.moving = false;
    R.ids.clear();
    R.join = kNoId;
  }
  if (R.moving && ImGui::IsKeyPressed(ImGuiKey_Escape)) R.pressed = R.moving = false, R.ids.clear(), R.join = kNoId;
  // K-480 S6a: right-click a token: its menu, as on the stereo stage (Sub send among it).
  if (over && hit >= 0 && !R.moving && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    const ObjectId id = v.toks[static_cast<size_t>(hit)].id;
    L.menuTrack = id;
    if (!isSelected(a, id)) selectOnly(a, id);
    a.selMixer = id;
    ImGui::OpenPopup("##stagetoken");
  }
  tokenPopup(a);
}

// The arrow keys turn (left / right, 5 degrees; Shift 1) and move near / far (up: further); Tab cycles.
void roundKeys(App& a) {
  View& v = gView;
  if (ImGui::GetIO().WantTextInput || v.toks.empty()) return;
  const bool fine = ImGui::GetIO().KeyShift;
  if (ImGui::IsKeyPressed(ImGuiKey_Tab)) {
    size_t at = 0;
    for (size_t i = 0; i < v.toks.size(); ++i)
      if (v.toks[i].id == a.selMixer) at = i + 1;
    selectOnly(a, v.toks[at % v.toks.size()].id);
    return;
  }
  double turn = 0, move = 0;
  if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) turn = fine ? -1 : -5;
  if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) turn = fine ? 1 : 5;
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) move = 0.25;
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) move = -0.25;
  if (turn == 0 && move == 0) return;
  const Song& s = song(a);
  std::vector<ObjectId> ids;
  for (ObjectId id : selection(a))
    if (tokOf(id) && !locked(a, id)) ids.push_back(id);
  if (ids.empty()) return;
  a.doc.beginGroup(turn != 0 ? "Turn" : move > 0 ? "Move further" : "Move nearer");
  for (ObjectId id : ids)
    if (const MixerTrack* m = s.mixerTrack(id))
      surround::place(a.doc, id, st::turnAzimuth(m->az, turn), move != 0 ? st::snapDepth(std::clamp(m->depth + move, 0.0, 1.0)) : m->depth);
  a.doc.endGroup();
}

const char* speakerName(spatial::Layout l, int c) {
  static const char* const k51[] = {"L", "R", "C", "LFE", "Ls", "Rs"};
  static const char* const k71[] = {"L", "R", "C", "LFE", "Lb", "Rb", "Ls", "Rs"};
  return l == spatial::Layout::S71 ? k71[c] : k51[c];
}

// The room's walls round the circle: this far outside it (as much as the body leaves, 4..10 px at 100 %).
float roundWallGap(const st::RoundGeo& g) {
  const View& v = gView;
  const float room = std::min({g.cy - g.radius - v.body0.y, v.body1.y - g.cy - g.radius, g.cx - g.radius - v.body0.x, v.body1.x - g.cx - g.radius});
  return std::max(0.0f, std::min(10.0f * g.scale, room - 2.0f));
}

void roundFloor(App& a, ImDrawList* dl) {
  const auto& P = pal();
  const View& v = gView;
  const st::RoundGeo& g = R.g;
  const float s = g.scale;
  const ImVec2 c(g.cx, g.cy);
  // K-480 S4: with a space the room's walls stand round the circle: a rounded square, its floor a step
  // between the window and the stage (no space: the open disc, as the stereo stage's open front).
  const float wall = g.radius + roundWallGap(g);
  if (shownStage(a).hasRoom()) {
    dl->AddRectFilled(ImVec2(c.x - wall, c.y - wall), ImVec2(c.x + wall, c.y + wall), theme::mix(v.bg, v.stage, 0.55f), wall * 0.32f);
    dl->AddRect(ImVec2(c.x - wall, c.y - wall), ImVec2(c.x + wall, c.y + wall), P.lineStrong, wall * 0.32f, 0, 1.5f);
  }
  dl->AddCircleFilled(c, g.radius, v.stage, 96);
  dl->AddCircle(c, g.radius, P.lineStrong, 96, 1.5f);
  for (double d : {0.0, 0.5, 1.0}) dl->AddCircle(c, g.rOf(d), theme::withAlpha(P.text, 0.07f), 96, 1.0f);
  if (v.roomOpen) {
    if (shownStage(a).hasRoom()) dl->AddRect(ImVec2(c.x - wall - 3 * s, c.y - wall - 3 * s), ImVec2(c.x + wall + 3 * s, c.y + wall + 3 * s), P.hot, wall * 0.32f + 3 * s, 0, 1.5f);
    else dl->AddCircle(c, g.radius + 8.0f * s, P.hot, 96, 1.5f);
  }
  const float fs = ImGui::GetFontSize();
  auto word = [&](const char* w, double az, float inset) {
    const char* t = i18n::tr(w);
    const ImVec2 ts = ImGui::CalcTextSize(t);
    const double r = g.radius - inset, ar = az * 3.14159265358979323846 / 180.0;
    const ImVec2 at(g.cx + static_cast<float>(r * std::sin(ar)), g.cy - static_cast<float>(r * std::cos(ar)));
    dl->AddText(ImVec2(std::round(at.x - ts.x * 0.5f), std::round(at.y - ts.y * 0.5f)), P.textFaint, t);
  };
  word(i18n::N_("Front"), 0, fs * 0.9f + 4.0f * s);
  const spatial::ListenOn hear = spatial::listenOnFromName(a.settings.getString("audio.listenOn"));
  if (hear == spatial::ListenOn::Speakers) {
    // The speakers: small rounded ticks on the outer ring (named on hover).
    const spatial::Layout lay = roundLayout(a);
    const ImVec2 m = ImGui::GetIO().MousePos;
    for (int ch = 0; ch < spatial::channels(lay); ++ch) {
      double deg = 0;
      if (ch == spatial::kLfe || !spatial::speakerAngle(lay, ch, deg)) continue;
      const double ar = deg * 3.14159265358979323846 / 180.0;
      const ImVec2 p(g.cx + static_cast<float>(g.radius * std::sin(ar)), g.cy - static_cast<float>(g.radius * std::cos(ar)));
      dl->AddCircleFilled(p, 4.5f * s, P.textFaint, 16);
      if (std::hypot(m.x - p.x, m.y - p.y) < 9.0f * s) ui::Tooltip(speakerName(lay, ch));
    }
  } else {
    word(i18n::N_("Left"), -90, fs * 1.6f);
    word(i18n::N_("Right"), 90, fs * 1.6f);
    word(i18n::N_("Behind"), 180, fs * 0.9f + 4.0f * s);
  }
}

void roundTokens(App& a, ImDrawList* dl) {
  const auto& P = pal();
  View& v = gView;
  const st::RoundGeo& g = R.g;
  const float s = g.scale;
  const Song& so = song(a);
  // Spread: a soft arc under the token, as wide round the circle as the track is.
  for (size_t i = 0; i < v.toks.size(); ++i) {
    const Tok& t = v.toks[i];
    const double sp = so.mixer[t.index].spread;
    if (sp < 0.01) continue;
    const float r = g.rOf(t.depth), half = static_cast<float>(sp * 45.0 * 3.14159265358979323846 / 180.0);
    const float mid = static_cast<float>((R.az[i] - 90.0) * 3.14159265358979323846 / 180.0);
    dl->PathArcTo(ImVec2(g.cx, g.cy), r, mid - half, mid + half, 24);
    dl->PathStroke(theme::withAlpha(t.selected ? P.hot : P.text, 0.12f), 0, 8.0f * s);
  }
  for (size_t i = 0; i < v.toks.size(); ++i) drawTile(a, dl, v.toks[i], v.toks[i].r, v.toks[i].id == v.hovered, L.focused);
  // Names under the tokens: the selected first, then in order; a name that would cover a token or another
  // name is left out (the hover tag shows it).
  std::vector<st::Rect> taken;
  R.names.clear(), R.nameOf.clear();
  R.tip = {}, R.tipCover = 0;
  for (const Tok& t : v.toks) taken.push_back(t.r);
  std::vector<size_t> order;
  for (size_t i = 0; i < v.toks.size(); ++i)
    if (v.toks[i].selected) order.push_back(i);
  for (size_t i = 0; i < v.toks.size(); ++i)
    if (!v.toks[i].selected) order.push_back(i);
  for (size_t i : order) {
    const Tok& t = v.toks[i];
    const std::string name = st::cutLabel(t.name, t.r.w() * 1.8f, [](const std::string& x) { return ImGui::CalcTextSize(x.c_str()).x; });
    const ImVec2 ts = ImGui::CalcTextSize(name.c_str());
    // Under the token, else above it, else beside it on the side away from the listener.
    // A selected token's name keeps its gap from the ring (3 px out, 2 px wide), not from the face.
    const float cxT = (t.r.x0 + t.r.x1) * 0.5f, cyT = (t.r.y0 + t.r.y1) * 0.5f, gap = 2.0f * s + (t.selected ? 4.0f : 0.0f);
    const float outX = cxT >= R.g.cx ? t.r.x1 + 4.0f * s : t.r.x0 - 4.0f * s - ts.x;
    const ImVec2 at[] = {ImVec2(cxT - ts.x * 0.5f, t.r.y1 + gap), ImVec2(cxT - ts.x * 0.5f, t.r.y0 - gap - ts.y), ImVec2(outX, cyT - ts.y * 0.5f)};
    for (const ImVec2& p0 : at) {
      const st::Rect box{std::round(p0.x), std::round(p0.y), std::round(p0.x) + ts.x, std::round(p0.y) + ts.y};
      bool clear = box.x0 >= v.body0.x && box.x1 <= v.body1.x;
      for (size_t k = 0; k < taken.size() && clear; ++k)
        if (k != i && st::overlapArea(box.grown(1.0f), taken[k]) > 0) clear = false;
      if (!clear) continue;
      taken.push_back(box);
      R.names.push_back(box), R.nameOf.push_back(static_cast<int>(t.index));
      dl->AddText(ImVec2(box.x0, box.y0), t.dim ? P.textFaint : P.textDim, name.c_str());
      break;
    }
  }
  // A drop that will join: the target lit as on the stereo stage, and what the drop does.
  if (R.moving && R.join != kNoId)
    if (const Tok* tt = tokOf(R.join)) {
      const st::Rect& r = tt->r;
      dl->AddRect(ImVec2(r.x0 - 3, r.y0 - 3), ImVec2(r.x1 + 3, r.y1 + 3), P.hot, corner(r.w() * 0.25f + 3), 0, 2.0f);
      const MixerTrack& jm = so.mixer[tt->index];
      char b[160];
      std::string l1, l2;
      if (R.joinMates > 1) {
        std::snprintf(b, sizeof b, i18n::tr("Join the group: %s"), roundPlaceWords(jm.az, jm.depth).c_str());
        l1 = b;
        std::snprintf(b, sizeof b, i18n::tr("Same spot as the other %d. Drop to join."), R.joinMates);
        l2 = b;
      } else {
        std::snprintf(b, sizeof b, i18n::tr("Join %s: %s"), tt->name.c_str(), roundPlaceWords(jm.az, jm.depth).c_str());
        l1 = b;
        l2 = i18n::tr("Takes its exact spot. Drop to join.");
      }
      // Radially outward from the listener, beyond the target's ring, over no other token's face or name;
      // else beside, above or below the target, whichever covers least.
      const ImVec2 ts = floatTipSize(a, l1, l2);
      std::vector<st::Rect> keep;
      for (const Tok& o : v.toks)
        if (o.id != R.join && std::find(R.ids.begin(), R.ids.end(), o.id) == R.ids.end()) keep.push_back(o.r);
      keep.insert(keep.end(), R.names.begin(), R.names.end());
      const st::Rect ring = r.grown(4.0f + 6.0f * g.scale);  // the target's ring and a gap
      const float b0x = v.body0.x + 4, b0y = v.body0.y + 4, b1x = v.body1.x - 4, b1y = v.body1.y - 4;
      auto boxAt = [&](float cx, float cy) {
        float x0 = std::round(cx - ts.x * 0.5f), y0 = std::round(cy - ts.y * 0.5f);
        x0 = std::max(b0x, std::min(x0, b1x - ts.x)), y0 = std::max(b0y, std::min(y0, b1y - ts.y));
        return st::Rect{x0, y0, x0 + ts.x, y0 + ts.y};
      };
      auto cover = [&](const st::Rect& bx) {
        int c = st::overlapArea(bx, ring) > 0 ? 1 : 0;
        for (const st::Rect& k : keep) c += st::overlapArea(bx, k) > 0 ? 1 : 0;
        return c;
      };
      const float tcx = (r.x0 + r.x1) * 0.5f, tcy = (r.y0 + r.y1) * 0.5f;
      float ux = tcx - g.cx, uy = tcy - g.cy;
      const float len = std::hypot(ux, uy);
      if (len < 1.0f) ux = 0, uy = -1;
      else ux /= len, uy /= len;
      st::Rect best = boxAt(tcx + ux * (ring.w() * 0.5f + ts.x * 0.5f), tcy + uy * (ring.h() * 0.5f + ts.y * 0.5f));
      int bestC = cover(best);
      for (float k = 0; bestC > 0 && k < g.radius * 2.0f; k += 2.0f) {  // outward until clear
        const st::Rect bx = boxAt(tcx + ux * k, tcy + uy * k);
        if (st::overlapArea(bx, ring) > 0) continue;
        if (const int c = cover(bx); c == 0) best = bx, bestC = 0;
      }
      if (bestC > 0) {
        const st::Rect side[] = {boxAt(ring.x1 + ts.x * 0.5f, tcy), boxAt(ring.x0 - ts.x * 0.5f, tcy), boxAt(tcx, ring.y0 - ts.y * 0.5f),
                                 boxAt(tcx, ring.y1 + ts.y * 0.5f)};
        for (const st::Rect& bx : side)
          if (const int c = cover(bx); c < bestC) best = bx, bestC = c;
      }
      R.tip = best, R.tipCover = bestC;
      floatTipAt(a, ImVec2(best.x0, best.y0), l1, l2);
    }
  // The angle, distance and level beside the hovered or dragged token (calm at rest); not while a drop
  // would join: the join's tooltip names the spot (the two would overlap).
  R.tags = 0;
  for (size_t i = 0; i < v.toks.size() && !(R.moving && R.join != kNoId); ++i) {
    const Tok& t = v.toks[i];
    if (t.id != v.hovered && !(R.moving && t.id == R.anchor)) continue;
    ++R.tags;
    const std::string tag = roundTag(i);
    const ImVec2 ts = ImGui::CalcTextSize(tag.c_str());
    const bool right = (t.r.x1 + 8.0f * s + ts.x + 8.0f * s) < v.body1.x;
    const float x = right ? t.r.x1 + 8.0f * s : t.r.x0 - 8.0f * s - ts.x - 8.0f * s, y = std::round((t.r.y0 + t.r.y1 - ts.y) * 0.5f) - 2.0f * s;
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + ts.x + 8.0f * s, y + ts.y + 4.0f * s), P.surface700, 4.0f * s);
    dl->AddText(ImVec2(x + 4.0f * s, y + 2.0f * s), P.text, tag.c_str());
  }
}

void roundListener(App& a, ImDrawList* dl) {
  const auto& P = pal();
  const st::RoundGeo& g = R.g;
  const float s = g.scale, r = 15.0f * s;
  const ImVec2 c(g.cx, g.cy);
  dl->AddCircleFilled(c, r, P.accent, 32);
  const ImU32 cup = theme::mix(P.text, gView.bg, 0.12f);
  for (float sx : {-1.0f, 1.0f}) {
    const ImVec2 mn(c.x + sx * (r + 1 * s) - (sx < 0 ? 7 * s : 0), c.y - 8 * s);
    dl->AddRectFilled(mn, ImVec2(mn.x + 7 * s, mn.y + 16 * s), cup, 3 * s);
  }
  const ImVec2 m = ImGui::GetIO().MousePos;
  if (gView.hovered == kNoId && !R.moving && g.onListener(m.x, m.y) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
    ui::Tooltip(i18n::N_("You: you hear the stage from here, all round"));
  (void)a;
}

// Spread out, Arrange by sound or a preset on the round stage, before Apply: dashed outlines where each
// track would go (with its icon and name), or only the outlines for a preset row under the pointer.
void roundPreview(App& a, ImDrawList* dl, const Preview& pv, bool hoverOnly) {
  const auto& P = pal();
  const st::RoundGeo& g = R.g;
  std::vector<double> az, depth;
  for (size_t k = 0; k < pv.ids.size() && k < pv.az.size() && k < pv.to.size(); ++k) az.push_back(pv.az[k]), depth.push_back(pv.to[k].depth);
  const std::vector<double> shown = st::separateRound(g, az, depth, 4.0f * g.scale);
  auto measure = [&](const std::string& t) { return a.fontBold->CalcTextSizeA(12.0f, 1e9f, 0, t.c_str()).x; };
  std::vector<st::Rect> taken;
  for (size_t k = 0; k < az.size(); ++k) taken.push_back(g.token(shown[k], depth[k]));
  for (size_t k = 0; k < az.size(); ++k) {
    const Tok* t = tokOf(pv.ids[k]);
    if (!t) continue;
    const st::Rect r = taken[k];
    const ImU32 col = theme::content(song(a).mixer[t->index].color);
    dashedRect(dl, ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), theme::withAlpha(col, hoverOnly ? 0.7f : 0.9f), 1.2f);
    if (hoverOnly) continue;
    const ImVec2 c((r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f);
    if (t->icon > 0) trackicons::draw(dl, t->icon, c, std::round(r.w() * 0.4f), col);
    const std::string lab = st::cutLabel(t->name, r.w() * 2.6f, measure);
    const float lw = measure(lab), lh = 14.0f;
    // Under the outline, else above it, else beside it away from the listener; a name that would cover
    // another outline or name is left out.
    const float outX = c.x >= g.cx ? r.x1 + 4 : r.x0 - 4 - lw;
    const ImVec2 at[] = {ImVec2(c.x - lw * 0.5f, r.y1 + 4), ImVec2(c.x - lw * 0.5f, r.y0 - 3 - lh), ImVec2(outX, c.y - lh * 0.5f)};
    for (const ImVec2& p0 : at) {
      const st::Rect box{std::round(p0.x), std::round(p0.y), std::round(p0.x) + lw, std::round(p0.y) + lh};
      bool clear = true;
      for (size_t j = 0; j < taken.size() && clear; ++j)
        if (j != k && st::overlapArea(box.grown(1.0f), taken[j]) > 0) clear = false;
      if (!clear) continue;
      taken.push_back(box);
      dl->AddText(a.fontBold, 12.0f, ImVec2(box.x0, box.y0), P.textDim, lab.c_str());
      break;
    }
    if (k < pv.why.size() && pv.why[k].source == 0) {  // not sure: "?" on the tile's corner
      const ImVec2 q(r.x1 - 1, r.y0 + 1);
      dl->AddCircleFilled(q, 7.0f, P.surface600, 16);
      const ImVec2 ts = a.fontBold->CalcTextSizeA(10.0f, 1e9f, 0, "?");
      dl->AddText(a.fontBold, 10.0f, ImVec2(std::round(q.x - ts.x * 0.5f), std::round(q.y - ts.y * 0.5f)), P.text, "?");
    }
  }
}

// The round stage's body: its geometry, gestures and picture (drawBody's middle when surround is on).
void roundBody(App& a, const std::vector<size_t>& shown, float stageY1, float wellY1) {
  View& v = gView;
  const float in = v.trk ? 4.0f : 0.0f;  // the Tracker look: inside its sunken well
  R.g = st::layoutRound(v.body0.x + in, v.body0.y + in, v.body1.x - in, stageY1, 1.0f, static_cast<int>(shown.size()));
  buildToks(a, shown);
  v.groups.clear();
  roundToks(a);
  roundInput(a);
  roundToks(a);  // this frame's drag
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (v.trk) {
    trackerview::bevelBox(dl, v.body0, ImVec2(v.body1.x, wellY1), true);
    dl->PushClipRect(ImVec2(v.body0.x + 1, v.body0.y + 1), ImVec2(v.body1.x - 1, wellY1 - 1), true);
    trackerRoundFloor(a, dl, R.g);
  } else {
    dl->PushClipRect(v.body0, ImVec2(v.body1.x, v.panel0.y - 1), true);
    roundFloor(a, dl);
  }
  if (v.preview.active() && !v.preview.az.empty()) {
    roundPreview(a, dl, v.preview, false);
  } else {
    roundTokens(a, dl);
    if (v.hoverPreview.active() && !v.hoverPreview.az.empty() && v.hoverPresetFrame >= ImGui::GetFrameCount() - 1) roundPreview(a, dl, v.hoverPreview, true);
  }
  if (v.trk) trackerListenerAt(dl, ImVec2(R.g.cx, R.g.cy), R.g.scale);
  else roundListener(a, dl);
  if (v.toks.empty())
    ui::EmptyState(dl, ImVec2(v.body0.x, v.body0.y + 40), ImVec2(v.body1.x, R.g.cy - 40), i18n::tr("No tracks on the stage yet"),
                   i18n::tr("Route a channel to a mixer track, or show every insert track from the stage menu."));
  dl->PopClipRect();
}

}  // namespace

void drawBody(App& a) {
  const auto& P = pal();
  View& v = gView;
  v.open = true;
  v.frame = ImGui::GetFrameCount();
  v.dragId = kNoId;
  v.panelLead.clear(), v.spaceCell.clear();
  v.compact = compactOn(a);
  const Song& s = song(a);
  if (!s.mixerTrack(a.selMixer) && !s.mixer.empty()) a.selMixer = s.masterId();
  L.focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  // The Tracker layout's Stage page: the same stage in the Tracker's look (StageTrackerUi.cpp).
  v.trk = trackerLook(a);
  if (v.trk) trackerToolbar(a);  // (its popovers open beside last frame's column)
  else toolbar(a);
  v.side0 = v.side1 = ImVec2(0, 0);
  const ImVec2 c0 = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
  v.body0 = c0;
  v.body1 = ImVec2(c0.x + avail.x, c0.y + std::max(1.0f, avail.y));
  bool panel = avail.y >= 380;
  const float bottom = v.body1.y;
  if (v.trk) {
    // The console column at the right (a quarter of the width at most), 2 px from the stage's well as
    // the band's boxes; no panel under the stage (its boxes are in the column).
    const float fs = ImGui::GetFontSize(), W = avail.x;
    const float sw = std::round(std::max(std::min(W * 0.25f, 22.0f * fs), std::min(13.0f * fs, W * 0.4f)));
    v.side0 = ImVec2(v.body1.x - sw, v.body0.y), v.side1 = ImVec2(v.body1.x, bottom);
    v.body1.x -= sw + trackerview::space::kGap;
    panel = false;
    v.panel1 = ImVec2(v.body1.x, bottom);
    v.panel0 = ImVec2(v.body0.x, bottom + 1);
    trackerColours();
  } else {
    const bool slim = avail.x - 2 * theme::kS4 < kSlimPanel;
    const float gut = slim ? 8.0f : theme::kS4;
    v.panel1 = ImVec2(v.body1.x - gut, v.body1.y - gut);
    v.panel0 = panel ? ImVec2(v.body0.x + gut, v.panel1.y - (slim ? v.slimH : 136.0f)) : ImVec2(v.body0.x + gut, v.body1.y);
    v.bg = ImGui::GetColorU32(ImGuiCol_WindowBg);
    // The floor: a little lighter than the window, in dark themes toward the text, in light ones toward white.
    v.stage = P.dark ? theme::mix(v.bg, P.text, 0.045f) : theme::mix(v.bg, P.paper, 0.6f);
    v.tray = theme::mix(v.stage, P.text, 0.05f);
  }
  // K-224: the rooms list down the left side; the stage and its panel take the rest.
  v.fullW = v.body1.x - v.body0.x, v.fullH = v.body1.y - v.body0.y, v.fullX = v.body0.x;
  if (L.drag.mode != Drag::Move) v.dropRoom = -1;
  // K-270: closed it keeps a thin edge with its tab, half way down the stage (clear of the panel under it).
  if (const float rw = railWidth(a); rw > 0) {
    drawRail(a, v.body0, ImVec2(v.body0.x + rw, bottom), std::round((v.body0.y + (panel ? v.panel0.y : bottom)) * 0.5f));
    const float gap = v.trk ? trackerview::space::kGap : 0.0f;
    v.body0.x += rw + gap;
    v.panel0.x += rw + gap;
  }
  roomPopups(a);
  pickPopups(a);
  const std::vector<size_t> shown = shownTracks(a);
  const bool round = roundStage(a);  // K-480: surround on: the round stage (in either look)
  if (round) {
    L.drag.mode = Drag::None;
    const float well = v.trk ? (panel ? v.panel0.y - trackerview::space::kGap : bottom) : 0.0f;
    roundBody(a, shown, v.trk ? well - 6 : panel ? v.panel0.y - 12 : v.body1.y - 8, well);
  } else {
  // While a track is dragged the stage keeps the size it had when the drag began (it never jumps
  // under the pointer).
  const bool held = L.drag.mode != Drag::None;
  if (!held) v.trayOnFloor = false;
  // The Tracker look: the stage stands in a sunken well (its edge 2 px from the panel), the floor inside it.
  const float wellY1 = v.trk ? (panel ? v.panel0.y - trackerview::space::kGap : bottom) : 0.0f;
  const float stageY1 = v.trk ? wellY1 - 6 : panel ? v.panel0.y - 12 : v.body1.y - 8;
  v.g = st::layout(v.body0.x, v.body0.y + (v.trk ? 4.0f : 0.0f), v.body1.x, stageY1, held ? v.g.scale : 1.0f, static_cast<int>(shown.size()));
  buildToks(a, shown);
  feedAnalysis(a);
  buildGroups(a);
  // K-270: on a short stage a group's tray can find no clear place: under its spot it hangs over the
  // front edge onto the listener, above it covers the next row's tiles and names. Each step tries the
  // trays kept on the floor, then lays the stage out a little smaller (down to 55 %), until nothing
  // overlaps; a stage with room for its trays (1920x1080) is never touched.
  if (v.compact) {
    // Compact groups: at rest no tray covers the stage, so it is never laid out smaller for them. An open
    // tray floats over the stage; only the listener stays clear (the tray kept above the front edge).
    updateFocus(a);
    applyOpen();
    if (!held && traysCrowdListener()) {
      v.trayOnFloor = true;
      buildGroups(a);
      applyOpen();
    }
  }
  auto crowded = [] { return traysCrowdListener() || traysCoverTiles(); };
  for (float sc = 1.0f; !v.compact && !held && crowded();) {
    if (!v.trayOnFloor) {
      v.trayOnFloor = true;  // first: the trays on the floor, above its front edge
      buildGroups(a);
      if (!crowded()) break;
    }
    if (sc * 0.9f < 0.55f) break;
    sc *= 0.9f;
    v.trayOnFloor = false;
    v.g = st::layout(v.body0.x, v.body0.y + (v.trk ? 4.0f : 0.0f), v.body1.x, stageY1, sc, static_cast<int>(shown.size()));
    buildToks(a, shown);
    buildGroups(a);
  }
  if (!v.compact && !held && traysCrowdListener() && !v.trayOnFloor) {  // never over the listener, whatever else
    v.trayOnFloor = true;
    buildGroups(a);
  }
  // Hover and gestures first (the drawing shows this frame's state), then the picture.
  stageInput(a);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (v.trk) {
    trackerview::bevelBox(dl, v.body0, ImVec2(v.body1.x, wellY1), true);
    dl->PushClipRect(ImVec2(v.body0.x + 1, v.body0.y + 1), ImVec2(v.body1.x - 1, wellY1 - 1), true);
    trackerFloor(a, dl);
  } else {
    dl->PushClipRect(v.body0, ImVec2(v.body1.x, v.panel0.y - 1), true);
    drawFloor(a, dl);
  }
  if (v.preview.active()) {
    drawPreview(a, dl, v.preview, false);
  } else {
    drawSingles(a, dl);
    drawTrays(a, dl, true);
    drawLabels(a, dl);
    drawTrays(a, dl, false);
    if (v.hoverPreview.active() && v.hoverPresetFrame >= ImGui::GetFrameCount() - 1) drawPreview(a, dl, v.hoverPreview, true);
    drawDrag(a, dl);
    drawBand(a, dl);
  }
  if (v.trk) trackerListener(dl);
  else drawListener(a, dl);
  if (v.toks.empty())
    ui::EmptyState(dl, ImVec2(v.body0.x, v.body0.y + 40), ImVec2(v.body1.x, v.g.frontY - 40), i18n::tr("No tracks on the stage yet"),
                   i18n::tr("Route a channel to a mixer track, or show every insert track from the stage menu."));
  dl->PopClipRect();
  }  // the trapezoid
  drawRailTab(a);
  if (panel) drawPanel(a);
  if (v.trk) trackerSide(a);
  if (!v.preview.active() && !a.settings.getBool("ui.stage.welcomed") && !v.toks.empty()) firstRunCard(a);
  else v.cardOpen = false, v.cardItems.clear();
  if (v.wantFx) {
    ImGui::OpenPopup("##stagefx");
    v.wantFx = false;
  }
  if (ImGui::BeginPopup("##stagefx")) {
    effectsPopover(a, v.fxTrack);
    ImGui::EndPopup();
  }
  if (L.focused) {
    if (round) roundKeys(a);
    else keyboard(a);
  }
  ImGui::SetCursorScreenPos(ImVec2(c0.x, v.body1.y - 1));
  ImGui::Dummy(ImVec2(1, 1));
}

void devCommand(App& a, int frame, const std::vector<std::string>& args) {
  const Song& s = a.doc.song();
  View& v = gView;
  if (!args.empty()) {
    const std::string& c = args[0];
    const std::string a1 = args.size() > 1 ? args[1] : "";
    if (c == "select") {
      a.mixerView.sel.clear();
      size_t at = 0;
      while (at <= a1.size()) {
        const size_t comma = a1.find(',', at);
        const int i = std::atoi(a1.substr(at, comma == std::string::npos ? std::string::npos : comma - at).c_str());
        if (i >= 0 && static_cast<size_t>(i) < s.mixer.size()) {
          a.mixerView.sel.insert(s.mixer[static_cast<size_t>(i)].id);
          if (at == 0) a.selMixer = s.mixer[static_cast<size_t>(i)].id;
        }
        if (comma == std::string::npos) break;
        at = comma + 1;
      }
    } else if (c == "none") {
      a.mixerView.sel.clear();
      a.selMixer = s.masterId();
    } else if (c == "preview") {
      startPreview(a, a1 == "spread" ? PreviewKind::Spread : a1 == "sound" ? PreviewKind::Sound : PreviewKind::Preset,
                   args.size() > 2 ? std::atoi(args[2].c_str()) : 0);
    } else if (c == "apply") {
      applyPreview(a);
    } else if (c == "room") {
      std::vector<ObjectId> ids;
      for (const Tok& t : v.toks) ids.push_back(t.id);
      mixops::setRoomType(a.doc, std::atoi(a1.c_str()), ids, shownRoom(a));
    } else if (c == "solo") {
      const int i = std::atoi(a1.c_str());
      if (i > 0 && static_cast<size_t>(i) < s.mixer.size()) a.doc.editMixerTrack(s.mixer[static_cast<size_t>(i)].id, "solo mixer track", [](MixerTrack& m) { m.solo = true; });
    } else if (c == "mute") {
      const int i = std::atoi(a1.c_str());
      if (i > 0 && static_cast<size_t>(i) < s.mixer.size()) a.doc.setParam(mixerParam(s.mixer[static_cast<size_t>(i)].id, MixerParam::Mute), 1.0, false);
    } else if (c == "roomnew") {  // K-224: a new room from the shown one ("roomnew [name]"), shown
      const int i = roomops::addRoom(a.doc, shownRoom(a), nullptr, a1);
      if (i >= 0) showRoom(a, i);
    } else if (c == "roomorder" && args.size() > 2) {  // "roomorder FROM TO": as the room menu's Move up / down
      moveRoomKeepShown(a, std::atoi(a1.c_str()), std::atoi(args[2].c_str()));
    } else if (c == "roomshow") {
      showRoom(a, std::atoi(a1.c_str()));
    } else if (c == "roommove" && args.size() > 2) {  // "roommove <room> <mixer indexes, commas>"
      std::vector<ObjectId> ids;
      for (size_t at = 0; at <= args[2].size();) {
        const size_t comma = args[2].find(',', at);
        const int i = std::atoi(args[2].substr(at, comma == std::string::npos ? std::string::npos : comma - at).c_str());
        if (i > 0 && static_cast<size_t>(i) < s.mixer.size()) ids.push_back(s.mixer[static_cast<size_t>(i)].id);
        if (comma == std::string::npos) break;
        at = comma + 1;
      }
      a.doc.endGesture();
      roomops::moveTracksToRoom(a.doc, ids, std::atoi(a1.c_str()));
      a.doc.endGesture();
    } else if (c == "roomtemplate" && args.size() > 2) {  // "roomtemplate <room> <factory index>"
      const auto& f = roomops::factoryTemplates();
      const int k = std::atoi(args[2].c_str());
      if (k >= 0 && static_cast<size_t>(k) < f.size()) roomops::applyTemplate(a.doc, std::atoi(a1.c_str()), f[static_cast<size_t>(k)]);
    } else if (c == "bring") {
      openBring(a, shownRoom(a));
    } else if (c == "pick") {  // tracks from the playlist (StagePickUi.cpp devPick)
      devPick(a, args);
    } else if (c == "listen" || c == "roomsolo") {  // "roomsolo <room> [only]": its headphones (click, right-click); "listen off": none
      if (a1 == "off" || a1.empty()) {
        v.soloRooms.clear();
        a.forceRebuild();
      } else if (const int r = std::atoi(a1.c_str()); r >= 0 && r < roomops::roomCount(s)) {
        const ObjectId id = roomops::roomIdAt(s, r);
        const auto at = std::find(v.soloRooms.begin(), v.soloRooms.end(), id);
        if (args.size() > 2 && args[2] == "only") {
          if (v.soloRooms.size() == 1 && at != v.soloRooms.end()) v.soloRooms.clear();
          else v.soloRooms.assign(1, id);
        } else if (at != v.soloRooms.end()) {
          v.soloRooms.erase(at);
        } else {
          v.soloRooms.push_back(id);
        }
        a.forceRebuild();
      }
    } else if (c == "roomdelete") {  // as the room menu's Delete room...: refused with the reason, or the confirm opens
      requestDeleteRoom(a, std::atoi(a1.c_str()));
    } else if (c == "rooms") {  // "rooms open|close" (at once, no slide), "rooms width <px>": the rooms column
      if (a1 == "width" && args.size() > 2) setRailWidth(a, static_cast<float>(std::atof(args[2].c_str())));
      else setRoomsPanelOpen(a, a1 != "close", false);
    } else if (c == "demorooms") {  // screenshots: 14 named, placed tracks in three rooms, one per song
      static const char* names[] = {"Kick", "Snare", "Hats", "Bass", "Keys", "Pad", "Lead", "Vocal", "Choir", "Strings", "Guitar", "Perc", "Brass", "FX"};
      static const Rgb cols[] = {0xD9695F, 0xE0A458, 0xD8C25A, 0x7FB069, 0x5FA8D3, 0x8E7DD6, 0xC77DBA, 0xE07FA2, 0x6DBBA6, 0xA3B565, 0xD08C60, 0x9AA5B1, 0xCFA15B, 0x7A9CC6};
      static const float pans[] = {0, 0.1f, 0.35f, 0, -0.45f, 0.5f, -0.25f, 0, -0.6f, 0.6f, -0.35f, 0.4f, 0.2f, -0.15f};
      static const float deps[] = {0, 0.25f, 0.25f, 0, 0.5f, 0.75f, 0.25f, 0, 0.75f, 0.5f, 0.5f, 0.5f, 0.75f, 1.0f};
      a.doc.beginGroup("demo");
      std::vector<ObjectId> all;
      for (size_t k = 0; k < 14 && k + 1 < s.mixer.size(); ++k) {
        const ObjectId id = a.doc.song().mixer[k + 1].id;
        all.push_back(id);
        a.doc.editMixerTrack(id, "demo", [k](MixerTrack& m) {
          m.name = names[k];
          m.color = cols[k];
        });
        a.doc.setParam(mixerParam(id, MixerParam::Pan), pans[k], false);
        a.doc.setParam(mixerParam(id, MixerParam::Depth), deps[k], false);
      }
      a.doc.endGroup();
      mixops::setRoomType(a.doc, rooms::kStudio, all, 0);
      roomops::renameRoom(a.doc, 0, "Opening");
      const int r1 = roomops::addRoom(a.doc, 0, &roomops::factoryTemplates()[3], "Glass Coast", 0xE07FA2);
      const int r2 = roomops::addRoom(a.doc, 0, &roomops::factoryTemplates()[2], "Night Drive", 0x6DBBA6);
      roomops::moveTracksToRoom(a.doc, {all.begin() + 8, all.begin() + 12}, r1);
      roomops::moveTracksToRoom(a.doc, {all.begin() + 12, all.end()}, r2);
      a.doc.endGesture();
      a.settings.set("ui.stage.welcomed", true);
    } else if (c == "compactdemo") {  // screenshots of compact groups: 15 named tracks, three groups, one track right behind a group
      static const char* names[] = {"Kick", "Snare", "Hats", "Clap", "Perc", "Vocal", "Pad", "Strings", "Choir", "Keys", "Guitar", "Bass", "Lead", "Brass", "FX"};
      static const Rgb cols[] = {0xD9695F, 0xE0A458, 0xD8C25A, 0xCFA15B, 0x9AA5B1, 0xE07FA2, 0x8E7DD6, 0xA3B565, 0x6DBBA6, 0x5FA8D3, 0xD08C60, 0x7FB069, 0xC77DBA, 0xCFA15B, 0x7A9CC6};
      static const float pans[] = {0, 0, 0, 0, 0, 0, -0.55f, -0.55f, -0.55f, 0.5f, 0.5f, -0.32f, 0.3f, 0.78f, -0.8f};
      static const float deps[] = {0, 0, 0, 0, 0, 0.25f, 0.75f, 0.75f, 0.75f, 0.5f, 0.5f, 0, 0.25f, 0.25f, 1.0f};
      a.doc.beginGroup("demo");
      std::vector<ObjectId> all;
      for (size_t k = 0; k < 15 && k + 1 < s.mixer.size(); ++k) {
        const ObjectId id = a.doc.song().mixer[k + 1].id;
        all.push_back(id);
        a.doc.editMixerTrack(id, "demo", [k](MixerTrack& m) {
          m.name = names[k];
          m.color = cols[k];
        });
        a.doc.setParam(mixerParam(id, MixerParam::Pan), pans[k], false);
        a.doc.setParam(mixerParam(id, MixerParam::Depth), deps[k], false);
      }
      a.doc.endGroup();
      mixops::setRoomType(a.doc, rooms::kStudio, all, 0);
      a.doc.endGesture();
      a.settings.set("ui.stage.welcomed", true);
    } else if (c == "compact") {  // compact groups: "compact open <mixer index>" (as a click on its chip), "close", "anim <0..1|off>"
      if (a1 == "open" && args.size() > 2) {
        const int i = std::atoi(args[2].c_str());
        if (i > 0 && static_cast<size_t>(i) < s.mixer.size()) L.focus.pin(s.mixer[static_cast<size_t>(i)].id);
      } else if (a1 == "close") {
        L.focus.close();
      } else if (a1 == "anim" && args.size() > 2) {
        L.freezeAnim = args[2] == "off" ? -1.0f : static_cast<float>(std::atof(args[2].c_str()));
      }
    } else if (c == "open") {
      if (a1 == "presets") L.openPresets = true;
      else if (a1 == "room") L.openRoom = true;
      else if (a1 == "fx") openEffects(a, a.selMixer);
      else if (a1 == "token" && args.size() > 2) {  // K-480 S6a
        const int i = std::atoi(args[2].c_str());
        if (i > 0 && i < static_cast<int>(s.mixer.size())) L.openToken = s.mixer[static_cast<size_t>(i)].id;
      }
    }
    return;
  }
  std::string sel;
  for (ObjectId id : mixerSelection(a)) sel += (sel.empty() ? "" : ",") + std::to_string(s.mixerIndex(id));
  std::printf("stage frame %d: open %d undo %zu sel %s focus %d shown %zu groups %zu preview %d stage %.1f %.1f %.1f %.1f panel %.1f hover %d drag %d mouse %.0f %.0f active %u\n", frame,
              v.open && v.frame >= ImGui::GetFrameCount() - 2 ? 1 : 0, a.doc.history().position(), sel.empty() ? "-" : sel.c_str(),
              s.mixerIndex(a.selMixer), v.toks.size(), v.groups.size(), static_cast<int>(v.preview.kind), static_cast<double>(v.g.cx - v.g.frontHalf),
              static_cast<double>(v.g.backY), static_cast<double>(v.g.cx + v.g.frontHalf), static_cast<double>(v.g.frontY), static_cast<double>(v.panel0.y),
              v.hovered == kNoId ? -1 : s.mixerIndex(v.hovered), static_cast<int>(L.drag.mode), static_cast<double>(ImGui::GetIO().MousePos.x),
              static_cast<double>(ImGui::GetIO().MousePos.y), static_cast<unsigned>(ImGui::GetActiveID()));
  for (const Tok& t : v.toks) {
    const MixerTrack* m = s.mixerTrack(t.id);
    std::printf("  token %zu x %.2f y %.2f side %.2f pan %.4f depth %.4f volume %.4f sep %.4f focus %.4f muted %d solo %d group %d cell %d\n", t.index,
                static_cast<double>((t.r.x0 + t.r.x1) * 0.5f), static_cast<double>((t.r.y0 + t.r.y1) * 0.5f), static_cast<double>(t.r.w()),
                m ? static_cast<double>(m->pan) : 0.0, m ? static_cast<double>(m->depth) : 0.0, m ? static_cast<double>(m->volume) : 0.0,
                m ? static_cast<double>(m->stereoSep) : 0.0, m ? static_cast<double>(m->focus) : 0.0, m && m->muted ? 1 : 0, m && m->solo ? 1 : 0, t.group, t.cell);
  }
  for (size_t gi = 0; gi < v.groups.size(); ++gi) {
    const Grp& gr = v.groups[gi];
    // box: what is on screen (a closed compact group: its chip); tray: where its tray stands when open.
    const st::Rect& box = v.compact && gr.open < 0.5f ? gr.chip.hit : gr.tray.box;
    std::printf("  group %zu count %zu box %.1f %.1f %.1f %.1f ring %.1f %.1f more %d open %.2f chip %.1f %.1f %.1f %.1f tray %.1f %.1f %.1f %.1f\n", gi,
                gr.toks.size(), static_cast<double>(box.x0), static_cast<double>(box.y0), static_cast<double>(box.x1), static_cast<double>(box.y1),
                static_cast<double>(gr.ring.x), static_cast<double>(gr.ring.y), gr.tray.more, static_cast<double>(gr.open),
                static_cast<double>(gr.chip.hit.x0), static_cast<double>(gr.chip.hit.y0), static_cast<double>(gr.chip.hit.x1),
                static_cast<double>(gr.chip.hit.y1), static_cast<double>(gr.tray.box.x0), static_cast<double>(gr.tray.box.y0),
                static_cast<double>(gr.tray.box.x1), static_cast<double>(gr.tray.box.y1));
  }
  const st::Rect tab = railTab();
  std::printf("  rooms %d shown %d listen %zu drop %d band %d rail %d menu %d slim %d width %.0f tab %.0f %.0f anim %.2f\n", roomops::roomCount(s), shownRoom(a),
              v.soloRooms.size(), v.dropRoom, L.drag.mode == Drag::Band && L.drag.bandLive ? 1 : 0, railShown(a) ? 1 : 0, railShown(a) ? railMenuRoom() : -1,
              railSlim(a) ? 1 : 0, static_cast<double>(railFits(a) ? v.body0.x - v.fullX : 0.0f), static_cast<double>((tab.x0 + tab.x1) * 0.5f),
              static_cast<double>((tab.y0 + tab.y1) * 0.5f), static_cast<double>(railAnim()));
  if (roundStage(a)) {  // K-480: the round stage, its listener and each token's angle
    const st::Rect rl = R.g.listener();
    std::printf("  round 1 cx %.1f cy %.1f radius %.1f near %.1f far %.1f listener %.0f %.0f %.0f %.0f moving %d\n", static_cast<double>(R.g.cx),
                static_cast<double>(R.g.cy), static_cast<double>(R.g.radius), static_cast<double>(R.g.rNear), static_cast<double>(R.g.rFar),
                static_cast<double>(rl.x0), static_cast<double>(rl.y0), static_cast<double>(rl.x1), static_cast<double>(rl.y1), R.moving ? 1 : 0);
    for (size_t i = 0; i < v.toks.size() && i < R.az.size(); ++i) {
      const MixerTrack* m = s.mixerTrack(v.toks[i].id);
      std::printf("  around %zu az %.2f shown %.2f placed %d\n", v.toks[i].index, m ? static_cast<double>(m->az) : 0.0, R.az[i], m && m->placed ? 1 : 0);
    }
    for (size_t k = 0; k < R.names.size() && k < R.nameOf.size(); ++k)
      std::printf("  roundname %d %.0f %.0f %.0f %.0f\n", R.nameOf[k], static_cast<double>(R.names[k].x0), static_cast<double>(R.names[k].y0),
                  static_cast<double>(R.names[k].x1), static_cast<double>(R.names[k].y1));
  } else {
    std::printf("  round 0\n");
  }
  std::printf("  surround %s switch %.0f %.0f %.0f %.0f\n", surround::layoutKey(s.surround.layout), static_cast<double>(L.layoutSw.x0),
              static_cast<double>(L.layoutSw.y0), static_cast<double>(L.layoutSw.x1), static_cast<double>(L.layoutSw.y1));
  if (v.preview.active() && !v.preview.az.empty())
    for (size_t k = 0; k < v.preview.ids.size() && k < v.preview.az.size(); ++k)
      std::printf("  previewto %d az %.2f depth %.4f\n", s.mixerIndex(v.preview.ids[k]), v.preview.az[k], v.preview.to[k].depth);
  if (R.moving)
    std::printf("  roundjoin %d mates %d moving %zu tags %d tip %.0f %.0f %.0f %.0f cover %d\n", R.join != kNoId ? s.mixerIndex(R.join) : -1, R.joinMates,
                R.ids.size(), R.tags, static_cast<double>(R.tip.x0), static_cast<double>(R.tip.y0), static_cast<double>(R.tip.x1),
                static_cast<double>(R.tip.y1), R.tipCover);
  std::printf("  panel lead %s\n", v.panelLead.empty() ? "-" : v.panelLead.c_str());
  if (!v.spaceCell.empty()) std::printf("  panel space %s\n", v.spaceCell.c_str());
  std::printf("  body %.1f %.1f %.1f %.1f\n", static_cast<double>(v.body0.x), static_cast<double>(v.body0.y), static_cast<double>(v.body1.x), static_cast<double>(v.body1.y));
  for (const std::string& t : v.cellTexts) std::printf("  cell %s\n", t.c_str());
  std::printf("  panel-rect %.1f %.1f %.1f %.1f\n", static_cast<double>(v.panel0.x), static_cast<double>(v.panel0.y), static_cast<double>(v.panel1.x), static_cast<double>(v.panel1.y));
  for (const std::string& t : v.barItems) std::printf("  bar %s\n", t.c_str());
  for (const std::string& t : v.cellNames) std::printf("  name %s\n", t.c_str());
  for (const std::string& t : v.slimItems) std::printf("  slim %s\n", t.c_str());
  for (const std::string& t : v.cardItems) std::printf("  card %s\n", t.c_str());

  const st::Rect lis = listenerRect(v.g);
  std::printf("  listener %.0f %.0f %.0f %.0f scale %.2f front %.0f\n", static_cast<double>(lis.x0), static_cast<double>(lis.y0), static_cast<double>(lis.x1),
              static_cast<double>(lis.y1), static_cast<double>(v.g.scale), static_cast<double>(v.g.frontY));
  {  // The Tracker look (StageTrackerUi.cpp): on or off, the well's colour, the stage and its column on screen,
     // the column's boxes folded (a bit each: Arrange, Track, Place, Level) and the group rows it has room for.
    const ImVec4 bg = ImGui::ColorConvertU32ToFloat4(v.bg), fl = ImGui::ColorConvertU32ToFloat4(v.stage);
    std::printf("  look tracker %d bg %.3f %.3f %.3f floor %.3f %.3f %.3f body %.0f %.0f %.0f %.0f side %.0f %.0f %.0f %.0f folded %d grouprows %d\n",
                v.trk ? 1 : 0, static_cast<double>(bg.x), static_cast<double>(bg.y), static_cast<double>(bg.z), static_cast<double>(fl.x),
                static_cast<double>(fl.y), static_cast<double>(fl.z), static_cast<double>(v.body0.x), static_cast<double>(v.body0.y),
                static_cast<double>(v.body1.x), static_cast<double>(v.body1.y), static_cast<double>(v.side0.x), static_cast<double>(v.side0.y),
                static_cast<double>(v.side1.x), static_cast<double>(v.side1.y), v.folded, v.groupRowsFit);
  }
  for (int r = 0; r < roomops::roomCount(s); ++r) {
    std::string ids;
    for (ObjectId id : roomops::roomTracks(s, r)) ids += (ids.empty() ? "" : ",") + std::to_string(s.mixerIndex(id));
    const MixerTrack* sp = mixops::stageRoom(s, r);
    const st::Rect row = static_cast<size_t>(r) < railRows().size() ? railRows()[static_cast<size_t>(r)] : st::Rect{0, 0, 0, 0};
    const st::Rect ph = static_cast<size_t>(r) < railPhones().size() ? railPhones()[static_cast<size_t>(r)] : st::Rect{0, 0, 0, 0};
    const ObjectId rid = roomops::roomIdAt(s, r);
    const bool solo = std::find(v.soloRooms.begin(), v.soloRooms.end(), rid) != v.soloRooms.end();
    std::printf("  room %d [%s] tracks %s space %d row %.0f %.0f %.0f %.0f solo %d used %zu phones %.0f %.0f\n", r, roomops::roomName(s, r).c_str(),
                ids.empty() ? "-" : ids.c_str(), sp ? s.mixerIndex(sp->id) : -1, static_cast<double>(row.x0), static_cast<double>(row.y0),
                static_cast<double>(row.x1), static_cast<double>(row.y1), solo ? 1 : 0, roomops::roomUsedTracks(s, r).size(),
                static_cast<double>((ph.x0 + ph.x1) * 0.5f), static_cast<double>((ph.y0 + ph.y1) * 0.5f));
  }
  std::fflush(stdout);
}

}  // namespace gl::stageui
