// Gridline — String Model (gl.string) editor, 1020 x 656 design px (approved layout, option A):
//   top bar   the exciter, volume, polyphony, output
//   row 1     the two strings with the strike and pickup points (drag them), and how long each
//             frequency rings on the string loop (the engine's damping law for a C3, both strings);
//             the body response (the engine's six resonators blended at the body mix) and the
//             strummer's string onsets (the engine's chord table, spacing and direction)
//   row 2     exciter and filter; the strings and the second string; body, amp and envelope
//   row 3     strummer and motion; effects
// Every control is the parameter's own (drag, double-click reset, right-click menu, undo, sync).
#include <complex>
#include "../../engine/Dsp.h"
#include "../synths/synths_dusk_ui.h"
#include "models.h"
#include "models_dusk.h"
#include "../spacefx/hb2_row.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::models {

namespace {

namespace dx = synths::duskx;
constexpr float kW = 1020, kH = 656;
constexpr double kRefNote = 48;  // C3: the note the graphs are drawn for

float sv(const PluginState& st, int k, float def) {
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
int si(const PluginState& st, int k, int def) { return static_cast<int>(std::lround(sv(st, k, static_cast<float>(def)))); }
std::string fmtF(double v, const char* f) { return duskFmt(v, f); }
std::string fHz(double v) { return v >= 1000.0 ? fmtF(v / 1000.0, "%.1f kHz") : fmtF(v, "%.0f Hz"); }
std::string fSec(double v) { return dx::fmtCompactSec(v); }
std::string fBip(double v) { return fmtF(v * 100.0, "%+.0f%%"); }
std::string choiceName(const PluginTarget& t, const App& a, int k) {
  const auto d = describeParam(a.doc.song(), t.pid(k));
  const PluginState* s = t.state(a.doc.song());
  if (!d || d->choices.empty() || !s) return {};
  return d->choices[static_cast<size_t>(gl::clampSafe(si(*s, k, 0), 0, static_cast<int>(d->choices.size()) - 1))];
}

// Loop decay (T60, s) of a partial at `hz` on a string tuned to `f0`: the engine's loop is a delay with
// a one-pole damping lowpass (its coefficient falls for high strings) and a gain set so that the
// fundamental rings for the decay time.
double loopT60(double hz, double f0, double decay, double damp, double sr) {
  const double d = std::clamp(damp * 0.92 * (0.25 + 0.75 * std::min(1.0, 300.0 / f0)), 0.0, 0.95);
  auto lp = [&](double f) {
    const double w = dsp::kTwoPi * f / sr;
    return (1 - d) / std::sqrt(1 - 2 * d * std::cos(w) + d * d);
  };
  const double g = std::min(0.99995, std::pow(10.0, -3.0 / (decay * f0)) / std::max(1e-3, lp(f0)));
  const double m = lp(hz) * g;
  return m < 1 ? -3.0 / (std::log10(m) * f0) : 60.0;
}

std::complex<double> biquadH(const dsp::Biquad& b, double hz, double sr) {
  const std::complex<double> z1 = std::polar(1.0, -dsp::kTwoPi * hz / sr), z2 = z1 * z1;
  return (b.b0 + b.b1 * z1 + b.b2 * z2) / (1.0 + b.a1 * z1 + b.a2 * z2);
}

// ------------------------------------------------------------------ string stage + decay
void stringStage(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const ImU32 c2 = C.mod;
  const float x0 = p0.x + cv.d(24.0f), x1 = p1.x - cv.d(24.0f), sy = (p0.y + p1.y) * 0.5f + cv.d(2.0f);
  const float pos = sv(st, StExcPos, 0.15f), pick = 0.04f + 0.46f * sv(st, StPickup, 0.3f);
  const float sx = x0 + (x1 - x0) * pos, px = x0 + (x1 - x0) * pick;
  const int s2 = si(st, St2Ratio, 1);
  // Bridges.
  for (float bx : {x0 - cv.d(4.0f), x1})
    cv.dl->AddRectFilled(ImVec2(bx, sy - cv.d(22.0f)), ImVec2(bx + cv.d(4.0f), sy + cv.d(22.0f)), C.textDim, cv.d(1.0f));
  // First modes of the string as the strike point excites them (a mode at the strike point's node stays still).
  const float amp = cv.d(16.0f);
  for (int m = 1; m <= 4; ++m) {
    ImVec2 prev(x0, sy);
    const float e = std::sin(3.14159265f * m * pos);
    for (int i = 1; i <= 64; ++i) {
      const float u = i / 64.0f;
      const ImVec2 q(x0 + (x1 - x0) * u, sy - std::sin(3.14159265f * m * u) * amp / m * e);
      cv.dl->AddLine(prev, q, theme::withAlpha(C.hot, 0.75f / m), cv.d(1.2f));
      prev = q;
    }
  }
  cv.dl->AddLine(ImVec2(x0, sy), ImVec2(x1, sy), C.text, cv.d(1.4f));
  if (s2 > 0) cv.dl->AddLine(ImVec2(x0, sy + cv.d(7.0f)), ImVec2(x1, sy + cv.d(7.0f)), theme::withAlpha(c2, 0.9f), cv.d(1.2f));
  dusk::dashedLine(cv.dl, ImVec2(sx, p0.y + cv.d(18.0f)), ImVec2(sx, p1.y - cv.d(4.0f)), theme::withAlpha(C.hot, 0.8f), cv.d(3.0f), cv.d(3.0f));
  cv.dl->AddQuadFilled(ImVec2(sx, sy - cv.d(6.0f)), ImVec2(sx + cv.d(6.0f), sy), ImVec2(sx, sy + cv.d(6.0f)), ImVec2(sx - cv.d(6.0f), sy), C.wellBg);
  cv.dl->AddQuad(ImVec2(sx, sy - cv.d(6.0f)), ImVec2(sx + cv.d(6.0f), sy), ImVec2(sx, sy + cv.d(6.0f)), ImVec2(sx - cv.d(6.0f), sy), C.hot, cv.d(1.6f));
  cv.dl->AddRectFilled(ImVec2(px - cv.d(8.0f), sy + cv.d(12.0f)), ImVec2(px + cv.d(8.0f), sy + cv.d(18.0f)), C.mod, cv.d(1.5f));
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const std::string sl = fmtF(pos * 100.0, "Strike %.0f%%"), pl = fmtF(sv(st, StPickup, 0.3f) * 100.0, "Pickup %.0f%%");
  cv.dl->AddText(ImVec2(p0.x + cv.d(8.0f), p0.y + cv.d(4.0f)), C.hot, sl.c_str());
  cv.dl->AddText(ImVec2(p0.x + cv.d(96.0f), p0.y + cv.d(4.0f)), C.mod, pl.c_str());
  std::string s2l = s2 > 0 ? "String 2: " + choiceName(t, a, St2Ratio) + fmtF(sv(st, StDetune, 4), " %+.0f ct") : std::string("String 2 off");
  const ImVec2 ts = ui::TextSizeExact(s2l.c_str());
  cv.dl->AddText(ImVec2(p1.x - cv.d(8.0f) - ts.x, p0.y + cv.d(4.0f)), s2 > 0 ? c2 : C.textDim, s2l.c_str());
  ImGui::PopFont();
  // Drag the strike point or the pickup (whichever is nearer when the drag starts).
  ImGui::SetCursorScreenPos(ImVec2(x0, p0.y + cv.d(16.0f)));
  ImGui::InvisibleButton("##stringDrag", ImVec2(std::max(1.0f, x1 - x0), std::max(1.0f, p1.y - p0.y - cv.d(16.0f))));
  static int dragging = 0;  // 1 strike, 2 pickup
  const ImVec2 m = ImGui::GetIO().MousePos;
  if (ImGui::IsItemActivated()) dragging = std::fabs(m.x - sx) <= std::fabs(m.x - px) ? 1 : 2;
  if (ImGui::IsItemActive() && dragging) {
    const float u = std::clamp((m.x - x0) / (x1 - x0), 0.0f, 1.0f);
    if (dragging == 1) a.doc.setParam(t.pid(StExcPos), std::clamp(u, 0.02f, 0.5f), true);
    else a.doc.setParam(t.pid(StPickup), std::clamp((u - 0.04f) / 0.46f, 0.0f, 1.0f), true);
  }
  if (ImGui::IsItemDeactivated()) {
    a.doc.endGesture();
    dragging = 0;
  }
  if (ImGui::IsItemHovered()) a.setHint("Drag the strike point (diamond) or the pickup (bar) along the string");
}

void decayGraph(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const float x0 = p0.x + cv.d(34.0f), x1 = p1.x - cv.d(10.0f), y0 = p0.y + cv.d(22.0f), y1 = p1.y - cv.d(16.0f);
  auto fx = [&](double hz) { return x0 + static_cast<float>(std::log(hz / 50.0) / std::log(400.0)) * (x1 - x0); };
  auto dy = [&](double sec) { return y1 - static_cast<float>(std::clamp(std::log(std::max(0.01, sec) / 0.01) / std::log(60.0 / 0.01), 0.0, 1.0)) * (y1 - y0); };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double s : {0.1, 1.0, 10.0}) {
    const float y = dy(s);
    dusk::dashedLine(cv.dl, ImVec2(x0, y), ImVec2(x1, y), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    const std::string lb = s < 1 ? fmtF(s, "%.1f s") : fmtF(s, "%.0f s");
    const ImVec2 ts = ui::TextSizeExact(lb.c_str());
    cv.dl->AddText(ImVec2(x0 - cv.d(5.0f) - ts.x, y - ts.y * 0.5f), C.textDim, lb.c_str());
  }
  static const double kHz[] = {50, 100, 250, 500, 1000, 2500, 5000, 10000, 20000};
  static const char* kHzL[] = {"50", "100", "250", "500", "1k", "2.5k", "5k", "10k", "20k"};
  for (int i = 0; i < 9; ++i) {
    const float x = fx(kHz[i]);
    cv.dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), C.gridSub, 1.0f);
    const ImVec2 ts = ui::TextSizeExact(kHzL[i]);
    cv.dl->AddText(ImVec2(gl::clampSafe(x - ts.x * 0.5f, x0, x1 - ts.x), y1 + cv.d(3.0f)), C.textDim, kHzL[i]);
  }
  ImGui::PopFont();
  const double decay = sv(st, StDecay, 4), damp = sv(st, StDamp, 0.35f), sr = 44100.0;
  const double f1 = dsp::noteToHz(kRefNote);
  const int s2 = si(st, St2Ratio, 1);
  const double f2 = f1 * stringRatio(s2) * std::pow(2.0, sv(st, StDetune, 4) / 1200.0);
  constexpr int N = 140;
  ImVec2 a1[N + 1], a2[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double hz = 50.0 * std::pow(400.0, static_cast<double>(i) / N);
    a1[i] = ImVec2(fx(hz), dy(loopT60(hz, f1, decay, damp, sr)));
    a2[i] = ImVec2(fx(hz), dy(loopT60(hz, f2, decay, damp, sr)));
  }
  if (s2 > 0) cv.dl->AddPolyline(a2, N + 1, theme::withAlpha(C.mod, 0.85f), 0, cv.d(1.3f));
  dusk::fillUnder(cv.dl, a1, N + 1, y1, C.led, C.dark ? 0.20f : 0.14f, 0.0f, y0);
  dusk::glowPoly(cv.dl, a1, N + 1, C.led, cv.d(1.7f), C.dark);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  float lx = p0.x + cv.d(8.0f);
  const float ly = p0.y + cv.d(5.0f);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), C.led, false, "How long each frequency rings (C3)", C.textDim);
  if (s2 > 0) lx = dusk::legendItem(cv, ImVec2(lx, ly), C.mod, false, "String 2", C.textDim);
  const std::string r = fmtF(decay, "Decay %.2f s · ") + fmtF(damp * 100.0, "damping %.0f%%");
  const ImVec2 ts = ui::TextSizeExact(r.c_str());
  if (lx + ts.x < p1.x - cv.d(8.0f)) cv.dl->AddText(ImVec2(p1.x - cv.d(8.0f) - ts.x, ly), C.led, r.c_str());
  ImGui::PopFont();
}

