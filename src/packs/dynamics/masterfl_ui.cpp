// Gridline — "dynamics" pack: the editors of Crest (gl.master; one grid,
// masterfl_layout.h, with the palette taken from the theme's roles) and Enhance
// (gl.enhance, reference-layout), drawn with Gridline's skin kit.
#include "app/GsfLive.h"
#include "../../core/I18n.h"
#include "maximus_ref.h"
#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include "../../app/LayoutAudit.h"
#include "../../app/PluginEditorsDynFl.h"
#include "../../app/PluginSkin.h"
#include "../../app/imgui_hooks/ImGuiItemHook.h"
#include "../../../third_party/imgui/imgui_internal.h"
#include "../../app/DuskRowsUi.h"
#include "dyn_widgets.h"
#include "dyn_dusk_ui.h"
#include "hb2_parts.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::dynamics {

namespace crest {
// A place in the editor, in design units.
struct Rect {
  float x = 0, y = 0, w = 0, h = 0;
  float x1() const { return x + w; }
  float y1() const { return y + h; }
  float cx() const { return x + w * 0.5f; }
  float cy() const { return y + h * 0.5f; }
};
}  // namespace crest

using skin::hex;
using i18n::tr;

namespace {

const char* kBand[4] = {"LOW", "MID", "HIGH", "MASTER"};

// ---------------------------------------------------------------- palette
// Crest's roles for the current theme, on the same surfaces as the flagship editors.
constexpr float kTextPx = 10.0f, kTinyPx = 9.0f;  // form px: captions, values on displays, axis figures
struct Pal {
  ImU32 frame, panel, head, well, wellHi, field, grid, gridStrong, line;
  ImU32 text, label, dim;
  ImU32 accent, select, selFace, selText, neutral;
  ImU32 face, faceOn, handle, rail, cap, pointer, plate;
};
float lum(ImU32 c) {
  auto ch = [](uint32_t v) {
    const float q = static_cast<float>(v & 0xFF) / 255.0f;
    return q <= 0.04045f ? q / 12.92f : std::pow((q + 0.055f) / 1.055f, 2.4f);
  };
  return 0.2126f * ch(c >> IM_COL32_R_SHIFT) + 0.7152f * ch(c >> IM_COL32_G_SHIFT) + 0.0722f * ch(c >> IM_COL32_B_SHIFT);
}
float contrast(ImU32 fg, ImU32 bg) {
  const float x = lum(fg), y = lum(bg);
  return (std::max(x, y) + 0.05f) / (std::min(x, y) + 0.05f);
}
// `fg` moved toward `to` until it reads at `target`:1 on the surfaces.
ImU32 lift(ImU32 fg, ImU32 to, float target, std::initializer_list<ImU32> bg) {
  auto worst = [&](ImU32 c) {
    float w = 1e9f;
    for (ImU32 q : bg) w = std::min(w, contrast(c, q));
    return w;
  };
  ImU32 c = fg;
  for (int i = 1; i <= 20 && worst(c) < target; ++i) c = theme::mix(fg, to, static_cast<float>(i) * 0.05f);
  return c;
}
Pal crestPal() {
  const theme::Palette& T = theme::pal();
  const bool d = T.dark;
  Pal p;
  p.frame = T.surface900;
  p.panel = T.surface800;
  p.head = theme::mix(T.surface800, T.surface700, d ? 0.55f : 0.35f);
  p.well = T.well;
  p.wellHi = theme::mix(T.well, T.surface900, 0.5f);
  p.field = T.field;
  p.grid = theme::mix(T.well, T.text, d ? 0.07f : 0.09f);
  p.gridStrong = theme::mix(T.well, T.text, d ? 0.16f : 0.2f);
  p.line = d ? T.line : T.lineStrong;
  p.text = T.text;
  p.label = lift(theme::mix(T.text, T.textDim, 0.45f), T.text, 4.5f, {p.panel, p.head, p.frame});
  p.dim = lift(T.textDim, T.text, 4.5f, {p.panel, p.well});
  p.accent = theme::litRole(theme::role::kMenu);  // Crest's family role, as in its brand mark
  p.select = p.accent;
  p.selFace = theme::mix(T.field, p.accent, d ? 0.26f : 0.2f);
  p.selText = lift(p.accent, T.text, 4.5f, {p.selFace});
  p.neutral = d ? theme::mix(T.knobFill, T.text, 0.2f) : theme::mix(T.textDim, T.text, 0.3f);
  p.face = d ? theme::mix(T.surface800, T.surface700, 0.8f) : T.surface700;
  p.faceOn = d ? T.surface600 : T.surface600;
  p.handle = d ? T.surface600 : T.textDim;
  p.rail = d ? T.field : T.surface600;
  p.cap = d ? T.surface600 : T.surface800;
  p.pointer = d ? theme::mix(T.text, hex(0xFFFFFF), 0.5f) : T.text;
  p.plate = theme::withAlpha(T.well, 0.88f);
  return p;
}
ImU32 bandCol(int b, const Pal& P) {
  static const ImU32 base[4] = {hex(0xCF7A74), hex(0xD9C25F), hex(0xCED671), hex(0xC9D5D4)};
  return b == 3 ? (theme::isDark() ? base[3] : P.text) : theme::lit(base[b]);
}
ImU32 bandText(int b, const Pal& P) { return lift(bandCol(b, P), P.text, 4.5f, {P.panel, P.field}); }

// A display: the well with its inner shade and border.
void wellFrame(ImDrawList* dl, const skin::Form& f, ImVec2 p0, ImVec2 p1, const Pal& P) {
  audit::group(p0, p1, "display");
  skin::gradientRect(dl, p0, p1, P.well, P.wellHi, f.d(theme::kRadiusSmBase));
  dl->AddRectFilledMultiColor(p0, ImVec2(p1.x, p0.y + f.d(4)), IM_COL32(0, 0, 0, theme::isDark() ? 60 : 18), IM_COL32(0, 0, 0, theme::isDark() ? 60 : 18), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
  dl->AddRect(p0, p1, P.line, f.d(theme::kRadiusSmBase));
}
// One band tab: its name, a stripe in its colour while selected, and what the band takes off now.
bool bandTabButton(const skin::Form& f, int band, const crest::Rect& r, bool selected, float gain, const Pal& P) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = f.p(r.x, r.y), p1 = f.p(r.x1(), r.y1());
  ImGui::PushID(band);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##maxband", ImVec2(p1.x - p0.x, p1.y - p0.y));
  gsf::live::item(("bands/band[#band:" + std::to_string(band + 1) + "]").c_str());
  static const char* const kSpoken[4] = {i18n::N_("Low band"), i18n::N_("Mid band"), i18n::N_("High band"), i18n::N_("Master band")};
  a11ytree::node(a11y::Role::Tab, i18n::tr(kSpoken[band & 3]));
  a11ytree::states(selected ? a11y::state::Selected : 0);
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImGui::PopID();
  // K-544 (batch 4): the four tabs are one track (the caller draws it); the chosen tab is the soft tint of its band's
  // colour, inset 2 px at the track's ends and 1 px at a joint (they were separate raised boxes with a side stripe)
  const ImVec2 f0(p0.x + f.d(band == 0 ? 2.0f : 1.0f), p0.y + f.d(2.0f)), f1(p1.x - f.d(band == kMsBands - 1 ? 2.0f : 1.0f), p1.y - f.d(2.0f));
  const theme::FaceLook l = gl::ui::face::segment(dl, f0, f1, f.d(3.0f), selected, hov, held, false, bandCol(band, P), "crest::bandTab");
  const float barH = 4, barPad = 8;
  skin::label(dl, f, r.x, r.y + 2, r.w, r.h - barH - barPad, kBand[band], l.text, 0, 11.0f, 1, true);
  const ImVec2 g0 = f.p(r.x + barPad, r.y1() - barH - barPad * 0.75f), g1 = f.p(r.x1() - barPad, r.y1() - barPad * 0.75f);
  // The band's gain-reduction meter (what it takes off now, 0 to 18 dB, from the right): its empty track is a faint wash
  // of the text colour on whatever face is under it, so it reads as a meter in both themes and on a chosen or plain tab
  // (it was the field colour: a dark bar in Dark, all but gone in Light, and it read as an underline)
  dl->AddRectFilled(g0, g1, theme::withAlpha(P.text, 0.16f), f.d(1));
  const float q = std::clamp(-gain / 18.0f, 0.0f, 1.0f);
  if (q > 0.002f) dl->AddRectFilled(ImVec2(g1.x - (g1.x - g0.x) * q, g0.y), g1, bandCol(band, P), f.d(1));
  return clicked;
}

struct MaxUi {
  int band = 3;
  bool init = false;
  int dragPt = -1, dragTen = -1, menuPt = -1;
  bool vis[8] = {true, true, true, true, true, true, true, true};
  float speed = 0.5f;
  std::vector<float> spare;
  bool lockSpare = false;
  // Monitor (reference engine).
  int view = 0;  // 0 monitor, 1 bands
  bool paused = false;
  uint32_t lastHead = 0;
  double headF = 0;
  std::vector<float> cache;
  // Spectrum and heatmap.
  bool hist = true, heat = false;
  int histRange = 1, histSlope = 3, histSmooth = 1, histSource = 0, heatPos = 2;
  std::vector<float> spec, heatMap;
  int heatHead = 0;
  double heatLast = 0;
  // Motion.
  float grShow[kMsBands] = {0, 0, 0, 0}, dot = 0;
  // Dev (GL_CREST_DEV, screenshots and tests): a menu opened on the first frames (1 options, 2 point, 3 linear phase).
  int devMenu = 0, devMenuFrames = 0;
  bool devDemo = false;  // a frozen picture of traces and gains (the offscreen runs have no signal)
};
MaxUi& maxUi(uint64_t key) {
  static std::map<uint64_t, MaxUi> m;
  return m[key];
}

// Dev (screenshots and tests, never set in normal use): "view=1", "pause=1", "menu=1|2|3", "demo=1", separated by commas.
void applyDevState(MaxUi& u) {
  const char* e = std::getenv("GL_CREST_DEV");
  if (!e) return;
  const std::string s(e);
  auto num = [&](const char* key, int fallback) {
    const size_t at = s.find(key);
    return at == std::string::npos ? fallback : std::atoi(s.c_str() + at + std::strlen(key));
  };
  u.view = num("view=", u.view);
  u.paused = num("pause=", 0) == 1;
  u.devMenu = num("menu=", 0);
  u.heat = num("heat=", u.heat ? 1 : 0) == 1;
  if (num("glyphs=", 1) == 0)
    for (bool& v : u.vis) v = false;
  if (num("demo=", 0) == 1) {
    constexpr int K = MasterScope::kFrames, S = kMsBands * 4 + 1;
    u.devDemo = u.paused = true;
    u.cache.assign(static_cast<size_t>(K * S), 0.f);
    for (int i = 0; i < K; ++i) {
      const float beat = std::pow(1.0f - std::fmod(static_cast<float>(i) / 90.0f, 1.0f), 2.0f);
      for (int b = 0; b < kMsBands; ++b) {
        const float level = (0.25f + 0.55f * beat) * (b == 1 ? 0.7f : 1.0f);
        float* fr = u.cache.data() + static_cast<size_t>(i) * S + b * 4;
        fr[0] = level, fr[1] = level * 0.7f, fr[2] = level * 0.85f, fr[3] = -9.0f * beat * (b == 3 ? 0.5f : 1.0f);
      }
      u.cache[static_cast<size_t>(i) * S + S - 1] = 0.9f * (0.3f + 0.6f * beat);
    }
    u.lastHead = K - 1;
    u.headF = K - 1;
    u.spec.resize(160);
    for (int i = 0; i < 160; ++i) u.spec[static_cast<size_t>(i)] = -24.f - static_cast<float>(i) * 0.3f + 6.f * std::sin(static_cast<float>(i) * 0.2f);
  }
}
// Opens menu `which` for the dev state, at a fixed place inside the editor.
bool devOpens(MaxUi& u, int which, ImVec2 at) {
  if (u.devMenu != which || u.devMenuFrames > 2) return false;
  ++u.devMenuFrames;
  ImGui::SetNextWindowPos(at);
  return u.devMenuFrames == 2;
}

double curveXForDb(double db) { return std::log(2.0 * std::pow(10.0, db / 20.0) + 1.0) / std::log(9.0); }

// A band's points (all of them: a long curve has up to 64 on the reference engine).
struct Pts {
  int n = 3;
  double x[kMsLongCurve] = {0, 0.5, 1}, y[kMsLongCurve] = {0, 0.5, 0.5}, t[kMsLongCurve] = {0, 0, 0};
  int type[kMsLongCurve] = {0, 0, 0};
};
Pts readPts(const PluginState& st, int band, bool ref) {
  Pts p;
  if (ref) {
    const maxref::Curve c = masterRefCurve(st, band);
    p.n = c.n;
    for (int k = 0; k < c.n; ++k) p.x[k] = c.x[k], p.y[k] = c.y[k], p.t[k] = c.t[k], p.type[k] = c.type[k];
  } else {
    const DrawnCurve c = masterDrawnCurve(st, band);
    p.n = c.n;
    for (int k = 0; k < c.n; ++k) p.x[k] = c.x[k], p.y[k] = c.y[k], p.t[k] = c.t[k], p.type[k] = 0;
  }
  return p;
}

// Writes a whole drawn curve (points sorted by x) as one undo step.
void writeCurve(App& a, const PluginTarget& t, const PluginState& st, int band, const Pts& c, bool ref, const char* label) {
  PluginState ns = st;
  normalizePluginState(ns);
  const int np = std::min(c.n, kMsCurvePts);
  ns.params[static_cast<size_t>(msExt(band, MxPoints))] = static_cast<float>(np);
  for (int k = 0; k < np; ++k) {
    const int src = k == np - 1 ? c.n - 1 : k;  // a long curve's parameters keep the first points and the last
    ns.params[static_cast<size_t>(msExt(band, MxPt0 + k * 3))] = static_cast<float>(c.x[src]);
    ns.params[static_cast<size_t>(msExt(band, MxPt0 + k * 3 + 1))] = static_cast<float>(c.y[src]);
    ns.params[static_cast<size_t>(msExt(band, MxPt0 + k * 3 + 2))] = static_cast<float>(c.t[src]);
    if (ref) ns.params[static_cast<size_t>(MsRef0 + MrPtType0 + band * kMsCurvePts + k)] = static_cast<float>(c.type[src]);
  }
  if (ref) {
    if (c.n > kMsCurvePts) {
      LongCurve lc;
      lc.n = c.n;
      for (int k = 0; k < c.n; ++k)
        lc.x[k] = static_cast<float>(c.x[k]), lc.y[k] = static_cast<float>(c.y[k]), lc.t[k] = static_cast<float>(c.t[k]), lc.type[k] = c.type[k];
      ns.data = masterLongCurvesWith(st.data, band, &lc);
    } else {
      ns.data = masterLongCurvesWith(st.data, band, nullptr);
    }
  }
  setPluginState(a, t, ns, label);
}

double curveDb(double x) { return 20.0 * std::log10(std::max((std::pow(9.0, x) - 1.0) * 0.5, 1e-6)); }

void selectBand(App& a, const PluginTarget& t, MaxUi& u, int b, bool ref) {
  u.band = b;
  if (ref) pui::setParamValue(a, t, MsRef0 + MrTarget, b);  // stored as the reference stores it; solo follows it
}

// ---------------------------------------------------------------- curve editor
// x = input, y = output, both on the log9(2a + 1) scale (0.5 = 0 dBFS, 1 = +12 dB). Drawn engine: drag points,
// drag a segment's middle handle up / down for its tension, double-click to add
// a point, right-click a point for its shape. Parametric engine: the curve the
// thresholds / ratios give (read only; switch the engine to draw).
void curveArea(App& a, const PluginTarget& t, const PluginState& st, MaxUi& u, const skin::Form& f, const crest::Rect& area, float inDb, const Pal& P) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int b = u.band;
  const bool ref = ui::ival(st, MsRef0 + MrModel) == 1;
  const bool drawn = ui::ival(st, msExt(b, MxCurveMode)) == 1 || ref;
  const int rev = ui::ival(st, MsRef0 + MrRevision);
  const int maxPts = ref ? kMsLongCurve : kMsCurvePts;
  const ImVec2 p0 = f.p(area.x, area.y), p1 = f.p(area.x1(), area.y1());
  wellFrame(dl, f, p0, p1, P);
  const float pad = f.d(10);
  const ImU32 band = bandCol(b, P);
  ImVec2 q0(p0.x + pad, p0.y + pad), q1(p1.x - pad, p1.y - pad);
  auto X = [&](double x) { return q0.x + static_cast<float>(x) * (q1.x - q0.x); };
  auto Y = [&](double y) { return q1.y - static_cast<float>(y) * (q1.y - q0.y); };
  auto invX = [&](float x) { return std::clamp((x - q0.x) / (q1.x - q0.x), 0.0f, 1.0f); };
  auto invY = [&](float y) { return std::clamp((q1.y - y) / (q1.y - q0.y), 0.0f, 1.0f); };
  const double grid[5] = {-24, -12, -6, 0, 6};
  for (double g : grid) {
    double x = curveXForDb(g);
    ImU32 c = g == 0 ? P.gridStrong : P.grid;
    dl->AddLine(ImVec2(X(x), q0.y), ImVec2(X(x), q1.y), c);
    dl->AddLine(ImVec2(q0.x, Y(x)), ImVec2(q1.x, Y(x)), c);
    char lb[8];
    std::snprintf(lb, sizeof lb, "%+.0f", g);
    skin::label(dl, f, (X(x) - f.o.x) / f.s - 14, area.y1() - 12, 28, 10, g == 0 ? "0" : lb, P.dim, 0, kTinyPx, 1, false);
  }
  dl->AddLine(ImVec2(X(0), Y(0)), ImVec2(X(1), Y(1)), P.gridStrong);
  const maxref::Curve refC = ref ? masterRefCurve(st, b) : maxref::Curve{};
  const DrawnCurve oldC = ref ? DrawnCurve{} : masterDrawnCurve(st, b);
  const Pts c = readPts(st, b, ref);
  auto curveY = [&](double x) {
    if (ref) return maxref::curveAt(refC, x, rev);
    if (drawn) return oldC.at(x);
    const double a01 = (std::pow(9.0, x) - 1.0) * 0.5;
    return curveXForDb(masterCurve(st, b, 20.0 * std::log10(std::max(a01, 1e-6))));
  };
  constexpr int kSeg = 240;  // fine enough for the stepped point shapes
  ImVec2 pts[kSeg + 1];
  for (int i = 0; i <= kSeg; ++i) {
    const double x = i / static_cast<double>(kSeg);
    pts[i] = ImVec2(X(x), Y(std::clamp(curveY(x), 0.0, 1.0)));
  }
  // Reduction shading between the unity line and the curve above the knee.
  for (int i = 0; i < kSeg; ++i) {
    const double x0 = i / static_cast<double>(kSeg), x1 = (i + 1) / static_cast<double>(kSeg);
    if (pts[i].y <= Y(x0) && pts[i + 1].y <= Y(x1)) continue;
    ImVec2 q[4] = {ImVec2(pts[i].x, Y(x0)), ImVec2(pts[i + 1].x, Y(x1)), pts[i + 1], pts[i]};
    dl->AddConvexPolyFilled(q, 4, theme::withAlpha(band, 0.12f));
  }
  dl->AddPolyline(pts, kSeg + 1, drawn ? band : theme::withAlpha(P.text, 0.6f), 0, f.d(2.0f));
  if (inDb > -90) {
    const double x = curveXForDb(inDb), y = std::clamp(curveY(x), 0.0, 1.0);
    dl->AddLine(ImVec2(X(x), q1.y), ImVec2(X(x), Y(y)), theme::withAlpha(P.text, 0.25f));
    dl->AddCircleFilled(ImVec2(X(x), Y(y)), f.d(4), P.text);
  }
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##maxcurve", ImVec2(p1.x - p0.x, p1.y - p0.y));
  bool hov = ImGui::IsItemHovered();
  ImGuiIO& io = ImGui::GetIO();
  if (!drawn) {
    skin::label(dl, f, area.x + 8, area.y + 6, area.w - 16, 12, tr("Parametric curve"), P.dim, 0, kTextPx, 0, true);
    skin::label(dl, f, area.x + 8, area.y + 19, area.w - 16, 12, tr("Curves, Release 2 and the detector"), P.dim, 0, kTinyPx, 0, false);
    skin::label(dl, f, area.x + 8, area.y + 31, area.w - 16, 12, tr("apply to drawn curves"), P.dim, 0, kTinyPx, 0, false);
    if (hov) a.setHint("Curve from the thresholds / ratios · choose \"Drawn curve\" in the options to draw it");
    return;
  }
  // Handles.
  auto ptPos = [&](int k) { return ImVec2(X(c.x[k]), Y(c.y[k])); };
  auto tenPos = [&](int k) {  // middle of segment k-1 → k
    double xm = 0.5 * (c.x[k - 1] + c.x[k]);
    return ImVec2(X(xm), Y(std::clamp(curveY(xm), 0.0, 1.0)));
  };
  int nearPt = -1, nearTen = -1;
  float best = f.d(10);
  for (int k = 0; k < c.n; ++k) {
    ImVec2 q = ptPos(k);
    float d = std::hypot(io.MousePos.x - q.x, io.MousePos.y - q.y);
    if (d < best) best = d, nearPt = k;
  }
  if (nearPt < 0)
    for (int k = 1; k < c.n; ++k) {
      ImVec2 q = tenPos(k);
      float d = std::hypot(io.MousePos.x - q.x, io.MousePos.y - q.y);
      if (d < best) best = d, nearTen = k;
    }
  if (ImGui::IsItemActivated()) u.dragPt = nearPt, u.dragTen = nearTen;
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
    Pts e = c;
    if (u.dragPt >= 0 && u.dragPt < e.n) {
      int k = u.dragPt;
      double lo = k == 0 ? 0.0 : e.x[k - 1], hi = k == e.n - 1 ? 1.0 : e.x[k + 1];
      e.x[k] = k == 0 ? 0.0 : gl::clampSafe(static_cast<double>(invX(io.MousePos.x)), lo, hi);
      e.y[k] = invY(io.MousePos.y);
      writeCurve(a, t, st, b, e, ref, "move curve point");
    } else if (u.dragTen > 0 && u.dragTen < e.n) {
      int k = u.dragTen;
      double dir = e.y[k] >= e.y[k - 1] ? 1.0 : -1.0;
      e.t[k] = std::clamp(e.t[k] - dir * io.MouseDelta.y * 0.02, -1.0, 1.0);
      writeCurve(a, t, st, b, e, ref, "curve tension");
    }
  }
  if (ImGui::IsItemDeactivated()) u.dragPt = u.dragTen = -1;
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && nearPt < 0 && c.n < maxPts) {
    Pts e = c;
    double x = invX(io.MousePos.x);
    int at = 1;
    while (at < e.n && e.x[at] < x) ++at;
    for (int k = e.n; k > at; --k) e.x[k] = e.x[k - 1], e.y[k] = e.y[k - 1], e.t[k] = e.t[k - 1], e.type[k] = e.type[k - 1];
    e.x[at] = x, e.y[at] = invY(io.MousePos.y), e.t[at] = 0, e.type[at] = 0;
    ++e.n;
    writeCurve(a, t, st, b, e, ref, "add curve point");
  }
  auto removePt = [&](int k) {
    Pts e = c;
    for (int i = k; i + 1 < e.n; ++i) e.x[i] = e.x[i + 1], e.y[i] = e.y[i + 1], e.t[i] = e.t[i + 1], e.type[i] = e.type[i + 1];
    --e.n;
    writeCurve(a, t, st, b, e, ref, "remove curve point");
  };
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && nearPt > 0) {
    if (ref) {  // the segment's shape, or remove the point
      u.menuPt = nearPt;
      ImGui::OpenPopup("##mxpt");
    } else if (c.n > 2) {
      removePt(nearPt);
    }
  }
  if (devOpens(u, 2, ImVec2(X(c.x[1]), Y(c.y[1])))) u.menuPt = 1, ImGui::OpenPopup("##mxpt");
  if (ImGui::BeginPopup("##mxpt")) {
    const int k = u.menuPt;
    if (k > 0 && k < c.n) {
      static const char* shapes[13] = {i18n::N_("Single bend"), i18n::N_("Double bend"), i18n::N_("Hold"), i18n::N_("Stairs"), i18n::N_("Smooth stairs"), i18n::N_("Pulse"), i18n::N_("Wave"), i18n::N_("Single bend 2"), i18n::N_("Double bend 2"), i18n::N_("Half sine"), C_("curve shape", "Smooth"), i18n::N_("Single bend 3"), i18n::N_("Double bend 3")};
      for (int i = 0; i < 13; ++i)
        if (ImGui::MenuItem(i18n::tr(shapes[i]), nullptr, c.type[k] == i)) {
          Pts e = c;
          e.type[k] = i;
          writeCurve(a, t, st, b, e, ref, "curve point shape");
        }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Remove point"), nullptr, false, c.n > 2)) removePt(k);
    }
    ImGui::EndPopup();
  }
  for (int k = 1; k < c.n; ++k) {
    ImVec2 q = tenPos(k);
    dl->AddCircle(q, f.d(3.4f), k == nearTen || k == u.dragTen ? P.text : theme::withAlpha(P.dim, 0.8f), 12, 1.0f);
  }
  for (int k = 0; k < c.n; ++k) {
    ImVec2 q = ptPos(k);
    bool hl = k == nearPt || k == u.dragPt;
    dl->AddCircleFilled(q, f.d(hl ? 5.5f : 4.4f), hl ? P.text : band, 16);
    dl->AddCircle(q, f.d(hl ? 5.5f : 4.4f), P.well, 16, 1.0f);
  }
  {  // K-538 (--dev-input "sdlpt / pts crest.curve"): the points where they are drawn
    pui::DevPoints dp;
    dp.x0 = q0.x, dp.y0 = q0.y, dp.x1 = q1.x, dp.y1 = q1.y, dp.drag = u.dragPt, dp.hot = nearPt;
    for (int k = 0; k < c.n; ++k) dp.pts.push_back({c.x[k], c.y[k], c.t[k]}), dp.at.push_back(ptPos(k));
    pui::devPointsSet("crest.curve", dp);
  }
  // Exact values of the point under the pointer.
  const int shown = u.dragPt >= 0 ? u.dragPt : nearPt;
  if (shown >= 0 && shown < c.n) {
    char lb[48];
    std::snprintf(lb, sizeof lb, "IN %+.1f  OUT %+.1f dB", curveDb(c.x[shown]), curveDb(c.y[shown]));
    skin::label(dl, f, area.x + 8, area.y + 6, area.w - 16, 12, lb, P.text, 0, kTextPx, 0, false);
  }
  if (hov)
    a.setHint(nearPt >= 0 ? "Drag the point · right-click for its shape or to remove it"
              : nearTen > 0 ? "Drag up / down to bend the segment"
                            : "Double-click to add a point (input across, output up; the 0 dB lines cross in the middle)");
}

