// Gridline — "spacefx" pack: editors. Layouts follow the grouping of the
// classic counterparts (graph / tap display / IR view on top, grouped
// controls below) drawn in Gridline's monochrome style.
#include <complex>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <vector>
#include "../PacksUi.h"
#include "../../app/DrawSmoothUi.h"
#include "../../app/UrlImportUi.h"
#include "../../engine/Dsp.h"
#include "../../engine/Program.h"
#include "sfx_common.h"
#include "sfx_convolver.h"
#include "sfx_hall.h"
#include "../../core/I18n.h"
#include "../../core/KnobMagnet.h"
#include "../../core/TimeKnob.h"
#include "sfx_skin.h"
#include "sfx_widgets.h"
#include "sfx_flcurves.h"
#include "sfx_mbd.h"
#include "hb2_row.h"
#include "spacefx.h"
#include "../../core/Platform.h"
#include "../synths/synths_dusk_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::ed {
double svfResponseDb(int mode, double cutoff, double reso01, double hz, double sr);  // app/PluginEditorsEq.cpp
}

namespace gl::packs::spacefx {

namespace {

using namespace ui2;
namespace duskx = gl::packs::synths::duskx;
using theme::pal;
namespace fs = std::filesystem;
constexpr double kPiD = 3.14159265358979323846;

// ============================================================== Convolver
// J-105: the IR EQ and the IR envelope are edited with points only (J-99's
// freehand painting is gone from both views). A click on empty space adds
// exactly one point and keeps dragging it; a press on a point moves that
// point (grab offset kept, clamped to the graph and between its neighbours,
// Shift 10x finer) and never adds one; a double-click on a point deletes it,
// right-click opens the point / curve menu, Alt-drag on a segment bends it
// (the end point's tension). Every gesture is one undo step.
// J-106: each curve is Smooth (SmoothCurve through every point; new curves) or
// Straight (segments + tension; older states), switched by one title-strip
// button. Alt-drag only bends Straight segments: on a Smooth curve it does
// nothing and the hint points at the button (tensions are kept for Straight).

// One point editor's interaction state (per view and plugin instance).
struct PtEdit {
  int drag = -1;  // point being moved
  int bend = -1;  // segment being bent (index of its end point)
  ImVec2 anchorMouse{0, 0}, anchorPt{0, 0};  // re-anchored when Shift toggles
  bool fine = false, moved = false;
  float bendY = 0, bendSign = 1;
  double bendK = 0;
  int fresh = -1;  // point added by the last click: the double-click that follows keeps it
  double freshTime = -1;
  int menu = -1;      // point the context menu edits (-1: the curve)
  bool open = false;  // a gesture holds its undo step open
};

struct ConvUi {
  bool db = true;
  bool eqTab = false;  // impulse view / equalizer view
  const Sample* cached = nullptr;
  int cachedW = 0;
  std::vector<float> colL, colR;  // per-column peaks
  int drag = -1;                  // IR handle: 0 fade-in end, 1 fade-out start, 2 length
  float grab = 0;                 // handle x minus pointer x at the press
  PtEdit env, eq;
  const Sample* specOf = nullptr;
  int specModel = -1;
  std::vector<float> specDb;  // IR magnitude (dB) on 240 bins along the EQ axis
};
std::map<uint64_t, ConvUi> convUi;

bool refModel(const PluginState& st) { return static_cast<int>(val(st, CvModel) + 0.5f) == 1; }

void loadIr(App& a, const PluginTarget& t, const std::string& path) {
  const PluginState* st = t.state(a.doc.song());
  if (!st || !isAudioFile(path)) return;
  PluginState ns = *st;
  ConvData cd = parseConvData(ns.data);
  cd.path = path;  // J-97 drop rule: the IR's own settings after the path stay
  ns.data = formatConvData(cd);
  if (static_cast<size_t>(CvSource) < ns.params.size()) ns.params[CvSource] = SrcFile;
  setPluginState(a, t, ns, "load impulse");
}

void openIrDialog(App& a, const PluginTarget& t, const std::string& cur) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = i18n::tr("Load impulse response");
  const char* h = gl::platform::homeEnv();
  a.fileDialog.dir = !cur.empty() ? fs::path(cur).parent_path().string() : (h ? h : ".");
  a.fileDialog.exts = {".wav", ".wave", ".flac", ".mp3"};
  PluginTarget tt = t;
  a.fileDialog.onOk = [&a, tt](const std::string& p) { loadIr(a, tt, p); };
}

// The last item accepts a browser file (audio files load as the impulse).
// Returns true while a file is dragged over it.
bool irDropTarget(App& a, const PluginTarget& t) {
  bool over = false;
  if (ImGui::BeginDragDropTarget()) {
    over = true;
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE"))
      loadIr(a, t, std::string(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize)));
    ImGui::EndDragDropTarget();
  }
  return over;
}
bool fileDragActive() {
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  return pl && pl->IsDataType("GL_FILE");
}

// Curve value at t with the active IR build's evaluator (J-106: the same objects
// the IR build uses, so the drawing is what is heard): Straight = that build's
// segment shapes, Smooth = SmoothCurve.
std::vector<double> sampleCurve(bool ref, bool smooth, const std::vector<EnvPoint>& p, double span, int n, double flat) {
  std::vector<double> out(static_cast<size_t>(n) + 1, flat);
  if (p.empty()) return out;
  const detail::ref::EnvEval ev(p, smooth);
  const ConvCurve cv(p, smooth);
  for (int i = 0; i <= n; ++i) {
    const double t = span * i / n;
    out[static_cast<size_t>(i)] = ref ? ev.at(t) : cv.at(t);
  }
  return out;
}
double curveAt(bool ref, bool smooth, const std::vector<EnvPoint>& p, double t) {
  if (p.empty()) return 0.5;
  return ref ? detail::ref::EnvEval(p, smooth).at(t) : ConvCurve(p, smooth).at(t);
}

// EQ axes of the two IR builds: x 0..1 <-> Hz, curve value 0..1 <-> dB.
struct EqAxis {
  bool ref = false;
  double hz(double x) const {
    if (!ref) return convEqHz(x);
    double lo = 0, hi = 22050;  // the reference axis is monotonic: bisection
    for (int i = 0; i < 48; ++i) {
      const double m = 0.5 * (lo + hi);
      (detail::ref::eqX(m) < x ? lo : hi) = m;
    }
    return 0.5 * (lo + hi);
  }
  double x(double f) const { return ref ? detail::ref::eqX(f) : std::log(std::max(f, 1.0) / 20.0) / std::log(1000.0); }
  double db(double v) const { return ref ? 20.0 * std::log10(std::max(1e-6, static_cast<double>(detail::ref::eqGain(v)))) : (v - 0.5) * 36.0; }
  double v(double d) const { return ref ? std::log(2.0 * std::pow(10.0, d / 20.0) + 1.0) / (2.0 * std::log(3.0)) : 0.5 + d / 36.0; }
};

std::string hzText(double hz) {
  char b[32];
  if (hz >= 1000)
    std::snprintf(b, sizeof b, hz >= 10000 ? "%.1f kHz" : "%.2f kHz", hz / 1000.0);
  else
    std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}
std::string dbText(double d) {
  char b[24];
  if (d < -90)
    std::snprintf(b, sizeof b, "-inf dB");
  else
    std::snprintf(b, sizeof b, "%+.1f dB", std::fabs(d) < 0.05 ? 0.0 : d);
  return b;
}
std::string secText(double s) {
  char b[24];
  if (s < 1.0)
    std::snprintf(b, sizeof b, "%.0f ms", s * 1000.0);
  else
    std::snprintf(b, sizeof b, s < 10 ? "%.2f s" : "%.1f s", s);
  return b;
}

// Plot rectangle: x p0.x..p1.x = 0..span, y p1.y..p0.y = value 0..1.
struct Plot {
  ImVec2 p0{0, 0}, p1{0, 0};
  double span = 1;
  float X(double t) const { return p0.x + static_cast<float>(t / span) * (p1.x - p0.x); }
  float Y(double v) const { return p1.y - static_cast<float>(v) * (p1.y - p0.y); }
  double T(float x) const { return std::clamp((x - p0.x) / std::max(1.0f, p1.x - p0.x), 0.0f, 1.0f) * span; }
  double V(float y) const { return std::clamp((p1.y - y) / std::max(1.0f, p1.y - p0.y), 0.0f, 1.0f); }
  ImVec2 at(const EnvPoint& q) const { return ImVec2(X(q.t), Y(q.v)); }
};

// Area between a polyline and a horizontal base, `top` alpha at the line fading to `base` alpha.
void fillToBase(ImDrawList* dl, const std::vector<ImVec2>& pts, float baseY, ImU32 col, float top, float base) {
  if (pts.size() < 2) return;
  const ImU32 ct = theme::withAlpha(col, top), cb = theme::withAlpha(col, base);
  const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
  const int n = static_cast<int>(pts.size()) - 1;
  dl->PrimReserve(n * 6, n * 4);
  for (int i = 0; i < n; ++i) {
    const ImDrawIdx v0 = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(pts[static_cast<size_t>(i)], uv, ct);
    dl->PrimWriteVtx(pts[static_cast<size_t>(i) + 1], uv, ct);
    dl->PrimWriteVtx(ImVec2(pts[static_cast<size_t>(i) + 1].x, baseY), uv, cb);
    dl->PrimWriteVtx(ImVec2(pts[static_cast<size_t>(i)].x, baseY), uv, cb);
    dl->PrimWriteIdx(v0);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(v0 + 1));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(v0 + 2));
    dl->PrimWriteIdx(v0);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(v0 + 2));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(v0 + 3));
  }
}

// Anti-aliased curve with a soft glow.
void glowLine(ImDrawList* dl, const std::vector<ImVec2>& pts, ImU32 col, float th) {
  if (pts.size() < 2) return;
  dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), theme::withAlpha(col, 0.10f), 0, th * 4.0f);
  dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), theme::withAlpha(col, 0.22f), 0, th * 2.2f);
  dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, 0, th);
}

// Point handle: 0 idle, 1 hovered, 2 dragged (glow on 1 and 2).
void pointHandle(ImDrawList* dl, ImVec2 c, ImU32 col, int state, float s, bool small) {
  const float r = (small ? 2.6f : 4.2f) * s;
  if (state > 0) {
    dl->AddCircleFilled(c, r * 3.4f, theme::withAlpha(col, state == 2 ? 0.14f : 0.09f), 28);
    dl->AddCircleFilled(c, r * 2.2f, theme::withAlpha(col, state == 2 ? 0.26f : 0.18f), 24);
  }
  const float rr = state > 0 ? r * 1.3f : r;
  dl->AddCircleFilled(c, rr + 1.6f * s, theme::withAlpha(pal().ink, pal().dark ? 0.6f : 0.22f), 20);
  skin::gradientCircle(dl, c, rr, skin::lighten(col, state == 2 ? 0.55f : 0.30f), state == 2 ? skin::lighten(col, 0.15f) : col);
  dl->AddCircle(c, rr, theme::withAlpha(skin::lighten(col, 0.6f), 0.55f), 20, 1.0f);
}

// Mono readout box anchored above `at` (below it near the top), kept inside [c0, c1].
void readout(App& a, ImDrawList* dl, ImVec2 at, const std::string& s, ImVec2 c0, ImVec2 c1, const skin::Skin& K, float fs, ImU32 edge) {
  ImGui::PushFont(a.fontMono, fs);
  const ImVec2 ts = ImGui::CalcTextSize(s.c_str());
  const float px = std::round(fs * 0.5f), py = std::round(fs * 0.25f);
  ImVec2 b0(at.x - ts.x * 0.5f - px, at.y - ts.y - 2 * py - fs);
  if (b0.y < c0.y + 2) b0.y = at.y + fs;
  b0.x = gl::clampSafe(b0.x, c0.x + 2, std::max(c0.x + 2, c1.x - ts.x - 2 * px - 2));
  b0 = ImVec2(std::round(b0.x), std::round(b0.y));
  const ImVec2 b1(b0.x + ts.x + 2 * px, b0.y + ts.y + 2 * py);
  dl->AddRectFilled(ImVec2(b0.x, b0.y + 1), ImVec2(b1.x, b1.y + 2), theme::withAlpha(pal().ink, pal().dark ? 0.32f : 0.10f), 4);
  dl->AddRectFilled(b0, b1, theme::withAlpha(K.lcdBg, 0.96f), 4);
  (void)edge;  // (K-536: read-only, no lit rim)
  dl->AddText(ImVec2(b0.x + px, b0.y + py), K.text, s.c_str());
  ImGui::PopFont();
}

// Nearest point within r of m, or -1.
int hitPoint(const Plot& P, const std::vector<EnvPoint>& pts, ImVec2 m, float r) {
  int hot = -1;
  float best = r;
  for (size_t i = 0; i < pts.size(); ++i) {
    const ImVec2 q = P.at(pts[i]);
    const float d = std::hypot(m.x - q.x, m.y - q.y);
    if (d <= best) best = d, hot = static_cast<int>(i);
  }
  return hot;
}

struct PtSpec {
  Plot pl;
  float hitR = 9;
  bool ref = false;
  bool smooth = false;      // J-106: Smooth curve (no Alt-bend, no straighten)
  double flat = 0.5;        // value of an empty list (shown as two end points)
  uint64_t key = 0;         // undo merge key of a gesture
  const char* what = "";    // undo label of a move
  const char* unity = "";   // menu item that sets a point to the neutral value
};
struct PtHover {
  int hot = -1, bend = -1;  // hovered point / bendable segment (end point index)
  bool flat = false;        // the list is empty (its two end points are drawn)
};
using PtCommit = std::function<void(const std::vector<EnvPoint>&, const std::string&, uint64_t)>;

