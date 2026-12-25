// Gridline — "mini" pack: editors (the Strip layout). Every Mini plugin is drawn by one template, on one
// 440 px design grid, with no title of its own (the plugin window's bar shows the name, once):
//   a full-width display well (412 x 112) with a caption and a live read-out in its top corners and a short
//   family-coloured rule on its top edge; the picture plots the engine's own maths (or is the control itself:
//   Pulse's steps, Vowel's pad, Weave's matrix);
//   one knob row on a six-column lattice (68.7 px; Vault's seven knobs use seven columns), 34 px knobs;
//   one option row under it: a choice gets one segment per lattice column (or a two-column drop-down when its
//   values do not fit), a switch one column (two when its label needs them); captions above the choices.
// Knobs, segments, switches and graph strokes use the family colour (the big plugins', theme::familyAccent:
// drive is Tone, pitch Voice, motion and time Space, utility Structure). Controls the engine ignores in the current state are
// dimmed but stay editable (Echo's Time and Rewind's Length while synced; Sieve's Gain or Slope by type).
// Every control is a parameter control of the shared kit: drag, wheel, double-click reset, right-click menu,
// one undo step per gesture, edits through Document::setParam (collaborators see them).
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include <vector>
#include "../../app/App.h"
#include "../../app/DuskGridUi.h"
#include "../../app/PluginEditorsCommon.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/ThemeFamily.h"
#include "../../core/I18n.h"
#include "../../engine/Dsp.h"
#include "../PacksUi.h"
#include "mini.h"
#include "mini_curves.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::mini {

namespace {

using dusk::Canvas;
namespace lg = dusk::lg;
using i18n::N_;
using cplx = std::complex<double>;
constexpr double kPi = 3.14159265358979323846;

// ---- the template's grid (design px) -------------------------------------------------
constexpr float kW = 440.0f;                 // the suite's one editor width
constexpr float kM = 14.0f;                  // outer margin
constexpr float kCW = kW - 2 * kM;           // 412: the display, the knob lattice
constexpr float kTop = 12.0f;                // display top
constexpr float kDispH = 112.0f;             // display height (every plugin)
constexpr float kKnob = 34.0f;               // knob diameter
constexpr float kKnobY = kTop + kDispH + 12.0f;
constexpr float kKnobCellH = kKnob + 34.0f;  // knob, label, value
constexpr float kOptY = kKnobY + kKnobCellH + 6.0f;
constexpr float kOptCap = 14.0f;             // caption line above the option controls
constexpr float kOptH = 24.0f;               // option control height
constexpr float kBottom = 14.0f;

// ---- values and texts ----------------------------------------------------------------
float val(const PluginState& s, int k) { return ed::val(s, k); }
int ival(const PluginState& s, int k) { return ed::ival(s, k); }
std::string fmtP(const PluginInfo& info, int k, double v) { return info.params[static_cast<size_t>(k)].format(v); }
std::string fmtV(const PluginInfo& info, const PluginState& s, int k) { return fmtP(info, k, val(s, k)); }
std::string choiceOf(const PluginInfo& info, const PluginState& s, int k) {
  const auto& c = info.params[static_cast<size_t>(k)].choices;
  return c.empty() ? std::string() : c[static_cast<size_t>(gl::clampSafe(ival(s, k), 0, static_cast<int>(c.size()) - 1))];
}
std::string printf1(const char* f, double v) {
  char b[64];
  std::snprintf(b, sizeof b, f, v);
  return b;
}

// The graph area inside the well, with the canvas scale for fixed sizes.
struct Well {
  ImDrawList* dl;
  ImVec2 p0, p1;
  float s;
  float w() const { return p1.x - p0.x; }
  float h() const { return p1.y - p0.y; }
  float d(float v) const { return v * s; }
};

void monoAt(const Well& w, ImVec2 at, ImU32 col, const char* text, float pt = 9.5f) {
  ImGui::PushFont(app().fontMono, std::max(7.5f, pt * w.s));
  w.dl->AddText(at, col, text);
  ImGui::PopFont();
}
float monoW(const Well& w, const char* text, float pt = 9.5f) {
  ImGui::PushFont(app().fontMono, std::max(7.5f, pt * w.s));
  const float x = ui::TextSizeExact(text).x;
  ImGui::PopFont();
  return x;
}

// A curve with its soft fill (to `baseY`) and the family stroke.
void curve(const Well& w, const ImVec2* pts, int n, ImU32 col, float baseY, bool fill = true) {
  const auto& P = theme::pal();
  if (fill) dusk::fillUnder(w.dl, pts, n, baseY, col, P.dark ? 0.26f : 0.22f, P.dark ? 0.06f : 0.08f, w.p0.y);
  dusk::glowPoly(w.dl, pts, n, col, w.d(1.8f), P.dark);
}

// ---- displays --------------------------------------------------------------------
// Response curve (dB over log frequency) with the live output spectrum beneath it.
template <typename F>
void responseCurve(App& a, const PluginTarget& t, const Well& w, double range, ImU32 col, F&& magDb) {
  const auto& P = theme::pal();
  pui::drawFreqGrid(w.dl, w.p0, w.p1, range, false);
  constexpr int N = 96;
  float spec[N];
  if (const ScopeTap* tap = t.tap(a)) {
    pui::spectrum(tap, t.key(), N, spec, a.engine.sampleRate());
    auto Y = [&](float db) { return w.p1.y - std::clamp((db + 90.f) / 96.f, 0.f, 1.f) * w.h(); };
    for (int k = 0; k + 1 < N; ++k)
      w.dl->AddLine(ImVec2(w.p0.x + w.w() * (k + 0.5f) / N, Y(spec[k])), ImVec2(w.p0.x + w.w() * (k + 1.5f) / N, Y(spec[k + 1])),
                    theme::withAlpha(P.textFaint, 0.5f));
  }
  constexpr int K = 160;
  ImVec2 pts[K];
  for (int k = 0; k < K; ++k) {
    const float x = w.p0.x + w.w() * k / (K - 1.f);
    const double db = gl::clampSafe(magDb(pui::xToFreq(x, w.p0.x, w.w())), -range, range);
    pts[k] = ImVec2(x, w.p0.y + w.h() * 0.5f - static_cast<float>(db / range) * w.h() * 0.5f);
  }
  curve(w, pts, K, col, w.p1.y);
}

double bqDb(dsp::Biquad::Type ty, double hz, double q, double gain, double f, double sr) {
  dsp::Biquad b;
  b.set(ty, sr, hz, q, gain);
  return 20.0 * std::log10(std::max(1e-9, b.magnitude(f, sr)));
}

// A square plot centred in the graph area (transfer and dynamics curves); `right` px kept free on the right.
std::pair<ImVec2, ImVec2> squareBox(const Well& w, float right = 0) {
  const float side = std::min(w.h(), w.w() - right);
  const float cx = w.p0.x + (w.w() - right) * 0.5f;
  return {ImVec2(cx - side * 0.5f, w.p0.y), ImVec2(cx + side * 0.5f, w.p0.y + side)};
}

// Transfer curve y = f(x), x and y in [-1, 1], on a square grid.
template <typename F>
void transfer(const Well& w, ImU32 col, F&& f) {
  const auto& P = theme::pal();
  const auto [b0, b1] = squareBox(w);
  pui::drawGrid(w.dl, b0, b1, 4, 4, true);
  w.dl->AddRect(b0, b1, P.line);
  const float cx = (b0.x + b1.x) * 0.5f, cy = (b0.y + b1.y) * 0.5f, sx = (b1.x - b0.x) * 0.5f - w.d(3), sy = (b1.y - b0.y) * 0.5f - w.d(3);
  w.dl->AddLine(ImVec2(cx - sx, cy + sy), ImVec2(cx + sx, cy - sy), theme::withAlpha(P.lineStrong, 0.5f));
  ImVec2 pts[161];
  for (int k = 0; k <= 160; ++k) {
    const double x = -1.0 + 2.0 * k / 160.0;
    const double y = std::clamp(f(x), -1.1, 1.1);
    pts[k] = ImVec2(cx + static_cast<float>(x) * sx, cy - static_cast<float>(y) * sy);
  }
  dusk::glowPoly(w.dl, pts, 161, col, w.d(2.0f), P.dark);
}

// Dynamics: the in / out curve (dB) on a square plot, the live input as a dot on it, and the gain meter on the
// right (reduction from the top, or gain change around the centre for the levellers).
template <typename F>
void dynamics(App& a, const PluginTarget& t, const Well& w, ImU32 col, double lo, F&& outDb, bool reduction = true) {
  const auto& P = theme::pal();
  float gr = 0, in = -120;
  if (!t.isChannel())
    if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
      gr = rt->meter.load();
      in = rt->input.load();
    }
  const float meterW = w.d(10.f);
  const auto box = squareBox(w, meterW + w.d(8.f));
  const ImVec2 c0 = box.first, c1 = box.second;
  auto X = [&](double db) { return c0.x + static_cast<float>((db - lo) / -lo) * (c1.x - c0.x); };
  auto Y = [&](double db) { return c1.y - static_cast<float>((gl::clampSafe(db, lo, 0.0) - lo) / -lo) * (c1.y - c0.y); };
  for (double db = lo; db <= 0.01; db += 12) {
    w.dl->AddLine(ImVec2(X(db), c0.y), ImVec2(X(db), c1.y), P.gridStep);
    w.dl->AddLine(ImVec2(c0.x, Y(db)), ImVec2(c1.x, Y(db)), P.gridStep);
  }
  w.dl->AddRect(c0, c1, P.line);
  w.dl->AddLine(ImVec2(X(lo), Y(lo)), ImVec2(X(0), Y(0)), theme::withAlpha(P.lineStrong, 0.5f));
  ImVec2 pts[97];
  for (int k = 0; k <= 96; ++k) {
    const double db = lo + (-lo) * k / 96.0;
    pts[k] = ImVec2(X(db), Y(outDb(db)));
  }
  dusk::glowPoly(w.dl, pts, 97, col, w.d(2.0f), P.dark);
  if (in > lo) w.dl->AddCircleFilled(ImVec2(X(std::min<double>(in, 0)), Y(outDb(std::min<double>(in, 0)))), w.d(4.f), P.dark ? P.paper : P.text);
  // Meter.
  const ImVec2 m0(w.p1.x - meterW, w.p0.y), m1(w.p1.x, w.p1.y);
  w.dl->AddRectFilled(m0, m1, P.dark ? P.field : theme::mix(P.well, P.textFaint, 0.25f), w.d(2));  // K-518: a recessed well in Light, not a white slab
  w.dl->AddRect(m0, m1, P.line, w.d(2));
  const float ih = m1.y - m0.y - w.d(2);
  if (reduction) {
    const float f = std::clamp(-std::min(0.f, gr) / 24.f, 0.f, 1.f);
    if (f > 0.004f) w.dl->AddRectFilled(ImVec2(m0.x + w.d(1), m0.y + w.d(1)), ImVec2(m1.x - w.d(1), m0.y + w.d(1) + std::max(w.d(2), ih * f)), col, w.d(1));
  } else {
    const float mid = (m0.y + m1.y) * 0.5f, f = std::clamp(gr / 24.f, -1.f, 1.f) * ih * 0.5f;
    w.dl->AddLine(ImVec2(m0.x + w.d(1), mid), ImVec2(m1.x - w.d(1), mid), P.lineStrong);
    if (std::fabs(f) > 0.5f) w.dl->AddRectFilled(ImVec2(m0.x + w.d(1), std::min(mid, mid - f)), ImVec2(m1.x - w.d(1), std::max(mid, mid - f)), col, w.d(1));
  }
}

