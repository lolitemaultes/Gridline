// Gridline — "spectral" pack: editors.
// Layouts follow the proportions of the classic stock plugins (band display
// under the vocoder controls, XY pad + sliders for the pitch shifter, pitch
// meter + keyboard for the corrector, platter for the scratcher, band graph for
// the splitter, stereo field for the spreader), drawn in Gridline's style.
#include "../PacksUi.h"
#include "../../app/A11yTree.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <vector>
#include "../../app/App.h"
#include "../../app/DrawSmoothUi.h"
#include "../../core/PluginBrand.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../engine/Program.h"
#include "spectral.h"
#include "spectral_blocks.h"
#include "scratcher_colors.h"
#include "../spacefx/sfx_skin.h"
#include "../synths/synths_dusk_ui.h"
#include "../spacefx/hb2_row.h"
#include "../spacefx/k401fx_ui.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::spectral {

void editorSplitterB21(App& a, const PluginTarget& t, float width);  // splitter_ui.cpp (round 21)

namespace {

using theme::pal;
namespace duskx = gl::packs::synths::duskx;

float val(const PluginState& s, int k) {
  audit::stateRead(k);  // J-92 binding audit
  return k >= 0 && static_cast<size_t>(k) < s.params.size() ? s.params[static_cast<size_t>(k)] : 0.f; }

// Live effect instance of a mixer slot (keeps the runtime alive while drawing).
struct Live {
  std::shared_ptr<EffectRuntime> rt;
  const SpectralFx* fx = nullptr;
  float v(int slot) const { return fx ? fx->tel.v[slot].load(std::memory_order_relaxed) : 0.f; }
};
Live live(App& a, const PluginTarget& t) {
  Live l;
  if (t.isChannel()) return l;
  l.rt = a.builder.effectRuntime(t.owner, t.slot);
  if (l.rt) l.fx = dynamic_cast<const SpectralFx*>(l.rt->fx.get());
  return l;
}

void setP(App& a, const PluginTarget& t, int k, double v, bool merge) { a.doc.setParam(t.pid(k), v, merge); }

void mono(ImDrawList* dl, ImVec2 p, ImU32 col, const char* text, float size = 10.0f) {
  ImGui::PushFont(app().fontMono, size);
  dl->AddText(p, col, text);
  ImGui::PopFont();
}
float monoWidth(const char* text, float size = 10.0f) {
  ImGui::PushFont(app().fontMono, size);
  float w = ImGui::CalcTextSize(text).x;
  ImGui::PopFont();
  return w;
}

const char* kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
void noteText(char* buf, size_t n, double midi) {
  int k = static_cast<int>(std::floor(midi + 0.5));
  int cents = static_cast<int>(std::lround((midi - k) * 100));
  std::snprintf(buf, n, "%s%d %+d ct", kNoteNames[((k % 12) + 12) % 12], k / 12 - 1, cents);
}

// ================================================================== Vocoder
double bandFreqT(double t, int n, double lo, double hi, double spacing) {
  // Continuous version of vocBandFreq (t = 0..1 across the bands).
  (void)n;
  if (hi < lo * 1.05) hi = lo * 1.05;
  double logF = lo * std::pow(hi / lo, t);
  if (spacing >= 0) return logF + (lo + (hi - lo) * t - logF) * spacing;
  double t2 = std::pow(t, 1.0 - spacing);
  return logF + (lo * std::pow(hi / lo, t2) - logF) * (-spacing);
}

// Value text of a per-band curve target (13 targets of the reference model).
void vxValueText(char* buf, size_t n, int m, double y) {
  switch (m) {
    case VmGain: std::snprintf(buf, n, "%+.1f dB", 20 * std::log10(std::max(1e-6, vxMapGain(y)))); break;
    case VmPass: std::snprintf(buf, n, "%+.1f dB", 20 * std::log10(std::max(1e-6, 0.5 * vxMapGain(y)))); break;
    case VmPan: std::snprintf(buf, n, "%+.0f%%", (2 * y - 1) * 100); break;
    case VmOffset: std::snprintf(buf, n, "%+.4f", vxMapOffset(y)); break;
    case VmNoise: std::snprintf(buf, n, "%.4f", vxMapNoise(y)); break;
    case VmHold: case VmAttack: case VmRelease: std::snprintf(buf, n, "x%.3f", vxMapTime(y)); break;
    case VmDist: std::snprintf(buf, n, "%.0f Hz", vxScaleHz(y)); break;
    case VmWidth: std::snprintf(buf, n, "x%.2f", vxMapWidth(y)); break;
    case VmPitch: std::snprintf(buf, n, "%+.2f oct", -2 * (y - 0.5)); break;
    default: std::snprintf(buf, n, "%.0f%%", y * 100); break;
  }
}

// Curve editor over band position (x 0..1) for one target.
void vxCurveEditor(App& a, const PluginTarget& t, const PluginState& st, const Live& lv, ImVec2 p, ImVec2 sz, const skin::Skin& K, int mode) {
  const auto& P = pal();
  const int m = std::clamp(static_cast<int>(val(st, VxEditTarget) + 0.5f), 0, kVxMaps - 1);
  const int nb = std::clamp(static_cast<int>(std::lround(val(st, VxBands))), 5, kVxMaxBands);
  VxData d;
  vxParse(st.data, d);
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##vxcurve", sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p1(p.x + sz.x, p.y + sz.y);
  dl->AddRectFilled(p, p1, K.graphBg, 3);
  const float pad = 8, gx = p.x + pad, gw = sz.x - 2 * pad, top = p.y + 8, bot = p1.y - 14;
  auto X = [&](double x) { return gx + static_cast<float>(x) * gw; };
  auto Y = [&](double y) { return bot - static_cast<float>(y) * (bot - top); };
  for (double g : {0.25, 0.5, 0.75}) dl->AddLine(ImVec2(gx, Y(g)), ImVec2(gx + gw, Y(g)), g == 0.5 ? K.graphGridStrong : K.graphGrid);
  // Band positions + live levels (modulator grey, output light).
  const int count = lv.fx ? std::min(nb, lv.fx->tel.count.load(std::memory_order_relaxed)) : 0;
  const float bwid = std::max(1.0f, gw / static_cast<float>(nb) * 0.35f);
  for (int b = 0; b < nb; ++b) {
    float x = X(static_cast<double>(b) / (nb - 1));
    dl->AddLine(ImVec2(x, bot), ImVec2(x, bot + 4), K.graphGridStrong);
    if (b < count) {
      float ym = std::clamp((lv.fx->tel.a[b].load(std::memory_order_relaxed) + 72.0f) / 72.0f, 0.0f, 1.0f);
      float yo = std::clamp((lv.fx->tel.b[b].load(std::memory_order_relaxed) + 72.0f) / 72.0f, 0.0f, 1.0f);
      dl->AddRectFilled(ImVec2(x - bwid, Y(ym)), ImVec2(x + bwid, bot), theme::withAlpha(P.text, 0.10f), 1);
      dl->AddRectFilled(ImVec2(x - bwid * 0.5f, Y(yo)), ImVec2(x + bwid * 0.5f, bot), theme::withAlpha(K.fill, 0.45f), 1);
    }
  }
  // Absolute point positions.
  std::vector<VxPoint>& pts = d.maps[m];
  double total = 0;
  for (size_t i = 1; i < pts.size(); ++i) total += pts[i].dx;
  if (total <= 0) total = 1;
  std::vector<double> ax(pts.size());
  {
    double acc = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
      if (i) acc += pts[i].dx;
      ax[i] = acc / total;
    }
  }
  std::vector<ImVec2> line;
  for (int i = 0; i <= 256; ++i) line.push_back(ImVec2(X(i / 256.0), Y(vxEval(pts, i / 256.0))));
  dl->AddPolyline(line.data(), static_cast<int>(line.size()), K.fill, 0, 2.0f);
  ImGuiIO& io = ImGui::GetIO();
  const double mx = std::clamp(static_cast<double>((io.MousePos.x - gx) / gw), 0.0, 1.0), my = std::clamp(static_cast<double>((bot - io.MousePos.y) / (bot - top)), 0.0, 1.0);
  int hover = -1;
  float best = 9;
  for (size_t i = 0; i < pts.size() && pts.size() <= 128; ++i) {
    float dd = std::hypot(io.MousePos.x - X(ax[i]), io.MousePos.y - Y(pts[i].y));
    if (dd < best) best = dd, hover = static_cast<int>(i);
  }
  static int drag = -1;
  auto commit = [&](const char* label, bool merge) {
    // Back to relative distances over a unit total.
    std::vector<VxPoint> out = pts;
    for (size_t i = 0; i < out.size(); ++i) out[i].dx = i ? std::max(0.0, ax[i] - ax[i - 1]) : 0.0;
    d.maps[m] = out;
    PluginState ns = st;
    ns.data = vxSerialize(d);
    setPluginState(a, t, ns, label, merge ? (0x5643ull << 32) + static_cast<uint64_t>(m) : 0);
  };
  const bool hovered = ImGui::IsItemHovered();
  if (mode == 1) {  // draw: one point per band; J-99: strokes fill every band between samples, smoothed (Alt: raw)
    const bool drawing = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    std::vector<float> cur(static_cast<size_t>(nb));
    drawui::Spec spec;
    spec.surface = "cipher";
    spec.p0 = p;
    spec.p1 = p1;
    spec.chipCorner = 2;
    spec.axis.resize(static_cast<size_t>(nb));
    for (int b = 0; b < nb; ++b) {
      spec.axis[static_cast<size_t>(b)] = static_cast<double>(b) / (nb - 1);
      cur[static_cast<size_t>(b)] = static_cast<float>(vxEval(pts, spec.axis[static_cast<size_t>(b)]));
    }
    if (const std::vector<float>* res = drawui::stroke(a, ImGui::GetItemID(), drawing, mx, my, cur.data(), nb, spec)) {
      if (static_cast<int>(pts.size()) != nb) {
        pts.assign(static_cast<size_t>(nb), VxPoint{});
        ax = spec.axis;
        for (int b = 0; b < nb; ++b) pts[static_cast<size_t>(b)].dx = b ? 1.0 / (nb - 1) : 0.0;
      }
      for (int b = 0; b < nb; ++b) pts[static_cast<size_t>(b)].y = (*res)[static_cast<size_t>(b)];
      commit("Draw vocoder curve", true);
    }
  } else {
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) drag = hover;
    if (ImGui::IsItemActive() && drag >= 0 && drag < static_cast<int>(pts.size()) && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1)) {
      size_t i = static_cast<size_t>(drag);
      if (i > 0 && i + 1 < pts.size()) ax[i] = gl::clampSafe(mx, ax[i - 1], ax[i + 1]);
      pts[i].y = my;
      commit("Edit vocoder curve", true);
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hover < 0) {
      size_t at = 1;
      while (at < ax.size() && ax[at] < mx) ++at;
      pts.insert(pts.begin() + static_cast<std::ptrdiff_t>(at), VxPoint{0, my, 0});
      ax.insert(ax.begin() + static_cast<std::ptrdiff_t>(at), mx);
      commit("Add vocoder curve point", false);
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hover > 0 && hover + 1 < static_cast<int>(pts.size())) {
      pts.erase(pts.begin() + hover);
      ax.erase(ax.begin() + hover);
      commit("Delete vocoder curve point", false);
    }
  }
  if (ImGui::IsItemDeactivated()) {
    drag = -1;
    a.doc.endGesture();
  }
  if (pts.size() <= 128)
    for (size_t i = 0; i < pts.size(); ++i) {
      bool hot = static_cast<int>(i) == hover || static_cast<int>(i) == drag;
      dl->AddCircleFilled(ImVec2(X(ax[i]), Y(pts[i].y)), hot ? 4.5f : 3.0f, hot ? P.paper : K.fill);
    }
  {  // K-538 (--dev-input "sdlpt / pts vx.curve"): the points where they are drawn
    pui::DevPoints dp;
    dp.x0 = gx, dp.y0 = top, dp.x1 = gx + gw, dp.y1 = bot, dp.drag = drag, dp.hot = hover;
    for (size_t i = 0; i < pts.size(); ++i) dp.pts.push_back({ax[i], pts[i].y, 0.0});
    pui::devPointsSet("vx.curve", dp);
  }
  char vb[48], hb[192];
  vxValueText(vb, sizeof vb, m, hovered ? my : vxEval(pts, 0.5));
  mono(dl, ImVec2(p1.x - monoWidth(vb) - 8, p.y + 4), K.lcdText, vb);
  if (hovered) {
    int b = gl::clampSafe(static_cast<int>(std::lround(mx * (nb - 1))), 0, nb - 1);
    std::snprintf(hb, sizeof hb, "Band %d: %s  (%s)", b + 1, vb,
                  mode == 1 ? "drag to draw per band, Alt: raw" : "drag points, double-click adds, right-click deletes");
    a.setHint(hb);
  }
  if (mode == 1) drawui::chip(a, "cipher", p, p1, 2);
}