// ------------------------------------------------------------------ body + strummer
void bodyGraph(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const auto& C = cv.c;
  const int body = std::clamp(si(st, StBody, 1), 0, kBodies - 1);
  const float mix = body == 0 ? 0.0f : sv(st, StBodyMix, 0.5f), size = sv(st, StBodySize, 1);
  const BodyMode* bm = bodyModes(body);
  dsp::Biquad f[kBodyModes];
  for (int k = 0; k < kBodyModes; ++k) f[k].set(dsp::Biquad::BandPass, 44100.0, bm[k].hz / size, bm[k].q, 0);
  const float x0 = p0.x + cv.d(30.0f), x1 = p1.x - cv.d(10.0f), y0 = p0.y + cv.d(22.0f), y1 = p1.y - cv.d(16.0f);
  auto fx = [&](double hz) { return x0 + static_cast<float>(std::log(hz / 50.0) / std::log(200.0)) * (x1 - x0); };
  auto dy = [&](double db) { return y0 + static_cast<float>((12.0 - std::clamp(db, -24.0, 12.0)) / 36.0) * (y1 - y0); };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double db : {6.0, 0.0, -12.0}) {
    const float y = dy(db);
    dusk::dashedLine(cv.dl, ImVec2(x0, y), ImVec2(x1, y), db == 0.0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
    const std::string lb = fmtF(db, "%+.0f");
    const ImVec2 ts = ui::TextSizeExact(lb.c_str());
    cv.dl->AddText(ImVec2(x0 - cv.d(5.0f) - ts.x, y - ts.y * 0.5f), C.textDim, lb.c_str());
  }
  static const double kHz[] = {50, 100, 250, 500, 1000, 2500, 5000, 10000};
  static const char* kHzL[] = {"50", "100", "250", "500", "1k", "2.5k", "5k", "10k"};
  for (int i = 0; i < 8; ++i) {
    const ImVec2 ts = ui::TextSizeExact(kHzL[i]);
    cv.dl->AddText(ImVec2(gl::clampSafe(fx(kHz[i]) - ts.x * 0.5f, x0, x1 - ts.x), y1 + cv.d(3.0f)), C.textDim, kHzL[i]);
  }
  ImGui::PopFont();
  constexpr int N = 160;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double hz = 50.0 * std::pow(200.0, static_cast<double>(i) / N);
    std::complex<double> b = 0;
    for (int k = 0; k < kBodyModes; ++k) b += biquadH(f[k], hz, 44100.0) * static_cast<double>(bm[k].gain);
    const std::complex<double> h = (1.0 - mix * 0.7) + b * (mix * 1.6);
    pts[i] = ImVec2(fx(hz), dy(20.0 * std::log10(std::max(1e-6, std::abs(h)))));
  }
  dusk::fillUnder(cv.dl, pts, N + 1, y1, col, C.dark ? 0.18f : 0.12f, 0.0f, y0);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), C.dark);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const char* cap = body == 0 ? "No body: the strings straight through" : "Body response at the body mix";
  cv.dl->AddText(ImVec2(p0.x + cv.d(8.0f), p0.y + cv.d(4.0f)), C.textDim, cap);
  const std::string r = fmtF(size, "Size %.2fx · ") + fmtF(mix * 100.0, "mix %.0f%%");
  const ImVec2 ts = ui::TextSizeExact(r.c_str());
  cv.dl->AddText(ImVec2(p1.x - cv.d(8.0f) - ts.x, p0.y + cv.d(4.0f)), col, r.c_str());
  ImGui::PopFont();
}