// Delay taps on a time line: (time 0..1 of the view, level 0..1, lane 0/1); the dry hit at the left.
void taps(const Well& w, ImU32 col, const std::vector<std::array<double, 3>>& v) {
  const auto& P = theme::pal();
  pui::drawGrid(w.dl, w.p0, w.p1, 8, 2, false);
  const float base = w.p1.y, top = w.p0.y + w.d(4);
  w.dl->AddLine(ImVec2(w.p0.x + w.d(2), base), ImVec2(w.p0.x + w.d(2), top), P.dark ? P.paper : P.text, w.d(2.f));
  for (const auto& tp : v) {
    if (tp[0] > 1.0 || tp[1] < 0.01) continue;
    const float x = w.p0.x + w.d(2) + static_cast<float>(tp[0]) * (w.w() - w.d(8));
    const float y = base - static_cast<float>(tp[1]) * (base - top);
    const ImU32 c = tp[2] > 0.5 ? theme::withAlpha(col, 0.6f) : col;
    w.dl->AddLine(ImVec2(x, base), ImVec2(x, y), c, w.d(2.f));
    w.dl->AddCircleFilled(ImVec2(x, y), w.d(2.8f), c);
  }
}

// Big value read-out (utility and pitch plugins), with an optional line under it.
void readout(App& a, const PluginState& s, const PluginInfo& info, const Well& w, int param, const char* sub = nullptr) {
  const auto& P = theme::pal();
  const std::string v = fmtV(info, s, param);
  ImFont* f = a.fontLarge ? a.fontLarge : ImGui::GetFont();
  const float size = w.d(28.f);
  const ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, 0, v.c_str());
  w.dl->AddText(f, size, ImVec2(std::round((w.p0.x + w.p1.x - ts.x) * 0.5f), std::round(w.p0.y + (w.h() - ts.y) * 0.5f - (sub ? w.d(8) : 0))), P.text,  // K-598: a value is text, not a mark
                v.c_str());
  if (sub) monoAt(w, ImVec2(std::round((w.p0.x + w.p1.x - monoW(w, sub)) * 0.5f), w.p1.y - w.d(16)), P.textFaint, sub);
}

// Ladder response (linear model of the Rungs DSP).
double rungsDb(const PluginState& s, double f, double sr) {
  const double fc = gl::clampSafe(static_cast<double>(val(s, rungs::Cutoff)), 20.0, sr * 0.45);
  const double k = 3.9 * std::clamp(static_cast<double>(val(s, rungs::Resonance)), 0.0, 1.0);
  const double g = std::tan(kPi * fc / sr);
  const cplx z1 = std::polar(1.0, -2.0 * kPi * f / sr);
  const cplx h1 = g * (1.0 + z1) / ((1.0 + g) + (g - 1.0) * z1);
  const cplx h2 = h1 * h1, h4 = h2 * h2, den = 1.0 + k * z1 * h4, gain = 1.0 + 0.5 * k;
  cplx h;
  switch (ival(s, rungs::Mode)) {
    case 1: h = h2 / den * gain; break;
    case 2: h = 2.0 * (h2 - h4) / den * gain; break;
    case 3: h = (1.0 - 4.0 * h1 + 6.0 * h2 - 4.0 * h2 * h1 + h4) / den * gain; break;
    default: h = h4 / den * gain; break;
  }
  return 20.0 * std::log10(std::max(1e-9, std::abs(h)));
}

// State-variable response (linear part of Scorch).
double svfDb(int type, double fc, double q, double f) {
  const cplx s(0.0, f / fc);
  const cplx den = s * s + s / q + 1.0;
  cplx h = type == 0 ? 1.0 / den : type == 1 ? s / den : type == 2 ? s * s / den : (s * s + 1.0) / den;
  return 20.0 * std::log10(std::max(1e-9, std::abs(h)));
}

double echoMs(App& a, const PluginState& s) {
  const double tempo = a.doc.song().tempo > 0 ? a.doc.song().tempo : 120.0;
  return ed::bval(s, echo::Sync) ? kNoteBeats[std::clamp(ival(s, echo::Steps), 0, kNoteValues - 1)] * 60000.0 / tempo : val(s, echo::Time);
}