// K-401 batch 12 (approved Option A, 980 x 630 design px): title band with what is heard and the vocoder
// model; the band spectrum (modulator and vocoded output per band, live) under the per-band curve editor
// (Reference) or the eight-point contour (Legacy), beside the filter lab: one band's resonator cascade
// as the engine designs it and the envelope follower's response to a burst with the engine's own law.
// Levels, Envelope, Filter bank and Contour cards hold the controls of the model in use (the other
// model's values are kept); the carrier card has the tone, chord and keys; the routing card the inputs
// and the reference model's compatibility laws.
std::string fmtParam(App& a, const PluginTarget& t, int k) {
  const Song& s = a.doc.song();
  auto d = describeParam(s, t.pid(k));
  return d ? d->format(getParam(s, t.pid(k)).value_or(0)) : std::string();
}

skin::Skin vocViewSkin(const dusk::Canvas& cv, ImU32 curve) {
  skin::Skin s;
  s.graphBg = cv.c.wellBg;
  s.graphGrid = cv.c.gridSub;
  s.graphGridStrong = cv.c.gridLine;
  s.graphText = cv.c.textDim;
  s.text = cv.c.text;
  s.textDim = cv.c.textDim;
  s.select = cv.c.accent;
  s.fill = curve;
  s.accent2 = cv.c.hot;
  s.lcdBg = cv.c.fieldBg;
  s.lcdText = cv.c.text;
  s.panelLo = cv.c.raisedTop;
  s.panel = cv.c.cardTop;  // the keyboard's black keys and frame are drawn from it in Dark
  return s;
}

// Analog band-pass magnitude (constant peak) of a resonator at ratio r = f / fc.
double bpMag(double r, double q) {
  const double x = q * (r - 1.0 / r);
  return 1.0 / std::sqrt(1.0 + x * x);
}

// One band's resonator cascade over +-span octaves around its centre: the stagger offsets and widths
// from vxStagger (Reference) or `ord` equal stages (Legacy), each stage dashed, the cascade solid.
void vocResonatorView(const dusk::Canvas& cv, const PluginState& st, const VxData& d, ImVec2 p0, ImVec2 p1, ImU32 col, ImU32 stageCol,
                      char* info, size_t infoN) {
  const auto& C = cv.c;
  const bool ref = val(st, VxModel) >= 0.5f;
  int ord = 1;
  double off[kVxMaxOrder] = {}, ws[kVxMaxOrder] = {};
  if (ref) {
    ord = std::clamp(static_cast<int>(val(st, VxOrder) + 0.5f) + 1, 1, kVxMaxOrder);
    const int nb = std::clamp(static_cast<int>(std::lround(val(st, VxBands))), 5, kVxMaxBands);
    const int b = nb / 2;
    auto fAt = [&](int i) { return vxScaleHz(vxEval(d.maps[VmDist], static_cast<double>(i) / (nb - 1))); };
    const double f = fAt(b);
    const double spacing = 0.5 * (std::fabs(std::log2(f / fAt(b - 1))) + std::fabs(std::log2(fAt(b + 1) / f)));
    const double bw = 0.5 * std::clamp(static_cast<double>(val(st, VxWidth)), 0.008, 4.0);
    const double w = std::clamp(spacing * bw * vxMapWidth(vxEval(d.maps[VmWidth], 0.5)), 1.0 / 60.0, 8.0);
    vxStagger(ord, std::clamp(static_cast<double>(val(st, VxFlatness)), 0.0, 1.0), 2.0 * w, off, ws);
    std::snprintf(info, infoN, "order %d  \xC2\xB7  %.2f oct", ord, 2.0 * w);
  } else {
    ord = std::clamp(static_cast<int>(val(st, VcOrder) + 0.5f) + 1, 1, 3);
    const int nb = vocBandCount(val(st, VcBands));
    const bool wide = val(st, VcRange) >= 0.5f;
    const double lo = val(st, wide ? VcLowW : VcLowFreq), hi = std::max(static_cast<double>(val(st, wide ? VcHighW : VcHighFreq)), lo * 1.1);
    const int b = nb / 2;
    const double f = vocBandFreq(b, nb, lo, hi, val(st, VcSpacing)), fn = vocBandFreq(std::min(b + 1, nb - 1), nb, lo, hi, val(st, VcSpacing)),
                 fp = vocBandFreq(std::max(b - 1, 0), nb, lo, hi, val(st, VcSpacing));
    const double spacingOct = nb > 1 ? std::log2(std::max(fn, f * 1.0001) / std::max(fp, 1.0)) / 2.0 : 1.0;
    const double widen = ord == 1 ? 1.0 : (ord == 2 ? 1.554 : 1.961);
    const double bwOct = std::clamp(spacingOct * val(st, VcBandwidth) * widen, 0.01, 4.0);
    for (int s = 0; s < ord; ++s) off[s] = 0, ws[s] = bwOct;
    std::snprintf(info, infoN, "%d stages  \xC2\xB7  %.2f oct", ord, bwOct);
  }
  double span = 1.0;
  for (int s = 0; s < ord; ++s) span = std::max(span, std::fabs(off[s]) + 2.5 * ws[s]);
  span = std::min(span, 4.0);
  const float gx0 = p0.x + cv.d(8), gx1 = p1.x - cv.d(8), top = p0.y + cv.d(22), bot = p1.y - cv.d(16);
  auto X = [&](double oct) { return gx0 + static_cast<float>((oct + span) / (2 * span)) * (gx1 - gx0); };
  auto Y = [&](double db) { return top + static_cast<float>(std::clamp(-db / 36.0, 0.0, 1.0)) * (bot - top); };
  for (int db = 0; db >= -36; db -= 12) cv.dl->AddLine(ImVec2(gx0, Y(db)), ImVec2(gx1, Y(db)), db == 0 ? C.gridLine : C.gridSub, 1.0f);
  cv.dl->AddLine(ImVec2(X(0), top), ImVec2(X(0), bot), C.gridLine, 1.0f);
  constexpr int N = 120;
  ImVec2 pts[N + 1];
  double q[kVxMaxOrder];
  for (int s = 0; s < ord; ++s) q[s] = 1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0 * ws[s]));
  if (ord > 1)
    for (int s = 0; s < ord; ++s) {
      for (int i = 0; i <= N; ++i) {
        const double oct = -span + 2 * span * i / N;
        pts[i] = ImVec2(X(oct), Y(20.0 * std::log10(std::max(1e-6, bpMag(std::pow(2.0, oct - off[s]), q[s])))));
      }
      for (int i = 0; i + 1 <= N; i += 2) cv.dl->AddLine(pts[i], pts[std::min(N, i + 1)], stageCol, 1.0f);
    }
  for (int i = 0; i <= N; ++i) {
    const double oct = -span + 2 * span * i / N;
    double m = 1.0;
    for (int s = 0; s < ord; ++s) m *= bpMag(std::pow(2.0, oct - off[s]), q[s]);
    pts[i] = ImVec2(X(oct), Y(20.0 * std::log10(std::max(1e-6, m))));
  }
  dusk::fillUnder(cv.dl, pts, N + 1, bot, col, 0.22f, 0.02f, top);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), C.dark);
  char b[16];
  std::snprintf(b, sizeof b, "-%.1f oct", span);
  duskx::tag(cv, (gx0 - cv.o.x) / cv.s, (bot - cv.o.y) / cv.s + 1, b, C.textDim);
  std::snprintf(b, sizeof b, "+%.1f oct", span);
  duskx::tag(cv, (gx1 - cv.o.x) / cv.s, (bot - cv.o.y) / cv.s + 1, b, C.textDim, true);
}

// The envelope follower's response to a burst (on for a while, then off) for a mid band: the hold,
// attack, release and their curves as the engine runs them (follow law, minimum times at 1 kHz).
void vocFollowerView(const dusk::Canvas& cv, const PluginState& st, const VxData& d, ImVec2 p0, ImVec2 p1, ImU32 col, char* info, size_t infoN) {
  const auto& C = cv.c;
  const bool ref = val(st, VxModel) >= 0.5f;
  double att, rel, hold = 0, ca = 1, cr = 1;
  if (ref) {
    att = val(st, VxAttackMs) * vxMapTime(vxEval(d.maps[VmAttack], 0.5));
    rel = val(st, VxReleaseMs) * vxMapTime(vxEval(d.maps[VmRelease], 0.5));
    hold = val(st, VxHoldMs) * vxMapTime(vxEval(d.maps[VmHold], 0.5));
    ca = std::clamp(static_cast<double>(val(st, VxAttCurve)), 1.0, 4.0);
    cr = std::clamp(static_cast<double>(val(st, VxRelCurve)), 1.0, 4.0);
    if (val(st, VxMinTimes) >= 0.5f) {
      const double k = static_cast<int>(val(st, VxHoldMode) + 0.5f) == 1 ? 2.0 : 1.0;
      const double minAr = 1000.0 / std::clamp(1000.0 * std::pow(2.0, -0.25 - 3.0), 40.0, 16000.0) * k, minHold = 1000.0 / 800.0 * k;
      att = std::max(att, minAr), rel = std::max(rel, minAr), hold = std::max(hold, minHold);
    }
  } else {
    att = std::max(1.0f, val(st, val(st, VcRange) >= 0.5f ? VcAttackW : VcAttack));
    rel = std::max(1.0f, val(st, VcRelease));
  }
  const double on = std::max(20.0, att * 3.0 + hold), span = on + hold + std::max(20.0, rel * 4.0);
  const float gx0 = p0.x + cv.d(8), gx1 = p1.x - cv.d(8), top = p0.y + cv.d(22), bot = p1.y - cv.d(16);
  constexpr int N = 200;
  ImVec2 pts[N + 1];
  const double dt = span / N;
  auto coef = [&](double ms) { return ms <= 0 ? 0.0 : std::exp(-dt / ms); };
  auto follow = [](double env, double x, double c, double cu) {
    if (cu <= 1.0001) return x + (env - x) * c;
    const double ue = std::pow(env, 1.0 / cu), ux = std::pow(x, 1.0 / cu);
    return std::pow(std::max(0.0, ux + (ue - ux) * c), cu);
  };
  double env = 0, holdLeft = 0;
  for (int i = 0; i <= N; ++i) {
    const double tms = i * dt, x = tms < on ? 1.0 : 0.0;
    if (x > env) env = follow(env, x, coef(att), ca), holdLeft = hold;
    else if (holdLeft > 0) holdLeft -= dt;
    else env = follow(env, x, coef(rel), cr);
    pts[i] = ImVec2(gx0 + (gx1 - gx0) * static_cast<float>(i) / N, bot - static_cast<float>(std::clamp(env, 0.0, 1.0)) * (bot - top));
  }
  cv.dl->AddLine(ImVec2(gx0, top), ImVec2(gx1, top), C.gridSub, 1.0f);
  cv.dl->AddLine(ImVec2(gx0, bot), ImVec2(gx1, bot), C.gridLine, 1.0f);
  const float xOff = gx0 + (gx1 - gx0) * static_cast<float>(on / span);
  dusk::dashedLine(cv.dl, ImVec2(xOff, top), ImVec2(xOff, bot), C.textDim, cv.d(2.0f), cv.d(3.0f));
  dusk::fillUnder(cv.dl, pts, N + 1, bot, col, 0.24f, 0.02f, top);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), C.dark);
  std::snprintf(info, infoN, "%s / %s", duskx::fmtCompactSec(att * 0.001).c_str(), duskx::fmtCompactSec(rel * 0.001).c_str());
  duskx::tag(cv, (gx0 - cv.o.x) / cv.s, (bot - cv.o.y) / cv.s + 1, "0", C.textDim);
  duskx::tag(cv, (gx1 - cv.o.x) / cv.s, (bot - cv.o.y) / cv.s + 1, duskx::fmtCompactSec(span * 0.001).c_str(), C.textDim, true);
}