// Point interaction on the last item (an InvisibleButton over the plot).
// `pts` comes in as stored and leaves as drawn (an empty list as its two
// flat end points); changes go through `commit` (merge key 0 = own step).
PtHover editPoints(App& a, PtEdit& s, const PtSpec& c, std::vector<EnvPoint>& pts, const PtCommit& commit) {
  ImGuiIO& io = ImGui::GetIO();
  const Plot& P = c.pl;
  const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  PtHover h;
  h.flat = pts.empty();
  if (h.flat) pts = {EnvPoint{0, c.flat, 0, 0}, EnvPoint{P.span, c.flat, 0, 0}};
  const int n0 = static_cast<int>(pts.size());
  if (s.drag >= n0) s.drag = -1;  // the list changed under the gesture (undo, preset)
  if (s.bend >= n0 || s.bend == 0) s.bend = -1;
  if (s.fresh >= n0) s.fresh = -1;
  const ImVec2 m = io.MousePos;
  if (hovered || active) {
    h.hot = hitPoint(P, pts, m, c.hitR);
    if (h.hot < 0 && io.KeyAlt && !c.smooth && pts.size() >= 2)  // tension only shapes Straight segments
      for (size_t i = 1; i < pts.size(); ++i) {
        const float xa = P.X(pts[i - 1].t), xb = P.X(pts[i].t);
        if (m.x < xa || m.x > xb || xb - xa < 3) continue;
        if (std::fabs(m.y - P.Y(curveAt(c.ref, false, pts, P.T(m.x)))) <= c.hitR * 1.5f) h.bend = static_cast<int>(i);
        break;
      }
  }
  bool changed = false, cleared = false;
  std::string label = c.what;
  uint64_t key = c.key;
  const double now = ImGui::GetTime();
  if (ImGui::IsItemActivated()) {
    a.doc.endGesture();  // every gesture starts its own undo step
    s.open = false;
    s.drag = s.bend = -1;
    s.moved = false;
    const bool keepFresh = h.hot >= 0 && h.hot == s.fresh && now - s.freshTime < io.MouseDoubleClickTime * 2.0;
    if (io.MouseClickedCount[0] >= 2 && h.hot >= 0 && !keepFresh) {  // double-click on a point: delete it
      pts.erase(pts.begin() + h.hot);
      changed = true, label = "delete point", key = 0;
      h.hot = s.fresh = -1;
    } else if (h.bend > 0) {  // Alt on a segment: bend it
      s.bend = h.bend;
      s.bendY = m.y, s.bendK = pts[static_cast<size_t>(s.bend)].k;
      std::vector<EnvPoint> seg = {pts[static_cast<size_t>(s.bend) - 1], pts[static_cast<size_t>(s.bend)]};
      seg[1].k = 0.5;
      const double mid = curveAt(c.ref, false, seg, 0.5 * (seg[0].t + seg[1].t)), lin = 0.5 * (seg[0].v + seg[1].v);
      s.bendSign = mid >= lin ? 1.0f : -1.0f;
    } else if (h.hot >= 0) {  // on a point: move it (never adds one)
      s.drag = h.hot;
      s.anchorMouse = m, s.anchorPt = P.at(pts[static_cast<size_t>(h.hot)]), s.fine = io.KeyShift;
    } else if (c.smooth && io.KeyAlt) {  // J-106: Alt-drag bends Straight segments only; nothing to do on a Smooth curve
    } else if (m.x >= P.p0.x && m.x <= P.p1.x && m.y >= P.p0.y && m.y <= P.p1.y) {  // empty space: exactly one new point, dragged from here on
      EnvPoint q;
      q.t = P.T(m.x), q.v = P.V(m.y);
      auto it = std::upper_bound(pts.begin(), pts.end(), q.t, [](double x, const EnvPoint& e) { return x < e.t; });
      s.drag = static_cast<int>(it - pts.begin());
      pts.insert(it, q);
      s.anchorMouse = m, s.anchorPt = P.at(q), s.fine = io.KeyShift;
      s.fresh = s.drag, s.freshTime = now;
      changed = true, label = "add point";
    }
  }
  const int n = static_cast<int>(pts.size());
  if (active && io.MouseDown[0] && s.drag >= 0 && s.drag < n) {
    if (io.KeyShift != s.fine) s.anchorPt = P.at(pts[static_cast<size_t>(s.drag)]), s.anchorMouse = m, s.fine = io.KeyShift;
    s.moved = s.moved || m.x != s.anchorMouse.x || m.y != s.anchorMouse.y;
    if (s.moved) {
      const float g = s.fine ? 0.1f : 1.0f;
      const ImVec2 to(s.anchorPt.x + (m.x - s.anchorMouse.x) * g, s.anchorPt.y + (m.y - s.anchorMouse.y) * g);
      EnvPoint& q = pts[static_cast<size_t>(s.drag)];
      const double lo = s.drag > 0 ? pts[static_cast<size_t>(s.drag) - 1].t : 0.0;
      const double hi = s.drag + 1 < n ? pts[static_cast<size_t>(s.drag) + 1].t : P.span;
      const double nt = gl::clampSafe(P.T(to.x), lo, hi), nv = P.V(to.y);
      if (nt != q.t || nv != q.v) q.t = nt, q.v = nv, changed = true;
    }
  }
  if (active && io.MouseDown[0] && s.bend > 0 && s.bend < n) {
    if (io.KeyShift != s.fine) s.bendY = m.y, s.bendK = pts[static_cast<size_t>(s.bend)].k, s.fine = io.KeyShift;
    const float range = std::max(40.0f, (P.p1.y - P.p0.y) * 0.5f) * (s.fine ? 10.0f : 1.0f);
    const double k = std::clamp(s.bendK + s.bendSign * (s.bendY - m.y) / range, -1.0, 1.0);
    if (m.y != s.bendY && k != pts[static_cast<size_t>(s.bend)].k) pts[static_cast<size_t>(s.bend)].k = k, changed = true, label = "bend segment";
  }
  if (c.smooth && io.KeyAlt && (hovered || active))
    a.setHint(i18n::tr("Bending works on straight segments: switch the curve to STRAIGHT (button above the graph)"));
  // Context menu: the point under the pointer, else the whole curve.
  if (hovered && !active && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    s.menu = h.hot;
    ImGui::OpenPopup("##ptmenu");
  }
  if (ImGui::BeginPopup("##ptmenu")) {
    const int i = s.menu < n ? s.menu : -1;
    if (i >= 0) {
      EnvPoint& q = pts[static_cast<size_t>(i)];
      if (ImGui::MenuItem(i18n::tr("Delete point"))) pts.erase(pts.begin() + i), changed = true, label = "delete point", key = 0;
      else if (ImGui::MenuItem(i18n::tr("Straighten segment"), nullptr, false, !c.smooth && i > 0 && q.k != 0)) q.k = 0, changed = true, label = "straighten segment", key = 0;
      else if (ImGui::MenuItem(c.unity, nullptr, false, q.v != c.flat)) q.v = c.flat, changed = true, label = "reset point", key = 0;
      ImGui::Separator();
    }
    if (ImGui::MenuItem(i18n::tr("Reset curve"), nullptr, false, !h.flat)) cleared = changed = true, label = "reset curve", key = 0;
    ImGui::EndPopup();
  }
  if (changed) {
    commit(cleared ? std::vector<EnvPoint>{} : pts, label, key);
    if (key) s.open = true;
    if (cleared) pts = {EnvPoint{0, c.flat, 0, 0}, EnvPoint{P.span, c.flat, 0, 0}};
    h.flat = cleared || (h.flat && !changed);
    if (!key) a.doc.endGesture();
  }
  // End of a gesture: release (also outside the graph), lost focus, deleted point.
  if ((s.drag >= 0 || s.bend >= 0 || s.open) && (!active || !io.MouseDown[0])) {
    s.drag = s.bend = -1;
    s.moved = false;
    if (s.open) a.doc.endGesture();
    s.open = false;
  }
  return h;
}

void drawPoints(ImDrawList* dl, const Plot& P, const std::vector<EnvPoint>& pts, const PtEdit& s, const PtHover& h, ImU32 col, float sc) {
  const bool small = pts.size() > 32;
  for (size_t i = 0; i < pts.size(); ++i) {
    const int st = static_cast<int>(i) == s.drag ? 2 : static_cast<int>(i) == h.hot ? 1 : 0;
    if (st == 0) pointHandle(dl, P.at(pts[i]), col, 0, sc, small);
  }
  for (size_t i = 0; i < pts.size(); ++i) {  // the live ones on top
    const int st = static_cast<int>(i) == s.drag ? 2 : static_cast<int>(i) == h.hot ? 1 : 0;
    if (st > 0) pointHandle(dl, P.at(pts[i]), col, st, sc, false);
  }
}

// Highlights the segment ending at point `b` (Alt hover / bend in progress).
void segmentGlow(ImDrawList* dl, const Plot& P, const std::vector<EnvPoint>& pts, int b, bool ref, ImU32 col, float sc) {
  if (b <= 0 || b >= static_cast<int>(pts.size())) return;  // only Straight curves bend (no smooth flag needed)
  const EnvPoint &q0 = pts[static_cast<size_t>(b) - 1], &q1 = pts[static_cast<size_t>(b)];
  std::vector<ImVec2> seg;
  for (int i = 0; i <= 32; ++i) {
    const double t = q0.t + (q1.t - q0.t) * i / 32.0;
    seg.push_back(ImVec2(P.X(t), P.Y(curveAt(ref, false, pts, t))));
  }
  dl->AddPolyline(seg.data(), static_cast<int>(seg.size()), theme::withAlpha(col, 0.35f), 0, 7.0f * sc);
  const ImVec2 mid = seg[16];
  dl->AddCircleFilled(mid, 3.5f * sc, col, 16);
}

void publishPoints(const char* name, const Plot& P, const std::vector<EnvPoint>& pts, bool flat, const PtEdit& s, const PtHover& h) {
  pui::DevPoints d;
  d.x0 = P.p0.x, d.y0 = P.p0.y, d.x1 = P.p1.x, d.y1 = P.p1.y, d.span = P.span;
  if (!flat)
    for (const EnvPoint& q : pts) d.pts.push_back({q.t, q.v, q.k});
  d.drag = s.drag, d.hot = h.hot;
  pui::devPointsSet(name, d);
}