// The display's caption (top left) and live read-out (top right).
void captionOf(App& a, const std::string& ty, const PluginState& s, const PluginInfo& info, const char*& cap, std::string& rd) {
  using std::string;
  if (ty == "gl.minitrim") cap = N_("Gain");
  else if (ty == "gl.minibreadth") cap = N_("Stereo field"), rd = i18n::tr("width") + string(" ") + fmtV(info, s, breadth::Width);
  else if (ty == "gl.miniskew") cap = N_("Haas");
  else if (ty == "gl.miniweave") cap = N_("Matrix");
  else if (ty == "gl.minibands") cap = N_("Response"), rd = fmtV(info, s, bands::LowSplit) + " \xc2\xb7 " + fmtV(info, s, bands::HighSplit);
  else if (ty == "gl.minisieve") {
    cap = N_("Response");
    rd = fmtV(info, s, sieve::Cutoff) + " \xc2\xb7 " + choiceOf(info, s, sieve::Type);
    if (ival(s, sieve::Type) <= 3) rd += " " + choiceOf(info, s, sieve::Slope);
  } else if (ty == "gl.minirungs") cap = N_("Response"), rd = fmtV(info, s, rungs::Cutoff) + " \xc2\xb7 " + choiceOf(info, s, rungs::Mode);
  else if (ty == "gl.miniscorch") cap = N_("Response"), rd = fmtV(info, s, scorch::Cutoff) + " \xc2\xb7 " + choiceOf(info, s, scorch::Flavour);
  else if (ty == "gl.minivowel")
    cap = N_("Vowel pad"), rd = i18n::tr("open") + string(" ") + fmtV(info, s, vowel::X) + " \xc2\xb7 " + i18n::tr("front") + " " + fmtV(info, s, vowel::Y);
  else if (ty == "gl.minitines") cap = N_("Comb"), rd = fmtV(info, s, tines::Freq) + " \xc2\xb7 " + choiceOf(info, s, tines::Polarity);
  else if (ty == "gl.minichime") cap = N_("Partials"), rd = fmtV(info, s, chime::Note) + " \xc2\xb7 " + choiceOf(info, s, chime::Partials);
  else if (ty == "gl.minipress")
    cap = N_("Transfer"), rd = fmtV(info, s, press::Ratio) + " " + i18n::tr("above") + " " + fmtV(info, s, press::Threshold);
  else if (ty == "gl.miniceiling") cap = N_("Transfer"), rd = i18n::tr("ceiling") + string(" ") + fmtV(info, s, ceiling::Ceiling);
  else if (ty == "gl.minishear")
    cap = N_("Clip curve"), rd = i18n::tr("drive") + string(" ") + fmtV(info, s, shear::Drive) + " \xc2\xb7 " + i18n::tr("soft") + " " + fmtV(info, s, shear::Soft);
  else if (ty == "gl.minipack") cap = N_("Transfer"), rd = i18n::tr("towards") + string(" ") + fmtV(info, s, pack::Threshold);
  else if (ty == "gl.minispan") cap = N_("Transfer"), rd = fmtV(info, s, span::LowThresh) + " \xc2\xb7 " + fmtV(info, s, span::HighThresh);
  else if (ty == "gl.minilatch") cap = N_("Gate"), rd = i18n::tr("opens at") + string(" ") + fmtV(info, s, latch::Threshold);
  else if (ty == "gl.minipunch")
    cap = N_("Envelope"),
    rd = i18n::tr("attack") + string(" ") + fmtV(info, s, punch::Attack) + " \xc2\xb7 " + i18n::tr("sustain") + " " + fmtV(info, s, punch::Sustain);
  else if (ty == "gl.miniburn") cap = N_("Curve"), rd = choiceOf(info, s, burn::Type) + " \xc2\xb7 " + fmtV(info, s, burn::Drive);
  else if (ty == "gl.minibend") cap = N_("Curve"), rd = choiceOf(info, s, bend::Shape) + " \xc2\xb7 " + choiceOf(info, s, bend::Edge);
  else if (ty == "gl.miniwarp") cap = N_("One cycle"), rd = i18n::tr("drive") + string(" ") + fmtV(info, s, warp::Drive);
  else if (ty == "gl.minicrumble") cap = N_("Steps"), rd = fmtV(info, s, crumble::Bits) + " \xc2\xb7 " + fmtV(info, s, crumble::Rate);
  else if (ty == "gl.miniclang")
    cap = N_("Carrier"), rd = ival(s, clang::Source) == 1 ? string(i18n::tr("sidechain input")) : fmtV(info, s, clang::Freq) + " \xc2\xb7 " + choiceOf(info, s, clang::Shape);
  else if (ty == "gl.minislide") cap = N_("Shift");
  else if (ty == "gl.miniinterval") cap = N_("Pitch");
  else if (ty == "gl.minidouble")
    cap = N_("Voices"), rd = printf1("%.0f ", ival(s, dbl::Voices) + 2.0) + i18n::tr("voices") + " \xc2\xb7 " + fmtV(info, s, dbl::Rate);
  else if (ty == "gl.minicrowd")
    cap = N_("Voices"), rd = printf1("%.0f ", std::round(val(s, crowd::Voices))) + i18n::tr("voices") + " \xc2\xb7 " + choiceOf(info, s, crowd::Motion);
  else if (ty == "gl.minijet") cap = N_("Sweep"), rd = fmtV(info, s, jet::Rate) + " \xc2\xb7 fb " + fmtV(info, s, jet::Feedback);
  else if (ty == "gl.miniorbit")
    cap = N_("Response"), rd = choiceOf(info, s, orbit::Stages) + " " + i18n::tr("stages") + " \xc2\xb7 " + fmtV(info, s, orbit::Centre);
  else if (ty == "gl.miniecho") {
    cap = N_("Taps");
    const std::string ms = printf1("%.0f ms", echoMs(a, s));
    rd = ed::bval(s, echo::Sync) ? choiceOf(info, s, echo::Steps) + " \xc2\xb7 " + ms : ms;
  } else if (ty == "gl.minivolley") {
    cap = N_("Taps");
    // K-535: the times the lines really hold (a tap past the line is cut there)
    const double sr = a.engine.sampleRate(), set = val(s, volley::Time);
    const double tl = volleyHeldMs(set, sr), tr = volleyHeldMs(set * val(s, volley::Ratio), sr);
    rd = "L " + printf1("%.0f ms", tl) + " \xc2\xb7 R " + printf1("%.0f ms", tr);
  } else if (ty == "gl.minivault") cap = N_("Decay"), rd = fmtV(info, s, vault::Decay);
  else if (ty == "gl.minirewind") {
    // K-535: a segment longer than the line holds is cut: the read-out shows the time it plays
    cap = N_("Segments");
    const double sr = a.engine.sampleRate();
    const bool sync = ed::bval(s, rewind::Sync);
    const double tempo = a.doc.song().tempo > 1 ? a.doc.song().tempo : 120.0;
    const double ms = sync ? kRewindBeats[std::clamp(ed::ival(s, rewind::Steps), 0, 4)] * 60000.0 / std::max(10.0, tempo) : val(s, rewind::Length);
    const double held = rewindHeldMs(ms, sr);
    if (held < ms) rd = (sync ? choiceOf(info, s, rewind::Steps) + " \xc2\xb7 " : std::string()) + printf1("%.0f ms", held);
    else rd = sync ? choiceOf(info, s, rewind::Steps) : fmtV(info, s, rewind::Length);
  }
  else if (ty == "gl.minihalt")
    cap = N_("Speed"), rd = i18n::tr("stop") + string(" ") + fmtV(info, s, halt::StopTime) + " \xc2\xb7 " + i18n::tr("start") + " " + fmtV(info, s, halt::StartTime);
  else if (ty == "gl.minipulse")
    cap = N_("Pattern"), rd = choiceOf(info, s, pulse::Rate) + " \xc2\xb7 " + i18n::tr("swing") + " " + fmtV(info, s, pulse::Swing);
}

