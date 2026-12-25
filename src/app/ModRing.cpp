// Gridline - K-476 M1: the one modulation ring and drop target (see ModRing.h).
//
// Input (the drop target, hover, the tooltip, an arc's depth drag) is handled at once, on the control's
// item. Drawing waits for the end of the frame (flush): only then are all the controls of a window known,
// and every ring is fitted to its own cell, half the gap to its nearest neighbour less 1 px, so no
// ring, arc, dot or outline ever reaches another control or another control's ring (coordinator 12-17).
#include "A11yTree.h"  // K-475 A8g
#include "ModRing.h"
#include "GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/Lfo.h"
#include "App.h"
#include "HostedUi.h"
#include "Theme.h"

namespace gl::modring {

namespace {

constexpr float kPi = 3.14159265f;
constexpr const char* kBoardPayload = "GL_LFO";  // an LFO card's handle (ObjectId); accepted as a source too
constexpr float kRoomMax = 7.0f;   // the most a ring reaches beyond its control (px at 1x)
constexpr float kArcStep = 3.0f;   // between stacked arcs
constexpr float kArcTop = 2.2f;    // the top arc's width
constexpr float kArcInside = 1.8f;  // one inside a flat knob's value ring
constexpr float kSymbol = 0.5f;     // a flat knob's symbol reaches this far from its middle, in radii (KnobKinds.h kIconBox)
constexpr int kMaxStacked = 4;

struct SourceAt {
  mod::ModSourceRef src;
  ImVec2 p0, p1;
};
// A control's face (round knob or rectangle) and its window: the neighbours a ring must keep clear of.
struct Face {
  const ImDrawList* dl = nullptr;
  bool round = true;
  ImVec2 c, mn, mx;
  float r = 0, ring = 0;
};
// What was drawn, for the no-intersect check.
struct Shape {
  const ImDrawList* dl = nullptr;
  int face = -1;
  bool round = true;  // a disc (c, R) or a rectangle (mn..mx)
  ImVec2 c, mn, mx;
  float R = 0;
  const char* what = "";
};
// One arc (or line) to draw: a link's reach, its live value, its colour.
struct Arc {
  float lo = 0, hi = 0, live = -1;
  ImU32 col = 0;
  float alpha = 1;
  bool top = false;
  mod::LinkId id = 0;
};
// What a control's overlay draws at the end of the frame.
struct Req {
  ImDrawList* dl = nullptr;
  ImVec2 clip0, clip1;
  int face = -1;
  uint64_t key = 0;
  bool drop = false, dropHover = false, stacked = false, lit = false;
  ImU32 dropCol = 0;
  std::vector<Arc> arcs;  // resting: one (the combined reach); stacked: one per link, the top one last
};
// The arcs drawn last frame, per item: where an arc's depth drag can start.
struct Band {
  mod::LinkId id = 0;
  bool round = true;
  ImVec2 c;
  float radius = 0, a0 = 0, a1 = 0;  // round
  ImVec2 p0, p1;                     // a line
};
struct ArcDrag {
  App* app = nullptr;
  mod::LinkId id = 0;
  ParamId pid;
  float start = 0, now = 0;
  uint64_t key = 0;
};
struct FrameState {
  int frame = -1;
  std::vector<SourceAt> sources, sourcesLast;  // the source items drawn (dev report)
  std::unordered_set<uint64_t> drawn;          // items drawn this frame
  std::vector<Face> faces, facesLast;
  std::vector<Shape> shapes, shapesLast;
  std::vector<Req> reqs;
  std::unordered_map<uint64_t, std::vector<Band>> bands, bandsLast;
  DevStats now, last;
  mod::ModSourceRef hovered;
  int hoveredFrame = -10;
  ParamId hoveredTarget;
  mod::LinkId hoveredLink = 0;
  int hoveredTargetFrame = -10;
  int hoveredTargetSince = -10;  // the frame the present hover of that target began
  struct Lit {
    ParamId pid;
    ImVec2 c;
    bool visible = false;
    float r = 0;
  };
  std::vector<Lit> lit, litLast;  // the controls lit (dev report)
  ArcDrag drag;
  // GSF G6 / K-476 review: the drop tooltip last drawn (screen px) and the face it was placed against (dev report "droptipbox")
  ImVec2 tip0, tip1, tipFace0, tipFace1, tipHost0, tipHost1;  // (tipHost: the window that draws the control)
  int tipFrame = -10;
};
FrameState& fs() {
  static FrameState f;
  return f;
}
void frameTick() {
  FrameState& f = fs();
  const int fr = ImGui::GetFrameCount();
  if (f.frame == fr) return;
  f.last = f.now;
  f.now = DevStats{};
  f.sourcesLast.swap(f.sources);
  f.sources.clear();
  f.facesLast.swap(f.faces);
  f.faces.clear();
  f.shapesLast.swap(f.shapes);
  f.shapes.clear();
  f.reqs.clear();  // (a frame that was never flushed draws nothing late)
  f.bandsLast.swap(f.bands);
  f.bands.clear();
  f.litLast.swap(f.lit);
  f.lit.clear();
  f.now.frame = fr;
  f.frame = fr;
  f.drawn.clear();
}

// ---- geometry -------------------------------------------------------------------------------------------
float rectGap(ImVec2 a0, ImVec2 a1, ImVec2 b0, ImVec2 b1) {
  const float dx = std::max({0.0f, b0.x - a1.x, a0.x - b1.x}), dy = std::max({0.0f, b0.y - a1.y, a0.y - b1.y});
  if (dx > 0 && dy > 0) return std::sqrt(dx * dx + dy * dy);
  if (dx > 0) return dx;
  if (dy > 0) return dy;
  return -1.0f;  // they overlap
}
float discRectGap(ImVec2 c, float R, ImVec2 mn, ImVec2 mx) {
  const float dx = std::max({0.0f, mn.x - c.x, c.x - mx.x}), dy = std::max({0.0f, mn.y - c.y, c.y - mx.y});
  return std::sqrt(dx * dx + dy * dy) - R;
}
float discGap(ImVec2 a, float ra, ImVec2 b, float rb) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)) - ra - rb; }
float gapFaceFace(const Face& a, const Face& b) {
  if (a.round && b.round) return discGap(a.c, a.r, b.c, b.r);
  if (a.round) return discRectGap(a.c, a.r, b.mn, b.mx);
  if (b.round) return discRectGap(b.c, b.r, a.mn, a.mx);
  return rectGap(a.mn, a.mx, b.mn, b.mx);
}
float gapShapeFace(const Shape& s, const Face& b) {
  if (s.round && b.round) return discGap(s.c, s.R, b.c, b.r);
  if (s.round) return discRectGap(s.c, s.R, b.mn, b.mx);
  if (b.round) return discRectGap(b.c, b.r, s.mn, s.mx);
  return rectGap(s.mn, s.mx, b.mn, b.mx);
}
float gapShapeShape(const Shape& a, const Shape& b) {
  if (a.round && b.round) return discGap(a.c, a.R, b.c, b.R);
  if (a.round) return discRectGap(a.c, a.R, b.mn, b.mx);
  if (b.round) return discRectGap(b.c, b.R, a.mn, a.mx);
  return rectGap(a.mn, a.mx, b.mn, b.mx);
}
// How far a control's ring may reach beyond its face: half the gap to its nearest neighbour in the same
// window, less 1 px (two neighbours' rings keep 2 px between them), at most kRoomMax (px at 1x).
float roomOf(const std::vector<Face>& faces, int i) {
  const Face& a = faces[static_cast<size_t>(i)];
  float room = kRoomMax;
  for (size_t j = 0; j < faces.size(); ++j) {
    const Face& b = faces[j];
    if (static_cast<int>(j) == i || b.dl != a.dl) continue;
    const float g = gapFaceFace(a, b);
    if (g < 0) continue;  // controls that overlap each other (a control and its own parts)
    room = std::min(room, g * 0.5f - 1.0f);
  }
  return std::max(0.0f, room);
}