// Impulse view: L / R waveform lanes on a time axis, the trim / fade handles,
// the tempo-length marker and the IR amplitude envelope's points.
void irView(App& a, const PluginTarget& t, const PluginState& st, ConvUi& u, ImVec2 r0, ImVec2 r1, float sc, const skin::Skin& K, ImU32 envCol) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  IrView v = convolverIr(st);
  const bool ref = refModel(st);
  const float fs = std::clamp(9.5f * sc, 10.0f, 18.0f);
  Plot P;
  P.p0 = ImVec2(r0.x + 46 * sc, r0.y + 22 * sc);
  P.p1 = ImVec2(r1.x - 14 * sc, r1.y - 22 * sc);
  const float hitR = std::max(8.0f, 9.0f * sc);
  ImGui::SetCursorScreenPos(ImVec2(P.p0.x - hitR, P.p0.y - hitR));
  ImGui::InvisibleButton("##irplot", ImVec2(P.p1.x - P.p0.x + 2 * hitR, P.p1.y - P.p0.y + 2 * hitR));
  const bool dropping = irDropTarget(a, t);
  const ImU32 grid = K.graphGrid, gridS = K.graphGridStrong, txt = K.graphText;
  const ImU32 wave = K.accent2C(), handleCol = K.text;
  if (!v.ir) {
    const char* msg = v.error.empty() ? i18n::tr("No impulse") : v.error.c_str();
    ImGui::PushFont(a.fontBold, std::clamp(12.0f * sc, 11.0f, 22.0f));
    const ImVec2 ts = ImGui::CalcTextSize(msg);
    dl->AddText(ImVec2(std::round((r0.x + r1.x - ts.x) * 0.5f), std::round((r0.y + r1.y) * 0.5f - ts.y)), K.textDim, msg);
    ImGui::PopFont();
    ImGui::PushFont(a.fontMono, fs);
    const char* sub = i18n::tr("Drop an audio file here or press LOAD");
    const ImVec2 ss = ImGui::CalcTextSize(sub);
    dl->AddText(ImVec2(std::round((r0.x + r1.x - ss.x) * 0.5f), std::round((r0.y + r1.y) * 0.5f + 4 * sc)), txt, sub);
    ImGui::PopFont();
    if (dropping || fileDragActive()) dl->AddRect(r0, r1, theme::withAlpha(K.select, dropping ? 0.9f : 0.45f), 5 * sc, 0, 2.0f * sc);
    return;
  }
  const Sample& ir = *v.ir;
  const double rate = ir.sampleRate, len = static_cast<double>(ir.frames()) / rate;
  // Time axis spans the longest length the current trim allows.
  double avail = std::max(len, std::min(60.0, (v.rawSeconds - val(st, CvStart) * 0.001) * val(st, CvStretch)));
  avail = std::max(avail, 0.02);
  P.span = avail;
  const float w = P.p1.x - P.p0.x, top = P.p0.y, bot = P.p1.y;
  dl->PushClipRect(r0, r1, true);
  // Time grid + labels (steps at least ~64 px apart).
  {
    static const double steps[] = {0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 20};
    double step = steps[std::size(steps) - 1];
    for (double s : steps)
      if (s / avail * w >= 64.0f * sc) {
        step = s;
        break;
      }
    ImGui::PushFont(a.fontMono, fs);
    for (int i = 0;; ++i) {
      const double tt = i * step;
      if (tt > avail + 1e-9) break;
      const float x = std::round(P.X(tt)) + 0.5f;
      for (int k = 1; k < 5 && i * step + k * step / 5 < avail; ++k) {
        const float xm = std::round(P.X(tt + k * step / 5)) + 0.5f;
        dl->AddLine(ImVec2(xm, bot), ImVec2(xm, bot + 3 * sc), grid, 1.0f);
      }
      dl->AddLine(ImVec2(x, top), ImVec2(x, bot), i == 0 ? gridS : grid, 1.0f);
      dl->AddLine(ImVec2(x, bot), ImVec2(x, bot + 5 * sc), gridS, 1.0f);
      std::string lb = i == 0 ? std::string("0") : secText(tt);
      const ImVec2 ts = ImGui::CalcTextSize(lb.c_str());
      float lx = x - ts.x * 0.5f;
      lx = gl::clampSafe(lx, P.p0.x - 4 * sc, P.p1.x - ts.x);
      dl->AddText(ImVec2(std::round(lx), std::round(bot + 6 * sc)), txt, lb.c_str());
    }
    ImGui::PopFont();
  }
  // Column peaks (cached per IR / width).
  const int cols = static_cast<int>(w);
  const int used = std::max(1, static_cast<int>(w * len / avail));
  if (u.cached != v.ir.get() || u.cachedW != cols) {
    u.cached = v.ir.get();
    u.cachedW = cols;
    u.colL.assign(static_cast<size_t>(used), 0.f);
    u.colR.assign(static_cast<size_t>(used), 0.f);
    size_t nf = ir.frames();
    for (int c = 0; c < used; ++c) {
      size_t a0 = static_cast<size_t>(static_cast<double>(c) / used * nf), a1 = std::max(a0 + 1, static_cast<size_t>(static_cast<double>(c + 1) / used * nf));
      float ml = 0, mr = 0;
      for (size_t i = a0; i < a1 && i < nf; ++i) {
        ml = std::max(ml, std::fabs(ir.left[i]));
        mr = std::max(mr, std::fabs(ir.right[i]));
      }
      u.colL[static_cast<size_t>(c)] = ml;
      u.colR[static_cast<size_t>(c)] = mr;
    }
  }
  float gmax = 1e-9f;
  for (size_t c = 0; c < u.colL.size(); ++c) gmax = std::max({gmax, u.colL[c], u.colR[c]});
  const float gap = 4 * sc, laneH = (bot - top - gap) * 0.5f;
  ImGui::PushFont(a.fontMonoBold, fs);
  for (int lane = 0; lane < 2; ++lane) {
    const std::vector<float>& col = lane ? u.colR : u.colL;
    const float mid = top + laneH * 0.5f + lane * (laneH + gap), half = laneH * 0.5f - 1;
    dl->AddLine(ImVec2(P.p0.x, mid), ImVec2(P.p1.x, mid), gridS, 1.0f);
    std::vector<ImVec2> upper, lower;
    const size_t step = std::max<size_t>(1, col.size() / 600);
    for (size_t c = 0; c < col.size(); c += step) {
      const double nrm = col[c] / gmax;
      const double hgt = u.db ? std::clamp((20 * std::log10(std::max(1e-6, nrm)) + 60) / 60, 0.0, 1.0) : nrm;
      const float x = P.p0.x + static_cast<float>(c) + 0.5f, d = static_cast<float>(hgt) * half;
      upper.push_back(ImVec2(x, mid - d));
      lower.push_back(ImVec2(x, mid + d));
    }
    fillToBase(dl, upper, mid, wave, 0.55f, 0.18f);
    fillToBase(dl, lower, mid, wave, 0.55f, 0.18f);
    if (upper.size() >= 2) {
      dl->AddPolyline(upper.data(), static_cast<int>(upper.size()), theme::withAlpha(wave, 0.85f), 0, 1.0f);
      dl->AddPolyline(lower.data(), static_cast<int>(lower.size()), theme::withAlpha(wave, 0.85f), 0, 1.0f);
    }
    dl->AddText(ImVec2(std::round(P.p0.x - 12 * sc), std::round(mid - fs * 0.6f)), txt, lane ? "R" : "L");
  }
  ImGui::PopFont();
  // Region beyond the length.
  if (P.X(len) < P.p1.x - 1) {
    const float xl = P.X(len);
    dl->AddRectFilled(ImVec2(xl, top), ImVec2(P.p1.x, bot), theme::withAlpha(K.graphBg, 0.70f));
    for (float x = xl - (bot - top); x < P.p1.x; x += 7 * sc)  // hatching
      dl->AddLine(ImVec2(std::max(x, xl), top + std::max(0.0f, xl - x)), ImVec2(std::min(x + (bot - top), P.p1.x), bot - std::max(0.0f, x + (bot - top) - P.p1.x)),
                  theme::withAlpha(grid, 0.6f), 1.0f);
  }
  // Fade / tighten shape over the IR (0..1 scale).
  const double fin = val(st, CvFadeIn) * 0.001, fout = val(st, CvFadeOut) * len, tight = val(st, CvTighten) * 9.0;
  std::vector<ImVec2> env;
  {
    for (int i = 0; i <= 160; ++i) {
      double tt = len * i / 160.0, g = 1.0;
      if (fin > 1e-4 && tt < fin) g *= 0.5 - 0.5 * std::cos(kPiD * tt / fin);
      if (fout > 1e-4 && len - tt < fout) g *= 0.5 - 0.5 * std::cos(kPiD * (len - tt) / fout);
      if (tight > 0) g *= std::exp(-tight * tt / len);
      env.push_back(ImVec2(P.X(tt), bot - static_cast<float>(g) * (bot - top)));
    }
    dl->AddPolyline(env.data(), static_cast<int>(env.size()), theme::withAlpha(handleCol, 0.75f), 0, 1.4f * sc);
  }
  // Tempo-synced length marker.
  if (val(st, CvSync) >= 0.5f) {
    double sec = kConvSyncBeats[std::clamp(static_cast<int>(val(st, CvSyncLen) + 0.5f), 0, 6)] * 60.0 / a.doc.song().tempo;
    if (sec < avail) {
      float x = P.X(sec);
      for (float y = top; y < bot; y += 6 * sc) dl->AddLine(ImVec2(x, y), ImVec2(x, y + 3 * sc), K.select, 1.5f);
      ImGui::PushFont(a.fontMono, fs);
      // Right of its line, or left of it where the right has no room: the graph's end, the length line, a fade handle or
      // the fade curve; at the foot of the line when both sides are taken. On a plain field in the graph's own colour, so the waveform does not run through the word.
      const char* tag = i18n::tr("tempo");
      const ImVec2 ts = ImGui::CalcTextSize(tag);
      const float pad = 2 * sc, right = x + 4 * sc, left = x - 4 * sc - ts.x, high = top + 2 * sc, low = bot - 2 * sc - ts.y;
      const auto inside = [&](float tx) { return tx >= P.p0.x && tx + ts.x <= P.p1.x; };
      const auto free = [&](float tx, float ty) {
        const float a0 = tx - pad, a1 = tx + ts.x + pad;
        const auto meets = [&](float at, float half) { return at + half > a0 && at - half < a1; };
        if (!inside(tx) || meets(P.X(len), sc)) return false;
        if (ty == high && (meets(P.X(std::min(fin, len)), 5 * sc) || meets(P.X(len - fout), 5 * sc))) return false;
        return std::none_of(env.begin(), env.end(), [&](const ImVec2& q) { return q.x > a0 && q.x < a1 && q.y > ty && q.y < ty + ts.y; });
      };
      ImVec2 at(inside(right) ? right : left, high);
      for (const ImVec2& c : {ImVec2(right, high), ImVec2(left, high), ImVec2(left, low), ImVec2(right, low)})
        if (free(c.x, c.y)) {
          at = c;
          break;
        }
      const float tx = std::round(at.x), ty = std::round(at.y);
      dl->AddRectFilled(ImVec2(tx - pad, ty), ImVec2(tx + ts.x + pad, ty + ts.y), K.graphBg);
      dl->AddText(ImVec2(tx, ty), K.select, tag);
      ImGui::PopFont();
    }
  }
  ImGuiIO& io = ImGui::GetIO();
  const ImVec2 m = io.MousePos;
  // IR amplitude envelope points (0.5 = unity). The reference build always applies them.
  const bool envEdit = val(st, CvEnvOn) >= 0.5f || ref;
  ConvData cd = parseConvData(st.data);
  std::vector<EnvPoint> pts = cd.env;
  // K-62: an FL state's envelope spans the whole source: the points show where they act.
  const double envScale = cd.envFit && !pts.empty() && pts.back().t > 0 && v.rawSeconds > 0 ? v.rawSeconds / pts.back().t : 1.0;
  for (EnvPoint& q : pts) q.t *= envScale;
  const int envHot = envEdit && (ImGui::IsItemHovered() || ImGui::IsItemActive()) ? hitPoint(P, pts.empty() ? std::vector<EnvPoint>{EnvPoint{0, 0.5, 0, 0}, EnvPoint{avail, 0.5, 0, 0}} : pts, m, hitR) : -1;
  // Trim handles: 0 fade-in end, 1 fade-out start, 2 length.
  const ImVec2 hs[3] = {ImVec2(P.X(std::min(fin, len)), top), ImVec2(P.X(len - fout), top), ImVec2(P.X(len), top + (bot - top) * 0.5f)};
  int hover = -1;
  if ((ImGui::IsItemHovered() || ImGui::IsItemActive()) && envHot < 0 && u.env.drag < 0 && u.env.bend < 0)
    for (int i = 0; i < 3; ++i)
      if (std::fabs(m.x - hs[i].x) < hitR && (i == 2 ? (m.y > top - hitR && m.y < bot + hitR) : std::fabs(m.y - hs[i].y) < hitR * 1.4f)) hover = i;
  if (ImGui::IsItemActivated() && hover >= 0) {
    u.drag = hover;
    u.grab = hs[hover].x - m.x;
  }
  if (ImGui::IsItemActive() && u.drag >= 0) {
    const double tt = P.T(m.x + u.grab);
    if (u.drag == 0) dragParam(a, t, CvFadeIn, std::clamp(tt * 1000.0, 0.0, 500.0));
    if (u.drag == 1) dragParam(a, t, CvFadeOut, std::clamp((len - tt) / len, 0.0, 1.0));
    if (u.drag == 2) dragParam(a, t, CvLength, std::clamp(tt, 0.02, 60.0));
  }
  if (u.drag >= 0 && (!ImGui::IsItemActive() || !io.MouseDown[0])) {
    u.drag = -1;
    a.doc.endGesture();
  }
  PtHover h;
  if (envEdit) {
    PtSpec c;
    const int mode = curveModeShown(cd.envMode, cd.env);
    c.pl = P, c.hitR = hitR, c.ref = ref, c.smooth = curveSmooth(mode), c.flat = 0.5, c.key = gestureKey(t, 0xC0E1), c.what = "edit impulse envelope";
    c.unity = i18n::tr("Set to unity");
    // A press on a trim handle belongs to the handle (not a new point).
    if (u.drag < 0) {
      h = editPoints(a, u.env, c, pts, [&](const std::vector<EnvPoint>& np, const std::string& lbl, uint64_t key) {
        PluginState ns = st;
        ConvData nd = parseConvData(st.data);
        nd.env = np;
        for (EnvPoint& q : nd.env) q.t /= envScale;
        nd.envMode = mode;  // a new curve keeps the Smooth it was shown with
        ns.data = formatConvData(nd);
        setPluginState(a, t, ns, lbl, key);
      });
    } else if (pts.empty()) {
      pts = {EnvPoint{0, 0.5, 0, 0}, EnvPoint{avail, 0.5, 0, 0}};
      h.flat = true;
    }
    // Curve, unity line, points.
    const std::vector<double> cv = sampleCurve(ref, c.smooth, h.flat ? std::vector<EnvPoint>{} : pts, avail, 240, 0.5);
    std::vector<ImVec2> line;
    for (size_t i = 0; i < cv.size(); ++i) line.push_back(ImVec2(P.X(avail * static_cast<double>(i) / 240.0), P.Y(cv[i])));
    for (float x = P.p0.x; x < P.p1.x; x += 8 * sc) dl->AddLine(ImVec2(x, P.Y(0.5)), ImVec2(std::min(x + 4 * sc, P.p1.x), P.Y(0.5)), theme::withAlpha(envCol, 0.35f), 1.0f);
    glowLine(dl, line, envCol, 1.8f * sc);
    segmentGlow(dl, P, pts, u.env.bend > 0 ? u.env.bend : h.bend, ref, envCol, sc);
    drawPoints(dl, P, pts, u.env, h, envCol, sc);
    publishPoints("conv.env", P, pts, h.flat, u.env, h);
  } else {
    pui::devPointsSet("conv.env", pui::DevPoints{});
  }
  // Trim handles on top.
  static const char* names[3] = {i18n::N_("Fade in"), i18n::N_("Fade out"), i18n::N_("Length")};
  for (int i = 0; i < 3; ++i) {
    const bool hot = hover == i || u.drag == i;
    if (i == 2) {
      dl->AddLine(ImVec2(hs[i].x, top), ImVec2(hs[i].x, bot), hot ? K.text : theme::withAlpha(K.text, 0.6f), hot ? 2.0f * sc : 1.0f * sc);
      if (hot) dl->AddRectFilled(ImVec2(hs[i].x - 7 * sc, hs[i].y - 14 * sc), ImVec2(hs[i].x + 7 * sc, hs[i].y + 14 * sc), theme::withAlpha(K.text, 0.15f), 4 * sc);
      skin::handleFace(dl, ImVec2(hs[i].x - 4 * sc, hs[i].y - 11 * sc), ImVec2(hs[i].x + 4 * sc, hs[i].y + 11 * sc), hot ? skin::lighten(K.text, 0.2f) : K.textDim, 2 * sc);
    } else {
      if (hot) dl->AddCircleFilled(hs[i], 11 * sc, theme::withAlpha(K.text, 0.15f), 24);
      skin::handleFace(dl, ImVec2(hs[i].x - 5 * sc, hs[i].y - 5 * sc), ImVec2(hs[i].x + 5 * sc, hs[i].y + 5 * sc), hot ? skin::lighten(K.text, 0.2f) : K.textDim, 2 * sc);
    }
    if (hot) {
      const int pk = i == 0 ? CvFadeIn : i == 1 ? CvFadeOut : CvLength;
      a.setHint(std::string(i18n::tr(names[i])) + "   " + i18n::tr("(drag to trim the impulse)"));
      readout(a, dl, ImVec2(hs[i].x, hs[i].y), std::string(i18n::tr(names[i])) + "  " + fmt(a, t, pk), r0, r1, K, fs, K.text);
    }
  }
  // Readouts: the point under the pointer / being dragged, else the crosshair.
  if (envEdit) {
    const int ri = u.env.drag >= 0 ? u.env.drag : h.hot;
    if (ri >= 0 && ri < static_cast<int>(pts.size())) {
      const EnvPoint& q = pts[static_cast<size_t>(ri)];
      char b[96];
      std::snprintf(b, sizeof b, "%s  %.0f%%  %s", secText(q.t).c_str(), q.v * 200.0, dbText(20 * std::log10(std::max(1e-6, 2.0 * q.v))).c_str());
      readout(a, dl, P.at(q), b, ImVec2(P.p0.x, r0.y), r1, K, fs, envCol);
    } else if (u.env.bend > 0 || h.bend > 0) {
      const int bi = u.env.bend > 0 ? u.env.bend : h.bend;
      if (bi < static_cast<int>(pts.size())) {
        char b[48];
        std::snprintf(b, sizeof b, "%s %+.2f", i18n::tr("bend"), pts[static_cast<size_t>(bi)].k);
        readout(a, dl, m, b, ImVec2(P.p0.x, r0.y), r1, K, fs, envCol);
      }
    }
    if ((ImGui::IsItemHovered() || ri >= 0) && !(io.KeyAlt && curveSmooth(curveModeShown(cd.envMode, cd.env))))
      a.setHint(curveSmooth(curveModeShown(cd.envMode, cd.env))
                    ? i18n::tr("IR envelope (smooth): click adds a point, drag moves it (Shift: fine), double-click deletes, right-click: menu; STRAIGHT for bendable segments")
                    : i18n::tr("IR envelope: click adds a point, drag moves it (Shift: fine), double-click deletes, right-click: menu, Alt-drag bends a segment"));
  }
  if (ImGui::IsItemHovered() && !ImGui::IsItemActive() && hover < 0 && h.hot < 0 && h.bend < 0 && m.x >= P.p0.x && m.x <= P.p1.x && m.y >= top && m.y <= bot) {
    dl->AddLine(ImVec2(std::round(m.x) + 0.5f, top), ImVec2(std::round(m.x) + 0.5f, bot), theme::withAlpha(txt, 0.45f), 1.0f);
    std::string s = secText(P.T(m.x));
    if (envEdit) {
      dl->AddLine(ImVec2(P.p0.x, std::round(m.y) + 0.5f), ImVec2(P.p1.x, std::round(m.y) + 0.5f), theme::withAlpha(txt, 0.25f), 1.0f);
      char b[32];
      std::snprintf(b, sizeof b, "  %.0f%%", P.V(m.y) * 200.0);
      s += b;
    }
    readout(a, dl, m, s, ImVec2(P.p0.x, r0.y), r1, K, fs, txt);
  }
  // Level axis (envelope): x2 / unity / 0.
  if (envEdit) {
    ImGui::PushFont(a.fontMono, fs);
    const char* lv[3] = {"200%", "100%", "0"};
    for (int i = 0; i < 3; ++i) {
      const float y = P.Y(1.0 - i * 0.5);
      const ImVec2 ts = ImGui::CalcTextSize(lv[i]);
      dl->AddText(ImVec2(std::round(r0.x + 6 * sc), std::round(gl::clampSafe(y - ts.y * 0.5f, r0.y + 2, r1.y - ts.y - 2))), theme::withAlpha(envCol, 0.8f), lv[i]);
    }
    ImGui::PopFont();
  }
  dl->PopClipRect();
  if (dropping || fileDragActive()) dl->AddRect(r0, r1, theme::withAlpha(K.select, dropping ? 0.9f : 0.45f), 5 * sc, 0, 2.0f * sc);
}