// A monitor label over the traces: on its own dark plate, so it reads whatever runs behind it.
// K-539: a band's name fits whole in its band (a narrow band's ran into the next one's, or over the edge).
bool bandNameFits(App& a, const skin::Form& f, float x0, float x1, const char* name) {
  return x1 - x0 >= a.fontMono->CalcTextSizeA(std::max(10.f, f.d(kTextPx)), FLT_MAX, 0.f, name).x + f.d(4 + 7 + 2);
}
void monitorTag(App& a, ImDrawList* dl, const skin::Form& f, float x, float y, const char* text, ImU32 col, const Pal& P, bool rightAligned = false) {
  const float size = std::max(10.f, f.d(kTextPx));
  const ImVec2 ts = a.fontMono->CalcTextSizeA(size, FLT_MAX, 0.f, text);
  const float padX = f.d(3.5f), padY = f.d(0.7f);
  const float x0 = rightAligned ? x - ts.x - 2 * padX : x;
  dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + ts.x + 2 * padX, y + ts.y + 2 * padY), P.plate, f.d(theme::kRadiusSmBase));
  dl->AddText(a.fontMono, size, ImVec2(x0 + padX, y + padY), col, text);
}

// ---------------------------------------------------------------- monitor (reference engine)
// Scrolling level and gain traces from the engine's monitor frames, over the
// output or input spectrum and an optional heatmap. Newest at the right.
void monitorRef(App& a, const PluginTarget& t, const PluginState& st, MaxUi& u, const skin::Form& f, const crest::Rect& area, const MasterScope* sc, const float* gr, const Pal& P) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = f.p(area.x, area.y), p1 = f.p(area.x1(), area.y1());
  wellFrame(dl, f, p0, p1, P);
  dl->PushClipRect(p0, p1, true);
  const ImU32 spectrumCol = theme::litRole(0x8BFC56), envCol = theme::litRole(0xFFBC40), gainCol = theme::litRole(0xDD4AEB), mainCol = theme::litRole(0x609E98);
  constexpr int K = MasterScope::kFrames, S = kMsBands * 4 + 1;
  ImGuiIO& io = ImGui::GetIO();
  if (u.cache.size() != static_cast<size_t>(K * S)) u.cache.assign(static_cast<size_t>(K * S), 0.f);
  if (sc && !u.paused) {
    const uint32_t h = sc->head.load(std::memory_order_acquire);
    if (h < u.lastHead || static_cast<double>(h) - u.headF > K / 4) u.headF = h;
    u.lastHead = h;
    float* out = u.cache.data();
    for (int i = 0; i < K; ++i) {
      for (int j = 0; j < S - 1; ++j) *out++ = sc->v[i][j].load(std::memory_order_relaxed);
      *out++ = sc->in[i].load(std::memory_order_relaxed);
    }
    u.headF += (static_cast<double>(h) - u.headF) * std::min(1.0, static_cast<double>(io.DeltaTime) * 24.0);
  }
  const uint32_t head = u.lastHead;
  auto frame = [&](int64_t i, int j) {
    if (i < 0 || i >= static_cast<int64_t>(head) || static_cast<int64_t>(head) - i >= K) return 0.f;
    return u.cache[static_cast<size_t>((i % K) * S + j)];
  };
  // Spectrum.
  constexpr int N = 160;
  if (u.spec.size() != N) u.spec.assign(N, -120.f);
  if (!u.paused) {
    float db[N];
    const ScopeTap* tap = u.histSource == 1 ? t.inputTap(a) : t.tap(a);
    pui::spectrum(tap, t.key() ^ (u.histSource == 1 ? 0x51ull : 0ull), N, db, a.engine.sampleRate());
    const float k = u.histSmooth == 0 ? 1.0f : u.histSmooth == 1 ? 0.45f : 0.15f;
    for (int i = 0; i < N; ++i) u.spec[static_cast<size_t>(i)] += (db[i] - u.spec[static_cast<size_t>(i)]) * k;
  }
  const float range = u.histRange == 0 ? 60.f : u.histRange == 1 ? 90.f : 120.f;
  auto specDb = [&](int i) {  // with the pivot slope around 1 kHz
    const float frac = (static_cast<float>(i) + 0.5f) / N;
    const double hz = pui::xToFreq(frac, 0.f, 1.f);
    return u.spec[static_cast<size_t>(i)] + static_cast<float>(u.histSlope) * std::log2(static_cast<float>(hz) / 1000.f);
  };
  // Heatmap.
  constexpr int HC = 128, HB = 40;
  if (u.heat) {
    if (u.heatMap.size() != HC * HB) u.heatMap.assign(HC * HB, -120.f);
    const double now = ImGui::GetTime();
    if (!u.paused && now - u.heatLast > 1.0 / 30.0) {
      u.heatLast = now;
      u.heatHead = (u.heatHead + 1) % HC;
      for (int y = 0; y < HB; ++y) {
        float m = -120.f;
        for (int i = y * N / HB; i < (y + 1) * N / HB; ++i) m = std::max(m, specDb(i));
        u.heatMap[static_cast<size_t>(u.heatHead * HB + y)] = m;
      }
    }
    const float H = p1.y - p0.y;
    const float top = u.heatPos == 1 ? p0.y + H * 0.5f : p0.y, bot = u.heatPos == 0 ? p0.y + H * 0.5f : p1.y;
    const float cw = (p1.x - p0.x) / HC, ch = (bot - top) / HB;
    for (int c = 0; c < HC; ++c) {
      const int col = (u.heatHead - c + HC) % HC;
      const float x1 = p1.x - static_cast<float>(c) * cw;
      for (int y = 0; y < HB; ++y) {
        const float v = (u.heatMap[static_cast<size_t>(col * HB + y)] + range) / range;
        if (v < 0.08f) continue;
        const float q = std::min(v, 1.0f);
        const ImU32 cc = q < 0.6f ? theme::withAlpha(theme::litRole(0x23889D), q * 1.2f) : theme::withAlpha(envCol, 0.5f + (q - 0.6f));
        const float yb = bot - static_cast<float>(y) * ch;
        dl->AddRectFilled(ImVec2(x1 - cw, yb - ch), ImVec2(x1, yb), cc);
      }
    }
  }
  const bool refm = true;
  const double fl = maxref::splitHz(ui::val(st, MsRef0 + MrRaw0)), fh = maxref::splitHz(ui::val(st, MsRef0 + MrRaw0 + 2));
  const float x1 = pui::freqToX(fl, p0.x, p1.x - p0.x), x2 = pui::freqToX(fh, p0.x, p1.x - p0.x);
  (void)refm;
  if (u.view == 0) {
    if (u.hist) {
      ImVec2 pts[N];
      for (int k = 0; k < N; ++k)
        pts[k] = ImVec2(p0.x + (p1.x - p0.x) * (static_cast<float>(k) + 0.5f) / N, p1.y - std::clamp((specDb(k) + range) / (range + 6.f), 0.0f, 1.0f) * (p1.y - p0.y));
      for (int k = 0; k + 1 < N; ++k) {
        ImVec2 q[4] = {pts[k], pts[k + 1], ImVec2(pts[k + 1].x, p1.y), ImVec2(pts[k].x, p1.y)};
        dl->AddConvexPolyFilled(q, 4, theme::withAlpha(spectrumCol, 0.07f));
      }
      dl->AddPolyline(pts, N, theme::withAlpha(spectrumCol, 0.40f), 0, 1.0f);
    }
    const float xs[4] = {p0.x, x1, x2, p1.x};
    for (int b = 0; b < 3; ++b)
      if (b == u.band) dl->AddRectFilled(ImVec2(xs[b], p0.y), ImVec2(xs[b + 1], p1.y), theme::withAlpha(bandCol(b, P), 0.06f));
  }
  // One lane of scrolling traces.
  static std::vector<ImVec2> line, gain;
  auto lane = [&](ImVec2 q0, ImVec2 q1, int band, bool selected) {
    const float w = q1.x - q0.x, h = q1.y - q0.y;
    dl->PushClipRect(q0, q1, true);
    auto yDb = [&](float v) { return q0.y + std::clamp((6.f - 20.f * std::log10(std::max(v, 1e-6f))) / 66.f, 0.f, 1.f) * h; };
    if (u.vis[6]) {  // level markers
      for (float m : {0.f, -6.f, -12.f, -24.f, -48.f}) {
        const float y = q0.y + (6.f - m) / 66.f * h;
        dl->AddLine(ImVec2(q0.x, y), ImVec2(q1.x, y), m == 0 ? P.gridStrong : P.grid);
      }
    }
    const int fpc = std::clamp(static_cast<int>(std::lround(8.f - u.speed * 7.f)), 1, 8);
    const int cols = std::min(static_cast<int>(w / f.d(1.4f)), (K - 2) / fpc);
    const float dx = w / static_cast<float>(cols);
    const int64_t base = static_cast<int64_t>(std::floor(u.headF / fpc)) * fpc;
    const float frac = static_cast<float>((u.headF - static_cast<double>(base)) / fpc);
    line.clear(), gain.clear();
    bool anyEnv = false, anyGain = false;
    for (int i = -1; i <= cols; ++i) {
      const int64_t end = base - static_cast<int64_t>(i) * fpc;
      float inP = 0, outP = 0, env = 0, g = 0, mainP = 0;
      for (int64_t q = end - fpc; q < end; ++q) {
        inP = std::max(inP, frame(q, band * 4)), outP = std::max(outP, frame(q, band * 4 + 1));
        env = std::max(env, frame(q, band * 4 + 2)), g = std::min(g, frame(q, band * 4 + 3));
        mainP = std::max(mainP, frame(q, S - 1));
      }
      const float x = q1.x - (static_cast<float>(i) - frac) * dx;
      if (u.vis[0] && band == 3 && mainP > 0) dl->AddRectFilled(ImVec2(x, yDb(mainP)), ImVec2(x + dx, q1.y), theme::withAlpha(mainCol, 0.22f));
      if (u.vis[1] && inP > 0) dl->AddRectFilled(ImVec2(x, yDb(inP)), ImVec2(x + dx, q1.y), theme::withAlpha(bandCol(band, P), 0.28f));
      if (u.vis[2] && outP > 0) dl->AddRectFilled(ImVec2(x, yDb(outP)), ImVec2(x + dx, q1.y), theme::withAlpha(bandCol(band, P), selected ? 0.55f : 0.42f));
      anyEnv = anyEnv || env > 1e-4f, anyGain = anyGain || g < -0.02f;
      line.push_back(ImVec2(x + dx * 0.5f, env > 1e-4f ? yDb(env) : q1.y + f.d(4)));  // silence leaves no floor line
      gain.push_back(ImVec2(x + dx * 0.5f, q0.y + std::clamp(-g / 24.f, 0.f, 1.f) * h));
    }
    if (u.vis[3] && anyEnv) dl->AddPolyline(line.data(), static_cast<int>(line.size()), theme::withAlpha(envCol, 0.85f), 0, f.d(1.1f));
    if (u.vis[4] && anyGain) {  // nothing taken off: no line, the lane stays clean
      for (size_t i = 0; i + 1 < gain.size(); ++i) {
        ImVec2 q[4] = {ImVec2(gain[i].x, q0.y), ImVec2(gain[i + 1].x, q0.y), gain[i + 1], gain[i]};
        if (gain[i].y > q0.y + 0.5f || gain[i + 1].y > q0.y + 0.5f) dl->AddConvexPolyFilled(q, 4, theme::withAlpha(gainCol, 0.22f));
      }
      dl->AddPolyline(gain.data(), static_cast<int>(gain.size()), theme::withAlpha(gainCol, 0.95f), 0, f.d(1.4f));
    }
    dl->PopClipRect();
  };
  // The dB scale of the full-height view, above everything drawn in the monitor.
  auto dbScale = [&] {
    if (!u.vis[6]) return;
    for (float m : {0.f, -6.f, -12.f, -24.f, -48.f}) {
      char lb[8];
      std::snprintf(lb, sizeof lb, "%.0f", static_cast<double>(m));
      monitorTag(a, dl, f, p1.x - f.d(3), std::max(p0.y + f.d(2), p0.y + (6.f - m) / 66.f * (p1.y - p0.y) - f.d(6.5f)), lb, P.text, P, true);
    }
  };
  if (u.view == 0) {
    lane(p0, p1, u.band, true);
    if (u.vis[5]) {  // all the bands' gain envelopes in their colours
      for (int b = 0; b < kMsBands; ++b) {
        if (b == u.band && u.vis[4]) continue;
        const int fpc = std::clamp(static_cast<int>(std::lround(8.f - u.speed * 7.f)), 1, 8);
        const float w = p1.x - p0.x;
        const int cols = std::min(static_cast<int>(w / f.d(1.4f)), (K - 2) / fpc);
        const float dx = w / static_cast<float>(cols);
        const int64_t base = static_cast<int64_t>(std::floor(u.headF / fpc)) * fpc;
        const float frac = static_cast<float>((u.headF - static_cast<double>(base)) / fpc);
        gain.clear();
        bool anyG = false;
        for (int i = -1; i <= cols; ++i) {
          const int64_t end = base - static_cast<int64_t>(i) * fpc;
          float g = 0;
          for (int64_t q = end - fpc; q < end; ++q) g = std::min(g, frame(q, b * 4 + 3));
          anyG = anyG || g < -0.02f;
          gain.push_back(ImVec2(p1.x - (static_cast<float>(i) - frac) * dx + dx * 0.5f, p0.y + std::clamp(-g / 24.f, 0.f, 1.f) * (p1.y - p0.y)));
        }
        if (anyG) dl->AddPolyline(gain.data(), static_cast<int>(gain.size()), theme::withAlpha(bandCol(b, P), 0.8f), 0, f.d(1.2f));
      }
    }
    for (double dec : {10.0, 100.0, 1000.0, 10000.0})
      for (int m = 1; m <= 9; ++m) {
        const double hz = dec * m;
        if (hz < 20 || hz > 20000) continue;
        const float gx = pui::freqToX(hz, p0.x, p1.x - p0.x);
        dl->AddLine(ImVec2(gx, p0.y), ImVec2(gx, p1.y), m == 1 ? P.grid : theme::withAlpha(P.grid, 0.5f));
      }
    for (int b = 0; b < 3; ++b) {
      const float xl = b == 0 ? p0.x : b == 1 ? x1 : x2;
      if (bandNameFits(a, f, xl, b == 0 ? x1 : b == 1 ? x2 : p1.x, kBand[b])) monitorTag(a, dl, f, xl + f.d(4), p1.y - f.d(18), kBand[b], b == u.band ? bandText(b, P) : P.dim, P);
    }
    dbScale();
  } else {
    const float H = (p1.y - p0.y) / 4.f;
    for (int b = 0; b < kMsBands; ++b) {
      const ImVec2 q0(p0.x, p0.y + H * static_cast<float>(b)), q1(p1.x, q0.y + H);
      if (b == u.band) dl->AddRectFilled(q0, q1, theme::withAlpha(bandCol(b, P), 0.07f));
      lane(q0, ImVec2(q1.x, q1.y - 1), b, b == u.band);
      dl->AddLine(ImVec2(q0.x, q1.y), q1, P.gridStrong);
      char lb[32];
      std::snprintf(lb, sizeof lb, "%s  %+.1f dB", kBand[b], gr[b] > -0.05f ? 0.0 : static_cast<double>(gr[b]));
      monitorTag(a, dl, f, q0.x + f.d(4), q0.y + f.d(3), lb, bandText(b, P), P);
    }
  }
  if (u.paused && !u.devDemo) monitorTag(a, dl, f, p0.x + (p1.x - p0.x) * 0.5f, p0.y + f.d(4), i18n::tr("PAUSED"), P.selText, P);
  dl->PopClipRect();
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##maxmon", ImVec2(p1.x - p0.x, p1.y - p0.y));
  a11ytree::node(a11y::Role::Image, i18n::tr("Monitor"));  // K-475 A8g
  static int drag = -1;
  if (u.view == 0) {
    if (ImGui::IsItemActivated()) {
      drag = std::fabs(io.MousePos.x - x1) < f.d(8) ? 0 : std::fabs(io.MousePos.x - x2) < f.d(8) ? 1 : -1;
      if (drag < 0) selectBand(a, t, u, io.MousePos.x < x1 ? 0 : io.MousePos.x < x2 ? 1 : 2, true);
    }
    if (ImGui::IsItemActive() && drag >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1)) {
      const double hz = pui::xToFreq(io.MousePos.x, p0.x, p1.x - p0.x);
      a.doc.setParam(t.pid(MsRef0 + MrRaw0 + (drag ? 2 : 0)), std::clamp(std::round(std::log2(hz / 30.0) / 0.000138227748), 0.0, 65536.0), true);
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture(), drag = -1;
    for (float x : {x1, x2}) dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), theme::withAlpha(P.text, 0.5f), f.d(1.4f));
    skin::hint(a, "Band levels and gain over time on the spectrum · click a band to edit it · drag a split line to move it");
  } else {
    if (ImGui::IsItemActivated()) selectBand(a, t, u, std::clamp(static_cast<int>((io.MousePos.y - p0.y) / ((p1.y - p0.y) / 4.f)), 0, 3), true);
    skin::hint(a, "All four bands over time · click a lane to edit that band");
  }
}