int gFace = -1;  // the face the shapes being drawn belong to
void shapeDisc(const ImDrawList* dl, ImVec2 c, float R, const char* what) {
  Shape sh;
  sh.dl = dl, sh.face = gFace, sh.round = true, sh.c = c, sh.R = R, sh.what = what;
  fs().shapes.push_back(sh);
}
void shapeRect(const ImDrawList* dl, ImVec2 mn, ImVec2 mx, const char* what) {
  Shape sh;
  sh.dl = dl, sh.face = gFace, sh.round = false, sh.mn = mn, sh.mx = mx, sh.what = what;
  fs().shapes.push_back(sh);
}

float angleOf(double n) { return kPi * 0.75f + static_cast<float>(std::clamp(n, 0.0, 1.0)) * kPi * 1.5f; }

void arc(ImDrawList* dl, ImVec2 c, float rr, double n0, double n1, ImU32 col, float thick) {
  shapeDisc(dl, c, rr + thick * 0.5f, "arc");  // (the whole circle the arc lies on: arcs move as links change)
  if (n1 < n0) std::swap(n0, n1);
  const float a0 = angleOf(n0), a1 = angleOf(n1);
  if (a1 - a0 < 0.02f) {  // a link with (almost) no reach: a short tick so it still shows
    dl->AddCircleFilled(ImVec2(c.x + std::cos(a0) * rr, c.y + std::sin(a0) * rr), thick * 0.8f, col, 8);
    return;
  }
  const int seg = std::max(6, static_cast<int>((a1 - a0) * std::max(rr, 4.0f) / 3.0f));
  dl->PathArcTo(c, rr, a0, a1, seg);
  dl->PathStroke(col, 0, thick);
}
void dot(ImDrawList* dl, ImVec2 p, float r, ImU32 col, bool outline = true) {
  shapeDisc(dl, p, outline ? r + 0.5f : r, "dot");
  dl->AddCircleFilled(p, r, col, 12);
  if (outline) dl->AddCircle(p, r, theme::pal().surface950, 12, 1.0f);
}

// A rectangle control's line: along its foot (left = 0), or beside its right edge for a tall one (a
// fader: bottom = 0), `off` px out.
struct Foot {
  ImVec2 a, b;
  ImVec2 at(double n) const {
    const float t = static_cast<float>(std::clamp(n, 0.0, 1.0));
    return ImVec2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
  }
};
bool tall(const Face& f) { return f.mx.y - f.mn.y > (f.mx.x - f.mn.x) * 1.5f; }
Foot footOf(const Face& f, float off) {
  if (tall(f)) return {ImVec2(f.mx.x + off, f.mx.y - 2), ImVec2(f.mx.x + off, f.mn.y + 2)};
  return {ImVec2(f.mn.x + 2, f.mx.y + off), ImVec2(f.mx.x - 2, f.mx.y + off)};
}
void footLine(ImDrawList* dl, const Foot& ft, double lo, double hi, ImU32 col, float thick) {
  dl->AddLine(ft.at(lo), ft.at(hi), col, thick);
  const float h = thick * 0.5f;
  shapeRect(dl, ImVec2(std::min(ft.a.x, ft.b.x) - h, std::min(ft.a.y, ft.b.y) - h), ImVec2(std::max(ft.a.x, ft.b.x) + h, std::max(ft.a.y, ft.b.y) + h), "line");
}