// Legacy model: the band layout with the live levels and the eight-point contour (dB), the points dragged
// up or down (one undo step per drag, double-click resets a point to 0 dB).
void vocLegacyBands(App& a, const PluginTarget& t, const PluginState& st, const Live& lv, const dusk::Canvas& cv, ImVec2 p, ImVec2 p1,
                    ImU32 modCol, ImU32 outCol, ImU32 curveCol) {
  const auto& C = cv.c;
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##bands", ImVec2(p1.x - p.x, p1.y - p.y));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Band levels"));  // K-475
  ImDrawList* dl = cv.dl;
  const float padL = cv.d(8), padR = cv.d(34), top = p.y + cv.d(22), bot = p1.y - cv.d(18);
  const float gx = p.x + padL, gw = p1.x - p.x - padL - padR;
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
    const float x = std::round(pui::freqToX(f, gx, gw)) + 0.5f;
    dl->AddLine(ImVec2(x, top), ImVec2(x, bot), C.gridSub, 1.0f);
    char buf[16];
    std::snprintf(buf, sizeof buf, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000 : f);
    const ImVec2 ts = ui::TextSizeExact(buf);
    dl->AddText(ImVec2(x - ts.x * 0.5f, bot + cv.d(3)), C.textDim, buf);
  }
  ImGui::PopFont();
  const int nb = vocBandCount(val(st, VcBands));
  const bool wide = val(st, VcRange) >= 0.5f;
  const double lo = val(st, wide ? VcLowW : VcLowFreq), hi = val(st, wide ? VcHighW : VcHighFreq), spc = val(st, VcSpacing);
  const int count = lv.fx ? std::min(nb, lv.fx->tel.count.load(std::memory_order_relaxed)) : 0;
  auto levelY = [&](float db) { return bot - std::clamp((db + 72.0f) / 72.0f, 0.0f, 1.0f) * (bot - top); };
  for (int b = 0; b < nb; ++b) {
    const double f = vocBandFreq(b, nb, lo, hi, spc);
    const float x = pui::freqToX(f, gx, gw);
    const double fn = vocBandFreq(std::min(nb - 1, b + 1), nb, lo, hi, spc), fp = vocBandFreq(std::max(0, b - 1), nb, lo, hi, spc);
    const float half = gl::clampSafe((pui::freqToX(fn, gx, gw) - pui::freqToX(fp, gx, gw)) * 0.2f, 1.0f, cv.d(9.0f));
    dl->AddLine(ImVec2(x, bot), ImVec2(x, bot - cv.d(4)), C.gridLine);
    if (b < count) {
      dl->AddRectFilled(ImVec2(x - half, levelY(lv.fx->tel.a[b].load(std::memory_order_relaxed))), ImVec2(x + half, bot), theme::withAlpha(modCol, 0.30f), 1);
      dl->AddRectFilled(ImVec2(x - half * 0.55f, levelY(lv.fx->tel.b[b].load(std::memory_order_relaxed))), ImVec2(x + half * 0.55f, bot), outCol, 1);
    }
  }
  auto contourY = [&](double db) { return top + static_cast<float>((12.0 - db) / 36.0) * (bot - top); };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double db : {12.0, 0.0, -12.0, -24.0}) {
    const float y = contourY(db);
    dl->AddLine(ImVec2(gx, y), ImVec2(gx + gw, y), db == 0 ? C.gridLine : C.gridSub, 1.0f);
    char buf[8];
    std::snprintf(buf, sizeof buf, "%+.0f", db);
    dl->AddText(ImVec2(p1.x - padR + cv.d(5), y - ImGui::GetFontSize() * 0.5f), C.textDim, buf);
  }
  ImGui::PopFont();
  float pts[kVocContour];
  for (int k = 0; k < kVocContour; ++k) pts[k] = val(st, VcContour0 + k);
  ImVec2 line[97];
  for (int i = 0; i <= 96; ++i) {
    const double tt = i / 96.0;
    line[i] = ImVec2(pui::freqToX(bandFreqT(tt, nb, lo, hi, spc), gx, gw), contourY(vocContourDb(pts, tt)));
  }
  dusk::glowPoly(dl, line, 97, curveCol, cv.d(1.8f), C.dark);
  ImVec2 handle[kVocContour];
  for (int k = 0; k < kVocContour; ++k)
    handle[k] = ImVec2(pui::freqToX(bandFreqT(static_cast<double>(k) / (kVocContour - 1), nb, lo, hi, spc), gx, gw), contourY(pts[k]));
  static int drag = -1;
  ImGuiIO& io = ImGui::GetIO();
  int hover = -1;
  float bestD = cv.d(14);
  for (int k = 0; k < kVocContour; ++k) {
    const float dd = std::fabs(io.MousePos.x - handle[k].x);
    if (ImGui::IsItemHovered() && dd < bestD) bestD = dd, hover = k;
  }
  if (ImGui::IsItemActivated()) drag = hover;
  for (int k = 0; k < kVocContour; ++k) {
    const bool hotP = k == hover || (drag == k && ImGui::IsItemActive());
    dl->AddCircleFilled(handle[k], cv.d(hotP ? 5.5f : 4.0f), C.wellBg, 16);
    dl->AddCircle(handle[k], cv.d(hotP ? 5.5f : 4.0f), hotP ? C.hot : curveCol, 16, cv.d(1.8f));
  }
  if (ImGui::IsItemActive() && drag >= 0) {
    const double db = std::clamp(12.0 - (io.MousePos.y - top) / (bot - top) * 36.0, -24.0, 12.0);
    setP(a, t, VcContour0 + drag, db, true);
    char buf[64];
    std::snprintf(buf, sizeof buf, "Contour %d: %+.1f dB", drag + 1, db);
    a.setHint(buf);
  }
  if (ImGui::IsItemDeactivated()) {
    drag = -1;
    a.doc.endGesture();
  }
  if (ImGui::IsItemHovered() && !ImGui::IsItemActive())
    a.setHint(i18n::tr("Bars: modulator and vocoded output per band. Drag a point to shape the band levels; double-click resets it."));
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hover >= 0) setP(a, t, VcContour0 + hover, 0.0, false);
}

// B2: listen and the vocoder model on the plugin header row.
pui::HeaderParts vocoderHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row()
      .choice(a, t, VcListen, i18n::N_("Listen"), i18n::N_("Listen: the vocoded output, the modulator or the carrier"))
      .choice(a, t, VxModel, i18n::N_("Model"), i18n::N_("Vocoder model: the legacy engine or the reference"))
      .into(p);
  return p;
}
const pui::HeaderPartsReg kVocoderHeader("gl.vocoder", vocoderHeader);