void strumGraph(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const auto& C = cv.c;
  const int chord = si(st, StStrum, 0), dir = si(st, StStrumDir, 0);
  const double gap = sv(st, StStrumTime, 0.025f);
  int semis[kStrumMax];
  const int n = strumChord(chord, semis);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const std::string cap = chord == 0 ? std::string("Strummer off: one string per note") : fmtF(gap * 1000.0, "String onsets, %.0f ms apart");
  cv.dl->AddText(ImVec2(p0.x + cv.d(8.0f), p0.y + cv.d(4.0f)), C.textDim, cap.c_str());
  static const char* kDir[3] = {"Down", "Up", "Alternating"};
  const char* dl = kDir[std::clamp(dir, 0, 2)];
  const ImVec2 dts = ui::TextSizeExact(dl);
  cv.dl->AddText(ImVec2(p1.x - cv.d(8.0f) - dts.x, p0.y + cv.d(4.0f)), col, dl);
  static const char* kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const float lx = p0.x + cv.d(40.0f), rx = p1.x - cv.d(12.0f), top = p0.y + cv.d(22.0f), bot = p1.y - cv.d(8.0f);
  const float rowH = (bot - top) / static_cast<float>(kStrumMax);
  const double span = std::max(gap * 5.0, 0.01) * 1.25;  // time axis: six strings' onsets with room
  for (int i = 0; i < n; ++i) {
    const int note = static_cast<int>(kRefNote) + semis[i];
    const int order = dir == 1 ? n - 1 - i : i;  // the down stroke starts on the lowest string
    const float y = top + rowH * (static_cast<float>(i) + 0.5f);
    const char* nm = kNames[((note % 12) + 12) % 12];
    char lbl[24];
    std::snprintf(lbl, sizeof lbl, "%s%d", nm, note / 12 - 1);
    cv.dl->AddText(ImVec2(p0.x + cv.d(8.0f), y - cv.d(5.0f)), C.textDim, lbl);
    const float x = lx + static_cast<float>(order * gap / span) * (rx - lx);
    const float vel = std::pow(0.94f, static_cast<float>(order));
    cv.dl->AddLine(ImVec2(lx, y), ImVec2(rx, y), C.gridSub, cv.d(1.0f));
    cv.dl->AddRectFilled(ImVec2(x, y - cv.d(1.5f)), ImVec2(rx, y + cv.d(1.5f)), theme::withAlpha(col, 0.25f + 0.35f * vel), cv.d(1.5f));
    cv.dl->AddCircleFilled(ImVec2(x, y), cv.d(3.6f), C.wellBg, 12);
    cv.dl->AddCircle(ImVec2(x, y), cv.d(3.6f), col, 12, cv.d(1.6f));
  }
  ImGui::PopFont();
}

}  // namespace