// EQ curve applied to the impulse over the IR's spectrum (log frequency, dB).
void eqView(App& a, const PluginTarget& t, const PluginState& st, ConvUi& u, ImVec2 r0, ImVec2 r1, float sc, const skin::Skin& K) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const bool ref = refModel(st);
  const EqAxis ax{ref};
  IrView v = convolverIr(st);
  const float fs = std::clamp(9.5f * sc, 10.0f, 18.0f);
  Plot P;
  P.p0 = ImVec2(r0.x + 40 * sc, r0.y + 14 * sc);
  P.p1 = ImVec2(r1.x - 14 * sc, r1.y - 22 * sc);
  P.span = 1;
  const float hitR = std::max(8.0f, 9.0f * sc);
  ImGui::SetCursorScreenPos(ImVec2(P.p0.x - hitR, P.p0.y - hitR));
  ImGui::InvisibleButton("##eqplot", ImVec2(P.p1.x - P.p0.x + 2 * hitR, P.p1.y - P.p0.y + 2 * hitR));
  const bool dropping = irDropTarget(a, t);
  const ImU32 grid = K.graphGrid, gridS = K.graphGridStrong, txt = K.graphText, curveCol = K.fill;
  dl->PushClipRect(r0, r1, true);
  // Frequency grid: 1..9 per decade, decades stronger, labels at 1-2-5.
  ImGui::PushFont(a.fontMono, fs);
  for (double dec = 10; dec <= 10000; dec *= 10)
    for (int k = 1; k <= 9; ++k) {
      const double f = dec * k;
      if (f < 20 || f > 20000) continue;
      const float x = std::round(P.X(ax.x(f))) + 0.5f;
      dl->AddLine(ImVec2(x, P.p0.y), ImVec2(x, P.p1.y), k == 1 ? gridS : theme::withAlpha(grid, 0.7f), 1.0f);
    }
  float lastRight = -1e9f;  // a label that would touch the one before it is left out (the reference axis is tighter)
  for (double f : {20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0}) {
    const float x = P.X(ax.x(f));
    char b[16];
    std::snprintf(b, sizeof b, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000 : f);
    const ImVec2 ts = ImGui::CalcTextSize(b);
    dl->AddLine(ImVec2(std::round(x) + 0.5f, P.p1.y), ImVec2(std::round(x) + 0.5f, P.p1.y + 4 * sc), gridS, 1.0f);
    const float lx = std::round(gl::clampSafe(x - ts.x * 0.5f, P.p0.x - 6 * sc, P.p1.x - ts.x + 6 * sc));
    if (lx < lastRight + 6 * sc) continue;
    dl->AddText(ImVec2(lx, std::round(P.p1.y + 6 * sc)), txt, b);
    lastRight = lx + ts.x;
  }
  // Gain grid.
  const std::vector<int> dbs = ref ? std::vector<int>{12, 6, 0, -6, -12, -24} : std::vector<int>{18, 12, 6, 0, -6, -12, -18};
  for (int d : dbs) {
    const float y = std::round(P.Y(ax.v(d))) + 0.5f;
    dl->AddLine(ImVec2(P.p0.x, y), ImVec2(P.p1.x, y), d == 0 ? gridS : grid, d == 0 ? 1.5f : 1.0f);
    char b[16];
    std::snprintf(b, sizeof b, d == 0 ? "0" : "%+d", d);
    const ImVec2 ts = ImGui::CalcTextSize(b);
    dl->AddText(ImVec2(std::round(P.p0.x - ts.x - 8 * sc), std::round(gl::clampSafe(y - ts.y * 0.5f, r0.y + 2, r1.y - ts.y - 2))), d == 0 ? K.textDim : txt, b);
  }
  ImGui::PopFont();
  // IR magnitude spectrum (cached per IR and axis).
  constexpr int kBins = 240;
  if (v.ir && (u.specOf != v.ir.get() || u.specModel != (ref ? 1 : 0))) {
    u.specOf = v.ir.get();
    u.specModel = ref ? 1 : 0;
    constexpr int N = 16384;
    detail::Fft f;
    f.init(N);
    std::vector<float> buf(2 * N, 0.f);
    const Sample& ir = *v.ir;
    for (size_t i = 0; i < ir.frames() && i < static_cast<size_t>(N); ++i) buf[2 * i] = 0.5f * (ir.left[i] + ir.right[i]);
    f.run(buf.data(), false);
    u.specDb.assign(kBins, -120.f);
    for (int b = 0; b < kBins; ++b) {
      double fa = ax.hz(static_cast<double>(b) / kBins), fb = ax.hz((b + 1.0) / kBins);
      int ka = gl::clampSafe(static_cast<int>(fa * N / ir.sampleRate), 1, N / 2), kb = gl::clampSafe(static_cast<int>(fb * N / ir.sampleRate), ka + 1, N / 2 + 1);
      double e = 0;
      for (int k = ka; k < kb; ++k) e += static_cast<double>(buf[2 * k]) * buf[2 * k] + static_cast<double>(buf[2 * k + 1]) * buf[2 * k + 1];
      u.specDb[static_cast<size_t>(b)] = static_cast<float>(10 * std::log10(std::max(1e-20, e / (kb - ka))));
    }
  }
  if (v.ir && !u.specDb.empty()) {
    // Smoothed (about 1/8 octave) so it reads as a backdrop, not as a second curve.
    const int nb = static_cast<int>(u.specDb.size());
    std::vector<float> sm(u.specDb.size());
    for (int b = 0; b < nb; ++b) {
      double acc = 0, wsum = 0;
      for (int j = -4; j <= 4; ++j) {
        const double wj = 5.0 - std::abs(j);
        acc += wj * u.specDb[static_cast<size_t>(gl::clampSafe(b + j, 0, nb - 1))], wsum += wj;
      }
      sm[static_cast<size_t>(b)] = static_cast<float>(acc / wsum);
    }
    const float mx = *std::max_element(sm.begin(), sm.end());
    std::vector<ImVec2> sp;
    for (int b = 0; b < nb; ++b) {
      const double nrm = std::clamp((sm[static_cast<size_t>(b)] - mx + 60.0) / 60.0, 0.0, 1.0);
      sp.push_back(ImVec2(P.X((b + 0.5) / nb), P.p1.y - static_cast<float>(nrm) * (P.p1.y - P.p0.y) * 0.9f));
    }
    fillToBase(dl, sp, P.p1.y, K.accent2C(), 0.13f, 0.01f);
    dl->AddPolyline(sp.data(), static_cast<int>(sp.size()), theme::withAlpha(K.accent2C(), 0.28f), 0, 1.0f);
  }
  // Points.
  ConvData cd = parseConvData(st.data);
  std::vector<EnvPoint> pts = cd.eq;
  PtSpec c;
  const int mode = curveModeShown(cd.eqMode, cd.eq);
  c.pl = P, c.hitR = hitR, c.ref = ref, c.smooth = curveSmooth(mode), c.flat = 0.5, c.key = gestureKey(t, 0xC0E2), c.what = "edit impulse EQ";
  c.unity = i18n::tr("Set to 0 dB");
  const PtHover h = editPoints(a, u.eq, c, pts, [&](const std::vector<EnvPoint>& np, const std::string& lbl, uint64_t key) {
    PluginState ns = st;
    ConvData nd = parseConvData(st.data);
    nd.eq = np;
    nd.eqMode = mode;  // a new curve keeps the Smooth it was shown with
    ns.data = formatConvData(nd);
    setPluginState(a, t, ns, lbl, key);
  });
  // Curve: gradient fill to 0 dB, glow, line (dimmer while EQ MIX is low).
  const int nS = std::max(96, static_cast<int>((P.p1.x - P.p0.x) / 2));
  const std::vector<double> cv = sampleCurve(ref, c.smooth, h.flat ? std::vector<EnvPoint>{} : pts, 1.0, nS, 0.5);
  std::vector<ImVec2> line;
  for (int i = 0; i <= nS; ++i) line.push_back(ImVec2(P.X(static_cast<double>(i) / nS), P.Y(cv[static_cast<size_t>(i)])));
  const float mixA = 0.45f + 0.55f * std::clamp(val(st, CvEqMix), 0.0f, 1.0f);
  const ImU32 cc = theme::withAlpha(curveCol, mixA);
  fillToBase(dl, line, P.Y(0.5), curveCol, 0.42f * mixA, 0.05f);
  glowLine(dl, line, cc, 2.0f * sc);
  segmentGlow(dl, P, pts, u.eq.bend > 0 ? u.eq.bend : h.bend, ref, curveCol, sc);
  drawPoints(dl, P, pts, u.eq, h, curveCol, sc);
  publishPoints("conv.eq", P, pts, h.flat, u.eq, h);
  // Readouts.
  ImGuiIO& io = ImGui::GetIO();
  const ImVec2 m = io.MousePos;
  const int ri = u.eq.drag >= 0 ? u.eq.drag : h.hot;
  if (ri >= 0 && ri < static_cast<int>(pts.size())) {
    const EnvPoint& q = pts[static_cast<size_t>(ri)];
    std::string s = hzText(ax.hz(q.t)) + "  " + dbText(ax.db(q.v));
    if (q.k != 0 && !c.smooth) {
      char b[32];
      std::snprintf(b, sizeof b, "  %s %+.2f", i18n::tr("bend"), q.k);
      s += b;
    }
    // (K-539: readouts stay in the plot, clear of the axis labels at its left)
    readout(a, dl, P.at(q), s, ImVec2(P.p0.x, r0.y), r1, K, fs, curveCol);
  } else if (u.eq.bend > 0 || h.bend > 0) {
    const int bi = u.eq.bend > 0 ? u.eq.bend : h.bend;
    if (bi < static_cast<int>(pts.size())) {
      char b[48];
      std::snprintf(b, sizeof b, "%s %+.2f", i18n::tr("bend"), pts[static_cast<size_t>(bi)].k);
      readout(a, dl, m, b, ImVec2(P.p0.x, r0.y), r1, K, fs, curveCol);
    }
  } else if (ImGui::IsItemHovered() && !ImGui::IsItemActive() && m.x >= P.p0.x && m.x <= P.p1.x && m.y >= P.p0.y && m.y <= P.p1.y) {
    dl->AddLine(ImVec2(std::round(m.x) + 0.5f, P.p0.y), ImVec2(std::round(m.x) + 0.5f, P.p1.y), theme::withAlpha(txt, 0.45f), 1.0f);
    dl->AddLine(ImVec2(P.p0.x, std::round(m.y) + 0.5f), ImVec2(P.p1.x, std::round(m.y) + 0.5f), theme::withAlpha(txt, 0.25f), 1.0f);
    readout(a, dl, m, hzText(ax.hz(P.T(m.x))) + "  " + dbText(ax.db(P.V(m.y))), ImVec2(P.p0.x, r0.y), r1, K, fs, txt);
  }
  if (h.flat && u.eq.drag < 0) {
    ImGui::PushFont(a.fontMono, fs);
    const char* s = i18n::tr("Flat - click to add a point");
    const ImVec2 ts = ImGui::CalcTextSize(s);
    const ImVec2 at(std::round((P.p0.x + P.p1.x - ts.x) * 0.5f), std::round(P.Y(0.5) - ts.y - 8 * sc));
    dl->AddRectFilled(ImVec2(at.x - 4 * sc, at.y - sc), ImVec2(at.x + ts.x + 4 * sc, at.y + ts.y + sc), K.graphBg);  // the grid and the spectrum run behind it
    dl->AddText(at, theme::withAlpha(K.textDim, 0.8f), s);
    ImGui::PopFont();
  }
  if ((ImGui::IsItemHovered() || ri >= 0) && !(io.KeyAlt && c.smooth))
    a.setHint(c.smooth ? i18n::tr("IR equalizer (smooth): click adds a point, drag moves it (Shift: fine), double-click deletes, right-click: menu; STRAIGHT for bendable segments; EQ MIX blends it in")
                       : i18n::tr("IR equalizer: click adds a point, drag moves it (Shift: fine), double-click deletes, right-click: menu, Alt-drag bends a segment; EQ MIX blends it in"));
  dl->PopClipRect();
  if (dropping || fileDragActive()) dl->AddRect(r0, r1, theme::withAlpha(K.select, dropping ? 0.9f : 0.45f), 5 * sc, 0, 2.0f * sc);
}

// K-401 batch 12 (approved Option A, 920 x 580 design px): title band with the IR build model; the impulse
// (L / R waveform, trim and fade handles, tempo-length marker, the amplitude envelope's points) beside the
// IR spectrum with the EQ curve; Source and Time shape cards; IR filter and Output cards with the stereo
// paths drawn from the stereo mode. Both graphs are the IR build's own data (convolverIr, the curve
// evaluators the build uses). The skin of the two views comes from the theme (Dark and Light).
skin::Skin convViewSkin(const dusk::Canvas& cv) {
  skin::Skin s;
  s.graphBg = cv.c.wellBg;
  s.graphGrid = cv.c.gridSub;
  s.graphGridStrong = cv.c.gridLine;
  s.graphText = cv.c.textDim;
  s.text = cv.c.text;
  s.textDim = cv.c.textDim;
  s.select = cv.c.accent;
  s.fill = theme::litRole(theme::role::kLoop);
  s.accent2 = theme::litRole(theme::role::kPaint);
  s.lcdBg = cv.c.fieldBg;
  s.panelLo = cv.c.raisedTop;
  return s;
}