// ---------------------------------------------------------------- monitor
void monitorArea(App& a, const PluginTarget& t, const PluginState& st, MaxUi& u, const skin::Form& f, const crest::Rect& area, const float* gr, const Pal& P) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = f.p(area.x, area.y), p1 = f.p(area.x1(), area.y1());
  wellFrame(dl, f, p0, p1, P);
  const ImU32 spectrumCol = theme::litRole(0x8BFC56);
  const int N = 160;
  float db[N];
  pui::spectrum(t.tap(a), t.key(), N, db, a.engine.sampleRate());
  if (u.vis[2]) {
    ImVec2 pts[N];
    for (int k = 0; k < N; ++k)
      pts[k] = ImVec2(p0.x + (p1.x - p0.x) * (k + 0.5f) / N, p1.y - std::clamp((db[k] + 90.0f) / 96.0f, 0.0f, 1.0f) * (p1.y - p0.y));
    for (int k = 0; k + 1 < N; ++k) {
      ImVec2 q[4] = {pts[k], pts[k + 1], ImVec2(pts[k + 1].x, p1.y), ImVec2(pts[k].x, p1.y)};
      dl->AddConvexPolyFilled(q, 4, theme::withAlpha(spectrumCol, 0.10f));
    }
    dl->AddPolyline(pts, N, theme::withAlpha(spectrumCol, 0.55f), 0, 1.0f);
  }
  pui::drawFreqGrid(dl, p0, p1, 24, false);
  const bool refm = ui::ival(st, MsRef0 + MrModel) == 1;  // J-35: reference engine stores the raw split values
  double fl = refm ? maxref::splitHz(ui::val(st, MsRef0 + MrRaw0)) : ui::val(st, MsLowFreq);
  double fh = refm ? maxref::splitHz(ui::val(st, MsRef0 + MrRaw0 + 2)) : ui::val(st, MsHighFreq);
  float x1 = pui::freqToX(fl, p0.x, p1.x - p0.x), x2 = pui::freqToX(fh, p0.x, p1.x - p0.x);
  float xs[4] = {p0.x, x1, x2, p1.x};
  for (int b = 0; b < 3; ++b) {
    if (b == u.band) dl->AddRectFilled(ImVec2(xs[b], p0.y), ImVec2(xs[b + 1], p1.y), theme::withAlpha(bandCol(b, P), 0.08f));
    if (u.vis[4]) {
      float hh = std::min(1.0f, -gr[b] / 24.0f) * (p1.y - p0.y - 24);
      if (hh > 1) dl->AddRectFilled(ImVec2(xs[b] + 5, p0.y + 4), ImVec2(xs[b + 1] - 5, p0.y + 4 + hh), theme::withAlpha(bandCol(b, P), 0.35f), 2);
    }
    if (bandNameFits(a, f, xs[b], xs[b + 1], kBand[b])) monitorTag(a, dl, f, xs[b] + f.d(4), p1.y - f.d(18), kBand[b], b == u.band ? bandText(b, P) : P.dim, P);
  }
  // J-68: scrolling gain envelopes of all four bands in their colours (the
  // reference's main monitor layer): newest at the right, 0 dB at the top,
  // −24 dB at the bottom; sampled from the engine's per-block reduction.
  if (u.vis[5]) {
    struct GrHist {
      enum { N = 512 };
      float v[4][N] = {};
      int head = 0;
      double last = -1;
    };
    static std::map<uint64_t, GrHist> hists;
    GrHist& h = hists[t.key()];
    const double now = ImGui::GetTime();
    if (h.last < 0) h.last = now;
    for (int guard = 0; now - h.last >= 1.0 / 60.0 && guard < 8; ++guard) {
      h.last += 1.0 / 60.0;
      h.head = (h.head + 1) % static_cast<int>(GrHist::N);
      for (int b = 0; b < 4; ++b) h.v[b][h.head] = std::min(0.0f, gr[b]);
    }
    if (now - h.last > 1.0) h.last = now;
    const float w = p1.x - p0.x;
    const int cols = std::min(static_cast<int>(GrHist::N), static_cast<int>(w / 1.5f));
    const float dx = w / static_cast<float>(cols);
    for (int b = 0; b < 4; ++b) {
      ImVec2 prev;
      for (int i = 0; i < cols; ++i) {
        const float v = h.v[b][(h.head - i + static_cast<int>(GrHist::N)) % static_cast<int>(GrHist::N)];
        const ImVec2 q(p1.x - static_cast<float>(i) * dx, p0.y + 2 + std::clamp(-v / 24.0f, 0.0f, 1.0f) * (p1.y - p0.y - 16));
        if (i) dl->AddLine(prev, q, theme::withAlpha(bandCol(b, P), b == u.band ? 0.95f : 0.55f), f.d(b == u.band ? 1.8f : 1.3f));
        prev = q;
      }
    }
  }
  // Master reduction strip on the right edge.
  float hm = std::min(1.0f, -gr[3] / 24.0f) * (p1.y - p0.y);
  if (hm > 1) dl->AddRectFilled(ImVec2(p1.x - f.d(8), p0.y), ImVec2(p1.x - f.d(1), p0.y + hm), theme::withAlpha(bandCol(3, P), 0.7f));
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##maxmon", ImVec2(p1.x - p0.x, p1.y - p0.y));
  a11ytree::node(a11y::Role::Image, i18n::tr("Monitor"));  // K-475 A8g
  ImGuiIO& io = ImGui::GetIO();
  static int drag = -1;
  if (ImGui::IsItemActivated()) {
    drag = std::fabs(io.MousePos.x - x1) < f.d(8) ? 0 : std::fabs(io.MousePos.x - x2) < f.d(8) ? 1 : -1;
    if (drag < 0) u.band = io.MousePos.x < x1 ? 0 : io.MousePos.x < x2 ? 1 : 2;
  }
  if (ImGui::IsItemActive() && drag >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1))
  {
    const double hz = pui::xToFreq(io.MousePos.x, p0.x, p1.x - p0.x);
    if (refm)
      a.doc.setParam(t.pid(MsRef0 + MrRaw0 + (drag ? 2 : 0)), std::clamp(std::round(std::log2(hz / 30.0) / 0.000138227748), 0.0, 65536.0), true);
    else
      a.doc.setParam(t.pid(drag ? MsHighFreq : MsLowFreq), hz, true);
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture(), drag = -1;
  for (float x : {x1, x2}) dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), theme::withAlpha(P.text, 0.5f), f.d(1.4f));
  skin::hint(a, "Output spectrum and bands · click a band to edit it · drag a split line to move it");
}