void drawDisplay(App& a, const PluginTarget& t, const PluginState& s, const PluginInfo& info, const std::string& ty, const Well& w, ImU32 col) {
  const auto& P = theme::pal();
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  if (ty == "gl.minitrim") {
    readout(a, s, info, w, trim::Gain,
            ed::bval(s, trim::FlipL) || ed::bval(s, trim::FlipR)
                ? (ed::bval(s, trim::FlipL) && ed::bval(s, trim::FlipR) ? i18n::tr("both sides flipped")
                                                                        : ed::bval(s, trim::FlipL) ? i18n::tr("left side flipped") : i18n::tr("right side flipped"))
                : nullptr);
  } else if (ty == "gl.minibreadth") {
    // Stereo field: the mid and side extents as a lozenge, moved by the pan.
    const float cx = (w.p0.x + w.p1.x) * 0.5f, cy = (w.p0.y + w.p1.y) * 0.5f, r = w.h() * 0.46f;
    pui::drawGrid(w.dl, w.p0, w.p1, 4, 2, true);
    const float wd = std::clamp(val(s, breadth::Width), 0.f, 2.f) * 0.5f, md = std::clamp(val(s, breadth::Mid), 0.f, 1.f);
    const float pan = val(s, breadth::Pan);
    const ImVec2 q[4] = {ImVec2(cx + pan * r, cy - r * md), ImVec2(cx + pan * r + r * 1.6f * wd, cy), ImVec2(cx + pan * r, cy + r * md),
                         ImVec2(cx + pan * r - r * 1.6f * wd, cy)};
    w.dl->AddConvexPolyFilled(q, 4, theme::withAlpha(col, 0.25f));
    w.dl->AddPolyline(q, 4, col, ImDrawFlags_Closed, w.d(2.f));
    monoAt(w, ImVec2(w.p0.x + w.d(2), w.p1.y - w.d(13)), P.textFaint, "L");
    monoAt(w, ImVec2(w.p1.x - w.d(9), w.p1.y - w.d(13)), P.textFaint, "R");
  } else if (ty == "gl.miniskew") {
    readout(a, s, info, w, skew::Delay, ival(s, skew::Side) == 1 ? i18n::tr("right side late") : i18n::tr("left side late"));
  } else if (ty == "gl.miniweave") {
    // 2 x 2 matrix: rows are outputs, columns inputs; cell fill = gain, red = negative. Each cell is a pad for
    // its gain (drag up / down, scroll, double-click: reset).
    const int idx[2][2] = {{weave::LL, weave::RL}, {weave::LR, weave::RR}};
    const char* ins[2] = {N_("L in"), N_("R in")};
    const char* outs[2] = {N_("L out"), N_("R out")};
    const float cw = w.d(64), ch = (w.h() - w.d(16)) / 2, x0 = (w.p0.x + w.p1.x) * 0.5f - cw, y0 = w.p0.y + w.d(14);
    for (int c = 0; c < 2; ++c) {
      const char* l = i18n::tr(ins[c]);
      monoAt(w, ImVec2(std::round(x0 + c * cw + (cw - monoW(w, l)) * 0.5f), w.p0.y), P.textFaint, l);
    }
    for (int r = 0; r < 2; ++r) {
      const char* l = i18n::tr(outs[r]);
      monoAt(w, ImVec2(std::round(x0 - w.d(8) - monoW(w, l)), std::round(y0 + r * ch + ch * 0.5f - w.d(6))), P.textFaint, l);
      for (int c = 0; c < 2; ++c) {
        const int k = idx[r][c];
        // K-544 (batch 6): the four cells 8 px apart (6 before)
        const ImVec2 a0(x0 + c * cw + w.d(4), y0 + r * ch + w.d(4)), a1(x0 + (c + 1) * cw - w.d(4), y0 + (r + 1) * ch - w.d(4));
        static const char* cellIds[4] = {"L to L cell", "R to L cell", "L to R cell", "R to R cell"};  // atitem names
        ImGui::PushID(k);
        dusk::graphPad(a, t, cellIds[k & 3], a0, a1, -1, k, k, false,
                       [&info, &s, k] { return info.params[static_cast<size_t>(k)].name + ": " + fmtV(info, s, k); }, nullptr, true);
        pui::nameParamChild(t.pid(k), "graph");  // K-482 H1: the cell is a second control of its gain: params/leftToLeft/graph
        const bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
        ImGui::PopID();
        const float v = val(s, k);
        w.dl->AddRect(a0, a1, hov ? col : P.line, w.d(3.f));
        const ImU32 fc = v >= 0 ? col : P.danger;
        const float m = std::min(1.f, std::fabs(v));
        const float mx = (a0.x + a1.x) * 0.5f, my = (a0.y + a1.y) * 0.5f;
        if (m > 0.004f)
          w.dl->AddRectFilled(ImVec2(mx - (a1.x - a0.x) * 0.5f * m, my - (a1.y - a0.y) * 0.5f * m), ImVec2(mx + (a1.x - a0.x) * 0.5f * m, my + (a1.y - a0.y) * 0.5f * m),
                              theme::withAlpha(fc, P.dark ? 0.7f : 0.34f), w.d(2.f));  // (Light: a tint, never a dark block)
      }
    }
  } else if (ty == "gl.minibands") {
    const double f1 = val(s, bands::LowSplit), f2 = std::max(f1 * 1.5, static_cast<double>(val(s, bands::HighSplit)));
    const double gl = dsp::dbToGain(val(s, bands::Low)), gm = dsp::dbToGain(val(s, bands::Mid)), gh = dsp::dbToGain(val(s, bands::High));
    responseCurve(a, t, w, 18, col, [&](double f) {
      auto lp = [&](double fc) { double m = dsp::dbToGain(bqDb(dsp::Biquad::LowPass, fc, 0.70710678, 0, f, sr)); return m * m; };
      auto hp = [&](double fc) { double m = dsp::dbToGain(bqDb(dsp::Biquad::HighPass, fc, 0.70710678, 0, f, sr)); return m * m; };
      return dsp::gainToDb(gl * lp(f1) + gm * hp(f1) * lp(f2) + gh * hp(f1) * hp(f2));
    });
    for (double fs : {f1, f2}) {
      const float x = pui::freqToX(fs, w.p0.x, w.w());
      dusk::dashedLine(w.dl, ImVec2(x, w.p0.y), ImVec2(x, w.p1.y), theme::withAlpha(col, 0.55f), w.d(3.5f), w.d(3.5f), 1.0f);
    }
  } else if (ty == "gl.minisieve") {
    static const dsp::Biquad::Type map[7] = {dsp::Biquad::LowPass, dsp::Biquad::HighPass, dsp::Biquad::BandPass, dsp::Biquad::Notch,
                                             dsp::Biquad::Peak, dsp::Biquad::LowShelf, dsp::Biquad::HighShelf};
    const int type = std::clamp(ival(s, sieve::Type), 0, 6);
    const int stages = type <= 3 ? std::clamp(ival(s, sieve::Slope), 0, 3) + 1 : 1;
    responseCurve(a, t, w, 30, col, [&](double f) {
      double db = 0;
      for (int k = 0; k < stages; ++k) db += bqDb(map[type], val(s, sieve::Cutoff), k == 0 ? val(s, sieve::Q) : 0.70710678, val(s, sieve::Gain), f, sr);
      return db;
    });
  } else if (ty == "gl.minirungs") {
    responseCurve(a, t, w, 30, col, [&](double f) { return rungsDb(s, f, sr); });
  } else if (ty == "gl.miniscorch") {
    responseCurve(a, t, w, 30, col, [&](double f) { return svfDb(ival(s, scorch::Type), val(s, scorch::Cutoff), std::max(0.5f, val(s, scorch::Q)), f); });
  } else if (ty == "gl.minivowel") {
    // Open / front pad: a press puts the dot under the pointer, a drag moves it, double-click resets.
    pui::drawGrid(w.dl, w.p0, w.p1, 4, 4, false);
    dusk::graphPad(a, t, "vowel pad", w.p0, w.p1, vowel::X, vowel::Y, -1, true, [&info, &s] {
      return i18n::tr("open") + std::string(" ") + fmtV(info, s, vowel::X) + "  " + i18n::tr("front") + " " + fmtV(info, s, vowel::Y);
    }, "vowelpad", true);
    const float x = w.p0.x + val(s, vowel::X) * w.w(), y = w.p1.y - val(s, vowel::Y) * w.h();
    struct Mark {
      const char* text;
      float x, y;
    };
    static const Mark marks[5] = {{"oo", 0.1f, 0.1f}, {"ee", 0.1f, 0.95f}, {"ah", 0.9f, 0.4f}, {"eh", 0.5f, 0.75f}, {"oh", 0.45f, 0.2f}};
    for (const Mark& m : marks) {
      const float mx = w.p0.x + m.x * w.w(), my = w.p1.y - m.y * w.h();
      const ImVec2 at(std::min(mx, w.p1.x - w.d(14)), gl::clampSafe(my - w.d(6), w.p0.y, w.p1.y - w.d(12)));
      if (std::fabs(at.x + w.d(6) - x) < w.d(18) && std::fabs(at.y + w.d(6) - y) < w.d(16)) continue;  // never under the dot
      // the grid stops at the words ("eh" and "oh" stood on its lines)
      const float tw = monoW(w, m.text, 10.f), th = std::max(7.5f, 10.f * w.s) * 1.05f;
      w.dl->AddRectFilled(ImVec2(at.x - w.d(2), at.y), ImVec2(at.x + tw + w.d(2), at.y + th), dusk::colors().wellBg, w.d(2.f));
      monoAt(w, at, P.textFaint, m.text, 10.f);
    }
    w.dl->AddCircleFilled(ImVec2(x, y), w.d(9.f), theme::withAlpha(col, 0.3f));
    w.dl->AddCircleFilled(ImVec2(x, y), w.d(5.f), col);
  } else if (ty == "gl.minitines") {
    const double f0 = std::max(1.f, val(s, tines::Freq)), fb = val(s, tines::Feedback), mix = val(s, tines::Mix);
    const double pol = ival(s, tines::Polarity) == 1 ? -1.0 : 1.0;
    responseCurve(a, t, w, 24, col, [&](double f) {
      const cplx z = std::polar(1.0, -2.0 * kPi * f / f0);
      const cplx wet = (1.0 - std::fabs(fb)) / (1.0 - fb * z);
      return 20.0 * std::log10(std::max(1e-9, std::abs((1.0 - mix) + mix * pol * wet)));
    });
  } else if (ty == "gl.minichime") {
    pui::drawFreqGrid(w.dl, w.p0, w.p1, 24, false);
    const double f0 = dsp::noteToHz(val(s, chime::Note)), bright = val(s, chime::Bright);
    const int set = ival(s, chime::Partials);
    for (int k = 0; k < 12; ++k) {
      const double r = set == 1 ? 2.0 * k + 1.0 : set == 2 ? std::pow(k + 1.0, 1.42) : k + 1.0;
      const double f = f0 * r;
      if (f > 20000) break;
      const float x = pui::freqToX(f, w.p0.x, w.w());
      const float amp = static_cast<float>(std::pow(0.15 + 0.85 * bright, k) / std::sqrt(k + 1.0));
      const float top = w.p1.y - amp * (w.h() - w.d(4));
      w.dl->AddLine(ImVec2(x, w.p1.y), ImVec2(x, top), col, w.d(2.f));
      w.dl->AddCircleFilled(ImVec2(x, top), w.d(2.4f), col);
    }
  } else if (ty == "gl.minipress") {
    const double th = val(s, press::Threshold), ra = val(s, press::Ratio), kn = val(s, press::Knee), mk = val(s, press::Makeup);
    dynamics(a, t, w, col, -60, [&](double in) { return in + curve::pressGain(in, th, ra, kn) + mk; });
  } else if (ty == "gl.miniceiling") {
    const double in = val(s, ceiling::Input), c = val(s, ceiling::Ceiling);
    dynamics(a, t, w, col, -36, [&](double x) { return std::min(x + in, c); });
  } else if (ty == "gl.minishear") {
    const double d = dsp::dbToGain(val(s, shear::Drive)), c = dsp::dbToGain(val(s, shear::Ceiling)), so = val(s, shear::Soft);
    const double o = dsp::dbToGain(val(s, shear::Output));
    transfer(w, col, [&](double x) { return curve::shear(x * d, c, so) * o; });
  } else if (ty == "gl.minipack") {
    const double th = val(s, pack::Threshold), am = val(s, pack::Amount);
    dynamics(a, t, w, col, -60, [&](double in) {
      const double fade = std::clamp((in - (th - 60.0)) / 20.0, 0.0, 1.0);
      return in + std::clamp((th - in) * am, -40.0, 24.0) * fade;
    }, false);
  } else if (ty == "gl.minispan") {
    const double lt = val(s, span::LowThresh), lr = val(s, span::LowRatio), ht = val(s, span::HighThresh), hr = val(s, span::HighRatio);
    const double out = val(s, span::Output);
    dynamics(a, t, w, col, -72, [&](double in) {
      double g = 0;
      if (in < lt) g += std::clamp((lt - in) * lr, -60.0, 24.0);
      if (in > ht) g -= (in - ht) * (1.0 - 1.0 / std::max(1.0, hr));
      return in + g + out;
    }, false);
  } else if (ty == "gl.minilatch") {
    const double th = val(s, latch::Threshold), fl = val(s, latch::Floor);
    const bool flip = ed::bval(s, latch::Flip);
    dynamics(a, t, w, col, -84, [&](double in) { return (in > th) != flip ? in : in + fl; });
  } else if (ty == "gl.minipunch") {
    // A hit's envelope (dim) and the shaped one: attack emphasis and sustain change, at the speed.
    pui::drawGrid(w.dl, w.p0, w.p1, 8, 2, false);
    const double at = val(s, punch::Attack), su = val(s, punch::Sustain), sp = val(s, punch::Speed);
    ImVec2 dry[97], wet[97];
    for (int k = 0; k <= 96; ++k) {
      const double tt = k / 96.0;
      const double env = std::min(1.0, tt * 60.0) * std::exp(-tt * 5.0);
      const double tr = std::exp(-tt * 40.0 / sp), tail = 1.0 - std::exp(-tt * 12.0 / sp);
      const double g = std::pow(10.0, (at * 12.0 * tr + su * 12.0 * tail) / 20.0);
      const float x = w.p0.x + static_cast<float>(tt) * w.w();
      dry[k] = ImVec2(x, w.p1.y - static_cast<float>(env * 0.45) * w.h());
      wet[k] = ImVec2(x, w.p1.y - static_cast<float>(std::min(2.2, env * g) * 0.45) * w.h());
    }
    w.dl->AddPolyline(dry, 97, P.textFaint, 0, w.d(1.5f));
    curve(w, wet, 97, col, w.p1.y);
  } else if (ty == "gl.miniburn") {
    const double d = dsp::dbToGain(val(s, burn::Drive)), b = 0.5 * val(s, burn::Bias), o = dsp::dbToGain(val(s, burn::Output));
    const int type = ival(s, burn::Type);
    transfer(w, col, [&](double x) { return (curve::burn(type, x * d + b) - curve::burn(type, b)) * o; });
  } else if (ty == "gl.minibend") {
    const int sh = ival(s, bend::Shape), ed2 = ival(s, bend::Edge);
    const double am = val(s, bend::Amount), d = dsp::dbToGain(val(s, bend::Drive));
    transfer(w, col, [&](double x) { return curve::bend(sh, am, ed2, x * d); });
  } else if (ty == "gl.minicrumble") {
    const double steps = std::pow(2.0, std::clamp(val(s, crumble::Bits), 1.f, 16.f) - 1.0);
    transfer(w, col, [&](double x) { return std::round(x * steps) / steps; });
  } else if (ty == "gl.miniwarp" || ty == "gl.miniclang") {
    // One cycle of a sine through the effect (Warp, over the plain sine) or the carrier (Clang).
    pui::drawGrid(w.dl, w.p0, w.p1, 4, 2, true);
    ImVec2 pts[129], ref[129];
    const float cy = (w.p0.y + w.p1.y) * 0.5f, ay = w.h() * 0.46f;
    for (int k = 0; k <= 128; ++k) {
      const double ph = k / 128.0;
      double y;
      if (ty == "gl.miniwarp") {
        const double m = val(s, warp::Drive) * (0.8 * std::sin(2 * kPi * ph) + val(s, warp::Bias)) * 0.25;
        y = std::sin(2 * kPi * (ph + m));
      } else {
        const int sh = ival(s, clang::Shape);
        const double c = sh == 1 ? (ph < 0.5 ? 4 * ph - 1 : 3 - 4 * ph) : sh == 2 ? (ph < 0.5 ? 1.0 : -1.0) : sh == 3 ? 2 * ph - 1 : std::sin(2 * kPi * ph);
        const double b = val(s, clang::Bias);
        y = (1 - b) * c + b;
      }
      const float x = w.p0.x + static_cast<float>(ph) * w.w();
      pts[k] = ImVec2(x, cy - static_cast<float>(y) * ay);
      ref[k] = ImVec2(x, cy - static_cast<float>(std::sin(2 * kPi * ph)) * ay);
    }
    if (ty == "gl.miniwarp") w.dl->AddPolyline(ref, 129, theme::withAlpha(P.textFaint, 0.7f), 0, w.d(1.2f));
    if (ty == "gl.miniclang" && ival(s, clang::Source) == 1) w.dl->AddPolyline(pts, 129, theme::withAlpha(col, 0.35f), 0, w.d(1.6f));
    else dusk::glowPoly(w.dl, pts, 129, col, w.d(2.0f), P.dark);
  } else if (ty == "gl.minislide") {
    readout(a, s, info, w, slide::Shift, i18n::tr("same Hz on every partial"));
  } else if (ty == "gl.miniinterval") {
    const std::string fine = i18n::tr("fine") + std::string(" ") + fmtV(info, s, interval::Fine);
    readout(a, s, info, w, interval::Pitch, fine.c_str());
  } else if (ty == "gl.minidouble" || ty == "gl.minicrowd" || ty == "gl.minijet") {
    // Voices as delay traces over two LFO cycles, one lane each.
    pui::drawGrid(w.dl, w.p0, w.p1, 8, 2, false);
    int voices = ty == "gl.minidouble" ? ival(s, dbl::Voices) + 2 : ty == "gl.minicrowd" ? static_cast<int>(std::lround(val(s, crowd::Voices))) : 2;
    voices = std::clamp(voices, 1, 12);
    for (int v = 0; v < voices; ++v) {
      ImVec2 pts[97];
      for (int k = 0; k <= 96; ++k) {
        const double tt = k / 96.0;
        double ph = 2.0 * tt + static_cast<double>(v) / voices;
        if (ty == "gl.minicrowd") ph = tt * (0.5 + 1.5 * std::fmod(v * 0.618034, 1.0)) + v * 0.381966;
        if (ty == "gl.minijet") ph = 2.0 * tt + v * 0.5 * val(s, jet::Stereo);
        const double depth = ty == "gl.minidouble" ? 0.8 : ty == "gl.minicrowd" ? val(s, crowd::Detune) : val(s, jet::Depth);
        const float lane = (v + 0.5f) / voices;
        const float y = w.p0.y + lane * w.h() + static_cast<float>(std::sin(2 * kPi * ph) * depth) * w.h() / (2.f * voices);
        pts[k] = ImVec2(w.p0.x + static_cast<float>(tt) * w.w(), y);
      }
      w.dl->AddPolyline(pts, 97, theme::withAlpha(col, 0.5f + 0.5f / voices), 0, w.d(1.6f));
    }
  } else if (ty == "gl.miniorbit") {
    static const int kStages[5] = {2, 4, 6, 8, 12};
    const int st = kStages[std::clamp(ival(s, orbit::Stages), 0, 4)];
    const double fc = val(s, orbit::Centre), mix = val(s, orbit::Mix), fb = val(s, orbit::Feedback);
    responseCurve(a, t, w, 24, col, [&](double f) {
      const double tn = std::tan(kPi * std::min(fc, sr * 0.45) / sr), ac = (tn - 1) / (tn + 1);
      const cplx z1 = std::polar(1.0, -2.0 * kPi * f / sr);
      const cplx ap = std::pow((ac + z1) / (1.0 + ac * z1), st);
      const cplx wet = ap / (1.0 - fb * ap);
      return 20.0 * std::log10(std::max(1e-9, std::abs((1.0 - mix) + mix * wet)));
    });
  } else if (ty == "gl.miniecho") {
    const double ms = echoMs(a, s);
    const double view = std::max(1000.0, ms * 6.5), fb = val(s, echo::Feedback);
    const bool pp = ed::bval(s, echo::PingPong);
    std::vector<std::array<double, 3>> v;
    double lvl = 1.0;
    for (int k = 1; k < 24 && lvl > 0.01; ++k, lvl *= fb) v.push_back({k * ms / view, lvl, pp ? static_cast<double>(k % 2 == 0) : 0.0});
    taps(w, col, v);
  } else if (ty == "gl.minivolley") {
    const double sr = a.engine.sampleRate(), set = val(s, volley::Time);  // K-535: the taps where they really land
    const double tl = volleyHeldMs(set, sr), tr = volleyHeldMs(set * val(s, volley::Ratio), sr), fb = val(s, volley::Feedback),
                 cr = val(s, volley::Cross);
    const double view = std::max(1000.0, std::max(tl, tr) * 5.5);
    std::vector<std::array<double, 3>> v;
    for (int k = 1; k < 12; ++k) {
      v.push_back({k * tl / view, std::pow(fb, k - 1) * (k == 1 ? 1.0 : 1.0 - 0.5 * cr), 0.0});
      v.push_back({k * tr / view, std::pow(fb, k - 1) * (k == 1 ? 1.0 : 1.0 - 0.5 * cr), 1.0});
    }
    taps(w, col, v);
  } else if (ty == "gl.minivault") {
    pui::drawGrid(w.dl, w.p0, w.p1, 8, 2, false);
    const double decay = val(s, vault::Decay), pre = val(s, vault::PreDelay) * 0.001, view = std::max(1.0, std::min(8.0, decay * 1.3 + pre));
    ImVec2 pts[129];
    for (int k = 0; k <= 128; ++k) {
      const double tt = view * k / 128.0;
      const double env = tt < pre ? 0.0 : std::pow(10.0, -3.0 * (tt - pre) / decay);
      pts[k] = ImVec2(w.p0.x + w.w() * k / 128.f, w.p1.y - static_cast<float>(env) * (w.h() - w.d(4)));
    }
    curve(w, pts, 129, col, w.p1.y);
    const double early = val(s, vault::Early);
    for (int j = 0; j < 6; ++j) {
      const double tt = pre + (7 + j * 8) * 0.001 * (0.5 + val(s, vault::Size));
      const float x = w.p0.x + static_cast<float>(tt / view) * w.w();
      w.dl->AddLine(ImVec2(x, w.p1.y), ImVec2(x, w.p1.y - static_cast<float>(early * 0.5 / (1 + j)) * (w.h() - w.d(4))), P.textDim, w.d(1.5f));
    }
  } else if (ty == "gl.minirewind") {
    // Segments as forward ramps (input) and the reversed playback under them, one segment late.
    pui::drawGrid(w.dl, w.p0, w.p1, 4, 2, false);
    const float mid = (w.p0.y + w.p1.y) * 0.5f, segW = w.w() / 4;
    for (int k = 0; k < 4; ++k) {
      const float x0 = w.p0.x + k * segW;
      w.dl->AddLine(ImVec2(x0, mid - w.d(6)), ImVec2(x0 + segW - w.d(4), w.p0.y + w.d(2)), P.textFaint, w.d(1.5f));
      if (k > 0) w.dl->AddLine(ImVec2(x0, mid + w.d(6)), ImVec2(x0 + segW - w.d(4), w.p1.y - w.d(2)), col, w.d(2.f));
    }
    // K-539: the words at the left (each segment's ramp ends at the right corners, through them)
    monoAt(w, ImVec2(w.p0.x + w.d(3), w.p0.y), P.textFaint, i18n::tr("in"));
    monoAt(w, ImVec2(w.p0.x + w.d(3), w.p1.y - w.d(12)), P.textFaint, i18n::tr("out"));
  } else if (ty == "gl.minihalt") {
    pui::drawGrid(w.dl, w.p0, w.p1, 8, 2, false);
    const double cv = val(s, halt::Curve), ts = val(s, halt::StopTime), tu = val(s, halt::StartTime);
    const double tot = ts + tu + 400.0;
    ImVec2 pts[130];
    for (int k = 0; k <= 129; ++k) {
      const double tt = tot * k / 129.0;
      double sp;
      if (tt < 100) sp = 1;
      else if (tt < 100 + ts) sp = std::pow(1.0 - (tt - 100) / ts, cv);
      else if (tt < 300 + ts) sp = 0;
      else if (tt < 300 + ts + tu) sp = std::pow((tt - 300 - ts) / tu, cv);
      else sp = 1;
      pts[k] = ImVec2(w.p0.x + w.w() * k / 129.f, w.p1.y - static_cast<float>(sp) * (w.h() - w.d(4)));
    }
    curve(w, pts, 130, col, w.p1.y);
  } else if (ty == "gl.minipulse") {
    // The 16 steps are the control: a click switches one; the right-click menu is the step's.
    const float gap = w.d(5), sw = (w.w() - gap * 15) / 16;
    for (int k = 0; k < pulse::kSteps; ++k) {
      const ImVec2 b0(w.p0.x + k * (sw + gap), w.p0.y), b1(b0.x + sw, w.p1.y);
      ImGui::SetCursorScreenPos(b0);
      ImGui::PushID(k);
      const ParamId pid = t.pid(pulse::Step0 + k);
      const bool on = ed::bval(s, pulse::Step0 + k);
      char sid[16];
      std::snprintf(sid, sizeof sid, "step %d", k + 1);  // atitem name
      if (ImGui::InvisibleButton(sid, ImVec2(sw, b1.y - b0.y))) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
      const bool hov = ImGui::IsItemHovered();
      pui::devItemHere(pid);
      pui::paramMenuItem(a, pid);
      ImGui::PopID();
      const bool alt = (k / 4) % 2 != 0;
      const float r = w.d(3.f);
      if (on) {
        dusk::vgradRect(w.dl, b0, b1, col, theme::mix(col, P.surface900, P.dark ? 0.18f : 0.10f), r);
        w.dl->AddRectFilled(ImVec2(b0.x + w.d(2), b0.y + w.d(1)), ImVec2(b1.x - w.d(2), b0.y + w.d(2.5f)), theme::withAlpha(P.paper, P.dark ? 0.35f : 0.6f), 1.f);
      } else {
        w.dl->AddRectFilled(b0, b1, alt ? theme::mix(P.stepOff, P.text, 0.12f) : P.stepOff, r);  // K-598: beats differ in shade, not hue
      }
      if (hov) {
        w.dl->AddRect(b0, b1, P.text, r);
        app().setHint(keycaps::fill(on ? N_("%s: on   (click to switch)") : N_("%s: off   (click to switch)"), {info.params[static_cast<size_t>(pulse::Step0 + k)].name}));
      }
    }
  }
}