void drawStringModel(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID("gl.string");
  hb2::trace(t, "gl.string", false);  // B2 dev check: no band controls of its own
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 violet = theme::litRole(theme::role::kLfo[0]), rose = theme::litRole(theme::role::kLfo[7]);
  // ---- top bar
  dusk::card(cv, 8, 8, 1004, 36);
  {
    static const char* kEx[5] = {"Pluck", "Pick", "Hammer", "Bow", "Breath"};
    dx::segSwitchTone(a, t, cv, StExciter, 16, 15, 380, 22, kEx, 5, C.hot, 10.0f);
    dx::valueBarCompact(a, t, cv, StVolume, 404, 15, 180, 22, "Volume", C.led, 9.8f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, StVoices, 590, 15, 150, 22, "Voices", C.mod, 9.8f, [](double v) { return fmtF(v, "%.0f"); });
    const std::string v = choiceName(t, a, StBody) + " body · " + (si(st, St2Ratio, 1) > 0 ? "two strings" : "one string");
    dusk::readout(cv, 746, 15, 236, 22, "Model", v.c_str(), 0.0f, 0, false, C.text);
    dusk::meterBar(cv, 990, 13, 14, 26, dusk::tapPeakDb(t.tap(a)));
  }
  // ---- row 1
  dusk::card(cv, 8, 52, 620, 270);
  dusk::cardStripe(cv, 8, 52, 620, C.hot);
  {
    const std::string right = choiceName(t, a, StExciter) + fmtF(sv(st, StExcPos, 0.15f) * 100.0, " · strike %.0f%%") +
                              fmtF(sv(st, StPickup, 0.3f) * 100.0, " · pickup %.0f%%");
    dusk::caption(cv, 16, 59, 604, "STRINGS AND DECAY", right.c_str(), C.hot);
    auto [s0, s1] = dusk::well(cv, 16, 74, 604, 84);
    stringStage(a, t, st, cv, s0, s1);
    auto [d0, d1] = dusk::well(cv, 16, 164, 604, 150);
    decayGraph(cv, st, d0, d1);
  }
  dusk::card(cv, 636, 52, 376, 270);
  dusk::cardStripe(cv, 636, 52, 376, violet);
  {
    const std::string right = choiceName(t, a, StBody) + (si(st, StStrum, 0) ? " · strum " + choiceName(t, a, StStrum) : std::string(" · no strum"));
    dusk::caption(cv, 644, 59, 360, "BODY · STRUMMER", right.c_str(), violet);
    auto [b0, b1] = dusk::well(cv, 644, 74, 360, 128);
    bodyGraph(cv, st, b0, b1, C.hot);
    auto [g0, g1] = dusk::well(cv, 644, 208, 360, 106);
    strumGraph(cv, st, g0, g1, violet);
  }
  // ---- row 2
  dusk::card(cv, 8, 330, 300, 200);
  dusk::cardStripe(cv, 8, 330, 300, C.hot);
  {
    const std::string right = choiceName(t, a, StExciter) + " · " + fHz(sv(st, StHiCut, 9000));
    dusk::caption(cv, 16, 337, 284, "EXCITER · FILTER", right.c_str(), C.hot);
    const float cw = 284.0f / 4.0f, x0 = 16.0f + cw * 0.5f;
    const bool bow = si(st, StExciter, 0) >= ExBow;
    dx::knobCompact(a, t, cv, StExcPos, x0, 356, 28, "Position", cw, C.hot, true, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StExcHard, x0 + cw, 356, 28, "Hardness", cw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StExcNoise, x0 + cw * 2, 356, 28, "Noise", cw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StBowForce, x0 + cw * 3, 356, 28, "Force", cw, C.hot, false, !bow, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StLoCut, x0, 446, 28, "Lo cut", cw, C.mod, false, false, fHz);
    dx::knobCompact(a, t, cv, StHiCut, x0 + cw, 446, 28, "Hi cut", cw, C.mod, false, false, fHz);
    dx::knobCompact(a, t, cv, StHiCutEnv, x0 + cw * 2, 446, 28, "Env amount", cw, C.mod, false, false, fBip);
    dx::knobCompact(a, t, cv, StHiCutDec, x0 + cw * 3, 446, 28, "Env decay", cw, C.mod, false, false, fSec);
  }
  dusk::card(cv, 314, 330, 370, 200);
  dusk::cardStripe(cv, 314, 330, 370, C.mod);
  {
    const int s2 = si(st, St2Ratio, 1);
    const std::string right = s2 > 0 ? "String 2: " + choiceName(t, a, St2Ratio) : std::string("String 2 off");
    dusk::caption(cv, 322, 337, 354, "STRINGS", right.c_str(), C.mod);
    const float cw = 354.0f / 5.0f, x0 = 322.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, StDecay, x0, 356, 28, "Decay", cw, C.led, true, false, fSec);
    dx::knobCompact(a, t, cv, StDamp, x0 + cw, 356, 28, "Damping", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StStiffness, x0 + cw * 2, 356, 28, "Stiffness", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StPickup, x0 + cw * 3, 356, 28, "Pickup", cw, C.mod, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StSaturation, x0 + cw * 4, 356, 28, "Saturation", cw, C.hot, false, false, dx::fmtPct01);
    cv.dl->AddLine(cv.p(322, 424), cv.p(676, 424), C.gridLine, 1.0f);
    dusk::caption(cv, 322, 430, 354, "SECOND STRING");
    dx::comboFieldCompact(a, t, cv, St2Ratio, 322, 452, 160, 22, "String 2", C.mod, 9.8f);
    {
      const std::string r = s2 > 0 ? fmtF(stringRatio(s2), "Tuning %.2fx") : std::string("Tuning: off");
      dusk::readout(cv, 322, 480, 160, 22, "Ratio", r.c_str(), 0.0f, 0, false, C.textDim);
    }
    dx::knobCompact(a, t, cv, St2Level, 534, 448, 28, "Level 2", 92, C.mod, false, s2 == 0, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StDetune, 626, 448, 28, "Detune", 92, C.mod, false, s2 == 0, [](double v) { return fmtF(v, "%+.0f ct"); });
  }
  dusk::card(cv, 690, 330, 322, 200);
  dusk::cardStripe(cv, 690, 330, 322, C.led);
  {
    const std::string right = choiceName(t, a, StBody) + (si(st, StCab, 0) ? " · cabinet" : "");
    dusk::caption(cv, 698, 337, 306, "BODY · AMP · ENVELOPE", right.c_str(), C.led);
    dx::comboFieldCompact(a, t, cv, StBody, 698, 352, 196, 22, "Body", C.led, 9.8f);
    dx::toggleTone(a, t, cv, StCab, 898, 352, 106, 22, "Cabinet", true, C.led, 9.8f);
    const bool noBody = si(st, StBody, 1) == 0;
    const float cw = 306.0f / 4.0f, x0 = 698.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, StBodyMix, x0, 382, 26, "Body mix", cw, C.led, false, noBody, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StBodySize, x0 + cw, 382, 26, "Size", cw, C.led, false, noBody, [](double v) { return fmtF(v, "%.2fx"); });
    dx::knobCompact(a, t, cv, StDrive, x0 + cw * 2, 382, 26, "Drive", cw, rose, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StTone, x0 + cw * 3, 382, 26, "Tone", cw, rose, false, false, fBip);
    const float ew = 306.0f / 3.0f, ex = 698.0f + ew * 0.5f;
    dx::knobCompact(a, t, cv, StAttack, ex, 454, 26, "Attack", ew, C.hot, false, false, fSec);
    dx::knobCompact(a, t, cv, StSustain, ex + ew, 454, 26, "Sustain", ew, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StRelease, ex + ew * 2, 454, 26, "Release", ew, C.hot, false, false, fSec);
  }
  // ---- row 3
  dusk::card(cv, 8, 538, 500, 110);
  dusk::cardStripe(cv, 8, 538, 500, violet);
  {
    const std::string right = choiceName(t, a, StStrum) + fmtF(sv(st, StStrumTime, 0.025f) * 1000.0, " · %.0f ms");
    dusk::caption(cv, 16, 545, 484, "STRUMMER · MOTION", right.c_str(), violet);
    dx::comboFieldCompact(a, t, cv, StStrum, 16, 562, 176, 22, "Chord", violet, 9.8f);
    static const char* kDir[3] = {"Down", "Up", "Alt"};
    dx::segSwitchTone(a, t, cv, StStrumDir, 16, 590, 176, 22, kDir, 3, violet, 9.8f);
    const float cw = 300.0f / 4.0f, x0 = 200.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, StStrumTime, x0, 562, 26, "Strum time", cw, violet, false, si(st, StStrum, 0) == 0,
                    [](double v) { return fmtF(v * 1000.0, "%.0f ms"); });
    dx::knobCompact(a, t, cv, StVibrato, x0 + cw, 562, 26, "Vibrato", cw, C.mod, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StVibRate, x0 + cw * 2, 562, 26, "Vib rate", cw, C.mod, false, false, [](double v) { return fmtF(v, "%.1f Hz"); });
    dx::knobCompact(a, t, cv, StSpread, x0 + cw * 3, 562, 26, "Spread", cw, C.mod, false, false, dx::fmtPct01);
  }
  dusk::card(cv, 514, 538, 498, 110);
  dusk::cardStripe(cv, 514, 538, 498, rose);
  {
    const std::string right = fmtF(sv(st, StFx + FxReverb, 0) * 100.0, "Reverb %.0f%%") + fmtF(sv(st, StFx + FxDelay, 0) * 100.0, " · delay %.0f%%");
    dusk::caption(cv, 522, 545, 482, "EFFECTS", right.c_str(), rose);
    const float cw = 482.0f / 6.0f, x0 = 522.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, StFx + FxChorus, x0, 562, 26, "Chorus", cw, C.mod, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StFx + FxDelay, x0 + cw, 562, 26, "Delay", cw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StFx + FxDelayTime, x0 + cw * 2, 562, 26, "Delay time", cw, C.hot, false, false, fSec);
    dx::knobCompact(a, t, cv, StFx + FxDelayFeedback, x0 + cw * 3, 562, 26, "Feedback", cw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StFx + FxReverb, x0 + cw * 4, 562, 26, "Reverb", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, StFx + FxRoomSize, x0 + cw * 5, 562, 26, "Room", cw, C.led, false, false, dx::fmtPct01);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