void editorVocoder(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  Live lv = live(a, t);
  constexpr float kW = 980, kH = 630;
  ImGui::PushID("voc");
  // B2: under the plugin header Listen and the model are on its row (vocoderHeader) and the band is left out;
  // drawn alone (a device chain card) the editor keeps its band with them.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.vocoder", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const ImU32 amber = C.hot, cyan = theme::litRole(theme::role::kPaint), lime = theme::litRole(theme::role::kLoop),
              violet = theme::litRole(theme::role::kStamp), rose = theme::litRole(theme::role::kMute);
  const bool ref = val(st, VxModel) >= 0.5f;
  VxData d;
  vxParse(st.data, d);

  // ---- title band: listen and the model
  duskx::titleBand(a, cv, "gl.vocoder", 0, 0, kW, hdr ? 0 : 420);
  if (!hdr) {
    static const char* kListen[3] = {"Wet", "Mod", "Car"};
    duskx::tag(cv, 596, 15, "LISTEN", C.textDim, true);
    duskx::segSwitchTone(a, t, cv, VcListen, 604, 8, 168, 24, kListen, 3, lime, 9.8f);
    static const char* kModel[2] = {"Legacy", "Reference"};
    duskx::segSwitchTone(a, t, cv, VxModel, 792, 8, 180, 24, kModel, 2, amber, 9.8f);
  }

  // ---- band spectrum and curve editor (x 8..648, y 46..300)
  static std::map<uint64_t, int> toolOf;
  int& tool = toolOf[t.key()];
  {
    const float x = 8, y = 46, w = 640, h = 254;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, amber);
    const int nb = ref ? std::clamp(static_cast<int>(std::lround(val(st, VxBands))), 5, kVxMaxBands) : vocBandCount(val(st, VcBands));
    char b[64];
    std::snprintf(b, sizeof b, "%d bands%s", nb, lv.v(TvUnvoiced) > 0.5f ? "  \xC2\xB7  consonant" : "");
    if (ref) {
      duskx::cardHead(cv, x + 12, y + 12, 120, "Band curves");
      duskx::comboFieldCompact(a, t, cv, VxEditTarget, x + 112, y + 8, 168, 22, nullptr, lime, 9.6f);
      const int m = std::clamp(static_cast<int>(val(st, VxEditTarget) + 0.5f), 0, kVxMaps - 1);
      if (duskx::actionButton(a, cv, "##vxpf", x + 288, y + 8, 96, 22, "Pitch follow", d.pf[m], cyan, "The curve follows the modulator pitch shift")) {
        VxData nd = d;
        nd.pf[m] = !nd.pf[m];
        PluginState ns = st;
        ns.data = vxSerialize(nd);
        setPluginState(a, t, ns, "Vocoder curve pitch follow");
      }
      if (a11ytree::collecting()) {  // K-475 A8c: a toggle for this curve
        a11ytree::node(a11y::Role::Toggle, i18n::tr("Pitch follow"));
        if (d.pf[m]) a11ytree::states(a11y::state::Pressed);
      }
      {  // K-544: the edit tool is one of two, so it is one segmented control
        const ImVec2 ta = cv.p(x + 392, y + 8), tb = cv.p(x + 504, y + 30);
        dusk::segTrack(cv, ta, tb);
        static const char* kTool[2] = {"Points", "Draw"};
        static const char* kToolHint[2] = {"Edit the curve by its points", "Draw one value per band"};
        for (int i = 0; i < 2; ++i) {
          ImVec2 c0, c1;
          ui::face::segmentRect(ta, tb, 2, i, 0.0f, &c0, &c1);
          ImGui::SetCursorScreenPos(c0);
          if (ImGui::InvisibleButton(i ? "##vxdraw" : "##vxpts", ImVec2(c1.x - c0.x, c1.y - c0.y))) tool = i;
          if (a11ytree::collecting()) {  // K-475 A8c: one of two edit tools
            a11ytree::node(a11y::Role::Radio, i18n::tr(kTool[i]));
            if (tool == i) a11ytree::states(a11y::state::Checked);
          }
          const bool hov = ImGui::IsItemHovered();
          dusk::segInTrack(cv, ta, tb, 2, i, tool == i, hov, ImGui::IsItemActive(), false, lime, kTool[i], 9.6f, "vocoder::tool");
          if (hov) a.setHint(i18n::tr(kToolHint[i]));
        }
      }
      if (duskx::actionButton(a, cv, "##vxreset", x + 512, y + 8, 56, 22, "Reset", false, lime, "Reset this curve")) {
        VxData nd = d;
        nd.maps[m] = vxDefaultData().maps[m];
        PluginState ns = st;
        ns.data = vxSerialize(nd);
        setPluginState(a, t, ns, "Reset vocoder curve");
      }
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Reset curve"));  // K-475 A8c
      if (duskx::actionButton(a, cv, "##vxflip", x + 576, y + 8, 56, 22, "Flip", false, lime, "Turn this curve upside down")) {
        VxData nd = d;
        for (auto& q : nd.maps[m]) q.y = 1.0 - q.y;
        PluginState ns = st;
        ns.data = vxSerialize(nd);
        setPluginState(a, t, ns, "Flip vocoder curve");
      }
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Flip curve"));  // K-475 A8c
      auto [p0, p1] = dusk::well(cv, x + 10, y + 36, w - 20, h - 46);
      const skin::Skin K = vocViewSkin(cv, lime);
      vxCurveEditor(a, t, st, lv, ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - p0.x - 2, p1.y - p0.y - 2), K, tool);
    } else {
      duskx::cardHead(cv, x + 12, y + 12, w - 24, "Bands and contour", b, amber);
      auto [p0, p1] = dusk::well(cv, x + 10, y + 36, w - 20, h - 46);
      vocLegacyBands(a, t, st, lv, cv, p0, p1, cyan, amber, lime);
    }
  }
  // ---- filter lab (x 656..972)
  {
    const float x = 656, y = 46, w = 316, h = 254;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, cyan);
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Filter lab", ref ? "mid band" : "mid band, legacy", C.textDim);
    char info[64];
    auto [r0, r1] = dusk::well(cv, x + 10, y + 36, w - 20, 100);
    vocResonatorView(cv, st, d, r0, r1, cyan, violet, info, sizeof info);
    duskx::tag(cv, x + 18, y + 40, "RESONATORS", C.textDim, false, true);
    duskx::tag(cv, x + w - 18, y + 40, info, cyan, true);
    auto [f0, f1] = dusk::well(cv, x + 10, y + 144, w - 20, 100);
    vocFollowerView(cv, st, d, f0, f1, rose, info, sizeof info);
    duskx::tag(cv, x + 18, y + 148, "FOLLOWER", C.textDim, false, true);
    duskx::tag(cv, x + w - 18, y + 148, info, rose, true);
  }

  // ---- row 2: levels, envelope, filter bank, contour (y 308..470)
  const float ry = 308, rh = 162;
  {  // levels (x 8..300)
    const float x = 8, w = 292;
    dusk::card(cv, x, ry, w, rh);
    dusk::cardStripe(cv, x, ry, w, amber);
    duskx::cardHead(cv, x + 12, ry + 12, w - 24, "Levels", ("wet " + fmtParam(a, t, VcWetLevel)).c_str(), amber);
    duskx::knobCompact(a, t, cv, VcWetLevel, x + 42, ry + 40, 48, "Wet", 72, amber, true);
    if (ref) {
      // Pass-through levels on the top row, their filters under them (the noise level over its high-pass).
      duskx::knobCompact(a, t, cv, VcModLevel, x + 112, ry + 36, 26, "Mod", 46, cyan, false, false, {}, 9.2f, 9.0f);
      duskx::knobCompact(a, t, cv, VcCarLevel, x + 160, ry + 36, 26, "Car", 46, violet, false, false, {}, 9.2f, 9.0f);
      duskx::knobCompact(a, t, cv, VxNoise, x + 208, ry + 36, 26, "Noise", 46, rose, false, false, {}, 9.2f, 9.0f);
      duskx::knobCompact(a, t, cv, VxEnhance, x + 256, ry + 36, 26, "Enhance", 46, amber, false, false, {}, 9.2f, 9.0f);
      duskx::knobCompact(a, t, cv, VxModHp, x + 112, ry + 98, 26, "Mod HP", 46, cyan, false, false, duskx::fmtHzCompact, 9.2f, 9.0f);
      duskx::knobCompact(a, t, cv, VxCarLp, x + 160, ry + 98, 26, "Car LP", 46, violet, false, false, duskx::fmtHzCompact, 9.2f, 9.0f);
      duskx::knobCompact(a, t, cv, VxNoiseHp, x + 208, ry + 98, 26, "Noise HP", 46, rose, false, false, duskx::fmtHzCompact, 9.2f, 9.0f);
    } else {
      duskx::vFader(a, t, cv, VcModLevel, x + 112, ry + 38, 80, "Mod", 46, cyan);
      duskx::vFader(a, t, cv, VcCarLevel, x + 160, ry + 38, 80, "Car", 46, violet);
      duskx::vFader(a, t, cv, VcFlatten, x + 208, ry + 38, 80, "Flatten", 46, lime);
      duskx::vFader(a, t, cv, VcSibilance, x + 256, ry + 38, 80, "Sibilance", 48, rose);
    }
  }
  {  // envelope (x 308..540)
    const float x = 308, w = 232;
    dusk::card(cv, x, ry, w, rh);
    dusk::cardStripe(cv, x, ry, w, rose);
    duskx::cardHead(cv, x + 12, ry + 12, 120, "Envelope");
    if (ref) {
      static const char* kHm[2] = {"Peak", "RMS"};
      duskx::segSwitchTone(a, t, cv, VxHoldMode, x + w - 112, ry + 9, 100, 22, kHm, 2, rose, 9.4f);
      duskx::knobCompact(a, t, cv, VxHoldMs, x + 40, ry + 40, 34, "Hold", 64, rose);
      duskx::knobCompact(a, t, cv, VxAttackMs, x + 116, ry + 40, 34, "Attack", 64, rose, true);
      duskx::knobCompact(a, t, cv, VxReleaseMs, x + 192, ry + 40, 34, "Release", 64, rose, true);
      duskx::knobCompact(a, t, cv, VxAttCurve, x + 116, ry + 104, 24, "Att curve", 64, rose, false, false, {}, 9.0f, 9.0f);
      duskx::knobCompact(a, t, cv, VxRelCurve, x + 192, ry + 104, 24, "Rel curve", 64, rose, false, false, {}, 9.0f, 9.0f);
      duskx::toggleTone(a, t, cv, VxMinTimes, x + 10, ry + 104, 66, 22, "Min time", false, lime, 9.2f);
      duskx::toggleTone(a, t, cv, VcHold, x + 10, ry + 130, 66, 22, "Freeze", false, cyan, 9.2f);
    } else {
      const bool wideR = val(st, VcRange) >= 0.5f;
      duskx::knobCompact(a, t, cv, wideR ? VcAttackW : VcAttack, x + 40, ry + 40, 34, "Attack", 64, rose, true);
      duskx::knobCompact(a, t, cv, VcRelease, x + 116, ry + 40, 34, "Release", 64, rose, true);
      duskx::toggleTone(a, t, cv, VcHold, x + 159, ry + 46, 66, 22, "Freeze", false, cyan, 9.2f);
      duskx::tag(cv, x + 12, ry + 122, "RANGE", C.textDim);
      static const char* kRange[2] = {"Narrow", "Wide"};
      duskx::segSwitchTone(a, t, cv, VcRange, x + 60, ry + 118, 160, 22, kRange, 2, rose, 9.4f);
    }
  }
  {  // filter bank (x 548..812)
    const float x = 548, w = 264;
    dusk::card(cv, x, ry, w, rh);
    dusk::cardStripe(cv, x, ry, w, cyan);
    duskx::cardHead(cv, x + 12, ry + 12, 120, "Filter bank");
    if (ref) {
      duskx::knobCompact(a, t, cv, VxWidth, x + 36, ry + 40, 32, "Width", 60, cyan, true);
      duskx::knobCompact(a, t, cv, VxModWidth, x + 98, ry + 40, 32, "Mod width", 60, cyan);
      duskx::knobCompact(a, t, cv, VcFormant, x + 160, ry + 40, 32, "Formant", 60, amber, true);
      duskx::knobCompact(a, t, cv, VxFlatness, x + 222, ry + 40, 32, "Flatness", 60, cyan);
      static const char* kOrd[4] = {"1", "2", "3", "4"};
      duskx::tag(cv, x + 12, ry + 110, "ORDER", C.textDim);
      duskx::segSwitchTone(a, t, cv, VxOrder, x + 60, ry + 106, 104, 22, kOrd, 4, cyan, 9.4f);
      duskx::valueBarCompact(a, t, cv, VxBands, x + 170, ry + 106, 82, 22, "Bands", cyan, 9.4f);
      duskx::valueBarCompact(a, t, cv, VxUnison, x + 12, ry + 132, 76, 22, "Uni", violet, 9.4f);
      duskx::valueBarCompact(a, t, cv, VxUnisonShift, x + 94, ry + 132, 76, 22, "Shift", violet, 9.4f);
      duskx::valueBarCompact(a, t, cv, VxUnisonPan, x + 176, ry + 132, 76, 22, "Pan", violet, 9.4f);
    } else {
      duskx::comboFieldCompact(a, t, cv, VcBands, x + w - 92, ry + 9, 80, 22, "Bands", cyan, 9.4f);
      const bool wideR = val(st, VcRange) >= 0.5f;
      duskx::knobCompact(a, t, cv, wideR ? VcLowW : VcLowFreq, x + 36, ry + 40, 32, "Low", 60, cyan, false, false, duskx::fmtHzCompact);
      duskx::knobCompact(a, t, cv, wideR ? VcHighW : VcHighFreq, x + 98, ry + 40, 32, "High", 60, cyan, false, false, duskx::fmtHzCompact);
      duskx::knobCompact(a, t, cv, VcSpacing, x + 160, ry + 40, 32, "Spacing", 60, cyan, true);
      duskx::knobCompact(a, t, cv, VcBandwidth, x + 222, ry + 40, 32, "Width", 60, cyan);
      static const char* kSlope[3] = {"12 dB", "24 dB", "36 dB"};
      duskx::tag(cv, x + 12, ry + 110, "SLOPE", C.textDim);
      duskx::segSwitchTone(a, t, cv, VcOrder, x + 60, ry + 106, 192, 22, kSlope, 3, cyan, 9.4f);
      duskx::valueBarCompact(a, t, cv, VcFormant, x + 12, ry + 132, 240, 22, "Formant", amber, 9.4f);
    }
  }
  {  // contour and routing details (x 820..972)
    const float x = 820, w = 152;
    dusk::card(cv, x, ry, w, rh);
    dusk::cardStripe(cv, x, ry, w, lime);
    duskx::cardHead(cv, x + 12, ry + 12, w - 24, ref ? "Contour" : "Band options");
    if (ref) {
      duskx::tag(cv, x + 12, ry + 34, "FROM", C.textDim);
      duskx::toggleTone(a, t, cv, VxContourCar, x + 12, ry + 48, 60, 22, "Carrier", false, lime, 9.0f);
      duskx::toggleTone(a, t, cv, VxContourCons, x + 80, ry + 48, 60, 22, "Cons.", false, lime, 9.0f);
      duskx::tag(cv, x + 12, ry + 76, "TO", C.textDim);
      duskx::toggleTone(a, t, cv, VxContourMod, x + 12, ry + 90, 60, 22, "Mod", false, lime, 9.0f);
      duskx::toggleTone(a, t, cv, VxContourNoise, x + 80, ry + 90, 60, 22, "Noise", false, lime, 9.0f);
      // K-544 (batch 3 review): the switch draws its name 2 px in, so it starts 2 px left: the name on FROM / TO's column
      duskx::toggleTone(a, t, cv, VxDenoise, x + 10, ry + 128, 130, 22, "Denoise", true, lime, 9.2f);
    } else {
      const dusk::OnOffBlock column(x + 12, 128, {"Invert bands", "Swap inputs"});  // K-545: one pair width down the column
      duskx::toggleTone(a, t, cv, VcInvert, x + 12, ry + 40, 128, 22, "Invert bands", true, lime, 9.2f);
      duskx::toggleTone(a, t, cv, VcSwap, x + 12, ry + 68, 128, 22, "Swap inputs", true, lime, 9.2f);
      duskx::knobCompact(a, t, cv, VcSpread, x + 76, ry + 98, 28, "Spread", 80, violet);
    }
  }

  // ---- carrier (x 8..648, y 478..622; rows 1 and 3 share the column edge)
  {
    const float x = 8, y = 478, w = 640, h = 144;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, violet);
    duskx::cardHead(cv, x + 12, y + 12, 120, "Carrier");
    if (ref) {
      duskx::comboFieldCompact(a, t, cv, VxTone, x + 92, y + 8, 140, 22, "Tone", violet, 9.4f);
      duskx::comboFieldCompact(a, t, cv, VcChord, x + 238, y + 8, 124, 22, "Chord", violet, 9.4f);
      // K-544 (batch 3 review): whole words, the widths to what each field shows
      duskx::valueBarCompact(a, t, cv, VcRoot, x + 368, y + 8, 68, 22, "Root", violet, 9.4f);
      duskx::valueBarCompact(a, t, cv, VxCarVoices, x + 442, y + 8, 76, 22, "Voices", violet, 9.4f,
                             [](double v) { return std::to_string(static_cast<int>(std::lround(v))); });
      duskx::valueBarCompact(a, t, cv, VxCarDetune, x + 524, y + 8, 104, 22, "Detune", violet, 9.4f);
    } else {
      duskx::comboFieldCompact(a, t, cv, VcCarrier, x + 92, y + 8, 140, 22, "Source", violet, 9.4f);
      duskx::comboFieldCompact(a, t, cv, VcChord, x + 238, y + 8, 124, 22, "Chord", violet, 9.4f);
      duskx::valueBarCompact(a, t, cv, VcRoot, x + 368, y + 8, 84, 22, "Root", violet, 9.4f);
    }
    // Keys: the held carrier keys (Reference: click toggles a key; none held = root and chord) or the root.
    const skin::Skin K = vocViewSkin(cv, violet);
    bool lit[128] = {};
    if (ref) {
      for (int k : d.keys) lit[k] = true;
      if (d.keys.empty()) lit[std::clamp(static_cast<int>(std::lround(val(st, VcRoot))), 0, 127)] = true;
    } else {
      lit[std::clamp(static_cast<int>(std::lround(val(st, VcRoot))), 0, 127)] = true;
    }
    auto [k0, k1] = dusk::well(cv, x + 10, y + 38, w - 20, h - 48);
    const int n = skin::keyboard("##vockeys", ImVec2(k0.x + cv.d(4), k0.y + cv.d(4)), ImVec2(k1.x - k0.x - cv.d(8), k1.y - k0.y - cv.d(8)), 36, 95, K, lit,
                                 -1, -1, -1);
    if (n >= 0) {
      if (ref) {
        VxData nd = d;
        if (nd.keys.empty() && st.data.empty()) nd = vxDefaultData();
        auto it = std::find(nd.keys.begin(), nd.keys.end(), n);
        if (it != nd.keys.end()) nd.keys.erase(it);
        else if (nd.keys.size() < 16) nd.keys.push_back(n);
        std::sort(nd.keys.begin(), nd.keys.end());
        PluginState ns = st;
        ns.data = vxSerialize(nd);
        setPluginState(a, t, ns, "Vocoder carrier keys");
      } else {
        setP(a, t, VcRoot, n, false);
      }
    }
    if (ImGui::IsItemHovered())
      a.setHint(ref ? i18n::tr("Held keys of the built-in carrier (click to toggle; none held: the root and chord)")
                    : i18n::tr("Carrier root note for the built-in carrier (click a key)"));
  }
  // ---- routing (x 656..972)
  {
    const float x = 656, y = 478, w = 316, h = 144;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, cyan);
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Routing", ref ? "" : "reference fields dimmed", C.textDim);
    static const char* kMod[2] = {"Input pair", "Sidechain"};
    duskx::tag(cv, x + 12, y + 40, "MODULATOR", C.textDim);
    duskx::segSwitchTone(a, t, cv, VcModSource, x + 92, y + 35, 212, 22, kMod, 2, cyan, 9.4f);
    static const char* kCar[3] = {"Built-in", "Input", "Sidechain"};
    duskx::tag(cv, x + 12, y + 68, "CARRIER", C.textDim);
    duskx::segSwitchTone(a, t, cv, VxCarSource, x + 92, y + 63, 212, 22, kCar, 3, duskx::dimmedCol(cv, violet, !ref), 9.4f);
    duskx::toggleTone(a, t, cv, VxLrEncoding, x + 12, y + 91, 142, 22, "L-R encoding", true, duskx::dimmedCol(cv, cyan, !ref), 9.2f);
    duskx::valueBarCompact(a, t, cv, VxMidiPort, x + 162, y + 91, 142, 22, "MIDI port", violet, 9.4f,
                           [](double v) { return v < 0 ? std::string("held keys") : std::to_string(static_cast<int>(std::lround(v))); }, 0, !ref);
    duskx::comboFieldCompact(a, t, cv, VxLatencyLaw, x + 12, y + 117, 142, 22, "Latency law", ref ? C.text : C.textDim, 9.2f);
    duskx::comboFieldCompact(a, t, cv, VxEnhanceLaw, x + 162, y + 117, 142, 22, "Enhancer law", ref ? C.text : C.textDim, 9.2f);
  }
  dusk::end(cv);
  ImGui::PopID();
}