// ---- layout --------------------------------------------------------------------
struct Layout {
  const char* type;
  std::vector<int> knobs;    // continuous parameters, knob row order
  std::vector<int> options;  // choices and toggles, option row order
};

const std::vector<Layout>& layouts() {
  static const std::vector<Layout> v = {
      {"gl.minitrim", {trim::Gain}, {trim::FlipL, trim::FlipR}},
      {"gl.minibreadth", {breadth::Width, breadth::Mid, breadth::Pan, breadth::MonoBelow}, {}},
      {"gl.miniskew", {skew::Delay, skew::Balance}, {skew::Side}},
      {"gl.miniweave", {weave::LL, weave::RL, weave::LR, weave::RR}, {}},
      {"gl.minibands", {bands::Low, bands::Mid, bands::High, bands::LowSplit, bands::HighSplit}, {}},
      {"gl.minisieve", {sieve::Cutoff, sieve::Q, sieve::Gain}, {sieve::Type, sieve::Slope}},
      {"gl.minirungs", {rungs::Cutoff, rungs::Resonance, rungs::Drive, rungs::Mix}, {rungs::Mode}},
      {"gl.miniscorch", {scorch::Cutoff, scorch::Q, scorch::Drive, scorch::Mix}, {scorch::Type, scorch::Flavour}},
      {"gl.minivowel", {vowel::X, vowel::Y, vowel::Sharpness, vowel::Shift, vowel::Mix}, {}},
      {"gl.minitines", {tines::Freq, tines::Feedback, tines::Damp, tines::Stereo, tines::Mix}, {tines::Polarity}},
      {"gl.minichime", {chime::Note, chime::Decay, chime::Bright, chime::Mix}, {chime::Partials}},
      {"gl.minipress", {press::Threshold, press::Ratio, press::Attack, press::Release, press::Knee, press::Makeup}, {press::Detect, press::Sidechain}},
      {"gl.miniceiling", {ceiling::Input, ceiling::Ceiling, ceiling::Release}, {}},
      {"gl.minishear", {shear::Drive, shear::Ceiling, shear::Soft, shear::Output}, {}},
      {"gl.minipack", {pack::Threshold, pack::Amount, pack::Attack, pack::Release, pack::Link}, {pack::Detect}},
      {"gl.minispan", {span::LowThresh, span::LowRatio, span::HighThresh, span::HighRatio, span::Speed, span::Output}, {}},
      {"gl.minilatch", {latch::Threshold, latch::Hysteresis, latch::Attack, latch::Hold, latch::Release, latch::Floor}, {latch::Flip, latch::Sidechain}},
      {"gl.minipunch", {punch::Attack, punch::Sustain, punch::Speed, punch::Output}, {punch::Clip}},
      {"gl.miniburn", {burn::Drive, burn::Bias, burn::Tone, burn::Output, burn::Mix}, {burn::Type}},
      {"gl.minibend", {bend::Amount, bend::Drive, bend::Mix}, {bend::Shape, bend::Edge}},
      {"gl.miniwarp", {warp::Drive, warp::Tone, warp::Bias, warp::Stereo, warp::Mix}, {}},
      {"gl.minicrumble", {crumble::Rate, crumble::Bits, crumble::Jitter, crumble::Smooth, crumble::Dither, crumble::Mix}, {}},
      {"gl.miniclang", {clang::Freq, clang::Bias, clang::Spread, clang::Mix}, {clang::Shape, clang::Source}},
      {"gl.minislide", {slide::Shift, slide::Stereo, slide::Feedback, slide::Mix}, {}},
      {"gl.miniinterval", {interval::Pitch, interval::Fine, interval::Grain, interval::Jitter, interval::Mix}, {}},
      {"gl.minidouble", {dbl::Delay, dbl::Depth, dbl::Rate, dbl::Spread, dbl::Mix}, {dbl::Voices}},
      {"gl.minicrowd", {crowd::Voices, crowd::Detune, crowd::Spread, crowd::Mix}, {crowd::Motion}},
      {"gl.minijet", {jet::Delay, jet::Depth, jet::Rate, jet::Feedback, jet::Stereo, jet::Mix}, {}},
      {"gl.miniorbit", {orbit::Centre, orbit::Depth, orbit::Rate, orbit::Feedback, orbit::Stereo, orbit::Mix}, {orbit::Stages}},
      {"gl.miniecho", {echo::Time, echo::Feedback, echo::Tone, echo::Duck, echo::Mix}, {echo::Steps, echo::Sync, echo::PingPong}},
      {"gl.minivolley", {volley::Time, volley::Ratio, volley::Feedback, volley::Cross, volley::Tone, volley::Mix}, {}},
      {"gl.minivault", {vault::Size, vault::Decay, vault::Damp, vault::PreDelay, vault::Width, vault::Early, vault::Mix}, {}},
      {"gl.minirewind", {rewind::Length, rewind::Fade, rewind::Mix}, {rewind::Steps, rewind::Sync}},
      {"gl.minihalt", {halt::StopTime, halt::StartTime, halt::Curve}, {halt::Run}},
      {"gl.minipulse", {pulse::Attack, pulse::Release, pulse::Floor, pulse::Swing, pulse::Mix}, {pulse::Rate}},
  };
  return v;
}