// J-106: one button switches a curve between Smooth (lit: through every point, no corners) and Straight
// (segments, Alt-drag bends them). One click = one undo step; points and tensions are kept. `dev`
// publishes its rectangle as "conv.curvemode" (the curve in focus).
void curveModeButton(App& a, const PluginTarget& t, const PluginState& st, bool eq, const dusk::Canvas& cv, float x, float y, ImU32 col,
                     bool dev) {
  const ConvData cd = parseConvData(st.data);
  const bool smooth = curveSmooth(curveModeShown(eq ? cd.eqMode : cd.envMode, eq ? cd.eq : cd.env));
  ImGui::PushID(eq ? "eqmode" : "envmode");
  if (duskx::actionButton(a, cv, "##curvemode", x, y, 84, 20, smooth ? C_("curve shape", "Smooth") : i18n::N_("Straight"), smooth, col,
                          smooth ? i18n::N_("Smooth curve: passes through every point with no corners. Click for straight segments (Alt-drag bends them)")
                                 : i18n::N_("Straight segments (Alt-drag bends one). Click for a smooth curve through every point"))) {
    PluginState ns = st;
    ConvData nd = cd;
    (eq ? nd.eqMode : nd.envMode) = smooth ? CurveStraight : CurveSmooth;
    ns.data = formatConvData(nd);
    a.doc.endGesture();
    setPluginState(a, t, ns, smooth ? "straight curve" : "smooth curve");
    a.doc.endGesture();
  }
  if (a11ytree::collecting()) {  // K-475 A8c: a toggle (it reads Smooth / Straight)
    a11ytree::node(a11y::Role::Toggle, i18n::tr("Smooth curve"));
    if (smooth) a11ytree::states(a11y::state::Pressed);
  }
  if (dev) {  // dev / test hook: the button's rectangle; its one point reads x = v = 1 for Smooth, 0 for Straight
    pui::DevPoints d;
    d.x0 = ImGui::GetItemRectMin().x, d.y0 = ImGui::GetItemRectMin().y, d.x1 = ImGui::GetItemRectMax().x, d.y1 = ImGui::GetItemRectMax().y;
    d.pts.push_back({smooth ? 1.0 : 0.0, smooth ? 1.0 : 0.0, 0.0});
    pui::devPointsSet("conv.curvemode", d);
  }
  ImGui::PopID();
}

// The signal paths of the stereo mode (CvStereo): Stereo L>L and R>R, True stereo all four, Mono the sum.
void stereoPaths(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, int mode, ImU32 col) {
  const auto& C = cv.c;
  const float xl = p0.x + cv.d(16.0f), xr = p1.x - cv.d(16.0f), yt = p0.y + cv.d(12.0f), yb = p1.y - cv.d(12.0f);
  const float r = cv.d(6.0f);
  auto node = [&](ImVec2 c, const char* s) {
    cv.dl->AddCircleFilled(c, r, C.fieldBg, 16);
    cv.dl->AddCircle(c, r, col, 16, 1.2f);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), C.text, s);
    ImGui::PopFont();
  };
  const ImVec2 il(xl, yt), ir(xl, yb), ol(xr, yt), orr(xr, yb);
  if (mode == 2) {  // mono: both inputs summed into one path, out to both sides
    const ImVec2 m((xl + xr) * 0.5f, (yt + yb) * 0.5f);
    for (ImVec2 q : {il, ir}) cv.dl->AddLine(ImVec2(q.x + r, q.y), m, col, 1.5f);
    for (ImVec2 q : {ol, orr}) cv.dl->AddLine(m, ImVec2(q.x - r, q.y), col, 1.5f);
    cv.dl->AddCircleFilled(m, cv.d(3.0f), col, 12);
  } else {
    cv.dl->AddLine(ImVec2(il.x + r, il.y), ImVec2(ol.x - r, ol.y), col, 1.5f);
    cv.dl->AddLine(ImVec2(ir.x + r, ir.y), ImVec2(orr.x - r, orr.y), col, 1.5f);
    if (mode == 1) {
      dusk::dashedLine(cv.dl, ImVec2(il.x + r, il.y), ImVec2(orr.x - r, orr.y), col, cv.d(3.0f), cv.d(3.0f), 1.2f);
      dusk::dashedLine(cv.dl, ImVec2(ir.x + r, ir.y), ImVec2(ol.x - r, ol.y), col, cv.d(3.0f), cv.d(3.0f), 1.2f);
    }
  }
  node(il, "L"), node(ir, "R"), node(ol, "L"), node(orr, "R");
}

// B2: the IR build model on the plugin header row.
pui::HeaderParts convolverHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row().choice(a, t, CvModel, i18n::N_("IR build"), i18n::N_("IR build: the editing chain or the reference")).into(p);
  return p;
}
const pui::HeaderPartsReg kConvolverHeader("gl.convolver", convolverHeader);

void editorConvolver(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ConvUi& u = convUi[t.key()];
  constexpr float kW = 920, kH = 580;
  ImGui::PushID("conv");
  // B2: under the plugin header the IR build switch is on its row (convolverHeader) and the band is left out;
  // drawn alone (a device chain card) the editor keeps its band with the switch.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.convolver", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const skin::Skin K = convViewSkin(cv);
  const ImU32 amber = C.hot, cyan = theme::litRole(theme::role::kPaint), lime = theme::litRole(theme::role::kLoop),
              violet = theme::litRole(theme::role::kStamp), rose = theme::litRole(theme::role::kMute);
  const bool file = static_cast<int>(val(st, CvSource) + 0.5f) == SrcFile;
  const bool ref = refModel(st);
  const ConvData cd = parseConvData(st.data);
  IrView v = convolverIr(st);

  // ---- title band: the wordmark, the IR build model at the right
  duskx::titleBand(a, cv, "gl.convolver", 0, 0, kW, hdr ? 0 : 260);
  if (!hdr) {
    static const char* kModel[2] = {"Editing chain", "Reference"};
    duskx::tag(cv, 674, 15, i18n::tr("IR BUILD"), C.textDim, true);
    duskx::segSwitchTone(a, t, cv, CvModel, 682, 8, 230, 24, kModel, 2, amber, 9.8f);
  }

  // ---- the impulse (x 8..596, y 46..300)
  {
    const float x = 8, y = 46, w = 588, h = 254;
    dusk::card(cv, x, y, w, h, !u.eqTab);
    dusk::cardStripe(cv, x, y, w, amber);
    std::string right;
    if (v.ir) {
      char b[96];
      std::snprintf(b, sizeof b, "%s  \xC2\xB7  %.0f kHz  \xC2\xB7  %s", secText(static_cast<double>(v.ir->frames()) / v.ir->sampleRate).c_str(),
                    v.ir->sampleRate / 1000.0, v.paths == 4 ? i18n::tr("4 paths") : i18n::tr("2 paths"));
      right = b;
    }
    duskx::cardHead(cv, x + 12, y + 12, 300, "Impulse response");
    const bool envEdit = val(st, CvEnvOn) >= 0.5f || ref;
    float bx = x + w - 12;
    bx -= 56;
    if (duskx::actionButton(a, cv, "##irdb", bx, y + 10, 56, 20, u.db ? "dB" : i18n::N_("Linear"), u.db, cyan, "Impulse display: dB or linear amplitude"))
      u.db = !u.db;
    if (a11ytree::collecting()) {  // K-475 A8c: a toggle (it reads dB / Linear)
      a11ytree::node(a11y::Role::Toggle, i18n::tr("Impulse in dB"));
      if (u.db) a11ytree::states(a11y::state::Pressed);
    }
    if (envEdit) {
      bx -= 92;
      curveModeButton(a, t, st, false, cv, bx, y + 10, amber, !u.eqTab);
    }
    duskx::tag(cv, bx - 10, y + 14, right.c_str(), C.textDim, true);
    auto [r0, r1] = dusk::well(cv, x + 10, y + 36, w - 20, h - 46);
    irView(a, t, st, u, r0, r1, cv.s, K, amber);
    if (ImGui::IsItemActivated()) u.eqTab = false;
  }
  // ---- IR spectrum and the EQ curve (x 604..912)
  {
    const float x = 604, y = 46, w = 308, h = 254;
    dusk::card(cv, x, y, w, h, u.eqTab);
    dusk::cardStripe(cv, x, y, w, lime);
    duskx::cardHead(cv, x + 12, y + 12, 180, "IR equalizer");
    {  // the heading focuses the EQ (the curve-mode hook follows the curve in focus); dev / test hook "conv.tabeq"
      ImGui::SetCursorScreenPos(cv.p(x + 8, y + 8));
      if (ImGui::InvisibleButton("##tabeq", cv.sz(110, 24))) u.eqTab = true;
      if (a11ytree::collecting()) {  // K-475 A8c: the heading picks the curve the mode switch follows
        a11ytree::node(a11y::Role::Tab, i18n::tr("IR equalizer"));
        if (u.eqTab) a11ytree::states(a11y::state::Selected);
      }
      if (ImGui::IsItemHovered()) a.setHint(i18n::tr("IR equalizer: the EQ curve applied to the impulse over its spectrum"));
      pui::DevPoints d;
      d.x0 = ImGui::GetItemRectMin().x, d.y0 = ImGui::GetItemRectMin().y, d.x1 = ImGui::GetItemRectMax().x, d.y1 = ImGui::GetItemRectMax().y;
      pui::devPointsSet("conv.tabeq", d);
    }
    curveModeButton(a, t, st, true, cv, x + w - 96, y + 10, lime, u.eqTab);
    auto [r0, r1] = dusk::well(cv, x + 10, y + 36, w - 20, h - 46);
    eqView(a, t, st, u, r0, r1, cv.s, K);
    if (ImGui::IsItemActivated()) u.eqTab = true;
  }

  // ---- source and generated space (x 8..428, y 308..444; rows 2 and 3 share the column edge)
  {
    const float x = 8, y = 308, w = 420, h = 136;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, cyan);
    static const char* const kSpaces[] = {i18n::N_("File"), i18n::N_("Room"), i18n::N_("Hall"), i18n::N_("Plate"), i18n::N_("Spring"), i18n::N_("Chamber"),
                                          i18n::N_("Cabinet"), i18n::N_("Gated"), C_("impulse", "Reverse")};  // K-545
    const size_t space = static_cast<size_t>(gl::clampSafe(static_cast<int>(val(st, CvSource) + 0.5f), 0, static_cast<int>(std::size(kSpaces)) - 1));
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Source", i18n::tr(kSpaces[space]), cyan);
    duskx::comboFieldCompact(a, t, cv, CvSource, x + 12, y + 34, 108, 24, nullptr, cyan, 9.8f, kSpaces, true);
    if (duskx::actionButton(a, cv, "##loadir", x + 128, y + 34, 54, 24, "Load...", false, cyan,
                            "Load a WAV / FLAC / MP3 impulse response (or drop a file on the impulse view)"))
      openIrDialog(a, t, cd.path);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Load impulse response"));  // K-475 A8c (it reads Load...)
    if (duskx::actionButton(a, cv, "##urlir", x + 190, y + 34, 42, 24, "URL", false, cyan,
                            "Import from URL: a web link's audio as the impulse response"))  // K-443
      urlimportui::openForPlugin(a, t, 0);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("From URL..."));  // K-475 A8c (it reads URL)
    {  // drop zone: a browser file loads as the impulse; a click browses
      const ImVec2 z0 = cv.p(x + 12, y + 66), z1 = cv.p(x + 232, y + 92);
      ImGui::SetCursorScreenPos(z0);
      const bool clicked = ImGui::InvisibleButton("##irdrop", ImVec2(z1.x - z0.x, z1.y - z0.y));
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Impulse response file"), cd.path.empty() ? std::string() : fs::path(cd.path).filename().string());  // K-475 A8c
      const bool hov = ImGui::IsItemHovered();
      const bool over = irDropTarget(a, t);
      if (clicked) openIrDialog(a, t, cd.path);
      const bool drag = fileDragActive();
      cv.dl->AddRectFilled(z0, z1, over ? theme::mix(C.fieldBg, cyan, 0.18f) : C.fieldBg, cv.d(3.5f));
      const ImU32 edge = over ? cyan : drag ? theme::withAlpha(cyan, 0.7f) : hov ? C.textDim : C.fieldBorder;
      dusk::dashedLine(cv.dl, ImVec2(z0.x + cv.d(3), z0.y + 0.5f), ImVec2(z1.x - cv.d(3), z0.y + 0.5f), edge, cv.d(3.5f), cv.d(3.0f));
      dusk::dashedLine(cv.dl, ImVec2(z0.x + cv.d(3), z1.y - 0.5f), ImVec2(z1.x - cv.d(3), z1.y - 0.5f), edge, cv.d(3.5f), cv.d(3.0f));
      const ImVec2 g0 = cv.p(x + 20, y + 72), g1 = cv.p(x + 29, y + 86);  // file glyph
      cv.dl->AddRect(g0, g1, file ? C.text : C.textDim, 1.5f, 0, 1.0f);
      cv.dl->AddLine(ImVec2(g0.x + cv.d(2), (g0.y + g1.y) * 0.5f), ImVec2(g1.x - cv.d(2), (g0.y + g1.y) * 0.5f), file ? C.text : C.textDim, 1.0f);
      const std::string s = over || drag ? std::string(i18n::tr("Drop to load the impulse"))
                            : !cd.path.empty() ? fs::path(cd.path).filename().string()
                                               : std::string(i18n::tr("Drop an audio file or click"));
      ImGui::PushFont(app().fontMono, cv.font(9.4f));
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.4f), ImVec2(cv.p(x + 36, 0).x, theme::textTop(ImGui::GetFont(), cv.font(9.4f), z0.y, z1.y - z0.y)),
                          z1.x - cv.p(x + 40, 0).x, file && !cd.path.empty() && !over ? C.text : C.textDim, s.c_str());
      ImGui::PopFont();
      if (hov) a.setHint(cd.path.empty() ? i18n::tr("Click to load an impulse response, or drop an audio file here") : cd.path.c_str());
    }
    duskx::toggleTone(a, t, cv, CvNormalize, x + 12, y + 100, 106, 24, i18n::tr("Normalize"), true, lime, 9.8f);
    duskx::toggleTone(a, t, cv, CvReverse, x + 126, y + 100, 106, 24, i18n::tr("Reverse"), true, rose, 9.8f);
    cv.dl->AddLine(cv.p(x + 244, y + 36), cv.p(x + 244, y + 124), C.cardBorder, 1.0f);
    duskx::knobCompact(a, t, cv, CvSize, x + 292, y + 42, 34, i18n::tr("Space size"), 64, cyan, false, file);
    duskx::knobCompact(a, t, cv, CvTone, x + 364, y + 42, 34, i18n::tr("Space tone"), 64, cyan, false, file);
    if (file) duskx::tag(cv, x + 400, y + 112, i18n::tr("generated spaces only"), C.textDim, true);
  }
  // ---- time shape, envelope and stretch (x 436..912)
  {
    const float x = 436, y = 308, w = 476, h = 136;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, amber);
    char b[64];
    std::snprintf(b, sizeof b, "%s  \xC2\xB7  %.2fx", fmt(a, t, CvLength).c_str(), static_cast<double>(val(st, CvStretch)));
    duskx::cardHead(cv, x + 12, y + 12, 326, "Time shape", b, amber);
    struct Kn {
      int k;
      const char* l;
    };
    const Kn ks[6] = {{CvStart, i18n::N_("IR start")}, {CvLength, i18n::N_("IR length")}, {CvStretch, C_("short label", "Stretch")},
                      {CvFadeIn, C_("short label", "Fade in")}, {CvFadeOut, C_("short label", "Fade out")}, {CvTighten, i18n::N_("Tighten")}};
    const char* names[6];
    for (int i = 0; i < 6; ++i) names[i] = ks[i].l;
    const auto cells = dusk::cellsByName(cv, names, x + 10.0f, 56.0f, nullptr, 9.8f, 6.0f, true);  // K-545: a long name takes room from the short ones
    for (int i = 0; i < 6; ++i) {
      const dusk::NamedCell& c = cells[static_cast<size_t>(i)];
      duskx::knobCompact(a, t, cv, ks[i].k, c.cx(), y + 42, 34, i18n::tr(ks[i].l), c.w, i == 5 ? rose : amber, i == 1);
    }
    cv.dl->AddLine(cv.p(x + 350, y + 32), cv.p(x + 350, y + 124), C.cardBorder, 1.0f);
    duskx::toggleTone(a, t, cv, CvEnvOn, x + 358, y + 32, 108, 20, i18n::tr(C_("short label", "IR envelope")), true, amber, 9.6f);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Apply the impulse amplitude envelope (edit its points on the impulse view)"));
    duskx::toggleTone(a, t, cv, CvSync, x + 358, y + 56, 108, 20, i18n::tr("Tempo length"), false, amber, 9.6f);
    duskx::comboFieldCompact(a, t, cv, CvSyncLen, x + 358, y + 80, 108, 20, i18n::tr("Sync"), val(st, CvSync) >= 0.5f ? amber : C.textDim, 9.6f, nullptr, true);
    // four 20 px rows on a 24 px pitch: the last ends 12 px above the card's bottom, as the head sits 12 px below its top
    static const char* kSm[2] = {"Resample", "Keep pitch"};
    duskx::segSwitchTone(a, t, cv, CvStretchMode, x + 358, y + 104, 108, 20, kSm, 2, cyan, 9.0f);
  }

  // ---- IR filter and character (x 8..428, y 452..572)
  {
    const float x = 8, y = 452, w = 420, h = 120;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, violet);
    char b[64];
    std::snprintf(b, sizeof b, "%s - %s", fmt(a, t, CvLowCut).c_str(), fmt(a, t, CvHighCut).c_str());
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "IR filter", b, violet);
    duskx::knobCompact(a, t, cv, CvLowCut, x + 40, y + 38, 34, i18n::tr("Low cut"), 62, violet);
    duskx::knobCompact(a, t, cv, CvHighCut, x + 104, y + 38, 34, i18n::tr("High cut"), 62, violet);
    duskx::knobCompact(a, t, cv, CvEqMix, x + 168, y + 38, 34, i18n::tr("EQ mix"), 62, lime);
    duskx::knobCompact(a, t, cv, CvSelfConv, x + 232, y + 38, 34, i18n::tr("Self-conv"), 62, cyan);
    cv.dl->AddLine(cv.p(x + 276, y + 36), cv.p(x + 276, y + 110), C.cardBorder, 1.0f);
    duskx::tag(cv, x + 288, y + 40, i18n::tr("REPORTED LATENCY"), C.textDim);
    duskx::valueBarCompact(a, t, cv, CvLatency, x + 288, y + 56, 120, 24, "", violet, 9.8f);
    duskx::tag(cv, x + 288, y + 88, i18n::tr("samples, compensated"), C.textDim);
  }
  // ---- pre-delay, stereo field and output (x 436..912)
  {
    const float x = 436, y = 452, w = 476, h = 120;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, lime);
    char b[64];
    std::snprintf(b, sizeof b, i18n::tr("dry %s  \xC2\xB7  wet %s"), fmt(a, t, CvDry).c_str(), fmt(a, t, CvWet).c_str());
    duskx::cardHead(cv, x + 12, y + 12, 318, "Output", b, lime);
    struct Kn {
      int k;
      const char* l;
      ImU32 c;
    };
    const Kn ks[5] = {{CvPreDelay, i18n::N_("Pre-delay"), amber}, {CvInWidth, i18n::N_("In width"), cyan}, {CvWidth, i18n::N_("Wet width"), lime},
                      {CvDry, i18n::N_("Dry"), cyan}, {CvWet, i18n::N_("Wet"), lime}};
    for (int i = 0; i < 5; ++i)
      duskx::knobCompact(a, t, cv, ks[i].k, x + 40.0f + 64.0f * static_cast<float>(i), y + 38, 34, i18n::tr(ks[i].l), 62, ks[i].c, i == 4);
    cv.dl->AddLine(cv.p(x + 340, y + 10), cv.p(x + 340, y + 110), C.cardBorder, 1.0f);
    static const char* kStereo[3] = {"Stereo", C_("stereo matrix", "True"), "Mono"};
    duskx::segSwitchTone(a, t, cv, CvStereo, x + 350, y + 10, 116, 22, kStereo, 3, lime, 9.2f);
    auto [m0, m1] = dusk::well(cv, x + 350, y + 38, 116, 72);
    stereoPaths(cv, m0, m1, std::clamp(static_cast<int>(val(st, CvStereo) + 0.5f), 0, 2), lime);
  }
  dusk::end(cv);
  ImGui::PopID();
}