// ========================================================== Pitch corrector
// K-401 batch 12 (approved Option A, 940 x 600 design px): title band with the pitch reference channel
// and the model; the last three seconds of the detected and the corrected pitch over the note rows (the
// scale's notes lit, bypassed notes marked), beside the correction response (a sung note 50 ct off, the
// output gliding with the engine's own speed law and amount) and the detector's confidence; the scale
// rail (twelve keys between the input and output pitch rails, the bypass LEDs); Correction, Voices and
// MIDI cards. Controls the model in use does not read are dimmed (their values are kept).
struct PitchHist {
  static constexpr int kN = 400;
  float det[kN] = {}, out[kN] = {}, at[kN] = {};
  int head = 0, count = 0;
  double last = -1;
};
std::map<uint64_t, PitchHist> pitchHist;

// K-542: a toggle parameter as a small switch face (with the parameter menu, the audit and dev hooks): the soft tint in
// `col` when on, a plain face when off (it was a round LED). Used where a row caption names the switches (BYP).
void ledParam(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, ImVec2 c, float r, ImU32 col, bool dimmed, const char* hint) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  const bool on = getParam(s, pid).value_or(0) >= 0.5;
  const ImVec2 p0(c.x - r * 1.8f, c.y - r - cv.d(2)), p1(c.x + r * 1.8f, c.y + r + cv.d(2));
  ImGui::SetCursorScreenPos(p0);
  ImGui::PushID(param);
  if (ImGui::InvisibleButton("##sw", ImVec2(p1.x - p0.x, p1.y - p0.y))) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  audit::bindControl(pid);
  pui::devItemHere(pid);
  if (desc) pui::paramMenuItem(a, pid, *desc);
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s   (on: click to switch off)") : i18n::N_("%s   (off: click to switch on)"), {std::string(hint)}));
  ImGui::PopID();
  ui::face::toggle(cv.dl, p0, p1, cv.d(3), on, hov, held, dimmed, col, "spectral::keySwitch");
}

void pitchHistoryView(const dusk::Canvas& cv, const PluginState& st, PitchHist& h, uint16_t targets, uint16_t bypass, ImVec2 p0, ImVec2 p1,
                      ImU32 detCol, ImU32 outCol, ImU32 tgtCol, ImU32 byCol) {
  const auto& C = cv.c;
  const double now = ImGui::GetTime();
  constexpr double kSpan = 3.0;
  // Note window: one octave and a bit around the latest detected pitch.
  double centre = 60;
  for (int i = 0; i < h.count; ++i) {
    const int k = (h.head - 1 - i + PitchHist::kN) % PitchHist::kN;
    if (h.det[k] > 0) {
      centre = h.det[k];
      break;
    }
  }
  const double lo = std::floor(centre) - 7, hi = lo + 14;
  const float gx0 = p0.x + cv.d(34), gx1 = p1.x - cv.d(8), top = p0.y + cv.d(22), bot = p1.y - cv.d(18);  // 22: below the legend
  auto Y = [&](double midi) { return bot - static_cast<float>((midi - lo) / (hi - lo)) * (bot - top); };
  auto X = [&](double tt) { return gx1 - static_cast<float>((now - tt) / kSpan) * (gx1 - gx0); };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int n = static_cast<int>(lo) + 1; n < static_cast<int>(hi); ++n) {
    const int pc = ((n % 12) + 12) % 12;
    const float y0 = Y(n + 0.5), y1 = Y(n - 0.5);
    if ((bypass >> pc) & 1) cv.dl->AddRectFilled(ImVec2(gx0, y0), ImVec2(gx1, y1), theme::withAlpha(byCol, C.dark ? 0.12f : 0.14f));
    else if ((targets >> pc) & 1) cv.dl->AddRectFilled(ImVec2(gx0, y0), ImVec2(gx1, y1), theme::withAlpha(C.text, C.dark ? 0.045f : 0.06f));
    cv.dl->AddLine(ImVec2(gx0, y0), ImVec2(gx1, y0), C.gridSub, 1.0f);
    char b[24];
    std::snprintf(b, sizeof b, "%s%d", kNoteNames[pc], n / 12 - 1);
    const ImVec2 ts = ui::TextSizeExact(b);
    if (y1 - y0 >= ts.y - cv.d(1))
      cv.dl->AddText(ImVec2(gx0 - ts.x - cv.d(5), Y(n) - ts.y * 0.5f), (targets >> pc) & 1 ? C.text : C.textDim, b);
  }
  for (int s = 0; s <= 3; ++s) {
    const float x = std::round(X(now - s)) + 0.5f;
    cv.dl->AddLine(ImVec2(x, top), ImVec2(x, bot), C.gridSub, 1.0f);
    char b[12];
    std::snprintf(b, sizeof b, s == 0 ? "now" : "-%d s", s);
    const ImVec2 ts = ui::TextSizeExact(b);
    cv.dl->AddText(ImVec2(gl::clampSafe(x - ts.x * 0.5f, gx0, gx1 - ts.x), bot + cv.d(3)), C.textDim, b);
  }
  ImGui::PopFont();
  cv.dl->PushClipRect(ImVec2(gx0, top), ImVec2(gx1, bot), true);
  auto trace = [&](const float* v, ImU32 col, float thick) {
    ImVec2 pts[PitchHist::kN];
    int n = 0;
    for (int i = h.count - 1; i >= 0; --i) {
      const int k = (h.head - 1 - i + PitchHist::kN) % PitchHist::kN;
      if (now - h.at[k] > kSpan + 0.1 || v[k] <= 0) {
        if (n > 1) dusk::glowPoly(cv.dl, pts, n, col, thick, C.dark);
        n = 0;
        continue;
      }
      pts[n++] = ImVec2(X(h.at[k]), Y(v[k]));
    }
    if (n > 1) dusk::glowPoly(cv.dl, pts, n, col, thick, C.dark);
  };
  trace(h.det, detCol, cv.d(1.4f));
  trace(h.out, outCol, cv.d(2.0f));
  cv.dl->PopClipRect();
  (void)st;
  (void)tgtCol;
}

// The correction of a note sung 50 ct flat: the output's error over time (cents) with the engine's
// glide (Reference: the correction-speed law; Legacy: the speed in ms) and the amount.
void correctionResponse(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col, char* info, size_t infoN) {
  const auto& C = cv.c;
  const bool ref = val(st, PcModel) >= 0.5f;
  const double tau = ref ? pitcherGlideMs(val(st, PcCorrSpeed)) : std::max(0.5f, val(st, PcSpeed));
  const double amount = std::clamp(static_cast<double>(val(st, PcAmount)), 0.0, 1.0);
  const double span = std::max(20.0, tau * 5.0);
  const float gx0 = p0.x + cv.d(34), gx1 = p1.x - cv.d(8), top = p0.y + cv.d(22), bot = p1.y - cv.d(16);
  auto Y = [&](double ct) { return top + static_cast<float>((10.0 - ct) / 70.0) * (bot - top); };  // +10 .. -60 ct
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int ct : {0, -25, -50}) {
    const float y = std::round(Y(ct)) + 0.5f;
    cv.dl->AddLine(ImVec2(gx0, y), ImVec2(gx1, y), ct == 0 ? C.gridLine : C.gridSub, 1.0f);
    char b[8];
    std::snprintf(b, sizeof b, "%d", ct);
    const ImVec2 ts = ui::TextSizeExact(b);
    cv.dl->AddText(ImVec2(gx0 - ts.x - cv.d(5), y - ts.y * 0.5f), C.textDim, b);
  }
  ImGui::PopFont();
  dusk::dashedLine(cv.dl, ImVec2(gx0, Y(-50)), ImVec2(gx1, Y(-50)), C.textDim, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 120;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double tms = span * i / N;
    const double shift = 50.0 * amount * (tau <= 0 ? 1.0 : 1.0 - std::exp(-tms / tau));
    pts[i] = ImVec2(gx0 + (gx1 - gx0) * static_cast<float>(i) / N, Y(-50.0 + shift));
  }
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.8f), C.dark);
  std::snprintf(info, infoN, "%s  \xC2\xB7  %.0f%%", tau <= 0 ? "instant" : duskx::fmtCompactSec(tau * 0.001).c_str(), amount * 100.0);
  duskx::tag(cv, (gx1 - cv.o.x) / cv.s, (bot - cv.o.y) / cv.s + 1, duskx::fmtCompactSec(span * 0.001).c_str(), C.textDim, true);
  duskx::tag(cv, (gx0 - cv.o.x) / cv.s, (bot - cv.o.y) / cv.s + 1, "0", C.textDim);
}

// B2: the pitch reference channel and the model on the plugin header row.
pui::HeaderParts pitcherHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row()
      .choice(a, t, PcRefChannel, i18n::N_("Detect"), i18n::N_("Detect: the channel the pitch is read from (reference engine)"))
      .choice(a, t, PcModel, i18n::N_("Engine"), i18n::N_("Engine: the legacy pitch corrector or the reference"))
      .into(p);
  return p;
}
const pui::HeaderPartsReg kPitcherHeader("gl.pitcher", pitcherHeader);