const Layout* layoutFor(const std::string& type) {
  for (const auto& l : layouts())
    if (type == l.type) return &l;
  return nullptr;
}

// Short captions where the parameter's name does not fit its cell (the name stays the parameter's, in the
// hint line, the menus, automation and presets).
const char* shortLabel(const std::string& ty, int k) {
  if (ty == "gl.miniweave") {
    switch (k) {
      case weave::LL: return N_("L to L");
      case weave::RL: return N_("R to L");
      case weave::LR: return N_("L to R");
      case weave::RR: return N_("R to R");
      default: break;
    }
  }
  if (ty == "gl.minispan" && k == span::LowThresh) return N_("Low Thresh");
  if (ty == "gl.minispan" && k == span::HighThresh) return N_("High Thresh");
  if (ty == "gl.minitrim" && k == trim::FlipL) return N_("Flip L");
  if (ty == "gl.minitrim" && k == trim::FlipR) return N_("Flip R");
  return nullptr;
}

// Controls the engine has no use for in this state (drawn dimmed, still editable).
bool idle(const std::string& ty, const PluginState& s, int k) {
  if (ty == "gl.miniecho") return k == echo::Time && ed::bval(s, echo::Sync);
  if (ty == "gl.minirewind") return k == rewind::Length && ed::bval(s, rewind::Sync);
  if (ty == "gl.minisieve") return ival(s, sieve::Type) <= 3 ? k == sieve::Gain : k == sieve::Slope;
  return false;
}
void idleCover(const Canvas& cv, float x, float y, float w, float h) {
  cv.dl->AddRectFilled(cv.p(x - 2, y - 2), cv.p(x + w + 2, y + h + 2), theme::withAlpha(ImGui::GetColorU32(ImGuiCol_WindowBg), 0.55f), cv.d(4.0f));
}