// =================================================================== Hall
// K-401 batch 12 (approved Option A, 980 x 610 design px): title band with the freeze mode and the reverb
// model; the decay over time (the tail's level at three frequencies from the RT60 the engine sets, the
// sixteen delay lines' first arrivals after the pre-delay) beside the RT60 over frequency with the wet
// peak EQ and the live envelope meter; Input, Reverb, Shimmer and Output cards; the envelope follower
// with its transfer curve, and the Legacy model's own controls. Controls the model in use does not
// read are dimmed (their values are kept).
struct HallUi {
  int drag = -1;
};
std::map<uint64_t, HallUi> hallUi;

bool hallRef(const PluginState& st) { return static_cast<int>(val(st, HvModel) + 0.5f) == 1; }

// Pre-delay in seconds as the model in use reads it (synced: ticks in the reference model, a note
// value in the legacy one).
double hallPreSeconds(const PluginState& st, double bpm) {
  if (val(st, HvPreSync) < 0.5f) return val(st, HvPreDelay) * 0.001;
  if (hallRef(st)) return hallTicksSeconds(val(st, HvPreTicks), bpm);
  const int i = gl::clampSafe(static_cast<int>(val(st, HvPreSyncTime) + 0.5f), 0, static_cast<int>(std::size(kSyncBeats)) - 1);
  return kSyncBeats[i] * 60.0 / std::max(1.0, bpm);
}

// The sixteen delay-line lengths (ms) of the model in use.
void hallLinesMs(const PluginState& st, double out[16]) {
  if (hallRef(st)) {
    int lens[16];
    hallLineLengths(val(st, HvSize), lens);
    for (int k = 0; k < 16; ++k) out[k] = lens[k] / 44.1;
  } else {
    for (int k = 0; k < 16; ++k) out[k] = detail::kHallBaseMs[k] * detail::hallSizeScale(val(st, HvSize));
  }
}

std::string hallSecText(double s) {
  char b[24];
  if (s >= 98.0) std::snprintf(b, sizeof b, "held");
  else if (s < 1.0) std::snprintf(b, sizeof b, "%.0f ms", s * 1000.0);
  else std::snprintf(b, sizeof b, s < 10 ? "%.2f s" : "%.1f s", s);
  return b;
}

// Decay over time: the tail's level (dB) at 250 Hz, 1 kHz and 5 kHz, falling 60 dB in that frequency's
// RT60 from the first line arrival; the lines' first arrivals as stems (one pass of the 1 kHz loss);
// the dry hit at 0. Dragging moves the pre-delay sideways (when it is not synced) and the decay up or down.
void hallDecayView(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 lo, ImU32 mid,
                   ImU32 hi) {
  const auto& C = cv.c;
  const double bpm = a.doc.song().tempo;
  const double pre = hallPreSeconds(st, bpm);
  double lines[16];
  hallLinesMs(st, lines);
  const double rtL = hallRt60(st, 250), rtM = hallRt60(st, 1000), rtH = hallRt60(st, 5000);
  const bool held = rtM >= 98.0;
  const double t0 = pre + lines[0] * 0.001;
  double span = held ? t0 + 4.0 : t0 + std::max({rtL, rtM, rtH}) * 1.05;
  span = std::clamp(span, 0.3, 32.0);
  const float gx0 = p0.x + cv.d(34), gx1 = p1.x - cv.d(10), top = p0.y + cv.d(22), bot = p1.y - cv.d(20);
  auto X = [&](double s) { return gx0 + static_cast<float>(std::clamp(s / span, 0.0, 1.0)) * (gx1 - gx0); };
  auto Y = [&](double db) { return top + static_cast<float>(std::clamp(-db / 60.0, 0.0, 1.0)) * (bot - top); };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int db = 0; db >= -60; db -= 20) {
    const float y = std::round(Y(db)) + 0.5f;
    cv.dl->AddLine(ImVec2(gx0, y), ImVec2(gx1, y), db == 0 ? C.gridLine : C.gridSub, 1.0f);
    char b[8];
    std::snprintf(b, sizeof b, "%d", db);
    const ImVec2 ts = ui::TextSizeExact(b);
    cv.dl->AddText(ImVec2(gx0 - ts.x - cv.d(5), y - ts.y * 0.5f), C.textDim, b);
  }
  {
    static const double steps[] = {0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10};
    double step = 10;
    for (double s : steps)
      if (s / span * (gx1 - gx0) >= cv.d(70)) {
        step = s;
        break;
      }
    for (int i = 0; i * step <= span + 1e-9; ++i) {
      const float x = std::round(X(i * step)) + 0.5f;
      cv.dl->AddLine(ImVec2(x, top), ImVec2(x, bot), i == 0 ? C.gridLine : C.gridSub, 1.0f);
      const std::string s = i == 0 ? std::string("0") : hallSecText(i * step);
      const ImVec2 ts = ui::TextSizeExact(s.c_str());
      cv.dl->AddText(ImVec2(gl::clampSafe(x - ts.x * 0.5f, gx0, gx1 - ts.x), bot + cv.d(4)), C.textDim, s.c_str());
    }
  }
  ImGui::PopFont();
  // Pre-delay region and the dry hit.
  if (pre > 0) cv.dl->AddRectFilled(ImVec2(X(0), top), ImVec2(X(pre), bot), theme::withAlpha(mid, C.dark ? 0.08f : 0.10f));
  cv.dl->AddLine(ImVec2(X(0) + 1, top), ImVec2(X(0) + 1, bot), C.text, cv.d(2.0f));
  const bool on = val(st, HvOn) >= 0.5f;
  // Tails.
  auto tail = [&](double rt, ImU32 col, bool fill) {
    constexpr int N = 96;
    ImVec2 pts[N + 1];
    const double end = held ? span : std::min(span, t0 + std::max(0.01, rt));  // the tail ends where it is 60 dB down
    for (int i = 0; i <= N; ++i) {
      const double s = t0 + (end - t0) * i / N;
      pts[i] = ImVec2(X(s), Y(held ? 0.0 : -60.0 * (s - t0) / std::max(0.01, rt)));
    }
    if (fill) dusk::fillUnder(cv.dl, pts, N + 1, bot, col, 0.22f, 0.02f, top);
    dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), C.dark);
  };
  if (on) {
    tail(rtL, lo, false);
    tail(rtH, hi, false);
    tail(rtM, mid, true);
    for (int k = 0; k < 16; ++k) {
      const double s = pre + lines[k] * 0.001;
      const double db = held ? 0.0 : -60.0 * lines[k] * 0.001 / std::max(0.01, rtM);
      const float x = X(s);
      cv.dl->AddLine(ImVec2(x, bot), ImVec2(x, Y(db)), theme::withAlpha(lo, 0.85f), cv.d(1.2f));
      cv.dl->AddCircleFilled(ImVec2(x, Y(db)), cv.d(1.8f), lo, 8);
    }
  } else {
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const char* s = i18n::tr("Reverb off: no tail");
    const ImVec2 ts = ui::TextSizeExact(s);
    cv.dl->AddText(ImVec2((gx0 + gx1 - ts.x) * 0.5f, (top + bot - ts.y) * 0.5f), C.textDim, s);
    ImGui::PopFont();
  }
  // Legend and the pre-delay read-out.
  ImGui::PushFont(nullptr, cv.font(9.4f));
  float lx = p0.x + cv.d(10);
  lx = dusk::legendItem(cv, ImVec2(lx, p0.y + cv.d(5)), lo, false, "250 Hz", C.textDim);
  lx = dusk::legendItem(cv, ImVec2(lx, p0.y + cv.d(5)), mid, false, "1 kHz", C.textDim);
  dusk::legendItem(cv, ImVec2(lx, p0.y + cv.d(5)), hi, false, "5 kHz", C.textDim);
  ImGui::PopFont();
  char b[64];
  std::snprintf(b, sizeof b, "pre %s  \xC2\xB7  RT60 %s", hallSecText(pre).c_str(), hallSecText(rtM).c_str());
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 8, (p0.y - cv.o.y) / cv.s + 6, b, mid, true);
  dusk::graphDrag(a, t, "##halldecay", p0, p1, val(st, HvPreSync) >= 0.5f ? -1 : HvPreDelay, HvDecay,
                  val(st, HvPreSync) >= 0.5f ? i18n::tr("Decay: drag up or down") : i18n::tr("Drag sideways for the pre-delay, up or down for the decay"));
}