// Draws one control's request, fitted to its room.
void drawReq(const Req& q, const Face& f, float room) {
  ImDrawList* dl = q.dl;
  dl->PushClipRect(q.clip0, q.clip1, false);
  std::vector<Band>& bands = fs().bands[q.key];
  if (f.round) {
    const float r = f.r;
    if (q.drop) {
      const float t = std::min(q.dropHover ? 2.5f : 1.5f, std::max(1.0f, room));
      const float rr = r + std::min(room, 5.25f) - t * 0.5f;
      dl->AddCircle(f.c, rr, theme::withAlpha(q.dropCol, q.dropHover ? 1.0f : 0.55f), 32, t);
      shapeDisc(dl, f.c, rr + t * 0.5f, "drop");
    } else if (q.lit) {  // hovered in the Links list: the same outline, lit in the accent colour
      const float t = std::min(2.0f, std::max(1.0f, room));
      const float rr = r + std::min(room, 5.25f) - t * 0.5f;
      dl->AddCircle(f.c, rr, theme::pal().accent, 32, t);
      shapeDisc(dl, f.c, rr + t * 0.5f, "lit");
    }
    if (!q.arcs.empty()) {
      // The outermost arc carries a dot: dot and arc stay inside the room (in a tight row they ride on
      // the knob's rim); stacked arcs go inward from there, kArcStep apart.
      float dR = room >= 4.0f ? 3.0f : 2.0f;
      float outer = std::min(r + 3.0f, r + room - dR - 0.5f);
      // K-626: a flat knob shows its value on the rim. Where the arc has no room outside, it runs just inside that
      // ring instead of on it, so both can be read: thinner, clear of the cap's symbol, and at rest in its full colour.
      const bool inside = f.ring > 0 && outer - kArcTop * 0.5f < r;
      float insideT = kArcInside, dotOut = 0;
      if (inside) {
        // One whole clear device pixel to the symbol (the rest of the 2.5: where it snaps to, the arc's soft edge, a corner),
        // but always 1 px of the arc in the light gap inside the ring: on the ring alone it is under 3:1 in Light.
        const float d = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
        const float in = std::max(r - f.ring - kArcInside, std::min(r * kSymbol + 2.5f / d, r - f.ring - 1.0f)), out = std::min(std::max(r - f.ring, in + 1.5f), r - f.ring * 0.5f);
        insideT = out - in, outer = (in + out) * 0.5f, dR = 2.0f, dotOut = std::min(in + 0.5f / d + dR, r + room - dR) - outer;  // (the dot swells out of the arc over the ring, not in to the symbol, and never past the room)
      }
      const int n = static_cast<int>(q.arcs.size());
      for (int k = 0; k < n; ++k) {
        const Arc& A = q.arcs[static_cast<size_t>(k)];
        if (inside && n > 1 && !A.top) continue;  // stacked, they would cross the symbol: the top one alone, all in the tooltip
        const float rr = std::max(2.0f, outer - kArcStep * static_cast<float>(n - 1 - k));
        const float t = q.stacked && !A.top ? 1.6f : inside ? insideT : q.stacked ? kArcTop : 2.0f;
        arc(dl, f.c, rr, A.lo, A.hi, theme::withAlpha(A.col, inside && !q.stacked ? 1.0f : A.alpha), t);
        if (A.live >= 0) {
          const float an = angleOf(A.live);
          dot(dl, ImVec2(f.c.x + std::cos(an) * (rr + dotOut), f.c.y + std::sin(an) * (rr + dotOut)), q.stacked && !A.top ? std::min(dR, 2.2f) : dR, A.col, !inside);
        }
        if (q.stacked && A.id) {
          Band b;
          b.id = A.id, b.round = true, b.c = f.c, b.radius = rr, b.a0 = angleOf(std::min(A.lo, A.hi)), b.a1 = angleOf(std::max(A.lo, A.hi));
          bands.push_back(b);
        }
      }
    }
  } else {
    if (q.drop) {
      const float t = std::min(q.dropHover ? 2.5f : 1.5f, std::max(1.0f, room));
      const float o = std::min(2.0f, room - t * 0.5f);
      dl->AddRect(ImVec2(f.mn.x - o, f.mn.y - o), ImVec2(f.mx.x + o, f.mx.y + o), theme::withAlpha(q.dropCol, q.dropHover ? 1.0f : 0.55f), 3.0f, 0, t);
      const float e = o + t * 0.5f;
      shapeRect(dl, ImVec2(f.mn.x - e, f.mn.y - e), ImVec2(f.mx.x + e, f.mx.y + e), "drop");
    } else if (q.lit) {
      const float t = std::min(2.0f, std::max(1.0f, room));
      const float o = std::min(2.0f, room - t * 0.5f);
      dl->AddRect(ImVec2(f.mn.x - o, f.mn.y - o), ImVec2(f.mx.x + o, f.mx.y + o), theme::pal().accent, 3.0f, 0, t);
      const float e = o + t * 0.5f;
      shapeRect(dl, ImVec2(f.mn.x - e, f.mn.y - e), ImVec2(f.mx.x + e, f.mx.y + e), "lit");
    }
    if (!q.arcs.empty()) {
      const float dR = std::clamp(room - 1.0f, 1.2f, 2.4f);
      const float outer = std::min(tall(f) ? 4.0f : 2.0f, room - dR - 0.5f);
      const int n = static_cast<int>(q.arcs.size());
      for (int k = 0; k < n; ++k) {
        const Arc& A = q.arcs[static_cast<size_t>(k)];
        const Foot ft = footOf(f, outer - kArcStep * static_cast<float>(n - 1 - k));
        footLine(dl, ft, A.lo, A.hi, theme::withAlpha(A.col, A.alpha), q.stacked ? (A.top ? 2.0f : 1.5f) : 2.0f);
        if (A.live >= 0) dot(dl, ft.at(A.live), q.stacked && !A.top ? std::min(dR, 2.2f) : dR, A.col);
        if (q.stacked && A.id) {
          Band b;
          b.id = A.id, b.round = false, b.p0 = ft.at(std::min(A.lo, A.hi)), b.p1 = ft.at(std::max(A.lo, A.hi));
          bands.push_back(b);
        }
      }
    }
  }
  dl->PopClipRect();
}

double normOf(const ParamDesc& d, double v) { return std::clamp(d.toNormalized(v), 0.0, 1.0); }

// The live value of one link (normalised), -1 when it has none to show.
// K-626: the link that speaks for a control which has room for one arc only: the one made or changed last while the
// control was on screen, else the strongest (enabled before switched off).
int leadLink(uint64_t key, const mod::LinkView* links, int n) {
  struct Seen {
    std::vector<std::pair<mod::LinkId, float>> depths;
    mod::LinkId last = 0;
  };
  static std::unordered_map<uint64_t, Seen> all;
  Seen& seen = all[key];
  mod::LinkId changed = 0;
  bool known = false;  // (none of them known: another project, or the first time)
  for (int k = 0; k < n; ++k) {
    const auto it = std::find_if(seen.depths.begin(), seen.depths.end(), [&](const auto& p) { return p.first == links[k].id; });
    if (it == seen.depths.end() || it->second != links[k].depth) changed = links[k].id;
    known = known || it != seen.depths.end();
  }
  if (!known) seen.last = 0;
  else if (changed) seen.last = changed;
  if (changed || seen.depths.size() != static_cast<size_t>(n)) {
    seen.depths.clear();
    for (int k = 0; k < n; ++k) seen.depths.emplace_back(links[k].id, links[k].depth);
  }
  int best = -1;
  auto weight = [&](int k) { return std::fabs(links[k].depth) + (links[k].enabled ? 1000.0f : 0.0f); };
  for (int k = 0; k < n; ++k) {
    if (links[k].id == seen.last) return k;
    if (best < 0 || weight(k) > weight(best)) best = k;
  }
  return best;
}