// The option row on the lattice: a switch takes one column (two when its label needs them), a choice one
// column per value when they all fit, else a two-column drop-down.
struct Cell {
  int param;
  enum Kind { Toggle, Segments, Drop } kind;
  int span;
};
float uiTextW(ImFont* f, float pt, const char* s) {
  ImGui::PushFont(f, pt);
  const float w = ui::TextSizeExact(s).x;
  ImGui::PopFont();
  return w;
}
std::vector<Cell> optionCells(const std::string& ty, const PluginInfo& info, const Layout& lay, float colW) {
  std::vector<Cell> out;
  for (int k : lay.options) {
    const ParamDesc& d = info.params[static_cast<size_t>(k)];
    if (d.kind == ParamKind::Toggle) {
      // K-542 / K-544 (batch 6): the name beside the full [Off | On] pair, in a cell 8 px from its neighbours
      const char* l = shortLabel(ty, k);
      const float need = uiTextW(nullptr, lg::kFBody, i18n::tr(l ? l : d.name.c_str())) + 8.0f + 2.0f * (uiTextW(nullptr, lg::kFBody, i18n::tr("Off")) + 18.0f) + 6.0f;
      out.push_back({k, Cell::Toggle, need <= colW - 8.0f ? 1 : 2});
    } else {
      bool fits = d.choices.size() <= 6;
      for (const auto& c : d.choices) fits = fits && uiTextW(app().fontBold, lg::kFCap, i18n::tr(c.c_str())) <= colW - 6.0f - 10.0f;
      out.push_back(fits ? Cell{k, Cell::Segments, static_cast<int>(d.choices.size())} : Cell{k, Cell::Drop, 2});
    }
  }
  auto total = [&] {
    int n = 0;
    for (const Cell& c : out) n += c.span;
    return n;
  };
  while (total() > 6) {
    Cell* big = nullptr;
    for (Cell& c : out)
      if (c.kind == Cell::Segments && (!big || c.span > big->span)) big = &c;
    if (!big) break;
    big->kind = Cell::Drop, big->span = 2;
  }
  return out;
}

// The option row: a choice as wide as its columns, a switch as wide as its name and pair, so the name stands at its own
// pair and not at the control before it. The row is centred under the knobs.
constexpr float kNameInset = 2.0f;   // the switch's name starts this far in its box (dusk::onOffDraw)
constexpr float kNameGap = 8.0f;     // from the name (bold, as drawn when on) to its pair
constexpr float kSwitchGap = 20.0f;  // from a switch, its name included, to the control beside it
constexpr float kOptGap = 8.0f;      // between two choices (K-544)
// The name of a switch as drawn, and its pair, for the layout trace.
void switchGeo(const Canvas& cv, const char* name, bool lit, float x, float y, float w, float pairW) {
  if (!lg::tracing()) return;
  const float nameW = dusk::textWAt(lit ? app().fontBold : nullptr, cv.font(lg::kFBody), i18n::tr(name)) / cv.d(1.0f);
  lg::geo("swname", name, x + kNameInset, y, nameW, kOptH);
  lg::geo("swpair", name, x + w - pairW, y, pairW, kOptH);
}