// Display-layer glyphs: SVG icons on the old glyphs' grid (half the glyph box per unit).
void glyphDots(ImDrawList* dl, ImVec2 c, float s, ImU32 col) { ::gl::ui::drawIconGlyph(dl, ::gl::ui::Icon::DisplayDots, c, s * 0.34f, 0.0f, col); }
void glyphBars(ImDrawList* dl, ImVec2 c, float s, ImU32 col) { ::gl::ui::drawIconGlyph(dl, ::gl::ui::Icon::DisplayBars, c, s * 0.32f, 0.0f, col); }  // a shade inside: the bars sit on part pixels at 1.5x
void glyphLine(ImDrawList* dl, ImVec2 c, float s, ImU32 col) { ::gl::ui::drawIconGlyph(dl, ::gl::ui::Icon::DisplayLine, c, s * 0.34f, 1.3f, col); }

// The heatmap's own glyph: a small block of cells, unlike the bars and lines beside it.
void glyphHeat(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
  static constexpr float kCell[3][4] = {{0.45f, 0.70f, 1.00f, 0.70f}, {0.70f, 1.00f, 0.70f, 0.45f}, {1.00f, 0.70f, 0.45f, 0.45f}};
  const float gap = std::max(1.0f, std::round(s / 24.0f));
  const float cell = std::max(2.0f, std::round((s * 0.60f - 3.0f * gap) / 4.0f));
  const float x0 = std::round(c.x - (4.0f * cell + 3.0f * gap) * 0.5f), y0 = std::round(c.y - (3.0f * cell + 2.0f * gap) * 0.5f);
  const float alpha = static_cast<float>((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
  for (int r = 0; r < 3; ++r)
    for (int k = 0; k < 4; ++k) {
      const ImVec2 a(x0 + static_cast<float>(k) * (cell + gap), y0 + static_cast<float>(r) * (cell + gap));
      dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), theme::withAlpha(col, alpha * kCell[r][k]), 1.0f);
    }
}