void editorPitcher(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  Live lv = live(a, t);
  constexpr float kW = 940, kH = 600;
  ImGui::PushID("pitcher");
  // B2: under the plugin header Detect and the model are on its row (pitcherHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.pitcher", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const ImU32 amber = C.hot, cyan = theme::litRole(theme::role::kPaint), lime = theme::litRole(theme::role::kLoop),
              violet = theme::litRole(theme::role::kStamp), rose = theme::litRole(theme::role::kMute);
  const bool ref = val(st, PcModel) >= 0.5f;
  const bool midiT = ref && val(st, PcMidiTargets) >= 0.5f;
  float pv[PcCount];
  for (int k = 0; k < PcCount; ++k) pv[k] = val(st, k);
  const uint16_t mask = pitcherMask(pv);
  const float det = lv.v(TvDetected), tgt = lv.v(TvTarget), outp = lv.v(TvOutput), conf = lv.v(TvConfidence);
  uint16_t heldPc = 0;
  for (int k = 0; k < 128; ++k)
    if (lv.fx && lv.fx->tel.wave[static_cast<size_t>(k)].load(std::memory_order_relaxed) > 0) heldPc = static_cast<uint16_t>(heldPc | (1 << (k % 12)));
  uint16_t bypass = 0;
  if (ref) {
    if (val(st, PcBypassAll) >= 0.5f) bypass = 0xFFF;
    for (int k = 0; k < 12; ++k)
      if (val(st, PcKeyBypass0 + k) >= 0.5f) bypass = static_cast<uint16_t>(bypass | (1 << k));
  }
  const uint16_t targets = midiT ? heldPc : mask;
  PitchHist& hist = pitchHist[t.key()];
  {
    const double now = ImGui::GetTime();
    if (lv.fx && now - hist.last >= 1.0 / 120.0) {
      hist.det[hist.head] = det;
      hist.out[hist.head] = det > 0 ? outp : 0.0f;
      hist.at[hist.head] = static_cast<float>(now);
      hist.head = (hist.head + 1) % PitchHist::kN;
      hist.count = std::min(hist.count + 1, PitchHist::kN);
      hist.last = now;
    }
  }

  // ---- title band: pitch reference channel and the model
  duskx::titleBand(a, cv, "gl.pitcher", 0, 0, kW, hdr ? 0 : 400);
  if (!hdr) {
    static const char* kRef[3] = {"L", "L+R", "R"};
    duskx::tag(cv, 596, 15, "DETECT", C.textDim, true);
    duskx::segSwitchTone(a, t, cv, PcRefChannel, 604, 8, 136, 24, kRef, 3, duskx::dimmedCol(cv, cyan, !ref), 9.8f);
    static const char* kModel[2] = {"Legacy", "Reference"};
    duskx::segSwitchTone(a, t, cv, PcModel, 752, 8, 180, 24, kModel, 2, amber, 9.8f);
  }

  // ---- pitch history (x 8..660, y 46..290; rows 1 and 3 share the column edge)
  {
    const float x = 8, y = 46, w = 652, h = 244;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, amber);
    char b[64];
    if (det > 0) {
      char nb[24], ob[24];
      noteText(nb, sizeof nb, det);
      noteText(ob, sizeof ob, outp);
      std::snprintf(b, sizeof b, "in %s  >  out %s", nb, ob);
    } else {
      std::snprintf(b, sizeof b, "%s", lv.fx ? "no pitch" : "not playing");
    }
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Pitch", b, det > 0 ? amber : C.textDim);
    auto [p0, p1] = dusk::well(cv, x + 10, y + 36, w - 20, h - 46);
    pitchHistoryView(cv, st, hist, targets, bypass, p0, p1, cyan, amber, violet, rose);
    ImGui::PushFont(nullptr, cv.font(9.4f));
    const float lx = dusk::legendItem(cv, ImVec2(p0.x + cv.d(40), p0.y + cv.d(5)), cyan, false, "detected", C.textDim);
    dusk::legendItem(cv, ImVec2(lx, p0.y + cv.d(5)), amber, false, "corrected", C.textDim);
    ImGui::PopFont();
  }
  // ---- correction response and detector (x 668..932)
  {
    const float x = 668, y = 46, w = 264, h = 244;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, violet);
    char info[64];
    auto [p0, p1] = dusk::well(cv, x + 10, y + 36, w - 20, 120);
    correctionResponse(cv, st, p0, p1, amber, info, sizeof info);
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Correction response", info, amber);
    duskx::tag(cv, x + 18, y + 40, "A NOTE SUNG 50 CT FLAT", C.textDim, false, true);
    // Detector: confidence and the correction applied now (+-100 ct).
    const float dy = y + 166;
    char b[64];
    if (det > 0) std::snprintf(b, sizeof b, "%.1f Hz", 440.0 * std::pow(2.0, (det - 69.0) / 12.0));
    else std::snprintf(b, sizeof b, "unvoiced");
    duskx::tag(cv, x + 12, dy, "CONFIDENCE", C.textDim, false, true);
    duskx::tag(cv, x + w - 12, dy, b, C.text, true);
    dusk::readout(cv, x + 12, dy + 14, w - 24, 18, "", "", std::clamp(conf, 0.0f, 1.0f), lime);
    const float corr = det > 0 ? (outp - det) * 100.0f : 0.0f;
    std::snprintf(b, sizeof b, "%+.0f ct", static_cast<double>(corr));
    duskx::tag(cv, x + 12, dy + 38, "CORRECTION NOW", C.textDim, false, true);
    duskx::tag(cv, x + w - 12, dy + 38, b, amber, true);
    dusk::readout(cv, x + 12, dy + 52, w - 24, 18, "", "", 0.5f + std::clamp(corr / 200.0f, -0.5f, 0.5f), amber, true);
    if (tgt > 0) {
      char tb[24];
      noteText(tb, sizeof tb, tgt);
      duskx::tag(cv, x + w / 2, dy + 38, (std::string("target ") + tb).c_str(), C.textDim, false);
    }
  }

  // ---- scale rail (x 8..932, y 298..406)
  {
    const float x = 8, y = 298, w = 924, h = 108;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, cyan);
    duskx::cardHead(cv, x + 12, y + 10, 220, "Scale and range");
    duskx::comboFieldCompact(a, t, cv, PcKey, x + 12, y + 32, 90, 22, "Key", cyan, 9.4f);
    duskx::comboFieldCompact(a, t, cv, PcScale, x + 108, y + 32, 176, 22, "Scale", cyan, 9.4f);
    if (ref) duskx::comboFieldCompact(a, t, cv, PcRange6, x + 12, y + 58, 133, 22, "Low", cyan, 9.4f);
    else duskx::comboFieldCompact(a, t, cv, PcLowest, x + 12, y + 58, 133, 22, "Low", cyan, 9.4f);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Lowest pitch the detector accepts (also its analysis window)"));
    duskx::valueBarCompact(a, t, cv, PcReference, x + 151, y + 58, 133, 22, "A4", amber, 9.4f);
    // K-544 (batch 3 review): the name on the Key / Low fields' column (the switch draws its name 2 px in)
    duskx::toggleTone(a, t, cv, PcBypassAll, x + 10, y + 84, 274, 20, "Bypass all keys", true, duskx::dimmedCol(cv, rose, !ref), 9.0f);
    // Twelve keys between the input and output pitch rails, the bypass LEDs below.
    auto [r0, r1] = dusk::well(cv, x + 300, y + 8, w - 310, h - 16);  // starts on row 3's column edge
    const float kx0 = r0.x + cv.d(30), kx1 = r1.x - cv.d(10), kw = (kx1 - kx0) / 12.0f;
    const float inY = r0.y + cv.d(4), keyY0 = r0.y + cv.d(14), keyY1 = r0.y + cv.d(58), outY = r0.y + cv.d(62), ledY = r0.y + cv.d(80);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(r0.x + cv.d(5), inY - cv.d(1)), C.textDim, "IN");
    cv.dl->AddText(ImVec2(r0.x + cv.d(5), outY - cv.d(1)), C.textDim, "OUT");
    cv.dl->AddText(ImVec2(r0.x + cv.d(5), ledY - ImGui::GetFontSize() * 0.5f), C.textDim, "BYP");
    ImGui::PopFont();
    auto pcX = [&](double midi) {
      double pc = std::fmod(midi, 12.0);
      if (pc < 0) pc += 12;
      return kx0 + static_cast<float>(pc + 0.5) * kw;
    };
    cv.dl->AddRectFilled(ImVec2(kx0, inY), ImVec2(kx1, inY + cv.d(7)), C.fieldBg, cv.d(2));
    cv.dl->AddRectFilled(ImVec2(kx0, outY), ImVec2(kx1, outY + cv.d(7)), C.fieldBg, cv.d(2));
    if (det > 0) {
      const float xi = pcX(det), xo = pcX(outp);
      cv.dl->AddTriangleFilled(ImVec2(xi - cv.d(5), inY), ImVec2(xi + cv.d(5), inY), ImVec2(xi, inY + cv.d(8)), cyan);
      cv.dl->AddTriangleFilled(ImVec2(xo, outY - cv.d(1)), ImVec2(xo - cv.d(5), outY + cv.d(7)), ImVec2(xo + cv.d(5), outY + cv.d(7)), amber);
    }
    const int tpc = tgt > 0 ? ((static_cast<int>(std::lround(tgt)) % 12) + 12) % 12 : -1;
    for (int k = 0; k < 12; ++k) {
      const bool on = (targets >> k) & 1, black = (0x54A >> k) & 1;
      const ImVec2 p0(kx0 + kw * k + cv.d(2), keyY0), p1(kx0 + kw * (k + 1) - cv.d(2), keyY1);
      ImGui::SetCursorScreenPos(p0);
      ImGui::PushID(400 + k);
      ImGui::InvisibleButton("##key", ImVec2(p1.x - p0.x, p1.y - p0.y));
      const ParamId pid = t.pid(PcNote0 + k);
      audit::bindControl(pid);
      pui::devItemHere(pid);
      if (auto d = describeParam(a.doc.song(), pid)) pui::paramMenuItem(a, pid, *d);
      const bool hov = ImGui::IsItemHovered();
      if (ImGui::IsItemClicked()) {
        PluginState ns = st;
        for (int q = 0; q < 12; ++q) ns.params[static_cast<size_t>(PcNote0 + q)] = (mask & (1 << q)) ? 1.f : 0.f;
        const size_t idx = static_cast<size_t>(PcNote0 + k);
        ns.params[idx] = ns.params[idx] >= 0.5f ? 0.f : 1.f;
        ns.params[PcScale] = static_cast<float>(kScaleCount - 1);
        setPluginState(a, t, ns, "edit scale notes");
      }
      if (hov)
        a.setHint(midiT ? i18n::tr("MIDI targets: the lit keys are the held notes (a click edits the scale used without MIDI)")
                        : i18n::tr("Click a key to add it to or remove it from the target notes (the scale becomes Custom)"));
      ImGui::PopID();
      const bool isT = k == tpc && det > 0;
      const ImU32 face = isT ? amber : on ? theme::mix(C.fieldBg, cyan, C.dark ? 0.55f : 0.45f) : black ? C.wellBg : C.fieldBg;
      cv.dl->AddRectFilled(p0, p1, face, cv.d(3));
      cv.dl->AddRect(p0, p1, hov ? C.text : on ? cyan : C.fieldBorder, cv.d(3), 0, hov ? 1.5f : 1.0f);
      ImGui::PushFont(app().fontBold, cv.font(10.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), p0, p1, isT ? C.stageBg : on ? C.textHi : C.textDim, kNoteNames[k]);
      ImGui::PopFont();
      char hint[96];
      std::snprintf(hint, sizeof hint, "Bypass %s: no correction while the sung note is %s", kNoteNames[k], kNoteNames[k]);
      ledParam(a, t, cv, PcKeyBypass0 + k, ImVec2(kx0 + kw * (k + 0.5f), ledY), cv.d(5), rose, !ref, hint);
    }
  }

  // ---- correction (x 8..300, y 414..592)
  {
    const float x = 8, y = 414, w = 292, h = 178;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, amber);
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "Correction");
    if (ref) duskx::knobCompact(a, t, cv, PcCorrSpeed, x + 50, y + 38, 44, "Speed", 76, amber, true);
    else duskx::knobCompact(a, t, cv, PcSpeed, x + 50, y + 38, 44, "Speed", 76, amber, true);
    duskx::knobCompact(a, t, cv, PcAmount, x + 146, y + 38, 44, "Amount", 76, amber, true);
    duskx::knobCompact(a, t, cv, PcFormant, x + 242, y + 38, 44, "Gender", 76, violet, false, false, duskx::fmtSt);
    duskx::knobCompact(a, t, cv, PcFine, x + 50, y + 112, 32, "Fine", 76, cyan, false, !ref);
    duskx::knobCompact(a, t, cv, PcStereo, x + 146, y + 112, 32, "Stereo", 76, lime, false, !ref);
    duskx::toggleTone(a, t, cv, PcPreserve, x + 196, y + 120, 88, 22, "Keep formants", false, violet, 9.0f);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Keep formants: pitch-synchronous resynthesis with the gender control (off: delay-line shifter)"));
  }
  // ---- voices (x 308..660)
  {
    const float x = 308, y = 414, w = 352, h = 178;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, cyan);
    duskx::cardHead(cv, x + 12, y + 12, 100, "Voices");
    duskx::toggleTone(a, t, cv, PcDiatonic, x + w - 132, y + 9, 120, 22, "Snap to scale", true, lime, 9.0f);
    struct V {
      const char* name;
      int iv, lvl, pan;
      ImU32 col;
    };
    const V vs[4] = {{"Lead", -1, PcLeadLevel, PcLeadPan, amber},
                     {"Voice 1", PcVoice1, PcVoice1Level, PcVoice1Pan, cyan},
                     {"Voice 2", PcVoice2, PcVoice2Level, PcVoice2Pan, violet},
                     {"Voice 3", PcVoice3, PcVoice3Level, PcVoice3Pan, lime}};
    for (int i = 0; i < 4; ++i) {
      const float cx = x + 10 + 84.0f * static_cast<float>(i);
      dusk::subCard(cv, cx, y + 36, 78, 134, vs[i].col);
      duskx::tag(cv, cx + 39 - 3.0f * static_cast<float>(std::strlen(vs[i].name)), y + 42, vs[i].name, vs[i].col, false, true);
      if (vs[i].iv >= 0) duskx::valueBarCompact(a, t, cv, vs[i].iv, cx + 6, y + 58, 66, 20, "", vs[i].col, 9.2f, duskx::fmtSt);
      else duskx::tag(cv, cx + 30, y + 62, "0 st", C.textDim);
      duskx::vFader(a, t, cv, vs[i].lvl, cx + 39, y + 84, 28, "", 70, vs[i].col, true, duskx::fmtPct01);
      duskx::valueBarCompact(a, t, cv, vs[i].pan, cx + 6, y + 146, 66, 20, "", vs[i].col, 9.2f, duskx::fmtPan);
    }
  }
  // ---- MIDI and harmonize (x 668..932)
  {
    const float x = 668, y = 414, w = 264, h = 178;
    dusk::card(cv, x, y, w, h);
    dusk::cardStripe(cv, x, y, w, violet);
    char b[96] = "";
    size_t used = 0;
    for (int k = 0; k < 4 && lv.fx; ++k) {
      const float vp = lv.fx->tel.wave[static_cast<size_t>(128 + k)].load(std::memory_order_relaxed);
      if (vp <= 0) continue;
      const int n = static_cast<int>(std::lround(vp));
      used += static_cast<size_t>(std::snprintf(b + used, sizeof b - used, "%s%s%d", used ? " " : "", kNoteNames[((n % 12) + 12) % 12], n / 12 - 1));
      if (used >= sizeof b - 1) break;
    }
    duskx::cardHead(cv, x + 12, y + 12, w - 24, "MIDI", used ? b : (ref ? "no voices" : "reference model only"), used ? violet : C.textDim);
    const ImU32 vc = duskx::dimmedCol(cv, violet, !ref);
    duskx::toggleTone(a, t, cv, PcMidiTargets, x + 12, y + 34, 74, 22, "Targets", false, vc, 9.0f);
    duskx::toggleTone(a, t, cv, PcMidiOctaves, x + 94, y + 34, 74, 22, "Octaves", false, vc, 9.0f);
    duskx::toggleTone(a, t, cv, PcHarmonize, x + 176, y + 34, 74, 22, "Harmony", false, vc, 9.0f);
    duskx::toggleTone(a, t, cv, PcHarmMix, x + 12, y + 60, 74, 22, "Mix dry", false, vc, 9.0f);
    duskx::toggleTone(a, t, cv, PcHarmVel, x + 94, y + 60, 74, 22, "Velocity", false, vc, 9.0f);
    duskx::valueBarCompact(a, t, cv, PcMidiPort, x + 176, y + 60, 74, 22, "Port", violet, 9.0f,
                           [](double v) { return v < 0 ? std::string("all") : std::to_string(static_cast<int>(std::lround(v))); }, 0, !ref);
    for (int k = 0; k < 4; ++k) {
      char lb[8];
      std::snprintf(lb, sizeof lb, "H%d pan", k + 1);
      duskx::valueBarCompact(a, t, cv, PcHarmPan1 + k, x + 12 + 122.0f * static_cast<float>(k % 2), y + 90 + 28.0f * static_cast<float>(k / 2), 118, 22,
                             lb, violet, 9.0f, duskx::fmtPan, 0, !ref);
    }
    duskx::tag(cv, x + 12, y + 152, ref ? "voices at the held notes" : "the Legacy model has no MIDI", C.textDim);
  }
  dusk::end(cv);
  ImGui::PopID();
}