double linkLive(App& a, const Song& s, const mod::LinkView& v, double base, double moved) {
  if (!v.enabled) return -1;
  switch (v.src.kind) {
    case mod::ModKind::Lfo:
    case mod::ModKind::Chaos:
    case mod::ModKind::Random:
    case mod::ModKind::Envelope: {
      const ModLink* m = findLfoLink(s, v.src.owner, v.target.owner, v.target.index);
      const SongLfo* L = s.lfo(v.src.owner);
      const auto rt = a.builder.lfoRuntime(v.src.owner);
      if (!m || !L || !L->on || !rt || !rt->running.load(std::memory_order_relaxed)) return -1;
      lfo::LinkShape k;
      k.amount = m->amount, k.min = m->min, k.max = m->max, k.mode = m->mode, k.direction = m->direction, k.invert = m->invert;
      k.unipolar = L->unipolar, k.curve = m->curve, k.steps = m->curveShape.steps, k.bend = m->curveShape.bend;
      const double y = lfo::linkValue(k, rt->display.load(std::memory_order_relaxed));
      return std::clamp(m->mode == kModAbsolute ? y : base + y, 0.0, 1.0);
    }
    case mod::ModKind::Macro:
    case mod::ModKind::Controller:
    case mod::ModKind::Midi: return moved;
    default: return -1;
  }
}

std::string paramName(const Song& s, ParamId pid) {
  std::string n = paramDisplayName(s, pid);
  for (size_t p = n.find(" \xE2\x80\xBA "); p != std::string::npos; p = n.find(" \xE2\x80\xBA ", p)) n.replace(p, 5, " \xC2\xB7 ");
  return n;
}

// K-476 M3: the pointer is over an installed plugin's own window (on top of the main window): a drop
// there arms touch to link (ModLearn.h), never a control of the main window behind it. Once a frame.
bool pointerOnPluginWindow() {
  static int frame = -1;
  static bool on = false;
  if (ImGui::GetFrameCount() != frame) {
    frame = ImGui::GetFrameCount();
    PluginTarget t;
    const ImVec2 m = ImGui::GetIO().MousePos;
    on = ImGui::GetDragDropPayload() != nullptr && hostedui::pluginWindowAtMainPoint(m.x, m.y, t);
  }
  return on;
}

std::string gDropTip;  // the drop tooltip shown last ("modring droptip"), its lines joined by " | "
int gDropTipFrame = -10;
// The drop target on the last item; true when the control takes `src` (*hover: the pointer is on it).
// `o0..o1`: the control's face; the drop tooltip goes just below its outline (above it when there is no room), so it
// covers nothing of the control (GSF G6 review 12-18).
bool dropTarget(App& a, ParamId pid, const mod::ModSourceRef& src, bool* hover, ImVec2 o0, ImVec2 o1) {
  const Song& s = a.doc.song();
  std::string why, warn;
  if (!mod::canLink(s, src, pid, &why, &warn)) return false;
  ++fs().now.dropTargets;
  *hover = false;
  if (!pointerOnPluginWindow() && ImGui::BeginDragDropTarget()) {
    const ImGuiPayload* cur = ImGui::GetDragDropPayload();
    const char* type = cur && cur->IsDataType(kBoardPayload) ? kBoardPayload : kPayload;
    if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload(type, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
      *hover = true;
      if (p->IsDelivery()) {
        if (!mod::add(a.doc, src, pid, kNewDepth)) a.notify(why.empty() ? i18n::tr("This control cannot take that source") : why, true);
      } else {
        // The tip's lines first, so its size is known before it is placed.
        const std::string line = std::string(i18n::tr("Drop:")) + " " + mod::sourceName(s, src) + " " + i18n::tr("moves") + " " + paramName(s, pid) + " (" +
                                 mod::depthText(s, pid, kNewDepth) + ")";
        std::string replaces;
        if (src.kind == mod::ModKind::Macro || src.kind == mod::ModKind::Controller)
          if (const ModLink* old = findModLink(s, pid.owner, pid.index))
            replaces = std::string(i18n::tr("Replaces the link from")) + " " + mod::sourceName(s, mod::sourceOf(s, *old));
        gDropTip = line + (replaces.empty() ? "" : " | " + replaces) + (warn.empty() ? "" : " | " + warn), gDropTipFrame = ImGui::GetFrameCount();
        // Inside the window that draws the control (coordinator 12-21: it ran past the LFO board's right edge, under the
        // next panel's frame): moved left to fit, its lines wrapped where the window is narrower, below the face or above
        // it. A window with no room on either side (a one-row strip) bounds it by the display instead.
        const ImGuiWindow* host = ImGui::GetCurrentWindowRead()->RootWindow;
        const ImGuiStyle& st = ImGui::GetStyle();
        const float pad = 8.0f;
        const ImVec2 disp = ImGui::GetIO().DisplaySize;
        const std::string* const lines[3] = {&line, &replaces, &warn};
        auto within = [&](ImVec2 h0, ImVec2 h1, ImVec2* at, float* wrap) {
          *wrap = std::max(80.0f, h1.x - h0.x - 2.0f * (pad + st.WindowPadding.x));
          ImVec2 size(0, 0);
          for (const std::string* t : lines) {
            if (t->empty()) continue;
            const ImVec2 ts = ImGui::CalcTextSize(t->c_str(), nullptr, false, *wrap);
            size.x = std::max(size.x, ts.x), size.y += ts.y + (size.y > 0 ? st.ItemSpacing.y : 0.0f);
          }
          size.x = std::ceil(size.x + 2.0f * st.WindowPadding.x), size.y = std::ceil(size.y + 2.0f * st.WindowPadding.y);
          const bool below = o1.y + pad + size.y <= h1.y - pad, above = o0.y - pad - size.y >= h0.y + pad;
          at->x = std::floor(std::max(h0.x + pad, std::min(o0.x, h1.x - pad - size.x)));
          at->y = std::floor(below ? o1.y + pad : above ? o0.y - pad - size.y : std::max(h0.y + pad, h1.y - pad - size.y));
          return below || above;
        };
        ImVec2 at;
        float wrap = 0;
        const ImVec2 h0(std::max(0.0f, host->Pos.x), std::max(0.0f, host->Pos.y));
        const ImVec2 h1(std::min(disp.x, host->Pos.x + host->Size.x), std::min(disp.y, host->Pos.y + host->Size.y));
        if (!within(h0, h1, &at, &wrap)) within(ImVec2(0, 0), disp, &at, &wrap);
        ImGui::SetNextWindowPos(at);
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(st.WindowPadding.x + wrap);
        ImGui::TextUnformatted(line.c_str());
        if (!replaces.empty()) ImGui::TextColored(theme::vec(theme::pal().textDim), "%s", replaces.c_str());
        if (!warn.empty()) ImGui::TextColored(theme::vec(theme::litRole(theme::role::kLfo[2])), "%s", warn.c_str());
        ImGui::PopTextWrapPos();
        {
          FrameState& f = fs();
          f.tip0 = ImGui::GetWindowPos(), f.tip1 = ImVec2(f.tip0.x + ImGui::GetWindowSize().x, f.tip0.y + ImGui::GetWindowSize().y);
          f.tipFace0 = o0, f.tipFace1 = o1, f.tipFrame = ImGui::GetFrameCount();
          f.tipHost0 = host->Pos, f.tipHost1 = ImVec2(host->Pos.x + host->Size.x, host->Pos.y + host->Size.y);
        }
        ImGui::EndTooltip();
      }
    }
    ImGui::EndDragDropTarget();
  }
  return true;
}