// Dev (GL_CREST_TRACE, tests): the editor's own items only; an open menu floats above them.
ImGuiWindow*& auditWindow() {
  static ImGuiWindow* w = nullptr;
  return w;
}
void auditItem(ImGuiID id, ImVec2 p0, ImVec2 p1) {
  if (ImGui::GetCurrentWindow() == auditWindow()) audit::item(id, p0, p1);
}
}  // namespace

// ===================================================================== gl.master (Dusk Grid layout)
namespace {

constexpr float kCrW = 980.0f, kCrH = 664.0f;

// The text of a reference word under its knob: dB, ms, Hz, percent, as the engine reads it.
enum Law { kNone, kGain, kTime, kTime2, kSplit, kCut, kMix, kSep, kSat };
std::function<std::string(double)> lawFmt(Law law) {
  if (law == kNone) return {};
  return [law](double v) {
    char buf[32];
    switch (law) {
      case kGain: {
        const double g = maxref::gain7(v);
        if (g <= 0) std::snprintf(buf, sizeof buf, "-inf dB");
        else std::snprintf(buf, sizeof buf, "%+.1f dB", 20.0 * std::log10(g));
        break;
      }
      case kTime: std::snprintf(buf, sizeof buf, "%.1f ms", maxref::timeMs(v)); break;
      case kTime2: std::snprintf(buf, sizeof buf, "%.0f ms", 2.0 * maxref::timeMs(v)); break;
      case kSplit: {
        const double hz = maxref::splitHz(v);
        if (hz >= 1000) std::snprintf(buf, sizeof buf, "%.2f kHz", hz / 1000.0);
        else std::snprintf(buf, sizeof buf, "%.0f Hz", hz);
        break;
      }
      case kCut:
        if (v < 0) std::snprintf(buf, sizeof buf, "Off");
        else std::snprintf(buf, sizeof buf, "%.0f Hz", maxref::lowCutHz(v));
        break;
      case kMix: std::snprintf(buf, sizeof buf, "%.0f%%", v / 10.0); break;
      case kSep: std::snprintf(buf, sizeof buf, "%+.0f%%", v / 10.0); break;
      case kSat:
        if (v == 0) std::snprintf(buf, sizeof buf, "Off");
        else std::snprintf(buf, sizeof buf, "%s %.0f%%", v < 0 ? "A" : "B", std::fabs(v) / 10.0);
        break;
      default: buf[0] = 0;
    }
    return std::string(buf);
  };
}

// Dev (GL_CREST_TRACE, tests): the alignment findings inside the editor, for the frame as drawn.
void reportAudit(const audit::Report& rep, const dusk::Canvas& cv) {
  static int frame = 0;
  if (++frame % 8 != 0) return;
  const ImVec2 a0 = cv.p(0, 0), a1 = cv.p(kCrW, kCrH);
  const ImRect room = ImGui::GetCurrentWindow()->InnerRect;
  const bool scrolls = room.GetWidth() < cv.d(kCrW) - 1 || ImGui::GetCurrentWindow()->ScrollMax.x > 0 || ImGui::GetCurrentWindow()->ScrollMax.y > 0;
  int shown = 0;
  for (const align::Finding& x : rep.findings) {
    if (x.a.x0 < a0.x - 1 || x.a.y0 < a0.y - 1 || x.a.x1 > a1.x + 1 || x.a.y1 > a1.y + 1) continue;
    if (scrolls && x.rule != "overlap") continue;  // a small main window: the rest scrolls, cut off at the window's edge
    // The Dusk Grid faces lift a lit label 1 to 2 px (the pressed look) and card titles sit above the first knob row:
    // the baseline and caption-centring rules of the old grid do not apply; overlaps, rows, gaps and cut text do.
    if (x.rule == "baseline" || x.rule == "label") continue;
    std::printf("crest-finding: %s\n", align::describe(x).c_str());
    ++shown;
  }
  int texts = 0;
  for (const align::Text& x : rep.scene.texts)
    if (x.r.x0 >= a0.x - 1 && x.r.y0 >= a0.y - 1 && x.r.x1 <= a1.x + 1 && x.r.y1 <= a1.y + 1) ++texts;
  std::printf("crest-audit: controls=%d texts=%d findings=%d inset=%d scale=%.3f form=%.1fx%.1f\n", static_cast<int>(rep.scene.ctls.size()), texts, shown,
              static_cast<int>(rep.issues.size()), static_cast<double>(cv.s), static_cast<double>(cv.d(kCrW)), static_cast<double>(cv.d(kCrH)));
  std::fflush(stdout);
}

// B2: the band's right slot on the plugin header row: the engine, and (reference) linear phase, oversampling and
// safety, or (legacy) the saturation oversampling.
const char* const kMxEng[2] = {i18n::N_("Legacy"), i18n::N_("Reference")};
const char* const kMxOsRef[4] = {i18n::N_("Off"), i18n::N_("2x"), i18n::N_("4x"), i18n::N_("8x")};
const char* const kMxOs[3] = {i18n::N_("Off"), i18n::N_("2x"), i18n::N_("4x")};
// Where the header drew the Linear phase switch (screen centre), for the dev place report (GL_CREST_TRACE).
std::map<uint64_t, ImVec2>& headerLinAt() {
  static std::map<uint64_t, ImVec2> m;
  return m;
}
pui::HeaderParts masterHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  const bool ref = sp && ui::ival(*sp, MsRef0 + MrModel) == 1;
  p.switchesW = ref ? hb2::total({hb2::segW(i18n::N_("Engine"), kMxEng, 2), hb2::togW(i18n::N_("Linear phase")), hb2::segW(i18n::N_("Oversample"), kMxOsRef, 4), hb2::togW(i18n::N_("Safety"))})
                    : hb2::total({hb2::segW(i18n::N_("Engine"), kMxEng, 2), hb2::segW(i18n::N_("Saturation oversampling"), kMxOs, 3)});
  p.switches = [](App& a2, const PluginTarget& t2) {
    const PluginState* s2 = t2.state(a2.doc.song());
    if (!s2) return;
    hb2::Row r;
    hb2::seg(a2, t2, r, MsRef0 + MrModel, i18n::N_("Engine"), kMxEng, 2, nullptr, nullptr, true);
    if (ui::ival(*s2, MsRef0 + MrModel) == 1) {
      hb2::tog(a2, t2, r, MsRef0 + MrLin, i18n::N_("Linear phase"), i18n::N_("Linear-phase band split"), true);
      const ImVec2 l0 = ImGui::GetItemRectMin(), l1 = ImGui::GetItemRectMax();
      headerLinAt()[t2.key()] = ImVec2((l0.x + l1.x) * 0.5f, (l0.y + l1.y) * 0.5f);
      hb2::seg(a2, t2, r, MsRef0 + MrOversample, i18n::N_("Oversample"), kMxOsRef, 4, nullptr, nullptr, true);
      hb2::tog(a2, t2, r, MsRef0 + MrSafetyOff, i18n::N_("Safety"), i18n::N_("Ceiling safety: on, or off (no ceiling safety)"), true, true);
    } else {
      hb2::seg(a2, t2, r, MsOversample, i18n::N_("Saturation oversampling"), kMxOs, 3);
    }
  };
  return p;
}
const pui::HeaderPartsReg kMasterHeader("gl.master", masterHeader);

}  // namespace