// ================================================================ Scratcher
// Turntable FX (old), approved Option B with the spinning platter kept: the title band with Volume and Pan;
// the platter (drag round it to scratch, as before), the selected pattern's hand motion and fader gate over two
// cycles and the crossfader curves, all from the engine's own laws (scratchPatternPos / scratchFaderGains in
// spectral.h); Pattern and Fader cards on the same split as the graphs; Motor and Hand; the recorded input.
// Every colour comes from the theme. Grid: cards 12 px from the edges and 8 px apart.
// The band's right slot: Volume and Pan (design x 540..828, y 9, 24 tall); on the B2 header row under the header.
constexpr float kScW = 840;
void scratcherSlot(App& a, const PluginTarget& t, const dusk::Canvas& cv) {
  const ImU32 col = k401fx::familyColour("gl.scratcher");
  dusk::lg::valueBar(a, t, cv, ScVolume, kScW - 12 - 288, 9, 140, 24, "Volume", col, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%+.1f dB", v);
    return std::string(b);
  });
  dusk::lg::valueBar(a, t, cv, ScPan, kScW - 12 - 140, 9, 140, 24, "Pan", col, [](double v) {
    char b[16];
    if (std::fabs(v) < 0.005) return std::string("C");
    std::snprintf(b, sizeof b, "%s %.0f", v < 0 ? "L" : "R", std::fabs(v) * 100.0);
    return std::string(b);
  });
}
pui::HeaderParts scratcherHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  hb2::Row().slot(kScW - 12 - 288, kScW - 12, 9, 24, scratcherSlot).into(p);
  return p;
}
const pui::HeaderPartsReg kScratcherHeader("gl.scratcher", scratcherHeader);