// RT60 over frequency (hallRt60, the DSP's own law) with the wet peak EQ's response; two handles: the
// reference model's Decay (low band) and Brightness (high band), or the legacy model's band crossovers
// and decay multipliers.
void hallRtView(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col, ImU32 eqCol) {
  const auto& C = cv.c;
  HallUi& u = hallUi[t.key()];
  const bool ref = hallRef(st);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##hallrt", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const float gx0 = p0.x + cv.d(32), gx1 = p1.x - cv.d(10), gw = gx1 - gx0, top = p0.y + cv.d(22), bot = p1.y - cv.d(20), gh = bot - top;
  const double decay = std::max(0.2f, val(st, HvDecay));
  const double rtMax = ref ? std::max(1.0, decay * 1.25)
                           : std::max(1.0, decay * std::max({1.0, static_cast<double>(val(st, HvLowMult)), static_cast<double>(val(st, HvHighMult))}) * 1.25);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
    const float x = std::round(pui::freqToX(f, gx0, gw)) + 0.5f;
    cv.dl->AddLine(ImVec2(x, top), ImVec2(x, bot), C.gridSub, 1.0f);
    char b[16];
    std::snprintf(b, sizeof b, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000 : f);
    const ImVec2 ts = ui::TextSizeExact(b);
    cv.dl->AddText(ImVec2(x - ts.x * 0.5f, bot + cv.d(4)), C.textDim, b);
  }
  for (int i = 0; i <= 4; i += 2) {
    const float y = std::round(bot - gh * i / 4.0f) + 0.5f;
    cv.dl->AddLine(ImVec2(gx0, y), ImVec2(gx1, y), i == 0 ? C.gridLine : C.gridSub, 1.0f);
    char b[16];
    std::snprintf(b, sizeof b, rtMax * i / 4 < 10 && i ? "%.1fs" : "%.0fs", rtMax * i / 4);
    const ImVec2 ts = ui::TextSizeExact(b);
    cv.dl->AddText(ImVec2(gx0 - ts.x - cv.d(5), y - ts.y * 0.5f), C.textDim, b);
  }
  ImGui::PopFont();
  {  // wet peak EQ (dB, +-18 around the middle)
    dsp::Biquad eq;
    eq.set(dsp::Biquad::Peak, 48000, val(st, HvEqFreq), val(st, HvEqQ), val(st, HvEqGain));
    constexpr int N = 120;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const float x = gx0 + gw * i / static_cast<float>(N);
      const double db = dsp::gainToDb(eq.magnitude(pui::xToFreq(x, gx0, gw), 48000));
      pts[i] = ImVec2(x, top + gh * 0.5f - static_cast<float>(std::clamp(db / 18.0, -1.0, 1.0)) * gh * 0.5f);
    }
    dusk::dashedLine(cv.dl, ImVec2(gx0, top + gh * 0.5f), ImVec2(gx1, top + gh * 0.5f), theme::withAlpha(eqCol, 0.35f), cv.d(2.0f), cv.d(4.0f));
    cv.dl->AddPolyline(pts, N + 1, eqCol, 0, cv.d(1.4f));
  }
  const bool frozen = static_cast<int>(val(st, HvFreeze) + 0.5f) != 0;
  {
    constexpr int N = 160;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const float x = gx0 + gw * i / static_cast<float>(N);
      const double r = frozen ? rtMax : std::min(rtMax, hallRt60(st, pui::xToFreq(x, gx0, gw)));
      pts[i] = ImVec2(x, bot - static_cast<float>(r / rtMax) * gh);
    }
    dusk::fillUnder(cv.dl, pts, N + 1, bot, col, 0.24f, 0.03f, top);
    dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.8f), C.dark);
  }
  double fl = val(st, HvLowXover) * 0.5, fh = val(st, HvHighXover) * 2.0;
  if (ref) fl = 60, fh = 16000;
  const double hx0 = ref ? fl : val(st, HvLowXover), hx1 = ref ? fh : val(st, HvHighXover);
  const ImVec2 h[2] = {ImVec2(pui::freqToX(hx0, gx0, gw), bot - static_cast<float>(std::min(rtMax, hallRt60(st, fl)) / rtMax) * gh),
                       ImVec2(pui::freqToX(hx1, gx0, gw), bot - static_cast<float>(std::min(rtMax, hallRt60(st, std::min(fh, 20000.0))) / rtMax) * gh)};
  ImGuiIO& io = ImGui::GetIO();
  int hover = -1;
  if (ImGui::IsItemHovered() || ImGui::IsItemActive())
    for (int i = 0; i < 2; ++i)
      if (std::hypot(io.MousePos.x - h[i].x, io.MousePos.y - h[i].y) < cv.d(10)) hover = i;
  if (ImGui::IsItemActivated()) u.drag = hover;
  if (ImGui::IsItemActive() && u.drag >= 0) {
    const double f = pui::xToFreq(io.MousePos.x, gx0, gw);
    const double r = std::clamp((bot - io.MousePos.y) / gh, 0.01f, 1.0f) * rtMax;
    if (ref) {
      if (u.drag == 0) dragParam(a, t, HvDecay, std::clamp(r, 0.25, 20.0));
      if (u.drag == 1) dragParam(a, t, HvBright, std::clamp(r / decay, 0.0, 1.0));
    } else if (u.drag == 0) {
      dragParam(a, t, HvLowXover, std::clamp(f, 50.0, 1500.0));
      dragParam(a, t, HvLowMult, std::clamp(r / decay, 0.25, 4.0));
    } else {
      dragParam(a, t, HvHighXover, std::clamp(f, 1000.0, 16000.0));
      dragParam(a, t, HvHighMult, std::clamp(r / decay, 0.05, 2.0));
    }
  }
  if (ImGui::IsItemDeactivated()) {
    u.drag = -1;
    a.doc.endGesture();
  }
  for (int i = 0; i < 2; ++i) {
    const bool hotH = hover == i || u.drag == i;
    dusk::dashedLine(cv.dl, ImVec2(h[i].x, top), ImVec2(h[i].x, bot), theme::withAlpha(col, 0.45f), cv.d(2.0f), cv.d(3.0f));
    cv.dl->AddCircleFilled(h[i], cv.d(hotH ? 6.0f : 4.5f), C.wellBg, 16);
    cv.dl->AddCircle(h[i], cv.d(hotH ? 6.0f : 4.5f), hotH ? C.hot : col, 16, cv.d(1.8f));
  }
  if (hover >= 0)
    a.setHint(ref ? (hover == 0 ? i18n::tr("Decay: drag up or down to set the tail length") : i18n::tr("Brightness: drag up or down to set the high-band decay"))
                  : (hover == 0 ? i18n::tr("Low band: drag sideways for the crossover, up or down for the low decay")
                                : i18n::tr("High band: drag sideways for the crossover, up or down for the high decay")));
  ImGui::PushFont(nullptr, cv.font(9.4f));
  const float lx = dusk::legendItem(cv, ImVec2(p0.x + cv.d(10), p0.y + cv.d(5)), col, false, "RT60", C.textDim);
  dusk::legendItem(cv, ImVec2(lx, p0.y + cv.d(5)), eqCol, false, "wet EQ", C.textDim);
  ImGui::PopFont();
  char b[48];
  std::snprintf(b, sizeof b, frozen ? "%s" : "1 kHz  %s", frozen ? "held" : hallSecText(hallRt60(st, 1000)).c_str());
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 8, (p0.y - cv.o.y) / cv.s + 6, b, frozen ? C.hot : col, true);
}

// The reference envelope follower's transfer (sfx_hallref.h): its modulation, scale x (level over the
// threshold + offset x threshold), against the follower's level; dB on the wet level or seconds on the
// decay. The live level as a dot.
void hallEnvView(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, float liveDb, bool live, ImU32 col) {
  const auto& C = cv.c;
  const int route = std::clamp(static_cast<int>(val(st, HvEnvRoute) + 0.5f), 0, 2);
  const double scale = route == HeOff ? 0.0 : val(st, HvEnvScale), off = val(st, HvEnvOffset), thr = val(st, HvEnvThresh);
  auto mod = [&](double lv) { return scale * (std::max(lv - thr, 0.0) + off * thr); };
  const double lo = std::min({mod(-60), mod(0), 0.0}), hi = std::max({mod(-60), mod(0), 0.0});
  const double range = std::max({std::fabs(lo), std::fabs(hi), route == HeDecay ? 2.0 : 12.0});
  const float gx0 = p0.x + cv.d(8), gx1 = p1.x - cv.d(8), top = p0.y + cv.d(20), bot = p1.y - cv.d(16);
  auto X = [&](double lv) { return gx0 + static_cast<float>((lv + 60.0) / 60.0) * (gx1 - gx0); };
  auto Y = [&](double m) { return (top + bot) * 0.5f - static_cast<float>(std::clamp(m / range, -1.0, 1.0)) * (bot - top) * 0.5f; };
  cv.dl->AddLine(ImVec2(gx0, Y(0)), ImVec2(gx1, Y(0)), C.gridLine, 1.0f);
  dusk::dashedLine(cv.dl, ImVec2(X(thr), top), ImVec2(X(thr), bot), theme::withAlpha(col, 0.55f), cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 60;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) pts[i] = ImVec2(X(-60.0 + 60.0 * i / N), Y(mod(-60.0 + 60.0 * i / N)));
  dusk::glowPoly(cv.dl, pts, N + 1, route == HeOff ? C.textDim : col, cv.d(1.6f), C.dark);
  if (live && route != HeOff) {
    const double lv = std::clamp(static_cast<double>(liveDb), -60.0, 0.0);
    dusk::glowDot(cv.dl, ImVec2(X(lv), Y(mod(lv))), cv.d(3.0f), C.hot, C.dark);
  }
  char b[48];
  if (route == HeOff) std::snprintf(b, sizeof b, "%s", i18n::tr("target off"));
  else if (route == HeWet) std::snprintf(b, sizeof b, "%+.1f dB at 0 dB in", mod(0.0));
  else std::snprintf(b, sizeof b, "%+.2f s at 0 dB in", mod(0.0));
  duskx::tag(cv, (p0.x - cv.o.x) / cv.s + 8, (p0.y - cv.o.y) / cv.s + 5, i18n::tr("RESPONSE"), C.textDim, false, true);
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 8, (p0.y - cv.o.y) / cv.s + 5, b, route == HeOff ? C.textDim : col, true);
  duskx::tag(cv, (p0.x - cv.o.x) / cv.s + 8, (p1.y - cv.o.y) / cv.s - 14, "-60 dB", C.textDim);
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 8, (p1.y - cv.o.y) / cv.s - 14, "0 dB", C.textDim, true);
}

// B2: freeze and the reverb model on the plugin header row (freeze's sides follow the model, as in the band).
pui::HeaderParts hallHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  const bool ref = sp && hallRef(*sp);
  auto pick = [](double v) {
    const int fz = std::clamp(static_cast<int>(v + 0.5), 0, 3);
    return fz >= HfInfinite ? 2 : fz;
  };
  hb2::Row r;
  if (ref)
    r.values(HvFreeze, nullptr, {i18n::N_("Normal"), i18n::N_("Freeze"), i18n::N_("Sustain")}, {HfNormal, HfFreeze, HfSustain},
             i18n::N_("Freeze mode of the reverb tail"), pick);
  else
    r.values(HvFreeze, nullptr, {i18n::N_("Off"), i18n::N_("Freeze"), i18n::N_("Infinite")}, {HfNormal, HfFreeze, HfInfinite}, i18n::N_("Freeze mode of the reverb tail"), pick);
  r.choice(a, t, HvModel, i18n::N_("Model"), i18n::N_("Reverb model: the legacy engine or the reference")).into(p);
  return p;
}
const pui::HeaderPartsReg kHallHeader("gl.hall", hallHeader);