void editorMasterFl(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  MaxUi& u = maxUi(t.key());
  float gr[kMsBands] = {0, 0, 0, 0};
  float inLevel = -120;
  if (auto rt = ui::runtime(a, t)) {
    for (int b = 0; b < kMsBands; ++b) gr[b] = rt->bands[b].load();
    inLevel = rt->input.load();
  }
  const bool ref = ui::ival(st, MsRef0 + MrModel) == 1;
  if (!u.init) {  // the band the state selects
    u.init = true;
    if (ref) u.band = std::clamp(ui::ival(st, MsRef0 + MrTarget), 0, 3);
    applyDevState(u);
  }
  const MasterScope* scope = nullptr;
  if (ref)
    if (auto rt = ui::runtime(a, t)) scope = masterScope(rt->fx.get());
  {  // gain readouts: fast down, gentle back
    const float dt = ImGui::GetIO().DeltaTime;
    for (int k = 0; k < kMsBands; ++k) {
      const float v = std::min(0.f, gr[k]);
      u.grShow[k] = v < u.grShow[k] ? v : u.grShow[k] + (v - u.grShow[k]) * std::min(1.f, dt * 7.f);
      gr[k] = u.grShow[k];
    }
    if (u.devDemo) gr[0] = -6.2f, gr[1] = -3.1f, gr[2] = -1.4f, gr[3] = -2.4f;
  }
  const int b = std::clamp(u.band, 0, 3);
  auto P_ = [&](int k) { return msParam(b, k); };
  auto X = [&](int k) { return msExt(b, k); };
  auto RB = [&](int tag) { return MsRef0 + MrRaw0 + maxref::rawIndex(b, tag); };
  auto RG = [&](int g) { return MsRef0 + MrRaw0 + g; };
  auto S = [&](int legacy, int refParam) { return ref ? refParam : legacy; };
  const bool drawn = ref || ui::ival(st, X(MxCurveMode)) == 1;
  const Pal P = crestPal();

  ImGui::PushID("gl.master");
  // B2: under the plugin header the band's switches are on its row (masterHeader) and the band is left out; an
  // editor drawn alone (a device chain card) keeps its band.
  const bool hdr = pui::headerDrawn(t);
  const dusk::Canvas cv = dusk::begin(width, kCrW, kCrH, hdr ? 40.0f : 0.0f);
  dusk::lg::traceCanvas(cv);  // K-544: the canvas rect for the layout checks (only with GRIDLINE_EDITOR_GEO)
  skin::Form f;
  f.o = cv.o, f.s = cv.s, f.w = cv.d(kCrW), f.h = cv.d(kCrH);
  static const bool trace = std::getenv("GL_CREST_TRACE") != nullptr;
  const bool tracing = trace && !audit::on();
  if (tracing) {
    audit::begin();
    auditWindow() = ImGui::GetCurrentWindow();
    imhook::setItemHook(&auditItem);
  }
  const ImU32 tPre = theme::litRole(theme::role::kStamp), tPost = cv.c.mod, tSat = theme::litRole(theme::role::kMute), tEnv = cv.c.hot,
              tSplit = cv.c.mod, tBand = bandText(b, P);
  auto knob = [&](int param, float cx, float y, float diam, const char* label, float cellW, ImU32 tone, Law law) {
    dusk::tintKnob(a, t, cv, param, cx, y, diam, label, cellW, tone, false, ref ? lawFmt(law) : std::function<std::string(double)>{});
  };

  // ---- title band: name, engine, linear phase, oversampling, safety (reference) or saturation oversampling
  // (under the plugin header: on its row, masterHeader)
  if (!hdr) {
    dk::titleBand(a, cv, "gl.master", 0, 0, kCrW, 620);
    static const char* eng[2] = {"Legacy", "Reference"};
    dk::tag(cv, 402, 15, tr("ENGINE"), cv.c.textDim, true);
    dk::segTone(a, t, cv, MsRef0 + MrModel, 410, 8, 160, 24, eng, 2, cv.c.hot, 9.6f, 1, true);
    if (ref) {
      dk::toggleTone(a, t, cv, MsRef0 + MrLin, 578, 8, 120, 24, tr("Linear phase"), true, tPost, true);
      static const char* os[4] = {"Off", "2x", "4x", "8x"};
      dk::segTone(a, t, cv, MsRef0 + MrOversample, 706, 8, 150, 24, os, 4, tPre, 9.6f, 1, true);
      dk::toggleTone(a, t, cv, MsRef0 + MrSafetyOff, 864, 8, 104, 24, tr("Safety"), true, cv.c.led, true, true);
    } else {
      dk::tag(cv, 780, 15, tr("SATURATION OVERSAMPLING"), cv.c.textDim, true);
      static const char* os[3] = {"Off", "2x", "4x"};
      dk::segTone(a, t, cv, MsOversample, 788, 8, 180, 24, os, 3, tPre);
    }
  }

  // ---- transfer curve
  {
    char cap[48];
    std::snprintf(cap, sizeof cap, "%s  %s", kBand[b], drawn ? tr("DRAWN") : tr("PARAMETRIC"));
    dk::cardHead(cv, 12, 44, 340, 318, tr("Transfer curve"), bandCol(b, P), cap, tBand);
    const float tw = 320.0f / 4.0f;
    dusk::segTrack(cv, cv.p(22, 72), cv.p(342, 106));
    for (int k = 0; k < kMsBands; ++k)
    {
      if (bandTabButton(f, k, crest::Rect{22 + static_cast<float>(k) * tw, 72, tw, 34}, k == b, gr[k], P) && k != u.band) selectBand(a, t, u, k, ref);
      if (ImGui::IsItemHovered()) {  // what the bar under the name is
        char h[128];
        std::snprintf(h, sizeof h, i18n::tr("%s: %.1f dB taken off now (the meter under the name). Click to edit this band"), kBand[k],
                      static_cast<double>(std::max(0.0f, -gr[k])));
        a.setHint(h);
      }
    }
    float inDb = b == 3 ? inLevel : -120.f;
    if (scope) {  // the level the band's curve is reading now
      float lv = 0;
      const uint32_t h = scope->head.load(std::memory_order_acquire);
      for (uint32_t i = 1; i <= 6 && i <= h; ++i) lv = std::max(lv, scope->v[(h - i) % MasterScope::kFrames][b * 4 + 2].load(std::memory_order_relaxed));
      u.dot = lv > u.dot ? lv : u.dot + (lv - u.dot) * std::min(1.f, ImGui::GetIO().DeltaTime * 10.f);
      inDb = 20.f * std::log10(std::max(u.dot, 1e-6f));
    }
    curveArea(a, t, st, u, f, crest::Rect{22, 112, 320, 202}, inDb, P);
    // What the band takes off now.
    char lb[48];
    std::snprintf(lb, sizeof lb, "%+.1f dB", gr[b] > -0.05f ? 0.0 : static_cast<double>(gr[b]));
    dk::tag(cv, 22, 324, tr("GAIN TAKEN OFF"), cv.c.textDim);
    dk::tag(cv, 342, 324, lb, gr[b] < -0.05f ? cv.c.text : cv.c.textDim, true);
    const float k = std::clamp(-gr[b] / 18.0f, 0.0f, 1.0f);
    const ImVec2 g0 = cv.p(22, 342), g1 = cv.p(342, 348);
    cv.dl->AddRectFilled(g0, g1, cv.c.fieldBg, cv.d(2));
    if (k > 0.002f) cv.dl->AddRectFilled(ImVec2(g1.x - (g1.x - g0.x) * k, g0.y), g1, bandCol(b, P), cv.d(2));
  }

  // ---- monitor
  {
    dk::cardHead(cv, 360, 44, 608, 318, ref ? tr("Band monitor") : tr("Monitor"), tPost, ref ? (u.view == 0 ? tr("LEVELS AND GAIN") : tr("BANDS")) : nullptr);
    if (ref) monitorRef(a, t, st, u, f, crest::Rect{370, 72, 588, 236}, scope, gr, P);
    else monitorArea(a, t, st, u, f, crest::Rect{370, 72, 588, 236}, gr, P);
    if (dk::button(a, cv, "##mxopt", 370, 316, 28, 28, "...", true, false, 0, i18n::N_("Monitor options: spectrum, heatmap, spare state"))) ImGui::OpenPopup("##maxopt");
    if (devOpens(u, 1, cv.p(370, 140))) ImGui::OpenPopup("##maxopt");
    if (ImGui::BeginPopup("##maxopt")) {
      ImGui::MenuItem(i18n::tr("Lock the spare state"), nullptr, &u.lockSpare);
      if (ref) {
        if (ImGui::BeginMenu(i18n::tr("Spectrum"))) {
          ImGui::MenuItem(i18n::tr("Show"), nullptr, &u.hist);
          if (ImGui::MenuItem(i18n::tr("Of the output"), nullptr, u.histSource == 0)) u.histSource = 0;
          if (ImGui::MenuItem(i18n::tr("Of the input"), nullptr, u.histSource == 1)) u.histSource = 1;
          ImGui::Separator();
          static const char* ranges[3] = {i18n::N_("Range 60 dB"), i18n::N_("Range 90 dB"), i18n::N_("Range 120 dB")};
          for (int q = 0; q < 3; ++q)
            if (ImGui::MenuItem(i18n::tr(ranges[q]), nullptr, u.histRange == q)) u.histRange = q;
          ImGui::Separator();
          for (int q = 0; q <= 6; ++q) {
            char lt[32];
            std::snprintf(lt, sizeof lt, i18n::tr("Tilt %d dB per octave"), q);
            if (ImGui::MenuItem(lt, nullptr, u.histSlope == q)) u.histSlope = q;
          }
          ImGui::Separator();
          static const char* smooths[3] = {i18n::N_("No smoothing"), i18n::N_("Some smoothing"), i18n::N_("Long average")};
          for (int q = 0; q < 3; ++q)
            if (ImGui::MenuItem(i18n::tr(smooths[q]), nullptr, u.histSmooth == q)) u.histSmooth = q;
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(i18n::tr("Heatmap"))) {
          ImGui::MenuItem(i18n::tr("Show"), nullptr, &u.heat);
          static const char* where[3] = {i18n::N_("Top half"), i18n::N_("Bottom half"), i18n::N_("Whole monitor")};
          for (int q = 0; q < 3; ++q)
            if (ImGui::MenuItem(i18n::tr(where[q]), nullptr, u.heatPos == q)) u.heatPos = q;
          ImGui::EndMenu();
        }
      }
      ImGui::EndPopup();
    }
    // Layers: a glyph on its own face, lit in the colour of what it shows.
    // K-544 (batch 4): the layer glyphs are one track of joined cells (each still its own on/off), 8 px after "..."
    const int ng = ref ? 8 : 4;
    const float gx0 = 406, gw = 28;
    dusk::segTrack(cv, cv.p(gx0, 316), cv.p(gx0 + gw * static_cast<float>(ng), 344));
    auto glyph = [&](const char* id, float x, bool& on, uint32_t role, void (*draw)(ImDrawList*, ImVec2, float, ImU32), const char* hint) {
      const ImVec2 p0 = cv.p(x, 316), p1 = cv.p(x + gw, 344);
      const int gi = static_cast<int>((x - gx0) / gw + 0.5f);
      ImGui::PushID(id);
      ImGui::SetCursorScreenPos(p0);
      ImGui::InvisibleButton("##g", ImVec2(p1.x - p0.x, p1.y - p0.y));
      gsf::live::autoItem(id);
      a11ytree::node(a11y::Role::Toggle, hint ? hint : "");
      a11ytree::states(on ? a11y::state::Pressed : 0);
      if (ImGui::IsItemClicked()) on = !on;
      const bool hov = ImGui::IsItemHovered();
      if (hint && hov) a.setHint(hint);
      ImGui::PopID();
      const ImU32 lit = theme::litRole(role);
      const ImVec2 f0(p0.x + cv.d(gi == 0 ? 2.0f : 1.0f), p0.y + cv.d(2.0f)), f1(p1.x - cv.d(gi == ng - 1 ? 2.0f : 1.0f), p1.y - cv.d(2.0f));
      gl::ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, ImGui::IsItemActive(), false, lit, "crest::layer");
      draw(cv.dl, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), std::min(f1.x - f0.x, f1.y - f0.y),
           on ? lit : theme::mix(lit, cv.c.textDim, 0.55f));
    };
    float gx = gx0;
    if (ref) {
      glyph("mvm", gx, u.vis[0], 0x609E98, glyphBars, i18n::tr("Main input peaks")), gx += gw;
      glyph("mvi", gx, u.vis[1], 0xC9B465, glyphBars, i18n::tr("Band input peaks")), gx += gw;
      glyph("mvo", gx, u.vis[2], 0xDDE67A, glyphBars, i18n::tr("Band output peaks")), gx += gw;
      glyph("mva", gx, u.vis[3], 0xFFBC40, glyphLine, i18n::tr("Level the curve reads")), gx += gw;
      glyph("mvg", gx, u.vis[4], 0xDD4AEB, glyphLine, i18n::tr("Gain of this band")), gx += gw;
      glyph("mve", gx, u.vis[5], 0xC9B465, glyphLine, i18n::tr("Gain of all the bands")), gx += gw;
      glyph("mvk", gx, u.vis[6], 0x9FB3BD, glyphDots, i18n::tr("Level markers")), gx += gw;
      glyph("mvh", gx, u.heat, 0x38BCD8, glyphHeat, i18n::tr("Spectrum heatmap"));
    } else {
      glyph("mvi", gx, u.vis[0], 0x609E98, glyphDots, "Show input level on the curve"), gx += gw;
      glyph("mvs", gx, u.vis[2], 0x8BFC56, glyphLine, "Show the output spectrum"), gx += gw;
      glyph("mvg", gx, u.vis[4], 0xDD4AEB, glyphBars, "Show band gain reduction"), gx += gw;
      glyph("mve", gx, u.vis[5], 0xC9B465, glyphLine, i18n::tr("Show the bands' gain envelopes over time"));
    }
    dk::tag(cv, 639, 324, tr("SPEED"), cv.c.textDim);
    skin::slider(f, "mxspeed", 674, 322, 66, 16, u.speed, cv.c.fieldBg, cv.c.textDim, "Monitor speed");
    if (ref) {
      // K-544 (batch 4): Monitor | Bands is one choice, so one track; the buttons after it 8 px apart
      const char* views[2] = {tr("Monitor"), tr("Bands")};
      const int v = dk::segUi(cv, "##mxview", 748, 316, 108, 28, views, 2, u.view, tPost, "crest::view");
      if (v >= 0) u.view = v;
      if (dk::button(a, cv, "##mxpause", 864, 316, 24, 28, "II", true, u.paused, cv.c.hot, "Pause the monitor")) u.paused = !u.paused;
    }
    if (dk::button(a, cv, "##mxstore", 896, 316, 22, 28, "S", true, false, 0, "Store in spare state") && !u.lockSpare) u.spare = st.params;
    if (dk::button(a, cv, "##mxflip", 926, 316, 32, 28, "A/B", !u.spare.empty(), false, 0, "Flip with spare state (A/B compare)") && !u.spare.empty()) {
      PluginState ns = st;
      std::vector<float> keep = st.params;
      ns.params = u.spare;
      if (!u.lockSpare) u.spare = keep;
      normalizePluginState(ns);
      setPluginState(a, t, ns, "flip with spare state");
    }
  }

  // ---- mode and stereo
  const float y2 = 370, h2 = 232;
  const bool solo = ref ? (b < 3 && ui::ival(st, MsRef0 + MrSolo) == 1 && ui::ival(st, MsRef0 + MrTarget) == b) : (b < 3 && ui::ival(st, MsSolo) == b + 1);
  {
    dk::cardHead(cv, 12, y2, 210, h2, tr("Mode and stereo"), bandCol(b, P), kBand[b], tBand);
    if (ref) {
      static const char* modes[4] = {"Comp", "No comp", "Mute", "Off"};
      dk::segTone(a, t, cv, RB(maxref::TMode), 22, y2 + 32, 190, 58, modes, 4, tBand, 9.6f, 2);
    } else {
      // Stored: 0 bypass, 1 active, 2 mute, 3 no compression, 4 merged (low and high bands only).
      static const char* modes[5] = {"Comp", "No comp", "Mute", "Off", "Merged"};
      static const int value[5] = {1, 3, 2, 0, 4};
      const int mv = std::clamp(ui::ival(st, P_(MbMode)), 0, 4);
      int cur = 0;
      for (int q = 0; q < 5; ++q)
        if (value[q] == mv) cur = q;
      const int n = (b == 0 || b == 2) ? 5 : 4;
      dk::segCells(a, t, cv, P_(MbMode), 22, y2 + 32, 190, 58, modes, n, cur, [](int i) { return static_cast<double>(value[i]); }, tBand, 9.6f, 2);
    }
    if (dk::button(a, cv, "##maxsolo", 22, y2 + 194, 190, 26, b < 3 ? tr("Solo this band") : tr("Solo: pick a split band"), b < 3, solo, tPre, "Solo the edited band") &&
        b < 3) {
      if (ref) {
        PluginState ns = st;
        normalizePluginState(ns);
        ns.params[static_cast<size_t>(MsRef0 + MrSolo)] = solo ? 0.f : 1.f;
        ns.params[static_cast<size_t>(MsRef0 + MrTarget)] = static_cast<float>(b);
        setPluginState(a, t, ns, "solo band");
      } else {
        pui::setParamValue(a, t, MsSolo, solo ? 0 : b + 1);
      }
    }
    knob(S(P_(MbStereo), RB(maxref::TSep)), 117, y2 + 112, 36, tr("Stereo"), 120, tPost, kSep);
  }
  // ---- gain and saturation
  {
    dk::cardHead(cv, 230, y2, 220, h2, tr("Gain and saturation"), tSat, kBand[b], tBand);
    knob(S(P_(MbPre), RB(maxref::TPre)), 285, y2 + 32, 36, tr("Pre gain"), 100, tPre, kGain);
    knob(S(P_(MbPost), RB(maxref::TPost)), 395, y2 + 32, 36, tr("Post gain"), 100, tPost, kGain);
    const bool satMode = !ref && drawn;
    const float sy = y2 + 112;
    knob(S(P_(MbSatThresh), RB(maxref::TSatThr)), 285, sy, 36, ref ? tr("Saturation") : tr("Sat threshold"), 100, tSat, kSat);
    knob(S(P_(MbSatCeil), RB(maxref::TSatCeil)), 395, sy, 36, tr("Sat ceiling"), 100, tSat, kGain);
    dk::tag(cv, 240, y2 + 180, tr("SATURATION SHAPE"), cv.c.textDim);
    static const char* sm[3] = {"Off", "Shape A", "Shape B"};
    if (satMode) {
      dk::segTone(a, t, cv, X(MxSatMode), 240, y2 + 194, 200, 26, sm, 3, tSat);
    } else if (ref) {  // the saturation word's sign picks the shape: shown here, set with the knob above
      const double v = ui::val(st, RB(maxref::TSatThr));
      const int cur = v == 0 ? 0 : v < 0 ? 1 : 2;
      dk::segUi(cv, nullptr, 240, y2 + 194, 200, 26, sm, 3, cur, tSat, "crest::satShape");  // shown only: one track
    } else {
      dk::note(cv, 240, y2 + 194, 200, 26, tr("Shape A or B: drawn curves only"));
    }
  }
  // ---- envelope
  int detParam = -1;
  {
    dk::cardHead(cv, 458, y2, 290, h2, tr("Envelope"), tEnv, drawn ? (ref ? tr("STAGED CURVES") : tr("DRAWN ENGINE")) : tr("PARAMETRIC ENGINE"), tEnv);
    if (drawn) {
      const float cw = 270.0f / 4.0f;
      knob(S(P_(MbAttack), RB(maxref::TAtt)), 468 + cw * 0.5f, y2 + 32, 36, tr("Attack"), cw - 2, tEnv, kTime);
      knob(S(P_(MbRelease), RB(maxref::TRel)), 468 + cw * 1.5f, y2 + 32, 36, tr("Release"), cw - 2, tEnv, kTime2);
      knob(S(X(MxRelease2), RB(maxref::TRel2)), 468 + cw * 2.5f, y2 + 32, 36, tr("Release 2"), cw - 2, tEnv, kTime2);
      knob(S(P_(MbWindow), RB(maxref::TWindow)), 468 + cw * 3.5f, y2 + 32, 36, tr("Window"), cw - 2, tEnv, kTime);
      static const char* nums[8] = {"1", "2", "3", "4", "5", "6", "7", "8"};
      dk::tag(cv, 468, y2 + 112, tr("ATTACK CURVE"), cv.c.textDim);
      dk::tag(cv, 612, y2 + 112, tr("RELEASE CURVE"), cv.c.textDim);
      if (ref) {
        const int ac = std::clamp(ui::ival(st, RB(maxref::TAttCurve)), 1, 8) - 1, rc = std::clamp(ui::ival(st, RB(maxref::TRelCurve)), 1, 8) - 1;
        dk::segCells(a, t, cv, RB(maxref::TAttCurve), 468, y2 + 126, 136, 24, nums, 8, ac, [](int i) { return i + 1.0; }, tEnv, 9.2f);
        dk::segCells(a, t, cv, RB(maxref::TRelCurve), 612, y2 + 126, 126, 24, nums, 8, rc, [](int i) { return i + 1.0; }, tEnv, 9.2f);
      } else {
        dk::segTone(a, t, cv, X(MxAtkCurve), 468, y2 + 126, 136, 24, nums, 8, tEnv, 9.2f);
        dk::segTone(a, t, cv, X(MxRelCurve), 612, y2 + 126, 126, 24, nums, 8, tEnv, 9.2f);
      }
      dk::tag(cv, 468, y2 + 180, tr("DETECTOR"), cv.c.textDim);
      static const char* det[2] = {"Peak", "RMS"};
      detParam = S(X(MxEnvMode), RB(maxref::TSusMode));
      dk::segTone(a, t, cv, detParam, 468, y2 + 194, 136, 26, det, 2, tPost);
    } else {
      // Parametric engine: attack, release and the RMS window, the compression above the threshold, the
      // expansion below the low threshold and the gate.
      const float cw = 270.0f / 5.0f;
      knob(P_(MbAttack), 468 + cw * 0.5f, y2 + 32, 36, tr("Attack"), cw - 2, tEnv, kNone);
      knob(P_(MbRelease), 468 + cw * 1.5f, y2 + 32, 36, tr("Release"), cw - 2, tEnv, kNone);
      knob(P_(MbWindow), 468 + cw * 2.5f, y2 + 32, 36, tr("Window"), cw - 2, tEnv, kNone);
      knob(P_(MbThreshHi), 468 + cw * 3.5f, y2 + 32, 36, tr("Threshold"), cw - 2, tSat, kNone);
      knob(P_(MbRatioHi), 468 + cw * 4.5f, y2 + 32, 36, tr("Ratio"), cw - 2, tSat, kNone);
      knob(P_(MbKnee), 468 + cw * 0.5f, y2 + 112, 36, tr("Knee"), cw - 2, tSat, kNone);
      knob(P_(MbThreshLo), 468 + cw * 1.5f, y2 + 112, 36, tr("Low thres"), cw - 2, tPost, kNone);
      knob(P_(MbRatioLo), 468 + cw * 2.5f, y2 + 112, 36, tr("Low ratio"), cw - 2, tPost, kNone);
      knob(P_(MbGate), 468 + cw * 3.5f, y2 + 112, 36, tr("Gate"), cw - 2, tPost, kNone);
      dk::note(cv, 468, y2 + 194, 270, 26, tr("Release 2, curves and the detector: drawn curves"));
    }
  }
  // ---- crossover and bands
  {
    dk::cardHead(cv, 756, y2, 212, h2, tr("Crossover and bands"), tSplit, ref && ui::ival(st, MsRef0 + MrLin) == 1 ? tr("LINEAR PHASE") : nullptr, tSplit);
    const float cw = 192.0f / 3.0f;
    knob(S(MsLowFreq, RG(0)), 766 + cw * 0.5f, y2 + 32, 36, tr("Low split"), cw - 2, bandText(0, P), kSplit);
    knob(S(MsHighFreq, RG(2)), 766 + cw * 1.5f, y2 + 32, 36, tr("High split"), cw - 2, bandText(2, P), kSplit);
    knob(S(MsLowCut, RG(6)), 766 + cw * 2.5f, y2 + 32, 36, tr("Low cut"), cw - 2, tSat, kCut);
    knob(S(MsLookahead, RG(4)), 766 + cw * 0.5f, y2 + 112, 36, tr("Delay"), cw - 2, tEnv, kTime);
    knob(S(MsBandMix, RG(5)), 766 + cw * 1.5f, y2 + 112, 36, tr("Band mix"), cw - 2, tPost, kMix);
    static const char* s3[3] = {"6", "12", "24"};
    static const char* s2[2] = {"12", "24"};
    dk::tag(cv, 896, y2 + 112, tr("LO SLOPE"), cv.c.textDim);
    dk::segTone(a, t, cv, S(MsLowSlope, RG(1)), 896, y2 + 126, 62, 24, ref ? s2 : s3, ref ? 2 : 3, tSplit, 9.2f);
    dk::tag(cv, 896, y2 + 180, tr("HI SLOPE"), cv.c.textDim);
    dk::segTone(a, t, cv, S(MsHighSlope, RG(3)), 896, y2 + 194, 62, 26, ref ? s2 : s3, ref ? 2 : 3, tSplit, 9.2f);
  }
  // ---- options strip
  {
    dusk::card(cv, 12, 610, 956, 44);
    if (ref) {
      dk::toggleTone(a, t, cv, MsRef0 + MrMasterMid, 22, 619, 172, 26, tr("Master on whole input"), true, tPost, true);
      dk::toggleTone(a, t, cv, MsRef0 + MrFir, 202, 619, 172, 26, tr("Older linear phase"), true, tPost, true);
      static const char* qn[6] = {"Lowest", "Low", "Normal", "High", "Higher", "Highest"};
      dk::listField(a, t, cv, MsRef0 + MrLinQuality, 382, 619, 160, 26, qn, 6, tPost, tr("Quality"), 0, true);
      static const char* sn[4] = {"Normal", "Fast", "Faster", "Ultra"};
      dk::listField(a, t, cv, MsRef0 + MrLinSpeed, 550, 619, 150, 26, sn, 4, tPost, tr("Change"));
      static const char* laws[2] = {"Older laws", "Current"};
      dk::segTone(a, t, cv, MsRef0 + MrRevision, 708, 619, 156, 26, laws, 2, cv.c.hot, 9.6f, 1, true);
    } else {
      static const char* cm[2] = {"Parametric", "Drawn"};
      char lb[32];
      std::snprintf(lb, sizeof lb, "%s %s", kBand[b], tr("ENGINE"));
      dk::tag(cv, 22, 627, lb, cv.c.textDim);
      dk::segTone(a, t, cv, X(MxCurveMode), 130, 619, 180, 26, cm, 2, tBand);
      if (dk::button(a, cv, "##alldrawn", 318, 619, 170, 26, tr("Drawn on all bands"))) {
        PluginState ns = st;
        normalizePluginState(ns);
        for (int q = 0; q < kMsBands; ++q) ns.params[static_cast<size_t>(msExt(q, MxCurveMode))] = 1.f;
        setPluginState(a, t, ns, "drawn curve engine");
      }
    }
    if (dk::button(a, cv, "##resetcurve", 872, 619, 86, 26, tr("Reset curve"), drawn, false, 0, "Reset this band's curve")) {
      Pts c;
      writeCurve(a, t, st, b, c, ref, "reset curve");
    }
  }
  if (tracing) {
    imhook::setItemHook(nullptr);
    audit::collectText(ImGui::GetCurrentWindow());
    const audit::Report rep = audit::end();
    reportAudit(rep, cv);
    auto at = [&](float x, float y) {
      const ImVec2 c = cv.p(x, y);
      return std::to_string(std::lround(c.x)) + "," + std::to_string(std::lround(c.y));
    };
    std::string linAt = at(640, 20);  // the Linear phase switch: in the band, or on the header row
    if (const auto it = headerLinAt().find(t.key()); hdr && it != headerLinAt().end())
      linAt = std::to_string(std::lround(it->second.x)) + "," + std::to_string(std::lround(it->second.y));
    const float tw = (320.0f - 9.0f) / 4.0f;
    static int uiFrame = 0;
    if (++uiFrame % 8 == 0)
      std::printf("crest-ui: band=%d view=%d paused=%d mode=%d solo=%d lin=%d detector=%d low=%d tab1=%s mode2=%s solo=%s lin=%s det1=%s slope0=%s bandsview=%s pause=%s\n", b,
                  u.view, u.paused ? 1 : 0, ref ? ui::ival(st, RB(maxref::TMode)) : ui::ival(st, P_(MbMode)), ref ? ui::ival(st, MsRef0 + MrSolo) : ui::ival(st, MsSolo),
                  ui::ival(st, MsRef0 + MrLin), detParam >= 0 ? ui::ival(st, detParam) : -1, ui::ival(st, S(MsLowSlope, RG(1))),
                  at(22 + tw * 1.5f + 3, 89).c_str(), at(22 + 190 * 0.25f, y2 + 32 + 45).c_str(), at(117, y2 + 207).c_str(), linAt.c_str(),
                  at(468 + 136 * 0.75f, y2 + 207).c_str(), at(896 + 31.0f * 0.5f, y2 + 138).c_str(), at(834, 330).c_str(), at(879, 330).c_str());
  }
  hb2::trace(t, "gl.master", cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kCrH).y);
  dusk::end(cv);
  ImGui::PopID();
}