struct OptionRow {
  std::vector<float> x, w;  // per cell, design px
  float pairW = 0.0f;       // one pair width for the row
};
OptionRow optionRow(const Canvas& cv, const std::string& ty, const PluginInfo& info, const std::vector<Cell>& cells, float pitch) {
  OptionRow r;
  if (cells.empty()) return r;
  const auto place = [&](float pairW) {  // returns the row's visible width
    r.x.clear(), r.w.clear(), r.pairW = pairW;
    float at = 0.0f;
    for (size_t i = 0; i < cells.size(); ++i) {
      const Cell& c = cells[i];
      const bool sw = c.kind == Cell::Toggle;
      if (i > 0) at += sw || cells[i - 1].kind == Cell::Toggle ? kSwitchGap : kOptGap;
      float w = pitch * static_cast<float>(c.span) - 8.0f;
      if (sw) {
        const char* l = shortLabel(ty, c.param);
        const char* name = l ? l : info.params[static_cast<size_t>(c.param)].name.c_str();
        w = dusk::onOffNameW(cv, name, lg::kFBody) - 8.0f + kNameGap + pairW;  // (onOffNameW: the name with 8 of margin)
      }
      r.x.push_back(at), r.w.push_back(w);
      at += w;
    }
    return at;
  };
  float total = place(dusk::onOffPairW(cv, lg::kFBody));
  if (total > kCW) total = place(dusk::onOffCompactW(cv, lg::kFBody));
  if (total > kCW) {  // a drop-down gives way last: its value is shortened, the names never
    for (size_t i = 0; i < cells.size() && total > kCW; ++i) {
      if (cells[i].kind != Cell::Drop) continue;
      const float take = std::min(total - kCW, r.w[i] - 72.0f);
      r.w[i] -= take, total -= take;
      for (size_t j = i + 1; j < cells.size(); ++j) r.x[j] -= take;
    }
  }
  for (float& x : r.x) x += kM + (kCW - total) * 0.5f;
  for (size_t i = 0; i < cells.size(); ++i)
    if (cells[i].kind == Cell::Toggle) r.x[i] -= kNameInset, r.w[i] += kNameInset;  // the box begins before the name
  return r;
}

void drawMini(App& a, const PluginTarget& t, const PluginInfo& info, const Entry& e, const Layout& lay, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState s = *sp;
  const std::string ty = e.type;
  const float H = (lay.options.empty() ? kKnobY + kKnobCellH : kOptY + kOptCap + kOptH) + kBottom;
  ImGui::PushID(e.type);
  // The name shows once: in the host's header (its wordmark) or the device card holding it, else here, on a
  // compact row above the strip.
  if (!headerShowedName(t) && !pui::hostShowsName()) {
    const float sc = width / kW, h = 16.0f * sc;
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const ImVec2 at(std::floor(o.x + kM * sc), std::floor(o.y + 8.0f * sc));
    if (pui::wordmarkAt(ImGui::GetWindowDrawList(), info.type, at, h) <= 0.0f) {
      ImGui::GetWindowDrawList()->AddText(app().fontBold, h, at, ImGui::GetColorU32(ImGuiCol_Text), info.name.c_str());
    }
    ImGui::Dummy(ImVec2(width, std::floor(8.0f * sc + h)));
  }
  // The Dusk canvas without its stage panel: the strip sits straight on the plugin window (lighter than the
  // full suite's carded editors).
  Canvas cv;
  cv.dl = ImGui::GetWindowDrawList();
  cv.o = ImGui::GetCursorScreenPos();
  cv.w = kW;
  cv.h = H;
  cv.s = width / kW;
  cv.c = dusk::colors();
  lg::traceCanvas(cv);
  const ImU32 fam = theme::familyAccent(std::string(e.type));

  // ---- display well: caption, read-out, the family rule, the picture
  {
    const float x0 = kM, y0 = kTop, x1 = kM + kCW, y1 = kTop + kDispH;
    const auto [p0, p1] = dusk::well(cv, x0, y0, kCW, kDispH);
    lg::geo("display", "display", x0, y0, kCW, kDispH);
    cv.dl->AddRectFilled(cv.p(x0 + 8, y0 - 0.5f), cv.p(x0 + 30, y0 + 2.0f), fam, cv.d(1.0f));
    const char* cap = "";
    std::string rd;
    captionOf(a, ty, s, info, cap, rd);
    const std::string capU = lg::upper(i18n::tr(cap));
    lg::text(cv, app().fontMonoBold, 9.5f, x0 + 8, y0 + 6, cv.c.textFaint, capU.c_str());
    const float capW = lg::textW(cv, app().fontMonoBold, 9.5f, capU.c_str());
    // The read-out drops its trailing parts rather than meet the caption.
    while (!rd.empty() && lg::textW(cv, app().fontMono, 9.5f, rd.c_str()) > (x1 - 8) - (x0 + 8 + capW + 10)) {
      const size_t cut = rd.rfind(" \xc2\xb7 ");
      rd = cut == std::string::npos ? std::string() : rd.substr(0, cut);
    }
    if (!rd.empty()) lg::textRight(cv, app().fontMono, 9.5f, x1 - 8, y0 + 6, cv.c.textDim, rd.c_str());
    const ImVec2 g0 = cv.p(x0 + 7, y0 + 22), g1 = cv.p(x1 - 7, y1 - 7);
    cv.dl->PushClipRect(p0, p1, true);
    drawDisplay(a, t, s, info, ty, Well{cv.dl, g0, g1, cv.s}, fam);
    cv.dl->PopClipRect();
  }

  // ---- knob row and option row on one lattice
  const int nk = static_cast<int>(lay.knobs.size());
  const int ncol = nk > 6 ? 7 : 6;
  const float pitch = kCW / static_cast<float>(ncol);
  const std::vector<Cell> cells = optionCells(ty, info, lay, kCW / 6.0f);
  // K-518 (user approved 2026-12-11): each row centred on its own count (the knob row sat left on the option row's width when it
  // had fewer cells: Clang, Bands, Burn); the lattice pitch stays one for both
  const float bx = kM + static_cast<float>(ncol - nk) * pitch * 0.5f;
  const OptionRow row = optionRow(cv, ty, info, cells, pitch);
  for (int j = 0; j < nk; ++j) {
    const int k = lay.knobs[static_cast<size_t>(j)];
    const bool dim = idle(ty, s, k);
    const float cx = bx + pitch * (static_cast<float>(j) + 0.5f);
    lg::knob(a, t, cv, k, cx, kKnobY, kKnob, shortLabel(ty, k), pitch, dim ? cv.c.textFaint : fam, {}, false,
             info.params[static_cast<size_t>(k)].name.c_str());
    if (dim) idleCover(cv, cx - pitch * 0.5f, kKnobY, pitch, kKnobCellH);
  }
  for (size_t i = 0; i < cells.size(); ++i) {
    const Cell& c = cells[i];
    const float x = row.x[i];
    const ParamDesc& d = info.params[static_cast<size_t>(c.param)];
    const bool dim = idle(ty, s, c.param);
    const float w = row.w[i], cy = kOptY + kOptCap;
    if (c.kind != Cell::Toggle) {
      const std::string capU = lg::upper(d.name.c_str());
      lg::text(cv, app().fontMonoBold, 9.5f, x + 1, kOptY, cv.c.textFaint, capU.c_str());
    }
    if (c.kind == Cell::Segments) {
      // K-542 (batch 6): one of n is one track (the choices were separate lit buttons 6 px apart)
      const int nseg = static_cast<int>(d.choices.size());
      std::vector<const char*> labels;
      for (const auto& ch : d.choices) labels.push_back(ch.c_str());
      lg::seg(a, t, cv, c.param, x, cy, w, kOptH, labels.data(), nseg, false, dim ? cv.c.textFaint : fam, false, d.name.c_str(), lg::kFCap);
    } else if (c.kind == Cell::Drop) {
      lg::combo(a, t, cv, c.param, x, cy, w, kOptH, "", &theme::textTop);
    } else {
      const char* sl = shortLabel(ty, c.param);  // the parameter's own name when there is no short one (it drew the pair unnamed)
      dusk::OnOffOpts o;
      o.accent = fam, o.fontPt = lg::kFBody, o.pairW = row.pairW;
      ImGui::PushID(c.param + 15485863);  // (the ID lg::toggle gives it)
      dusk::onOff(a, t, cv, c.param, x, cy, w, kOptH, sl ? sl : d.name.c_str(), o);
      ImGui::PopID();
      lg::geo("btn", d.name.c_str(), x, cy, w, kOptH);
      switchGeo(cv, sl ? sl : d.name.c_str(), ed::bval(s, c.param), x, cy, w, row.pairW);
    }
    if (c.kind != Cell::Toggle) lg::geo("option", d.name.c_str(), x, cy, w, kOptH);
    if (dim) idleCover(cv, x, cy, w, kOptH);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginInfo* info = t.info(a.doc.song());
  if (!info) return false;
  const Entry* e = findEntry(info->type);
  const Layout* lay = e ? layoutFor(info->type) : nullptr;
  if (!lay) return false;
  drawMini(a, t, *info, *e, *lay, width);
  return true;
}

}  // namespace gl::packs::mini