void editorHall(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = 980, kH = 610;
  ImGui::PushID("hall");
  // B2: under the plugin header freeze and the model are on its row (hallHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.hall", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const ImU32 amber = C.hot, cyan = theme::litRole(theme::role::kPaint), lime = theme::litRole(theme::role::kLoop),
              violet = theme::litRole(theme::role::kStamp), rose = theme::litRole(theme::role::kMute);
  const bool ref = hallRef(st);
  float liveDb = -120.0f;
  bool live = false;
  if (!t.isChannel())
    if (auto rtm = a.builder.effectRuntime(t.owner, t.slot)) liveDb = rtm->meter.load(std::memory_order_relaxed), live = true;
  auto dimR = [&](ImU32 c) { return ref ? c : duskx::dimmedCol(cv, c, true); };  // reference-only control in the legacy model

  // ---- title band: freeze and the model
  duskx::titleBand(a, cv, "gl.hall", 0, 0, kW, hdr ? 0 : 450);
  if (!hdr) {
    const int fz = std::clamp(static_cast<int>(val(st, HvFreeze) + 0.5f), 0, 3);
    if (ref) {
      static const char* kL[3] = {"Normal", "Freeze", "Sustain"};
      static const int kV[3] = {HfNormal, HfFreeze, HfSustain};
      duskx::valueSeg(a, t, cv, HvFreeze, 560, 8, 216, 24, kL, kV, 3, fz >= HfInfinite ? 2 : fz, cyan, 9.8f);
    } else {
      static const char* kL[3] = {"Off", "Freeze", "Infinite"};
      static const int kV[3] = {HfNormal, HfFreeze, HfInfinite};
      duskx::valueSeg(a, t, cv, HvFreeze, 560, 8, 216, 24, kL, kV, 3, fz >= HfInfinite ? 2 : fz, cyan, 9.8f);
    }
    static const char* kModel[2] = {"Legacy", "Reference"};
    duskx::segSwitchTone(a, t, cv, HvModel, 792, 8, 180, 24, kModel, 2, amber, 9.8f);
  }

  // ---- decay over time (x 8..608, y 46..262; rows 1 and 3 share the column edge)
  {
    const float x = 8, y = 46, w = 600, h = 216;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, amber);
    char b[64];
    std::snprintf(b, sizeof b, "size %s  \xC2\xB7  diffusion %s", fmt(a, t, HvSize).c_str(), fmt(a, t, HvDiffusion).c_str());
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Decay over time", b, amber);
    auto [p0, p1] = dusk::well(cv, x + 10, y + 36, w - 20, h - 46);
    hallDecayView(a, t, st, cv, p0, p1, cyan, amber, violet);
  }
  // ---- RT60 over frequency and the envelope meter (x 616..972)
  {
    const float x = 616, y = 46, w = 356, h = 216;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, cyan);
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Decay over frequency", ref ? "drag the handles" : "drag the band handles", C.textDim);
    auto [p0, p1] = dusk::well(cv, x + 10, y + 36, w - 60, h - 46);
    hallRtView(a, t, st, cv, p0, p1, cyan, lime);
    // Envelope meter: the follower's level (reference) or the envelope gain (legacy), live from the effect.
    auto [m0, m1] = dusk::well(cv, x + w - 44, y + 36, 34, h - 46);
    const bool envOn = static_cast<int>(val(st, ref ? HvEnvRoute : HvEnvMode) + 0.5f) != 0;
    const float g = live && envOn ? (ref ? std::clamp((liveDb + 60.0f) / 60.0f, 0.0f, 1.0f) : std::clamp(static_cast<float>(dsp::dbToGain(liveDb)), 0.0f, 1.0f)) : 0.0f;
    const float mh = (m1.y - m0.y - cv.d(34)) * g;
    cv.dl->AddRectFilled(ImVec2(m0.x + cv.d(10), m1.y - cv.d(8) - mh), ImVec2(m1.x - cv.d(10), m1.y - cv.d(8)), rose, cv.d(2));
    duskx::tag(cv, x + w - 27 - 9, y + 42, "ENV", C.textDim, false, true);
  }

  // ---- input (x 8..136, y 270..454)
  {
    const float x = 8, y = 270, w = 128, h = 184;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, rose);
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Input");
    duskx::vFader(a, t, cv, HvInGain, x + 30, y + 40, 100, "Gain", 50, rose);
    duskx::knobCompact(a, t, cv, HvInLowCut, x + 92, y + 40, 30, "Lo cut", 60, rose);
    duskx::knobCompact(a, t, cv, HvInHighCut, x + 92, y + 108, 30, "Hi cut", 60, rose);
  }
  // ---- reverb tank (x 144..480)
  {
    const float x = 144, y = 270, w = 336, h = 184;
    const bool on = val(st, HvOn) >= 0.5f;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, amber);
    duskx::powerTitleToggle(a, t, cv, HvOn, x + 8, y + 9, 96, 22, "Reverb", amber);
    char b[48];
    std::snprintf(b, sizeof b, "16 lines  \xC2\xB7  RT60 %s", hallSecText(hallRt60(st, 1000)).c_str());
    duskx::tag(cv, x + w - 12, y + 14, b, on ? amber : C.textDim, true);
    duskx::knobCompact(a, t, cv, HvDecay, x + 44, y + 44, 52, "Decay", 80, amber, true, !on, {}, 10.4f, 9.6f);
    struct Kn {
      int k;
      const char* l;
      bool refOnly;
    };
    const Kn r1[4] = {{HvBright, "Bright", true}, {HvSize, "Size", false}, {HvDiffusion, "Diffusion", false}, {HvCharacter, "Character", false}};
    for (int i = 0; i < 4; ++i)
      duskx::knobCompact(a, t, cv, r1[i].k, x + 120.0f + 58.0f * static_cast<float>(i), y + 40, 30, r1[i].l, 58, r1[i].refOnly ? dimR(amber) : amber, false,
                         !on || (r1[i].refOnly && !ref));
    // Pre-delay: milliseconds, or the synced ticks (reference) / the synced note value (legacy model card).
    const bool sync = val(st, HvPreSync) >= 0.5f;
    if (sync && ref) {
      duskx::knobCompact(a, t, cv, HvPreTicks, x + 120, y + 108, 30, "Pre ticks", 58, amber, false, !on, [](double v) {
        const double steps = 16.0 * (std::clamp(v, 1.0, 768.0) - 1.0) / 767.0;
        const int whole = static_cast<int>(steps);
        char s[24];
        std::snprintf(s, sizeof s, "%d:%02d", whole, static_cast<int>((steps - whole) * 24.0 + 0.5));
        return std::string(s);
      });
    } else if (sync) {
      const ParamDesc* d = desc(a, t, HvPreSyncTime);
      dusk::readout(cv, x + 92, y + 116, 56, 22, "", d ? d->format(val(st, HvPreSyncTime)).c_str() : "", 0.0f, 0, false, amber, !on);
      duskx::tag(cv, x + 120 - 21, y + 142, "Pre sync", C.textDim);
    } else {
      duskx::knobCompact(a, t, cv, HvPreDelay, x + 120, y + 108, 30, "Pre-delay", 58, amber, false, !on);
    }
    duskx::knobCompact(a, t, cv, HvModDepth, x + 178, y + 108, 30, "Mod amt", 58, amber, false, !on);
    duskx::knobCompact(a, t, cv, HvModFreq, x + 236, y + 108, 30, "Mod freq", 58, dimR(amber), false, !on || !ref);
    duskx::toggleTone(a, t, cv, HvPreSync, x + 266, y + 108, 56, 22, "Sync", false, amber, 9.4f);
    duskx::toggleTone(a, t, cv, HvHQ, x + 266, y + 136, 56, 22, "HQ", true, lime, 9.4f);
  }
  // ---- shimmer and pitch voices (x 488..788)
  {
    const float x = 488, y = 270, w = 300, h = 184;
    const bool on = val(st, HvFbOn) >= 0.5f;
    const bool ff = ref && static_cast<int>(val(st, HvFbMode) + 0.5f) == 1;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, violet);
    duskx::powerTitleToggle(a, t, cv, HvFbOn, x + 8, y + 9, 100, 22, "Shimmer", violet);
    static const char* kMode[2] = {"Feedback", "Feed-fwd"};
    duskx::segSwitchTone(a, t, cv, HvFbMode, x + 128, y + 10, 162, 22, kMode, 2, violet, 9.4f);
    auto delayKnob = [&](int msK, int syncK, int ticksK, float cx, float ky, const char* lbl) {
      if (ref && val(st, syncK) >= 0.5f)
        duskx::knobCompact(a, t, cv, ticksK, cx, ky, 30, lbl, 56, violet, false, !on, [](double v) {
          const double steps = 16.0 * (std::clamp(v, 1.0, 768.0) - 1.0) / 767.0;
          const int whole = static_cast<int>(steps);
          char s[24];
          std::snprintf(s, sizeof s, "%d:%02d", whole, static_cast<int>((steps - whole) * 24.0 + 0.5));
          return std::string(s);
        });
      else
        duskx::knobCompact(a, t, cv, msK, cx, ky, 30, lbl, 56, violet, false, !on);
    };
    // Four columns on a 64 px pitch, two knob rows (y + 40, y + 108) as in the Reverb card.
    if (!ff) {
      duskx::knobCompact(a, t, cv, HvFbPitch, x + 54, y + 40, 30, "Pitch", 62, violet, true, !on);
      duskx::knobCompact(a, t, cv, HvFbGain, x + 118, y + 40, 30, "Gain", 62, violet, false, !on);
      delayKnob(HvFbDelay, HvFbSync, HvFbTicks, x + 182, y + 40, "Delay");
      duskx::knobCompact(a, t, cv, HvFbMix, x + 246, y + 40, 30, "Into reverb", 62, violet, false, !on);
      duskx::knobCompact(a, t, cv, HvFbLowCut, x + 54, y + 108, 30, "Lo cut", 62, violet, false, !on);
      duskx::knobCompact(a, t, cv, HvFbHighCut, x + 118, y + 108, 30, "Hi cut", 62, violet, false, !on);
      duskx::toggleTone(a, t, cv, HvFbSync, x + 154, y + 108, 56, 22, "Sync", false, dimR(violet), 9.4f);
      duskx::tag(cv, x + w - 12, y + 160, ref ? "reverb out > pitch > back in" : "pitch shift in the loop", C.textDim, true);
    } else {
      duskx::knobCompact(a, t, cv, HvFfDirect, x + 54, y + 40, 30, "Unpitched", 62, violet, false, !on);
      duskx::knobCompact(a, t, cv, HvFfPitch1, x + 118, y + 40, 30, "Pitch 1", 62, violet, true, !on);
      duskx::knobCompact(a, t, cv, HvFfAmp1, x + 182, y + 40, 30, "Level 1", 62, violet, false, !on);
      delayKnob(HvFfDelay1, HvFfSync1, HvFfTicks1, x + 246, y + 40, "Delay 1");
      const dusk::OnOffBlock column(x + 26, 56, {"Sync 1", "Sync 2"});  // K-545: one pair width down the column
      duskx::toggleTone(a, t, cv, HvFfSync1, x + 26, y + 108, 56, 22, "Sync 1", true, violet, 9.4f);
      duskx::toggleTone(a, t, cv, HvFfSync2, x + 26, y + 136, 56, 22, "Sync 2", true, violet, 9.4f);
      duskx::knobCompact(a, t, cv, HvFfPitch2, x + 118, y + 108, 30, "Pitch 2", 62, violet, true, !on);
      duskx::knobCompact(a, t, cv, HvFfAmp2, x + 182, y + 108, 30, "Level 2", 62, violet, false, !on);
      delayKnob(HvFfDelay2, HvFfSync2, HvFfTicks2, x + 246, y + 108, "Delay 2");
      duskx::tag(cv, x + w - 12, y + 166, "input > two pitched voices > reverb", C.textDim, true);
    }
  }
  // ---- output and the wet EQ (x 796..972)
  {
    const float x = 796, y = 270, w = 176, h = 184;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, lime);
    duskx::cardHead(cv, x + 12, y + 12, 80, "Output");
    duskx::toggleTone(a, t, cv, HvLimiter, x + 92, y + 9, 74, 22, "Limiter", false, lime, 9.4f);
    auto db1 = [](double v) {
      char s[16];
      std::snprintf(s, sizeof s, "%.1f", v);
      return std::string(s);
    };
    duskx::vFader(a, t, cv, HvDry, x + 22, y + 42, 98, "Dry dB", 42, cyan, true, db1);
    duskx::vFader(a, t, cv, HvWet, x + 64, y + 42, 98, "Wet dB", 42, lime, true, db1);
    duskx::knobCompact(a, t, cv, HvEqFreq, x + 112, y + 40, 28, "EQ Hz", 48, lime, false, false, duskx::fmtHzCompact);
    duskx::knobCompact(a, t, cv, HvEqGain, x + 152, y + 40, 28, "EQ dB", 44, lime, false, false, [](double v) {
      char s[16];
      std::snprintf(s, sizeof s, "%+.1f", v);
      return std::string(s);
    });
    duskx::knobCompact(a, t, cv, HvEqQ, x + 112, y + 108, 28, "EQ Q", 50, lime);
    duskx::knobCompact(a, t, cv, HvWidth, x + 152, y + 108, 28, "Width", 46, lime, true);
  }

  // ---- envelope follower and sidechain (x 8..608, y 462..604)
  {
    const float x = 8, y = 462, w = 600, h = 142;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, rose);
    const int route = std::clamp(static_cast<int>(val(st, HvEnvRoute) + 0.5f), 0, 2);
    static const char* kRoute[3] = {"Off", "Wet", "Decay"};
    char b[64];
    std::snprintf(b, sizeof b, ref ? "target %s  \xC2\xB7  scale %+.2f" : "%s", ref ? kRoute[route] : i18n::tr("legacy envelope: Legacy model card"),
                  static_cast<double>(val(st, HvEnvScale)));
    duskx::cardHead(cv, x + 12, y + 12, 400, "Envelope follower", b, ref ? rose : C.textDim);
    duskx::segSwitchTone(a, t, cv, HvEnvRoute, x + 12, y + 34, 156, 22, kRoute, 3, dimR(rose), 9.4f);
    duskx::toggleTone(a, t, cv, HvEnvSidechain, x + 176, y + 34, 102, 22, "Sidechain", true, dimR(rose), 9.4f);
    {  // the sidechain source (the track's route, set where the track's sources are chosen)
      const int sc = static_cast<int>(std::lround(val(st, HvScIn)));
      char s[32];
      if (sc < 0) std::snprintf(s, sizeof s, "track");
      else if (sc == 0) std::snprintf(s, sizeof s, "none");
      else std::snprintf(s, sizeof s, "input %d", sc);
      dusk::readout(cv, x + 286, y + 34, 116, 22, "Source", s, 0.0f, 0, false, C.text, !ref || val(st, HvEnvSidechain) < 0.5f);
    }
    const bool off = ref ? route == HeOff : false;
    struct Kn {
      int k;
      const char* l;
      bool refOnly;
    };
    const Kn ks[7] = {{HvEnvThresh, "Thresh", false}, {HvEnvScale, "Scale", true},   {HvEnvOffset, "Offset", true}, {HvEnvAttack, "Attack", false},
                      {HvEnvRelease, "Release", false}, {HvEnvSmooth, "Smooth", true}, {HvEnvLowCut, "Lo cut", true}};
    for (int i = 0; i < 7; ++i)
      duskx::knobCompact(a, t, cv, ks[i].k, x + 38.0f + 56.0f * static_cast<float>(i), y + 66, 30, ks[i].l, 56, ks[i].refOnly ? dimR(rose) : rose,
                         ks[i].k == HvEnvScale, off || (ks[i].refOnly && !ref));
    auto [p0, p1] = dusk::well(cv, x + 412, y + 34, 178, 98);
    if (ref) hallEnvView(cv, st, p0, p1, liveDb, live, rose);
    else duskx::tag(cv, x + 501 - 72, y + 78, "reference model only", C.textDim);
  }
  // ---- the legacy model's own controls (x 616..972)
  {
    const float x = 616, y = 462, w = 356, h = 142;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, ref ? C.textFaint : amber);
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Legacy model", ref ? "read by the Legacy model" : "in use", ref ? C.textDim : amber, !ref);
    const ImU32 c = ref ? C.textDim : amber;
    const float cx0 = x + 12, cx1 = x + 186, fw = 158;
    duskx::comboFieldCompact(a, t, cv, HvPreSyncTime, cx0, y + 34, fw, 22, "Pre sync", c, 9.4f);
    duskx::valueBarCompact(a, t, cv, HvModRate, cx1, y + 34, fw, 22, "Mod rate", amber, 9.4f, {}, 0, ref);
    duskx::valueBarCompact(a, t, cv, HvLowMult, cx0, y + 60, fw, 22, "Low decay", cyan, 9.4f, {}, 0, ref);
    duskx::valueBarCompact(a, t, cv, HvLowXover, cx1, y + 60, fw, 22, "Low xover", cyan, 9.4f, {}, 0, ref);
    duskx::valueBarCompact(a, t, cv, HvHighMult, cx0, y + 86, fw, 22, "High decay", violet, 9.4f, {}, 0, ref);
    duskx::valueBarCompact(a, t, cv, HvHighXover, cx1, y + 86, fw, 22, "High xover", violet, 9.4f, {}, 0, ref);
    duskx::comboFieldCompact(a, t, cv, HvEnvMode, cx0, y + 112, fw, 22, "Env mode", ref ? C.textDim : rose, 9.4f);
    duskx::valueBarCompact(a, t, cv, HvEnvAmount, cx1, y + 112, fw, 22, "Env amount", rose, 9.4f, {}, 0, ref);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace

void editorMultiDelayK401(App& a, const PluginTarget& t, float width);  // multidelay_ui.cpp
void editorBandDelayK401(App& a, const PluginTarget& t, float width);   // banddelay_ui.cpp
void editorEnsembleK401(App& a, const PluginTarget& t, float width);    // ensemble_ui.cpp
void editorBbdChorusK401(App& a, const PluginTarget& t, float width);   // bbdchorus_ui.cpp
void editorSwirlK401(App& a, const PluginTarget& t, float width);       // swirl_ui.cpp
void editorPhaserK401(App& a, const PluginTarget& t, float width);      // vphaser_ui.cpp

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  if (ty.compare(0, 3, "gl.") != 0) return false;
  ImGui::PushID("spacefx");
  bool ok = true;
  if (ty == "gl.convolver")
    editorConvolver(a, t, width);
  else if (ty == "gl.multidelay")
    editorMultiDelayK401(a, t, width);
  else if (ty == "gl.banddelay")
    editorBandDelayK401(a, t, width);
  else if (ty == "gl.hall")
    editorHall(a, t, width);
  else if (ty == "gl.ensemble")
    editorEnsembleK401(a, t, width);
  else if (ty == "gl.bbdchorus")
    editorBbdChorusK401(a, t, width);
  else if (ty == "gl.swirl")
    editorSwirlK401(a, t, width);
  else if (ty == "gl.vphaser")
    editorPhaserK401(a, t, width);
  else
    ok = false;
  ImGui::PopID();
  return ok;
}

bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path) {
  const PluginInfo* info = t.info(a.doc.song());
  if (!info || info->type != "gl.convolver") return false;
  loadIr(a, t, path);
  return true;
}

}  // namespace gl::packs::spacefx