void editorScratcher(App& a, const PluginTarget& t, float width) {
  const Song& s = a.doc.song();
  const PluginState* sp = t.state(s);
  if (!sp) return;
  const PluginState st = *sp;
  Live lv = live(a, t);
  constexpr float kW = kScW, kH = 576;
  constexpr float kSplit = 588;  // pattern graph and Pattern card right edge; the fader column starts at kSplit + 8
  ImGui::PushID("gl.scratcher");
  // B2: under the plugin header Volume and Pan are on its row (scratcherHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.scratcher", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  dusk::lg::traceCanvas(cv);
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  const ImU32 col = k401fx::familyColour("gl.scratcher");
  const ImU32 liveCol = theme::litRole(theme::role::kPaint);
  const int pattern = std::clamp(static_cast<int>(std::lround(val(st, ScPattern))), 0, 5);
  const int rate = std::clamp(static_cast<int>(std::lround(val(st, ScRate))), 0, 3);
  const int curve = std::clamp(static_cast<int>(std::lround(val(st, ScCurve))), 0, 2);
  const float fader = std::clamp(val(st, ScFader), 0.0f, 1.0f);
  k401fx::titleBand(a, cv, "gl.scratcher", kW, hdr ? 0 : 296);
  if (!hdr) scratcherSlot(a, t, cv);

  // ---- the platter (x 12..224, y 44..256): drag round it to scratch
  {
    const auto [p, p1] = dusk::well(cv, 12, 44, 212, 212);
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton("##platter", ImVec2(std::max(1.0f, p1.x - p.x), std::max(1.0f, p1.y - p.y)));
    pui::devItemHere(t.pid(ScHand), p, p1);
    const ImVec2 c((p.x + p1.x) * 0.5f, (p.y + p1.y) * 0.5f - cv.d(4.0f));
    const float R = (p1.y - p.y) * 0.5f - cv.d(26.0f);
    dl->AddCircleFilled(c, R + cv.d(4.0f), C.cardBorder, 96);
    dl->AddCircleFilled(c, R, platterFill(C), 96);
    for (float r = R * 0.42f; r < R - 3; r += cv.d(4.0f)) dl->AddCircle(c, r, theme::withAlpha(C.dark ? C.text : C.wellBg, 0.08f), 96);
    dl->AddCircleFilled(c, R * 0.34f, col, 64);
    dl->AddCircleFilled(c, cv.d(3.0f), C.wellBg, 16);
    const float ang = lv.v(TvAngle) * 6.2831853f - 1.5707963f;
    dl->AddLine(ImVec2(c.x + std::cos(ang) * R * 0.38f, c.y + std::sin(ang) * R * 0.38f), ImVec2(c.x + std::cos(ang) * (R - 4), c.y + std::sin(ang) * (R - 4)),
                tonearmInk(C), cv.d(2.5f));
    const float hand = std::clamp(lv.fx ? lv.v(TvHandPos) : val(st, ScHand), 0.0f, 1.0f);
    const float hr = R + cv.d(12.0f);
    dl->PathArcTo(c, hr, -1.5707963f - 2.4f, -1.5707963f, 48);
    dl->PathStroke(C.gridLine, 0, cv.d(3.0f));
    const float ha = -1.5707963f - 2.4f * hand;
    dl->AddCircleFilled(ImVec2(c.x + std::cos(ha) * hr, c.y + std::sin(ha) * hr), cv.d(4.5f), C.hot);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%+.0f%%", lv.v(TvVelocity) * 100.0f);
    k401fx::tag(cv, 20, 44 + 212 - 18, buf, C.textDim);
    std::snprintf(buf, sizeof buf, "%.0f ms", lv.v(TvLag) * 1000.0f);
    k401fx::tag(cv, 12 + 212 - 8, 44 + 212 - 18, buf, C.textDim, 1);
    static float lastAng = 0;
    static bool grabbedByDrag = false;
    ImGuiIO& io = ImGui::GetIO();
    const float ma = std::atan2(io.MousePos.y - c.y, io.MousePos.x - c.x);
    if (ImGui::IsItemActivated()) {
      lastAng = ma;
      grabbedByDrag = val(st, ScGrab) < 0.5f;
      if (grabbedByDrag) setP(a, t, ScGrab, 1, true);
    }
    if (ImGui::IsItemActive()) {
      float d = ma - lastAng;
      if (d > 3.14159f) d -= 6.2831853f;
      if (d < -3.14159f) d += 6.2831853f;
      lastAng = ma;
      const double turns = d / 6.2831853 * (io.KeyShift ? 0.15 : 1.0);  // Shift: a fine scratch
      const double rangeS = std::max(0.1f, val(st, ScRange));
      const double nh = std::clamp(val(*t.state(a.doc.song()), ScHand) - turns * 1.8 / rangeS, 0.0, 1.0);
      if (d != 0) setP(a, t, ScHand, nh, true);
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) setP(a, t, ScHand, 0, true);  // back to the live position
    }
    if (ImGui::IsItemDeactivated()) {
      if (grabbedByDrag) setP(a, t, ScGrab, 0, true);
      grabbedByDrag = false;
      a.doc.endGesture();
    }
    // the wheel nudges the platter (one undo step per run of steps)
    static double wheelAt = -1;
    const bool hov = ImGui::IsItemHovered();
    if (hov && !ImGui::IsItemActive() && io.MouseWheel != 0.0f) {
      const double nh = std::clamp(static_cast<double>(val(*t.state(a.doc.song()), ScHand)) - io.MouseWheel * (io.KeyShift ? 0.005 : 0.025), 0.0, 1.0);
      setP(a, t, ScHand, nh, true);
      wheelAt = a.now;
    } else if (wheelAt >= 0 && (!hov || a.now - wheelAt > 0.4)) {
      a.doc.endGesture();
      wheelAt = -1;
    }
    if (hov || ImGui::IsItemActive()) {
      char h[240];
      std::snprintf(h, sizeof h, "%s %.0f%%  \xC2\xB7  %s %+.0f%%  \xC2\xB7  %s %.0f ms   (%s)", i18n::tr("platter"),
                    static_cast<double>(val(*t.state(a.doc.song()), ScHand)) * 100.0, i18n::tr("speed"), static_cast<double>(lv.v(TvVelocity)) * 100.0,
                    i18n::tr("behind"), static_cast<double>(lv.v(TvLag)) * 1000.0,
                    ImGui::IsItemActive() ? i18n::tr("clockwise plays forward, anticlockwise pulls the record back")
                                          : i18n::tr("drag round to scratch, scroll to nudge, Shift: fine, double-click: back to live"));
      a.setHint(h);
    }
  }

  // ---- the pattern: hand position and fader gate over two cycles (x 232..588)
  static const char* const kPats[6] = {"Off", "Baby", "Forward", "Chirp", "Transform", "Tear"};
  static const char* const kPatsUp[6] = {"OFF", "BABY", "FORWARD", "CHIRP", "TRANSFORM", "TEAR"};
  static const char* const kRates[4] = {"1/2", "1/4", "1/8", "1/16"};
  {
    const auto [g0, g1] = dusk::well(cv, 232, 44, kSplit - 232, 212);
    char left[48], right[64];
    std::snprintf(left, sizeof left, "PATTERN  \xC2\xB7  %s", kPatsUp[pattern]);
    std::snprintf(right, sizeof right, "%s  \xC2\xB7  %s %s", i18n::tr("2 cycles"), kRates[rate], i18n::tr("note each"));
    k401fx::heading(cv, 242, 53, kSplit - 252, left, right, col);
    const ImVec2 q0(g0.x + cv.d(10.0f), g0.y + cv.d(30.0f)), q1(g1.x - cv.d(10.0f), g1.y - cv.d(28.0f));
    const float W = q1.x - q0.x, H = q1.y - q0.y;
    for (int i = 1; i < 8; ++i) dl->AddLine(ImVec2(q0.x + W * i / 8, q0.y), ImVec2(q0.x + W * i / 8, q1.y), i == 4 ? C.gridLine : C.gridSub, 1.0f);
    for (int i = 1; i < 4; ++i) dl->AddLine(ImVec2(q0.x, q0.y + H * i / 4), ImVec2(q1.x, q0.y + H * i / 4), C.gridSub, 1.0f);
    const float gy0 = q1.y + cv.d(9.0f), gy1 = q1.y + cv.d(19.0f);
    k401fx::tag(cv, 242, 44 + 212 - 22, "gate", C.textDim);
    const float gx0 = q0.x + cv.d(30.0f);
    if (pattern > 0) {
      std::vector<ImVec2> pts;
      constexpr int kN = 480;
      for (int i = 0; i <= kN; ++i) {
        double gate = 1.0;
        const double h = scratchPatternPos(pattern, 2.0 * i / kN, gate);
        pts.push_back(ImVec2(q0.x + W * static_cast<float>(i) / kN, q1.y - static_cast<float>(h) * H));
      }
      k401fx::curve(cv, pts, q1.y, col, 1.8f, false);
      for (int i = 0; i < kN; ++i) {  // the gate: lit where the fader is open
        double gate = 1.0;
        scratchPatternPos(pattern, 2.0 * (i + 0.5) / kN, gate);
        const float x0 = std::max(gx0, q0.x + W * static_cast<float>(i) / kN), x1 = q0.x + W * static_cast<float>(i + 1) / kN;
        if (x1 > x0) dl->AddRectFilled(ImVec2(x0, gy0), ImVec2(x1, gy1), gate > 0.5 ? C.hot : C.fieldBg);
      }
    } else {  // no pattern: the hand follows the platter
      const float h = std::clamp(val(st, ScHand), 0.0f, 1.0f);
      dl->AddLine(ImVec2(q0.x, q1.y - h * H), ImVec2(q1.x, q1.y - h * H), col, cv.d(1.8f));
      dl->AddRectFilled(ImVec2(gx0, gy0), ImVec2(q1.x, gy1), C.hot);
      k401fx::tag(cv, (kSplit + 232) * 0.5f, 44 + 96, "no pattern: the platter sets the hand", C.textDim, 0);
    }
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##patgraph", ImVec2(std::max(1.0f, g1.x - g0.x), std::max(1.0f, g1.y - g0.y)));
    if (ImGui::IsItemHovered()) {
      const double ph = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, W), 0.0f, 1.0f) * 2.0;
      double gate = 1.0;
      const double h = pattern > 0 ? scratchPatternPos(pattern, ph, gate) : static_cast<double>(val(st, ScHand));
      char b[160];
      std::snprintf(b, sizeof b, "%s %.2f  \xC2\xB7  %s %.0f%%  \xC2\xB7  %s %s", i18n::tr("cycle"), ph, i18n::tr("hand"), h * 100.0, i18n::tr("fader"),
                    gate > 0.5 ? i18n::tr("open") : i18n::tr("closed"));
      a.setHint(b);
    }
  }

  // ---- the fader curves (x 596..828)
  static const char* const kCurves[3] = {C_("curve shape", "Smooth"), "Sharp", C_("curve shape", "Cut")};
  {
    const float x = kSplit + 8, w = kW - 12 - x;
    const auto [g0, g1] = dusk::well(cv, x, 44, w, 212);
    char left[48];
    std::snprintf(left, sizeof left, "FADER CURVE  \xC2\xB7  %s", curve == 0 ? "SMOOTH" : curve == 1 ? "SHARP" : "CUT");
    k401fx::heading(cv, x + 10, 53, w - 20, left);
    const ImVec2 q0(g0.x + cv.d(10.0f), g0.y + cv.d(30.0f)), q1(g1.x - cv.d(10.0f), g1.y - cv.d(28.0f));
    const float W = q1.x - q0.x, H = q1.y - q0.y;
    for (int i = 1; i < 4; ++i) {
      dl->AddLine(ImVec2(q0.x + W * i / 4, q0.y), ImVec2(q0.x + W * i / 4, q1.y), C.gridSub, 1.0f);
      dl->AddLine(ImVec2(q0.x, q0.y + H * i / 4), ImVec2(q1.x, q0.y + H * i / 4), C.gridSub, 1.0f);
    }
    std::vector<ImVec2> deck, lvp;
    for (int i = 0; i <= 200; ++i) {
      double gd = 0, gl = 0;
      scratchFaderGains(curve, i / 200.0, gd, gl);
      deck.push_back(ImVec2(q0.x + W * static_cast<float>(i) / 200, q1.y - static_cast<float>(gd) * H));
      lvp.push_back(ImVec2(q0.x + W * static_cast<float>(i) / 200, q1.y - static_cast<float>(gl) * H));
    }
    k401fx::curve(cv, lvp, q1.y, liveCol, 1.8f, false);
    k401fx::curve(cv, deck, q1.y, col, 1.8f, false);
    const float fxp = q0.x + W * fader;
    dl->AddLine(ImVec2(fxp, q0.y), ImVec2(fxp, q1.y), C.hot, cv.d(1.5f));
    k401fx::tag(cv, x + 10, 44 + 212 - 22, "Live", liveCol);
    k401fx::tag(cv, x + w - 10, 44 + 212 - 22, "Deck", col, 1);
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##fadergraph", ImVec2(std::max(1.0f, g1.x - g0.x), std::max(1.0f, g1.y - g0.y)));
    if (ImGui::IsItemHovered()) {
      const double f = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, W), 0.0f, 1.0f);
      double gd = 0, gl = 0;
      scratchFaderGains(curve, f, gd, gl);
      char b[128];
      std::snprintf(b, sizeof b, "%s %.0f%%  \xC2\xB7  %s %.0f%%  \xC2\xB7  %s %.0f%%", i18n::tr("fader"), f * 100.0, i18n::tr("deck"), gd * 100.0,
                    i18n::tr("live"), gl * 100.0);
      a.setHint(b);
    }
  }

  // ---- Pattern (y 264..356) and Fader
  {
    k401fx::section(cv, 12, 264, kSplit - 12, 92, "PATTERN", col);
    dusk::segSwitch(a, t, cv, ScPattern, 24, 290, kSplit - 36, 24, kPats, 6, 11.0f);
    dusk::segSwitch(a, t, cv, ScRate, 24, 322, kSplit - 36, 24, kRates, 4, 11.0f);
  }
  {
    const float x = kSplit + 8, w = kW - 12 - x;
    k401fx::section(cv, x, 264, w, 92, "FADER", col);
    dusk::segSwitch(a, t, cv, ScCurve, x + 12, 290, w - 24, 24, kCurves, 3, 11.0f);
    dusk::lg::valueBar(a, t, cv, ScFader, x + 12, 322, w - 24, 24, "Crossfader", col, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.0f%% deck", v * 100.0);
      return std::string(b);
    });
  }

  // ---- Motor (y 364..456) and Hand
  {
    const float hw = (kW - 24 - 8) * 0.5f;
    auto secs = [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.2f s", v);
      return std::string(b);
    };
    k401fx::section(cv, 12, 364, hw, 92, "MOTOR", col);
    k401fx::cellToggle(a, t, cv, ScMotor, k401fx::cellX(16, hw - 8, 0, 3), 390, 96, "Motor", col);
    k401fx::knob(a, t, cv, ScStart, k401fx::cellX(16, hw - 8, 1, 3), 390, C_("start position", "Start"), col, 120, secs);
    k401fx::knob(a, t, cv, ScStop, k401fx::cellX(16, hw - 8, 2, 3), 390, "Stop", col, 120, secs);
    const float x = 12 + hw + 8;
    k401fx::section(cv, x, 364, hw, 92, "HAND", col);
    k401fx::cellToggle(a, t, cv, ScGrab, k401fx::cellX(x + 4, hw - 8, 0, 3), 390, 96, "Hold", col);
    k401fx::knob(a, t, cv, ScRange, k401fx::cellX(x + 4, hw - 8, 1, 3), 390, "Range", col, 120, secs);
    k401fx::knob(a, t, cv, ScSmooth, k401fx::cellX(x + 4, hw - 8, 2, 3), 390, C_("smoothing", "Smooth"), col, 120, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.0f ms", v);
      return std::string(b);
    });
  }

  // ---- the recorded input (y 464..564), live
  {
    const auto [w0, w1] = dusk::well(cv, 12, 464, kW - 24, kH - 12 - 464);
    k401fx::heading(cv, 22, 473, kW - 44, "RECORDED INPUT", i18n::tr("last 6 s"), col);
    const ImVec2 q0(w0.x + cv.d(10.0f), w0.y + cv.d(28.0f)), q1(w1.x - cv.d(10.0f), w1.y - cv.d(8.0f));
    if (lv.fx) {
      const int wp = lv.fx->tel.wavePos.load(std::memory_order_relaxed);
      const float mid = (q0.y + q1.y) * 0.5f, hh0 = (q1.y - q0.y) * 0.5f;
      for (int i = 0; i < 256; ++i) {
        const float v = lv.fx->tel.wave[static_cast<size_t>((wp + i) & 255)].load(std::memory_order_relaxed);
        const float x = q0.x + (q1.x - q0.x) * static_cast<float>(i) / 255.0f;
        const float hh = std::min(1.0f, v) * hh0;
        dl->AddLine(ImVec2(x, mid - hh), ImVec2(x, mid + hh), theme::withAlpha(col, 0.75f), cv.d(2.0f));
      }
      const float span = std::max(0.1f, lv.v(TvLatency));
      const float lx = q0.x + (q1.x - q0.x) * (1.0f - std::clamp(lv.v(TvLag) / span, 0.0f, 1.0f));
      dl->AddLine(ImVec2(lx, q0.y), ImVec2(lx, q1.y), C.hot, cv.d(2.0f));
    } else {
      k401fx::tag(cv, kW * 0.5f, 464 + 56, "the input shows here while the effect runs on a mixer track", C.textDim, 0);
    }
    ImGui::SetCursorScreenPos(w0);
    ImGui::InvisibleButton("##recorded", ImVec2(std::max(1.0f, w1.x - w0.x), std::max(1.0f, w1.y - w0.y)));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Recorded input"));  // K-475 A8c: the last seconds of input the deck plays from
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("The last 6 seconds of input the deck plays from; the line is where the deck is reading now"));
  }
  dusk::end(cv);
  ImGui::PopID();
}



}  // namespace

void editorTurntable(App& a, const PluginTarget& t, float width);  // turntable_ui.cpp
void editorPitchK401(App& a, const PluginTarget& t, float width);  // pitch_ui.cpp
void editorSpreadK401(App& a, const PluginTarget& t, float width);  // spread_ui.cpp

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  if (ty == "gl.vocoder") editorVocoder(a, t, width);
  else if (ty == "gl.pitch") editorPitchK401(a, t, width);
  else if (ty == "gl.pitcher") editorPitcher(a, t, width);
  else if (ty == "gl.scratcher") editorScratcher(a, t, width);
  else if (ty == "gl.turntable" || ty == "gl.turntablefx") editorTurntable(a, t, width);  // K-23: the effect and the 0.7.1 instrument
  else if (ty == "gl.splitter") editorSplitterB21(a, t, width);
  else if (ty == "gl.spread") editorSpreadK401(a, t, width);
  else return false;
  return true;
}

}  // namespace gl::packs::spectral