// An arc of the item `key` (drawn last frame) under the pointer: its link, 0 when none.
mod::LinkId bandAt(uint64_t key, ImVec2 m) {
  const auto it = fs().bandsLast.find(key);
  if (it == fs().bandsLast.end()) return 0;
  mod::LinkId best = 0;
  float bestD = 3.5f;  // px from the arc's line
  for (const Band& b : it->second) {
    float d;
    if (b.round) {
      const float dx = m.x - b.c.x, dy = m.y - b.c.y;
      float an = std::atan2(dy, dx);
      if (an < kPi * 0.5f) an += 2.0f * kPi;  // the dial runs from 135 to 405 degrees
      if (an < b.a0 - 0.2f || an > b.a1 + 0.2f) continue;
      d = std::fabs(std::sqrt(dx * dx + dy * dy) - b.radius);
    } else {
      const ImVec2 ab(b.p1.x - b.p0.x, b.p1.y - b.p0.y);
      const float len2 = std::max(1e-3f, ab.x * ab.x + ab.y * ab.y);
      const float t = std::clamp(((m.x - b.p0.x) * ab.x + (m.y - b.p0.y) * ab.y) / len2, 0.0f, 1.0f);
      const float px = b.p0.x + ab.x * t - m.x, py = b.p0.y + ab.y * t - m.y;
      d = std::sqrt(px * px + py * py);
    }
    if (d <= bestD) bestD = d, best = b.id;
  }
  return best;
}

// The arc depth drag in progress: follows the pointer, one undo step, the depth in words beside it.
void runArcDrag() {
  ArcDrag& g = fs().drag;
  if (!g.app || !g.id) return;
  App& a = *g.app;
  ImGuiIO& io = ImGui::GetIO();
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    a.doc.endGesture();
    g = ArcDrag{};
    return;
  }
  mod::LinkView v;
  if (!mod::find(a.doc, g.id, v)) {
    g = ArcDrag{};
    return;
  }
  const float dy = io.MouseDelta.y;
  if (dy != 0) {
    g.now = std::clamp(g.now - dy * (io.KeyShift ? 0.001f : 0.005f), -1.0f, 1.0f);
    mod::setDepth(a.doc, g.id, g.now, 0x4D4F44000000ull ^ g.id);
  }
  ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
  const Song& s = a.doc.song();
  ImGui::BeginTooltip();
  ImGui::TextColored(theme::vec(colour(v.colour)), "%s  %s", mod::sourceName(s, v.src).c_str(), mod::depthText(s, v.target, g.now).c_str());
  ImGui::EndTooltip();
}

}  // namespace

void sourcePayload(const mod::ModSourceRef& src) { ImGui::SetDragDropPayload(kPayload, &src, sizeof src); }

bool dragSource(mod::ModSourceRef& out) {
  const ImGuiPayload* p = ImGui::GetDragDropPayload();
  if (!p) return false;
  if (p->IsDataType(kPayload) && p->DataSize == static_cast<int>(sizeof(mod::ModSourceRef))) {
    std::memcpy(&out, p->Data, sizeof out);
    return out.valid();
  }
  return false;
}

bool dragSource(const Song& s, mod::ModSourceRef& out) {
  if (dragSource(out)) return true;
  const ImGuiPayload* p = ImGui::GetDragDropPayload();
  if (!p || !p->IsDataType(kBoardPayload) || p->DataSize != static_cast<int>(sizeof(ObjectId))) return false;
  ObjectId id;
  std::memcpy(&id, p->Data, sizeof id);
  out = mod::boardSource(s, id);
  return out.valid();
}

void hoverSource(const mod::ModSourceRef& src) {
  FrameState& f = fs();
  f.hovered = src;
  f.hoveredFrame = ImGui::GetFrameCount();
}
void hoverTarget(ParamId pid, mod::LinkId link) {
  FrameState& f = fs();
  const int fr = ImGui::GetFrameCount();
  if (!(f.hoveredTarget == pid) || fr - f.hoveredTargetFrame > 1) f.hoveredTargetSince = fr;
  f.hoveredTarget = pid;
  f.hoveredLink = link;
  f.hoveredTargetFrame = ImGui::GetFrameCount();
}
bool hoveredTarget(ParamId& pid, mod::LinkId& link) {
  const FrameState& f = fs();
  if (f.hoveredTarget.owner == kNoId || ImGui::GetFrameCount() - f.hoveredTargetFrame > 1) return false;
  pid = f.hoveredTarget, link = f.hoveredLink;
  return true;
}
bool targetInView(ParamId pid, bool* known) {
  frameTick();
  const FrameState& f = fs();
  // Last frame's lit controls tell: only once the hover has lasted since before that frame.
  const bool k = f.hoveredTarget == pid && ImGui::GetFrameCount() - f.hoveredTargetFrame <= 1 && f.hoveredTargetSince < f.frame - 1;
  if (known) *known = k;
  if (!k) return false;
  for (const FrameState::Lit& l : f.litLast)
    if (l.pid == pid && l.visible) return true;
  return false;
}
bool litAt(ParamId pid, ImVec2* c, float* r) {
  frameTick();
  for (const FrameState::Lit& l : fs().litLast)
    if (l.pid == pid) {
      if (c) *c = l.c;
      if (r) *r = l.r;
      return true;
    }
  return false;
}
// True when another window (not a tooltip) is over `p` in front of the current window, in its viewport.
static bool coveredAt(ImVec2 p) {
  ImGuiContext& g = *GImGui;
  ImGuiWindow* me = ImGui::GetCurrentWindowRead();
  if (!me) return false;
  for (int i = g.Windows.Size - 1; i >= 0; --i) {
    ImGuiWindow* w = g.Windows[i];
    if (!w->WasActive || w->Hidden || (w->Flags & ImGuiWindowFlags_Tooltip) || w->Viewport != me->Viewport) continue;
    if (!w->OuterRectClipped.Contains(p)) continue;
    return w->RootWindowDockTree != me->RootWindowDockTree;
  }
  return false;
}
bool hoveredSource(mod::ModSourceRef& out) {
  const FrameState& f = fs();
  if (!f.hovered.valid() || ImGui::GetFrameCount() - f.hoveredFrame > 1) return false;
  out = f.hovered;
  return true;
}