// ===================================================================== gl.enhance (560 x 460 design)
// The title band; one big knob (the Amount, or the Emphasis in the peak emphasis program) over the voicing
// A-D and the program; under them what the program shows: the gain reduction of the four bands (built-in
// voicings and the imported program), the reference program's reduction, or the peak emphasis program's
// input, output and switches. A control only appears where the program uses it (the voicing only with the
// built-in voicings, the peak emphasis controls only in that program); the 295 imported-program parameters
// stay import-only, as before.
void editorEnhanceFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 560, kH = 460;
  constexpr const char* kType = "gl.enhance";
  ImGui::PushID(kType);
  const bool hdr = pui::headerDrawn(t);  // B2: the band carries only the name
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : -1.0f);
  const auto& C = cv.c;
  const ImU32 col = duskr::familyColour(kType);
  const int prog = std::clamp(ui::ival(st, EnCustom), 0, 3);
  const bool peak = prog == 2;

  duskr::titleBand(a, cv, kType, 0, 0, kW);

  // ---- the knob, the voicing and the program (y 44..316)
  duskr::section(cv, 12, 44, 536, 272, "", col);
  if (peak) dusk::tintKnob(a, t, cv, EnPeakEmph, 280, 58, 110, "Emphasis", 220, col);
  else dusk::tintKnob(a, t, cv, EnAmount, 280, 58, 110, prog == 0 ? "Amount" : "Amount (band mix)", 220, col);
  dusk::caption(cv, 22, 206, 516, "VOICING");
  if (prog == 0) {
    static const char* modes[4] = {"A", "B", "C", "D"};
    dusk::segSwitch(a, t, cv, EnMode, 22, 222, 516, 26, modes, 4, 10.5f);
  } else {
    duskr::noteField(cv, 22, 222, 516, 26, "", peak ? "the peak emphasis program has no voicing" : "set by the imported program");
  }
  dusk::caption(cv, 22, 258, 516, "PROGRAM");
  dusk::comboField(a, t, cv, EnCustom, 22, 274, 516, 26);

  // ---- what the program shows (y 324..448)
  const auto rt = ui::runtime(a, t);
  const duskr::Grid g{22, 516, 8, peak ? 3 : 4};
  char buf[48];
  if (peak) {
    duskr::section(cv, 12, 324, 536, 124, "PEAK EMPHASIS", col);
    dusk::tintKnob(a, t, cv, EnPeakIn, g.centre(0), 342, 34, "Input", g.colW(), col);
    const float gr = rt ? rt->meter.load() : 0.0f;
    std::snprintf(buf, sizeof buf, "%.1f dB", std::min(0.0f, gr));
    dusk::readout(cv, g.left(1), 350, g.colW(), 26, "Reduction", buf, std::clamp(-gr / 18.0f, 0.0f, 1.0f), C.hot);
    dusk::tintKnob(a, t, cv, EnPeakOut, g.centre(2), 342, 34, "Output", g.colW(), col, false, [](double v) {
      char b[24];
      if (v <= 1e-6) std::snprintf(b, sizeof b, "-inf dB");
      else std::snprintf(b, sizeof b, "%.1f dB", 20.0 * std::log10(v));
      return std::string(b);
    });
    dusk::togglePill(a, t, cv, EnPeakSoft, g.left(0), 412, g.colW(), 24, "Soft clipping", true, col);
    dusk::togglePill(a, t, cv, EnPeakMatch, g.left(1), 412, g.colW(), 24, "Level matching", true, col);
    dusk::togglePill(a, t, cv, EnPeakBypass, g.left(2), 412, g.colW(), 24, "Bypass", true, col);
  } else if (prog == 3) {
    duskr::section(cv, 12, 324, 536, 124, "GAIN REDUCTION", col, "reference program");
    const float gr = rt ? rt->meter.load() : 0.0f;
    std::snprintf(buf, sizeof buf, "%.1f dB", std::min(0.0f, gr));
    dusk::readout(cv, 22, 350, 516, 26, "Master band", buf, std::clamp(-gr / 18.0f, 0.0f, 1.0f), C.hot);
    duskr::noteField(cv, 22, 388, 516, 26, "Bands", "the reference program meters its master band only");
  } else {
    duskr::section(cv, 12, 324, 536, 124, "GAIN REDUCTION", col, "per band");
    static const char* names[4] = {"Low", "Mid", "High", "Master"};
    for (int b = 0; b < 4; ++b) {
      const float gr = rt ? rt->bands[b].load() : 0.0f;
      const float cx = g.centre(b);
      dusk::meterBar(cv, cx - 10.0f, 346, 20, 64, std::min(0.0f, gr), true, 18.0f);
      std::snprintf(buf, sizeof buf, "%s  %.1f dB", names[b], std::min(0.0f, gr));
      ImGui::PushFont(app().fontMono, cv.font(9.6f));
      const ImVec2 ts = gl::ui::TextSizeExact(buf);
      cv.dl->AddText(ImVec2(cv.p(cx, 0).x - ts.x * 0.5f, cv.p(0, 418).y), C.textDim, buf);
      ImGui::PopFont();
    }
  }
  hb2::trace(t, kType, cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