void keepClear(ImVec2 c, float r) {
  frameTick();
  Face fc;
  fc.dl = ImGui::GetWindowDrawList(), fc.round = true, fc.c = c, fc.r = r, fc.mn = ImVec2(c.x - r, c.y - r), fc.mx = ImVec2(c.x + r, c.y + r);
  fs().faces.push_back(fc);
}

void sourceItem(const mod::ModSourceRef& src, const char* name, ImVec2 p0, ImVec2 p1) {
  if (!src.valid()) return;
  if (p1.x > p0.x && p1.y > p0.y) {
    const ImVec2 back = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(p0);
    ImGui::PushID(static_cast<int>(src.output) + 900);
    ImGui::InvisibleButton("##modsrc", ImVec2(p1.x - p0.x, p1.y - p0.y));
    gsf::live::autoItem("modsrc", {}, "#output:" + std::to_string(src.output));  // K-482 H1: one path per output
    if (name && a11ytree::collecting()) a11ytree::node(a11y::Role::Image, std::string(i18n::tr("Modulation source")) + ": " + i18n::tr(name));  // K-475 A8g: a drag handle
    ImGui::PopID();
    ImGui::SetCursorScreenPos(back);
  }
  frameTick();
  fs().sources.push_back({src, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
    hoverSource(src);
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  }
  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoDisableHover)) {
    sourcePayload(src);
    ImGui::TextUnformatted(i18n::tr(name));
    ImGui::EndDragDropSource();
  }
}

ImU32 colour(const mod::ColourRole& c) {
  using F = mod::ColourFamily;
  ImU32 col = 0;
  switch (c.family) {
    case F::Lfo:
    case F::Envelope:  // (K-476 M2: a board envelope keeps its card's colour)
    case F::Local: col = theme::litRole(theme::role::kLfo[c.index % 8]); break;
    case F::Macro: col = theme::litRole(theme::role::kModMacro[c.index % 8]); break;
    case F::Controller: col = theme::litRole(theme::role::kModCtl[c.index % 4]); break;
    case F::Midi: col = theme::litRole(theme::role::kModMidi); break;
    default: col = theme::litRole(theme::role::kLfo[0]); break;
  }
  // K-476 M9: in Light the paler colours (cyan, yellow, teal, green) are darkened just enough to reach 3:1 against the
  // panels the controls sit on (WCAG's ratio for graphics); in Dark every colour already does.
  if (!theme::pal().dark) {
    const theme::Palette& P = theme::pal();
    col = theme::readableOnEach(col, {P.surface900, P.surface800, P.surface700}, 3.0f);
  }
  return col;
}

void overlay(App& a, ParamId pid, ImVec2 c, float r, bool round, ImVec2 mn, ImVec2 mx, bool active, bool rings, float ring) {
  if (pid.owner == kNoId) return;
  frameTick();
  FrameState& f = fs();
  // Once per item and frame (several paths reach the same control).
  const ImGuiID item = ImGui::GetItemID();
  const uint64_t key = item ? (static_cast<uint64_t>(item) << 1) : ((pid.packed() * 0x9E3779B97F4A7C15ull) ^ static_cast<uint64_t>(mn.x * 7 + mn.y * 131)) | 1;
  if (!f.drawn.insert(key).second) {
    ++f.now.skipped;
    return;
  }
  ++f.now.overlays;
  if (!round) c = ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f), r = std::min(mx.x - mn.x, mx.y - mn.y) * 0.5f;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int face = static_cast<int>(f.faces.size());
  {
    Face fc;
    fc.dl = dl, fc.round = round, fc.c = c, fc.r = r, fc.ring = ring;
    fc.mn = round ? ImVec2(c.x - r, c.y - r) : mn, fc.mx = round ? ImVec2(c.x + r, c.y + r) : mx;
    f.faces.push_back(fc);
  }
  Req q;
  q.dl = dl, q.clip0 = dl->GetClipRectMin(), q.clip1 = dl->GetClipRectMax(), q.face = face, q.key = key;
  // An arc's depth drag: a press on one of last frame's stacked arcs takes the gesture from the control.
  if (ImGui::IsItemActivated() && !f.drag.id)
    if (const mod::LinkId id = bandAt(key, ImGui::GetIO().MousePos)) {
      mod::LinkView v;
      if (mod::find(a.doc, id, v)) {
        ImGui::ClearActiveID();
        f.drag.app = &a, f.drag.id = id, f.drag.pid = pid, f.drag.start = f.drag.now = v.depth, f.drag.key = key;
        a.doc.endGesture();
      }
    }
  const bool arcDragging = f.drag.id && f.drag.key == key;
  // Drop target while a source is dragged (GL_MODSRC, or a board card's GL_LFO).
  {
    mod::ModSourceRef src;
    bool dragging = dragSource(src);
    if (!dragging)
      if (const ImGuiPayload* p = ImGui::GetDragDropPayload(); p && p->IsDataType(kBoardPayload) && p->DataSize == static_cast<int>(sizeof(ObjectId))) {
        ObjectId id;
        std::memcpy(&id, p->Data, sizeof id);
        src = mod::boardSource(a.doc.song(), id), dragging = true;
      }
    // A knob's face for the drop tooltip is its whole cell: the label and value rows drawn under it (two lines of
    // text, as the board, pui::knobCell and the packs' editors draw them) are part of it, so the tip sits below them
    // and covers neither them nor the labels of the knobs beside it (K-476 review 12-18). The editors' knobs come
    // here as their square item (dragParam): a square face up to 96 px is taken as a knob (a square button with no
    // label under it only gets its tip a little lower).
    const bool knobLike = round || (std::fabs((mx.x - mn.x) - (mx.y - mn.y)) <= 2.0f && mx.x - mn.x <= 96.0f);
    const float cellBelow = knobLike ? 2.0f * ImGui::GetFontSize() + 6.0f : 0.0f;
    if (dragging && dropTarget(a, pid, src, &q.dropHover, round ? ImVec2(c.x - r, c.y - r) : mn, round ? ImVec2(c.x + r, c.y + r + cellBelow) : ImVec2(mx.x, mx.y + cellBelow)))
      q.drop = true, q.dropCol = colour(mod::colourOf(a.doc.song(), src));
  }
  // Hovered in the Links list (hoverTarget): lit, and stacked below.
  mod::LinkId litLink = 0;
  {
    ParamId ht;
    if (hoveredTarget(ht, litLink) && ht == pid) {
      q.lit = true;
      ++f.now.lit;
      const bool vis = ImGui::IsItemVisible() && !coveredAt(c);
      if (vis) ++f.now.litVisible;
      f.lit.push_back({pid, c, vis, round ? r : std::max(mx.x - mn.x, mx.y - mn.y) * 0.5f});
    }
  }
  if (rings) {
    mod::LinkView links[mod::kMaxLinksPerParam];
    const int n = std::min(mod::linksOn(a.doc, pid, links, mod::kMaxLinksPerParam), mod::kMaxLinksPerParam);
    const Song& s = a.doc.song();
    const std::optional<ParamDesc> d = n > 0 ? describeParam(s, pid) : std::nullopt;
    if (n > 0 && d) {
      // The value the links move around, and the moved value now.
      double base = 0.5, moved = -1, v = 0;
      if (a.builder.modulatedValue(pid, v)) base = normOf(*d, v);
      else if (const auto g = getParam(s, pid)) base = normOf(*d, *g);
      if (a.builder.lfoValue(pid, v)) moved = normOf(*d, v);
      else if (a.builder.modulatedValue(pid, v)) moved = normOf(*d, v);
      // Stacked when hovered, Alt-dragged, an arc dragged, or one of its sources hovered elsewhere.
      mod::ModSourceRef hs;
      const bool srcHover = hoveredSource(hs);
      int top = -1;
      for (int k = 0; k < n; ++k)
        if ((srcHover && links[k].src == hs) || (arcDragging && links[k].id == f.drag.id) || (q.lit && litLink && links[k].id == litLink)) top = k;
      const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
      q.stacked = hovered || (active && ImGui::GetIO().KeyAlt) || top >= 0 || arcDragging || q.lit;
      const int lead = ring > 0 ? leadLink(key, links, n) : -1;
      ++f.now.rings;
      if (q.stacked) ++f.now.stacked;
      if (!q.stacked) {
        Arc A;
        A.lo = 1, A.hi = 0;
        bool any = false;
        for (int k = 0; k < n; ++k) {
          if (!links[k].enabled) continue;
          if (!any) A.col = colour(links[k].colour);
          any = true;
          A.lo = std::min(A.lo, links[k].lo), A.hi = std::max(A.hi, links[k].hi);
        }
        if (any) {
          A.alpha = 0.45f, A.live = static_cast<float>(moved);
          q.arcs.push_back(A);
        }
      } else {
        // One arc per link (at most kMaxStacked); the hovered or dragged source's last, on top.
        int order[mod::kMaxLinksPerParam];
        int m = 0;
        for (int k = 0; k < n; ++k)
          if (k != top) order[m++] = k;
        if (top >= 0) order[m++] = top;
        else if (ring > 0 && lead >= 0) std::rotate(std::find(order, order + m, lead), std::find(order, order + m, lead) + 1, order + m);
        for (int i = std::max(0, m - kMaxStacked); i < m; ++i) {
          const mod::LinkView& lv = links[order[i]];
          Arc A;
          A.lo = lv.lo, A.hi = lv.hi, A.col = colour(lv.colour), A.top = i == m - 1, A.id = lv.id;
          A.alpha = lv.enabled ? (A.top ? 1.0f : 0.7f) : 0.3f;
          A.live = static_cast<float>(linkLive(a, s, lv, base, moved));
          q.arcs.push_back(A);
        }
        // The links in words (and how to change one), under the control's own tooltip.
        if (hovered && !active && !arcDragging && !ImGui::GetDragDropPayload()) {
          ImGui::BeginTooltip();
          for (int k = 0; k < n; ++k) {
            const mod::LinkView& lv = links[k];
            const std::string name = mod::sourceName(s, lv.src);
            const std::string depth = mod::depthText(s, pid, lv.depth);
            ImGui::TextColored(theme::vec(lv.enabled ? colour(lv.colour) : theme::pal().textFaint), "%s  %s%s%s", name.c_str(), lv.around ? "\xC2\xB1" : "",
                               lv.around && (depth[0] == '+' || depth[0] == '-') ? depth.c_str() + 1 : depth.c_str(), lv.enabled ? "" : i18n::tr("  (off)"));
          }
          ImGui::TextColored(theme::vec(theme::pal().textFaint), "%s", i18n::tr("Drag an arc up or down to change its depth"));
          ImGui::EndTooltip();
        }
      }
    }
  }
  if (q.drop || q.lit || !q.arcs.empty()) f.reqs.push_back(std::move(q));
}

void flush() {
  frameTick();
  FrameState& f = fs();
  runArcDrag();
  for (const Req& q : f.reqs) {
    if (q.face < 0 || static_cast<size_t>(q.face) >= f.faces.size()) continue;
    gFace = q.face;
    drawReq(q, f.faces[static_cast<size_t>(q.face)], roomOf(f.faces, q.face));
  }
  gFace = -1;
  f.reqs.clear();
}

Check check() {
  frameTick();
  const FrameState& f = fs();
  Check c;
  c.faces = static_cast<int>(f.facesLast.size());
  c.shapes = static_cast<int>(f.shapesLast.size());
  auto note = [&](const char* what, ImVec2 at, ImVec2 other) {
    ++c.violations;
    if (c.examples.size() < 12) {
      char b[160];
      std::snprintf(b, sizeof b, "%s at %.0f,%.0f reaches the control at %.0f,%.0f", what, static_cast<double>(at.x), static_cast<double>(at.y),
                    static_cast<double>(other.x), static_cast<double>(other.y));
      c.examples.push_back(b);
    }
  };
  const auto& F = f.facesLast;
  const auto& S = f.shapesLast;
  for (size_t i = 0; i < S.size(); ++i) {
    const Shape& s = S[i];
    if (s.face < 0 || static_cast<size_t>(s.face) >= F.size()) continue;
    const Face& own = F[static_cast<size_t>(s.face)];
    const ImVec2 at = s.round ? s.c : ImVec2((s.mn.x + s.mx.x) * 0.5f, (s.mn.y + s.mx.y) * 0.5f);
    for (size_t j = 0; j < F.size(); ++j) {
      const Face& b = F[j];
      if (static_cast<int>(j) == s.face || b.dl != s.dl) continue;
      if (gapFaceFace(own, b) < 0) continue;  // controls that overlap each other: not the ring's doing
      if (gapShapeFace(s, b) < 1.0f - 1e-3f) note(s.what, at, b.c);
    }
    for (size_t j = i + 1; j < S.size(); ++j) {
      const Shape& t = S[j];
      if (t.dl != s.dl || t.face == s.face || t.face < 0 || static_cast<size_t>(t.face) >= F.size()) continue;
      if (gapFaceFace(own, F[static_cast<size_t>(t.face)]) < 0) continue;
      if (gapShapeShape(s, t) < 2.0f - 1e-3f) note(s.what, at, F[static_cast<size_t>(t.face)].c);
    }
  }
  return c;
}

DevStats devStats() {
  frameTick();
  return fs().last;
}

void devCommand(App& a, int frame, const std::string& what) {
  if (what == "droptipbox") {  // the drop tooltip drawn last (screen px) and the face it was placed against
    const FrameState& f = fs();
    std::printf("modring droptipbox frame %d: drawn %d ago tip %.1f %.1f %.1f %.1f face %.1f %.1f %.1f %.1f host %.1f %.1f %.1f %.1f\n", frame, ImGui::GetFrameCount() - f.tipFrame,
                f.tip0.x, f.tip0.y, f.tip1.x, f.tip1.y, f.tipFace0.x, f.tipFace0.y, f.tipFace1.x, f.tipFace1.y, f.tipHost0.x, f.tipHost0.y,
                f.tipHost1.x, f.tipHost1.y);
    std::fflush(stdout);
    return;
  }
  if (what == "links") {
    const Song& s = a.doc.song();
    std::printf("modring links frame %d: %zu\n", frame, s.modLinks.size());
    for (const ModLink& l : s.modLinks) {
      const mod::ModSourceRef src = mod::sourceOf(s, l);
      std::printf("  link %s %llu %d %d -> %llu %u range %.3f %.3f amount %.3f\n", mod::kindName(src.kind), static_cast<unsigned long long>(src.owner),
                  src.slot, src.output, static_cast<unsigned long long>(l.owner), l.index, static_cast<double>(l.min), static_cast<double>(l.max),
                  static_cast<double>(l.amount));
    }
    std::fflush(stdout);
    return;
  }
  if (what == "check") {
    const Check c = check();
    std::printf("modring check frame %d: faces %d shapes %d violations %d\n", frame, c.faces, c.shapes, c.violations);
    for (const std::string& e : c.examples) std::printf("  %s\n", e.c_str());
    std::fflush(stdout);
    return;
  }
  if (what == "arcs") {  // the stacked arcs drawn last frame: "  arc <link id> at <x> <y>" (the middle of each)
    frameTick();
    size_t n = 0;
    for (const auto& [key, v] : fs().bandsLast) n += v.size();
    std::printf("modring arcs frame %d: %zu\n", frame, n);
    for (const auto& [key, v] : fs().bandsLast)
      for (const Band& b : v) {
        ImVec2 p;
        if (b.round) {
          const float an = (b.a0 + b.a1) * 0.5f;
          p = ImVec2(b.c.x + std::cos(an) * b.radius, b.c.y + std::sin(an) * b.radius);
        } else {
          p = ImVec2((b.p0.x + b.p1.x) * 0.5f, (b.p0.y + b.p1.y) * 0.5f);
        }
        std::printf("  arc %llu at %.1f %.1f\n", static_cast<unsigned long long>(b.id), static_cast<double>(p.x), static_cast<double>(p.y));
      }
    std::fflush(stdout);
    return;
  }
  if (what == "droptip") {  // the drop tooltip of this frame or the last: "modring droptip frame F: <lines joined by | >"
    std::printf("modring droptip frame %d: %s\n", frame, ImGui::GetFrameCount() - gDropTipFrame <= 1 ? gDropTip.c_str() : "");
    std::fflush(stdout);
    return;
  }
  if (what == "lit") {
    frameTick();
    std::printf("modring lit frame %d: %zu\n", frame, fs().litLast.size());
    for (const FrameState::Lit& l : fs().litLast)
      std::printf("  lit %llu %u at %.1f %.1f visible %d\n", static_cast<unsigned long long>(l.pid.owner), l.pid.index, static_cast<double>(l.c.x),
                  static_cast<double>(l.c.y), l.visible ? 1 : 0);
    std::fflush(stdout);
    return;
  }
  if (what == "sources") {
    frameTick();
    std::printf("modring sources frame %d: %zu\n", frame, fs().sourcesLast.size());
    for (const SourceAt& s : fs().sourcesLast)
      std::printf("  source %s %llu %d %d at %.1f %.1f\n", mod::kindName(s.src.kind), static_cast<unsigned long long>(s.src.owner), s.src.slot,
                  s.src.output, static_cast<double>((s.p0.x + s.p1.x) * 0.5f), static_cast<double>((s.p0.y + s.p1.y) * 0.5f));
    std::fflush(stdout);
    return;
  }
  const DevStats st = devStats();
  std::printf("modring frame %d: overlays %d skipped %d rings %d stacked %d drops %d revision %llu links %zu undo %zu\n", frame, st.overlays,
              st.skipped, st.rings, st.stacked, st.dropTargets, static_cast<unsigned long long>(mod::revision(a.doc)),
              a.doc.song().modLinks.size(), a.doc.history().position());
  std::fflush(stdout);
}

}  // namespace gl::modring
