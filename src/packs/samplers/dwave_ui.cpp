// Gridline - "samplers" pack, J-33 group "dwave": Folio editor (gl.waveprogram), 980 x 640 design (K-401 Option A).
//   title band (wordmark and tagline; play mode, high quality and automatic glide at its right);
//   the program's zones: a list, the key x velocity map over the program's key range and a keyboard under it
//     that plays the channel; the selected zone's sample with its start and loop points, its two filters'
//     response (the engine's cascaded biquads, serial or parallel), its amp and first mod envelope (the
//     engine's square-root law) and its matrix slots;
//   the program controls (master, glide, both drives, the four mod values), the two program LFOs (wave, sync
//     and their curve) and the three send buses (delay, plate reverb, chorus).
// The program switches live in the plugin data (WP1 text, dwave_edit.h): each click is one undo step. The
// zones come from an imported program and are shown, not edited (the engine has no zone editor). Read-outs
// use the engine's laws (dwave_dsp.cpp): times 1 ms + 10 s x v^4, filter and delay cut frequencies
// 440 Hz x 2^(127 v / 12 - 5), LFO rate 20 Hz x v^2 (synced: (127.5 v^2 + 1) sixteenths).
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <map>
#include <string>
#include "../../app/A11yTree.h"  // K-475 A8g
#include "../../app/KeyGlide.h"
#include "../../app/PluginEditorsB2.h"
#include "../../core/I18n.h"
#include "dwave.h"
#include "dwave_edit.h"
#include "sampler_dusk_ui.h"
#include "samplers.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::samplers {

using namespace dw;
using samplerui::noteName;

namespace {

constexpr float kW = 980.0f, kH = 640.0f;
constexpr const char* kType = "gl.waveprogram";
constexpr double kPi = 3.14159265358979323846;

double timeOf(double v) { return 0.001 + 10.0 * v * v * v * v; }
double frq(double v) { return 440.0 * std::exp2((127.0 * std::clamp(v, 0.0, 1.0)) / 12.0 - 5.0); }

std::string fmtSec(double s) {
  char b[24];
  if (s < 0.9995) std::snprintf(b, sizeof b, "%d ms", static_cast<int>(std::lround(s * 1000.0)));
  else std::snprintf(b, sizeof b, "%.2f s", s);
  return b;
}
std::string fmtHz(double hz) {
  char b[24];
  if (hz < 999.5) std::snprintf(b, sizeof b, "%d Hz", static_cast<int>(std::lround(hz)));
  else std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  return b;
}
std::string fmtPct(double v) { return std::to_string(static_cast<int>(std::lround(v * 100.0))) + "%"; }

// Per-person view state (never in the plugin state, never synced or undone).
struct FolioView {
  int sel = 0, scroll = 0, kbKey = -1;
};
std::map<uint64_t, FolioView> gView;

// The engine's sources and destinations of the zone matrix (dwave_dsp.cpp, source() and the dest table).
const char* srcName(int s) {
  static const char* n[] = {"none", "Key", "Velocity", "Mod wheel", "Bend", "Prog LFO 1", "Prog LFO 2", "-", "-", "Mod env 1", "Mod env 2",
                            "Zone LFO 1", "Zone LFO 2", "Follower", "Position", "Random", "Mod 1", "Mod 2", "Mod 3", "Mod 4"};
  return s >= 0 && s < 20 ? n[s] : "?";
}
std::string dstName(int d) {
  static const char* n[] = {"none", "Pitch", "Gain", "Pan", "Start", "Loop start", "Loop end", "F1 cutoff", "F1 reso", "F1 shape",
                            "F2 cutoff", "F2 reso", "F2 shape", "Attack", "Decay", "Sustain", "Release"};
  if (d >= 0 && d <= 16) return n[d];
  if (d >= 17 && d <= 24) return std::string("FX ") + std::to_string((d - 17) / 2 + 1) + ((d - 17) % 2 ? " B" : " A");
  static const char* sends[] = {"Delay send", "Chorus send", "Reverb send", "Dry"};
  if (d >= 25 && d <= 28) return sends[d - 25];
  static const char* ts[] = {"Stretch time", "Grain", "Smooth"};
  if (d >= 29 && d <= 31) return ts[d - 29];
  if (d >= 32 && d <= 47) return "Slot " + std::to_string(d - 31);
  return "?";
}
const char* kWaveNames[8] = {"Sine", i18n::N_("Rectified"), "Triangle", "Square", "Saw up", "Saw down", "Steps", "Smooth random"};

// One program LFO cycle shape (dwave_dsp.cpp lfoShape); the random shapes as a fixed example.
double lfoAt(int w, double ph) {
  const double p = ph * 2.0 * kPi;
  switch (w) {
    case 0: return std::sin(p);
    case 1: return std::fabs(std::sin(p));
    case 2: return p < kPi ? -1.0 + 2.0 * p / kPi : 3.0 - 2.0 * p / kPi;
    case 3: return p < kPi ? -1.0 : 1.0;
    case 4: return p / kPi - 1.0;
    case 5: return 1.0 - p / kPi;
    default: return 0.0;
  }
}

// A zone filter (two cascaded RBJ biquads of `type`) at frequency hz, as a complex response.
std::complex<double> biquadH(int type, double fc, double Q, double hz, double sr) {
  const double w0 = 2.0 * kPi * gl::clampSafe(fc, 1.0, 0.49 * sr) / sr, sn = std::sin(w0), cs = std::cos(w0), al = sn / (2.0 * Q);
  double B0 = 1, B1 = 0, B2 = 0;
  const double A0 = 1 + al, A1 = -2 * cs, A2 = 1 - al;
  switch (type) {
    case 1: B0 = (1 - cs) / 2, B1 = 1 - cs, B2 = (1 - cs) / 2; break;
    case 2: B0 = (1 + cs) / 2, B1 = -(1 + cs), B2 = (1 + cs) / 2; break;
    case 3: B0 = sn / 2, B1 = 0, B2 = -sn / 2; break;
    case 4: B0 = 1, B1 = -2 * cs, B2 = 1; break;
    default: B0 = 1 - al, B1 = -2 * cs, B2 = 1 + al; break;
  }
  const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * std::min(hz, 0.49 * sr) / sr), z2 = z1 * z1;
  const std::complex<double> h = (B0 + B1 * z1 + B2 * z2) / (A0 + A1 * z1 + A2 * z2);
  return h * h;
}
const char* kFilterNames[6] = {"off", "LP", "HP", "BP", "notch", "all-pass"};

// Min / max waveform of the sample into a well.
void drawWave(ImDrawList* dl, const Sample* smp, ImVec2 p0, ImVec2 p1, ImU32 col) {
  if (!smp || smp->frames() == 0) return;
  const float mid = (p0.y + p1.y) * 0.5f, half = (p1.y - p0.y) * 0.44f;
  const int w = std::max(1, static_cast<int>(p1.x - p0.x));
  const int64_t n = static_cast<int64_t>(smp->frames());
  for (int x = 0; x < w; ++x) {
    const int64_t a0 = n * x / w, a1 = std::max(a0 + 1, n * (x + 1) / w);
    float lo = 0, hi = 0;
    const int64_t step = std::max<int64_t>(1, (a1 - a0) / 48);
    for (int64_t i = a0; i < a1 && i < n; i += step) {
      const float v = (smp->left[static_cast<size_t>(i)] + smp->right[static_cast<size_t>(i)]) * 0.5f;
      lo = std::min(lo, v), hi = std::max(hi, v);
    }
    dl->AddLine(ImVec2(p0.x + static_cast<float>(x), mid - hi * half), ImVec2(p0.x + static_cast<float>(x), mid - lo * half + 1.0f), col);
  }
}

void commitProgram(App& a, const PluginTarget& t, const char* label, const std::function<void(DwProgram&)>& fn) {
  const PluginState* cur = t.state(a.doc.song());
  if (!cur) return;
  PluginState ns = *cur;
  if (editProgram(ns.data, fn)) setPluginState(a, t, ns, label);
}

// ---- the zones card: list, key x velocity map and the keyboard under it
void zonesCard(App& a, const PluginTarget& t, const dusk::Canvas& cv, const DwProgram& prog, FolioView& v, bool builtin) {
  const auto& C = cv.c;
  const ImU32 colSel = C.hot, colZone = theme::litRole(theme::role::kGraph);
  dusk::card(cv, 12, 48, 580, 302);
  char right[96];
  std::snprintf(right, sizeof right, builtin ? "built-in tone: no program loaded" : "%zu zones", prog.zones.size());
  dusk::caption(cv, 22, 56, 560, "ZONES", right);
  const int n = static_cast<int>(prog.zones.size());
  // List.
  {
    auto [l0, l1] = dusk::well(cv, 22, 74, 196, 266);
    const float rowH = cv.d(22.0f);
    const int rows = static_cast<int>((l1.y - l0.y - cv.d(4.0f)) / rowH);
    ImGui::SetCursorScreenPos(l0);
    ImGui::InvisibleButton("##zlist", ImVec2(l1.x - l0.x, l1.y - l0.y));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Zone list"), i18n::plural(n, "%d zone", "%d zones"));
    const bool hov = ImGui::IsItemHovered();
    if (hov && ImGui::GetIO().MouseWheel != 0.0f) v.scroll -= ImGui::GetIO().MouseWheel > 0 ? 1 : -1;
    v.scroll = gl::clampSafe(v.scroll, 0, std::max(0, n - rows));
    const int hit = hov ? v.scroll + static_cast<int>((ImGui::GetIO().MousePos.y - l0.y - cv.d(2.0f)) / rowH) : -1;
    if (ImGui::IsItemClicked() && hit >= 0 && hit < n) v.sel = hit;
    cv.dl->PushClipRect(l0, l1, true);
    for (int r = 0; r < rows && v.scroll + r < n; ++r) {
      const int i = v.scroll + r;
      const DwZone& z = prog.zones[static_cast<size_t>(i)];
      const ImVec2 r0(l0.x + cv.d(3.0f), l0.y + cv.d(2.0f) + rowH * static_cast<float>(r)), r1(l1.x - cv.d(3.0f), r0.y + rowH - cv.d(2.0f));
      const bool sel = i == v.sel;
      if (sel) cv.dl->AddRectFilled(r0, r1, theme::withAlpha(colSel, C.dark ? 0.22f : 0.18f), cv.d(3.0f));
      else if (i == hit) cv.dl->AddRectFilled(r0, r1, theme::withAlpha(C.text, 0.06f), cv.d(3.0f));
      cv.dl->AddRectFilled(ImVec2(r0.x + cv.d(2.0f), r0.y + cv.d(4.0f)), ImVec2(r0.x + cv.d(4.0f), r1.y - cv.d(4.0f)), sel ? colSel : colZone);
      const std::string nm = z.name.empty() ? (builtin ? std::string("Built-in tone") : "Zone " + std::to_string(i + 1)) : z.name;
      const std::string rg = noteName(z.lo) + "-" + noteName(z.hi);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const float rw = ui::TextSizeExact(rg.c_str()).x;
      const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.0f), r0.y, r1.y - r0.y);
      cv.dl->AddText(ImVec2(r1.x - cv.d(5.0f) - rw, ty), sel ? C.text : C.textDim, rg.c_str());
      ImGui::PopFont();
      ImGui::PushFont(sel ? app().fontBold : nullptr, cv.font(10.0f));
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(10.0f), ImVec2(r0.x + cv.d(10.0f), theme::textTop(ImGui::GetFont(), cv.font(10.0f), r0.y, r1.y - r0.y)),
                          r1.x - r0.x - cv.d(22.0f) - rw, sel ? C.textHi : C.text, nm.c_str());
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();
    if (hov && hit >= 0 && hit < n) {
      const DwZone& z = prog.zones[static_cast<size_t>(hit)];
      a.setHint(keycaps::fill(i18n::N_("%s   keys %s to %s, velocity %s to %s, root %s   (click to select, scroll the list)"),
                              {z.name.empty() ? keycaps::fill(i18n::N_("Zone %s"), {std::to_string(hit + 1)}) : z.name, noteName(z.lo), noteName(z.hi),
                               std::to_string(z.vlo), std::to_string(z.vhi), noteName(z.root)}));
    }
  }
  // Key range shown: the program's keys, whole octaves, at least three.
  int klo = 127, khi = 0;
  for (const DwZone& z : prog.zones) klo = std::min(klo, z.lo), khi = std::max(khi, z.hi);
  if (klo > khi) klo = 36, khi = 95;
  klo = std::max(0, klo / 12 * 12), khi = std::min(127, (khi / 12 + 1) * 12 - 1);
  while (khi - klo + 1 < 36) {
    if (klo >= 12) klo -= 12;
    else if (khi <= 115) khi += 12;
    else break;
  }
  const int keys = khi - klo + 1;
  // Map.
  auto [m0, m1] = dusk::well(cv, 226, 74, 356, 226);
  const float padR = cv.d(22.0f);
  const float mx0 = m0.x + cv.d(2.0f), mx1 = m1.x - padR, my0 = m0.y + cv.d(2.0f), my1 = m1.y - cv.d(2.0f);
  const float kw = (mx1 - mx0) / static_cast<float>(keys);
  auto kx = [&](double key) { return mx0 + static_cast<float>(key - klo) * kw; };
  auto vy = [&](double vel) { return my1 - static_cast<float>(vel / 128.0) * (my1 - my0); };
  for (int k = klo; k <= khi + 1; ++k)
    if (k % 12 == 0) cv.dl->AddLine(ImVec2(kx(k), my0), ImVec2(kx(k), my1), C.gridLine);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int vv = 32; vv < 128; vv += 32) {
    dusk::dashedLine(cv.dl, ImVec2(mx0, vy(vv)), ImVec2(mx1, vy(vv)), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    const std::string s = std::to_string(vv);
    cv.dl->AddText(ImVec2(m1.x - cv.d(4.0f) - ui::TextSizeExact(s.c_str()).x, vy(vv) - cv.d(6.0f)), C.textDim, s.c_str());
  }
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(ImVec2(mx0, my0));
  ImGui::InvisibleButton("##zmap", ImVec2(mx1 - mx0, my1 - my0));
  a11ytree::node(a11y::Role::Image, i18n::tr("Zone map"));
  const bool mhov = ImGui::IsItemHovered();
  const ImVec2 mp = ImGui::GetIO().MousePos;
  int hit = -1;
  if (mhov)
    for (int i = n - 1; i >= 0; --i) {
      const DwZone& z = prog.zones[static_cast<size_t>(i)];
      if (mp.x >= kx(z.lo) && mp.x < kx(z.hi + 1) && mp.y >= vy(z.vhi + 1) && mp.y <= vy(z.vlo)) {
        hit = i;
        if (i == v.sel) break;
      }
    }
  if (ImGui::IsItemClicked() && hit >= 0) v.sel = hit;
  cv.dl->PushClipRect(ImVec2(mx0, my0), ImVec2(mx1, my1), true);
  auto drawZone = [&](int i, bool sel) {
    const DwZone& z = prog.zones[static_cast<size_t>(i)];
    const ImVec2 a0(kx(z.lo) + 1.0f, vy(z.vhi + 1) + 1.0f), a1(kx(z.hi + 1) - 1.0f, vy(z.vlo) - 1.0f);
    const ImU32 col = sel ? colSel : colZone;
    cv.dl->AddRectFilled(a0, a1, theme::withAlpha(col, sel ? (C.dark ? 0.30f : 0.26f) : (i == hit ? 0.22f : 0.13f)), cv.d(2.0f));
    cv.dl->AddRect(a0, a1, theme::withAlpha(col, sel ? 1.0f : 0.65f), cv.d(2.0f), 0, sel ? 1.5f : 1.0f);
    const float rx = kx(z.root + 0.5);
    if (rx > a0.x && rx < a1.x) cv.dl->AddLine(ImVec2(rx, a1.y - cv.d(7.0f)), ImVec2(rx, a1.y), sel ? C.textHi : C.textDim, cv.d(1.5f));
    if (!z.name.empty() && a1.x - a0.x > cv.d(34.0f) && a1.y - a0.y > cv.d(16.0f)) {
      cv.dl->PushClipRect(a0, a1, true);
      ImGui::PushFont(nullptr, cv.font(9.0f));
      cv.dl->AddText(ImVec2(a0.x + cv.d(4.0f), a0.y + cv.d(2.0f)), sel ? C.textHi : C.text, z.name.c_str());
      ImGui::PopFont();
      cv.dl->PopClipRect();
    }
  };
  for (int i = 0; i < n; ++i)
    if (i != v.sel) drawZone(i, false);
  if (v.sel >= 0 && v.sel < n) drawZone(v.sel, true);
  cv.dl->PopClipRect();
  if (mhov) {
    const int key = std::clamp(klo + static_cast<int>((mp.x - mx0) / kw), 0, 127);
    const int vel = std::clamp(static_cast<int>((my1 - mp.y) / (my1 - my0) * 128.0f), 0, 127);
    a.setHint(keycaps::fill(hit >= 0 ? i18n::N_("Key %s, velocity %s   (click to select this zone)") : i18n::N_("Key %s, velocity %s"), {noteName(key), std::to_string(vel)}));
  }
  // Keyboard aligned with the map columns: plays the channel (a drag glides from key to key; lower = louder).
  auto [k0, k1] = dusk::well(cv, 226, 304, 356, 36);
  const float ky0 = k0.y + cv.d(2.0f), ky1 = k1.y - cv.d(2.0f);
  ImGui::SetCursorScreenPos(ImVec2(mx0, ky0));
  ImGui::InvisibleButton("##fkeys", ImVec2(mx1 - mx0, ky1 - ky0));
  a11ytree::node(a11y::Role::Image, i18n::tr("Keyboard"));
  const bool khov = ImGui::IsItemHovered();
  const auto& P = theme::pal();
  for (int k = klo; k <= khi; ++k) {
    const bool black = samplerui::isBlackKey(k), held = v.kbKey == k;
    const ImU32 c = held ? C.hot : black ? (C.dark ? P.surface950 : P.keyBlack) : (C.dark ? theme::mix(C.cardTop, C.raisedTop, 0.45f) : P.keyWhite);
    cv.dl->AddRectFilled(ImVec2(kx(k), ky0), ImVec2(kx(k + 1) - 1.0f, black ? ky0 + (ky1 - ky0) * 0.62f : ky1), c, 1.0f);
    for (int i = 0; i < n; ++i)
      if (prog.zones[static_cast<size_t>(i)].root == k) {
        const ImU32 mc = i == v.sel ? C.hot : colZone;
        cv.dl->AddTriangleFilled(ImVec2((kx(k) + kx(k + 1)) * 0.5f, ky0 + cv.d(7.0f)), ImVec2(kx(k) + 1.0f, ky0 + cv.d(1.0f)),
                                 ImVec2(kx(k + 1) - 1.0f, ky0 + cv.d(1.0f)), mc);
      }
  }
  // The octaves' names over the finished keys, each on a plain base below the black keys (the keys are 3 px wide: their
  // lines ran through the names, and the keys after a C were drawn over its name)
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int k = (klo + 11) / 12 * 12; k <= khi; k += 12) {
    const std::string nm = noteName(k);
    const ImVec2 b0(kx(k), ky1 - cv.d(12.0f)), b1(kx(k) + cv.d(4.0f) + ui::TextSizeExact(nm.c_str()).x, ky1);
    cv.dl->AddRectFilled(b0, b1, C.dark ? theme::mix(C.cardTop, C.raisedTop, 0.45f) : P.keyWhite);
    cv.dl->AddText(ImVec2(b0.x + cv.d(2.0f), b0.y), C.dark ? C.text : P.ink, nm.c_str());
    togglelog::noteBox("folio::key", nm.c_str(), b0, b1);
  }
  ImGui::PopFont();
  {
    const ImGuiIO& io = ImGui::GetIO();
    const bool over = khov && io.MousePos.x >= mx0 && io.MousePos.x < mx1;
    const int k = over ? std::clamp(klo + static_cast<int>((io.MousePos.x - mx0) / kw), 0, 127) : -1;
    const float vel = std::clamp(0.35f + 0.65f * (io.MousePos.y - ky0) / std::max(1.0f, ky1 - ky0), 0.1f, 1.0f);
    keyglide::follow(a, t.isChannel() ? t.owner : kNoId, ImGui::IsItemActive(), k, v.kbKey, vel);
    keyglide::devNoteStrip("folio", ImVec2(mx0, ky0), ImVec2(mx1, ky1), klo, kx(klo), kw, v.kbKey);
    if (khov) a.setHint(keycaps::fill(i18n::N_("Click or drag across the keys to play %s   (lower on a key = louder; marks: root keys)"), {k >= 0 ? noteName(k) : std::string()}));
  }
}

// ---- the selected zone: sample, filters, envelopes, matrix
void zoneCard(App& a, const dusk::Canvas& cv, const DwZone& z, bool builtin, double sr) {
  const auto& C = cv.c;
  const ImU32 colWave = theme::litRole(theme::role::kGraph), colLoop = C.hot, colF = theme::litRole(theme::role::kPaint), colAmp = C.led,
              colMod = theme::litRole(theme::role::kStamp);
  dusk::card(cv, 600, 48, 368, 302);
  const std::string zn = z.name.empty() ? (builtin ? std::string("Built-in tone") : std::string("unnamed zone")) : z.name;
  dusk::caption(cv, 610, 56, 348, "SELECTED ZONE", zn.c_str(), C.textDim);
  // Sample.
  {
    auto [w0, w1] = dusk::well(cv, 610, 74, 348, 96);
    const SamplePtr smp = resolveSample(z.path);
    const int64_t n = smp ? static_cast<int64_t>(smp->frames()) : 0;
    const ImVec2 g0(w0.x + cv.d(4.0f), w0.y + cv.d(16.0f)), g1(w1.x - cv.d(4.0f), w1.y - cv.d(16.0f));
    if (n > 1) {
      auto fx = [&](int64_t f) { return g0.x + static_cast<float>(static_cast<double>(gl::clampSafe<int64_t>(f, 0, n)) / static_cast<double>(n)) * (g1.x - g0.x); };
      const bool loop = z.loopMode >= 2;
      const int64_t ls = z.loopStart, le = z.loopEnd > 0 ? z.loopEnd : n;
      if (loop) cv.dl->AddRectFilled(ImVec2(fx(ls), g0.y), ImVec2(fx(le), g1.y), theme::withAlpha(colLoop, 0.14f));
      drawWave(cv.dl, smp.get(), g0, g1, theme::withAlpha(colWave, 0.9f));
      if (z.sampleStart > 0) cv.dl->AddRectFilled(g0, ImVec2(fx(z.sampleStart), g1.y), theme::withAlpha(C.wellBg, 0.6f));
      struct Mk {
        int64_t f;
        const char* tag;
        bool on;
        ImU32 col;
      } mk[3] = {{z.sampleStart, "S", true, C.text}, {ls, "L", loop, colLoop}, {le, "E", loop, colLoop}};
      ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
      for (const Mk& m : mk) {
        if (!m.on) continue;
        const float x = fx(m.f);
        cv.dl->AddLine(ImVec2(x, g0.y), ImVec2(x, g1.y), m.col, cv.d(1.2f));
        const ImVec2 ts = ui::TextSizeExact(m.tag);
        const float tx = m.tag[0] == 'E' ? x - ts.x - cv.d(5.0f) : x;
        cv.dl->AddRectFilled(ImVec2(tx, g1.y), ImVec2(tx + ts.x + cv.d(5.0f), g1.y + cv.d(12.0f)), m.col, cv.d(2.0f));
        cv.dl->AddText(ImVec2(tx + cv.d(2.5f), g1.y), C.wellBg, m.tag);
      }
      ImGui::PopFont();
      static const char* loopNames[5] = {"no loop", "one shot", "forward loop", "sustain loop", "bounce loop"};
      char info[160];
      std::snprintf(info, sizeof info, "%.2f s  %.0f Hz  %s", smp->seconds(), smp->sampleRate, loopNames[std::clamp(z.loopMode, 0, 4)]);
      samplerui::line(cv, 618, 77, 332, info, C.textDim, 9.0f, true);
    } else {
      samplerui::line(cv, 618, 77, 332, z.path.empty() ? "no sample" : "sample not found", C.textDim, 9.0f, true);
    }
    char keys[96];
    std::snprintf(keys, sizeof keys, "root %s  keys %s-%s  vel %d-%d", noteName(z.root).c_str(), noteName(z.lo).c_str(), noteName(z.hi).c_str(), z.vlo, z.vhi);
    duskx::tag(cv, 950, 156, keys, C.textDim, true);
  }
  // Filters.
  {
    auto [f0, f1] = dusk::well(cv, 610, 178, 170, 92);
    const bool any = z.f[0].type > 0 || z.f[1].type > 0;
    char cap[64];
    if (!any) std::snprintf(cap, sizeof cap, "FILTERS OFF");
    else std::snprintf(cap, sizeof cap, "F1 %s  F2 %s  %s", kFilterNames[std::clamp(z.f[0].type, 0, 5)], kFilterNames[std::clamp(z.f[1].type, 0, 5)],
                       z.parallel ? "par" : "ser");
    samplerui::line(cv, 616, 181, 158, cap, C.textDim, 9.0f, true);
    const float px0 = f0.x + cv.d(5.0f), px1 = f1.x - cv.d(5.0f), top = f0.y + cv.d(16.0f), bot = f1.y - cv.d(5.0f);
    const float y0 = top + (bot - top) * 0.3f;
    dusk::dashedLine(cv.dl, ImVec2(px0, y0), ImVec2(px1, y0), C.gridLine, cv.d(2.0f), cv.d(3.0f));
    constexpr int N = 90;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / N, hz = 20.0 * std::pow(1000.0, u);
      std::complex<double> h1 = 1.0, h2 = 1.0;
      if (z.f[0].type > 0) h1 = biquadH(std::clamp(z.f[0].type, 1, 5), frq(z.f[0].cut), 0.70711 / (1.01 - std::clamp(static_cast<double>(z.f[0].res), 0.0, 1.0)), hz, sr);
      if (z.f[1].type > 0) h2 = biquadH(std::clamp(z.f[1].type, 1, 5), frq(z.f[1].cut), 0.70711 / (1.01 - std::clamp(static_cast<double>(z.f[1].res), 0.0, 1.0)), hz, sr);
      // The engine runs a filter of type 0 as a bypass (serial) or leaves it out of the sum (parallel).
      std::complex<double> h;
      if (z.parallel) h = (z.f[0].type > 0 ? h1 : 0.0) + (z.f[1].type > 0 ? h2 : 0.0);
      else h = h1 * h2;
      const double db = 20.0 * std::log10(std::max(std::abs(h), 1e-6));
      pts[i] = ImVec2(px0 + static_cast<float>(u) * (px1 - px0), gl::clampSafe(y0 - static_cast<float>(db) * (bot - y0) / 48.0f, top, bot));
    }
    dusk::fillUnder(cv.dl, pts, N + 1, bot, colF, 0.20f, 0.0f, top);
    dusk::glowPoly(cv.dl, pts, N + 1, any ? colF : C.textDim, cv.d(1.5f), C.dark);
  }
  // Amp and mod envelope 1 (rest values): attack 0 to 1, decay to sustain, release to 0, at 1 / time steps; out e^2.
  {
    auto [e0, e1] = dusk::well(cv, 788, 178, 170, 92);
    const float lx = 794;
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    float nx = dusk::legendItem(cv, cv.p(lx, 181), colAmp, false, "amp", C.textDim);
    dusk::legendItem(cv, ImVec2(nx, cv.p(lx, 181).y), colMod, true, "mod 1", C.textDim);
    ImGui::PopFont();
    auto seg = [](const float* e, double& A, double& D, double& S, double& R) {
      S = std::clamp(static_cast<double>(e[2]), 0.0, 1.0);
      A = timeOf(std::clamp(static_cast<double>(e[0]), 0.0, 1.0));
      D = (1.0 - S) * timeOf(std::clamp(static_cast<double>(e[1]), 0.0, 1.0));
      R = S * timeOf(std::clamp(static_cast<double>(e[3]), 0.0, 1.0));
    };
    double A[2], D[2], S[2], R[2];
    seg(z.amp, A[0], D[0], S[0], R[0]);
    seg(z.menv[0], A[1], D[1], S[1], R[1]);
    const double longest = std::max(A[0] + D[0] + R[0], A[1] + D[1] + R[1]);
    const double hold = std::max(0.05, longest * 0.25), span = std::max(0.05, longest + hold);
    const float x0 = e0.x + cv.d(5.0f), x1 = e1.x - cv.d(5.0f), top = e0.y + cv.d(17.0f), bot = e1.y - cv.d(5.0f);
    for (int k = 1; k >= 0; --k) {
      constexpr int N = 100;
      ImVec2 pts[N + 1];
      for (int i = 0; i <= N; ++i) {
        const double tt = span * i / N, relAt = A[k] + D[k] + hold;
        double e;
        if (tt < A[k]) e = A[k] > 0 ? tt / A[k] : 1.0;
        else if (tt < A[k] + D[k]) e = 1.0 - (tt - A[k]) / std::max(1e-9, D[k]) * (1.0 - S[k]);
        else if (tt < relAt) e = S[k];
        else e = std::max(0.0, S[k] - (tt - relAt) / std::max(1e-9, R[k]) * S[k]);
        pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, bot - static_cast<float>(e * e) * (bot - top));
      }
      if (k == 0) {
        dusk::fillUnder(cv.dl, pts, N + 1, bot, colAmp, 0.20f, 0.0f, top);
        dusk::glowPoly(cv.dl, pts, N + 1, colAmp, cv.d(1.5f), C.dark);
      } else {
        for (int i = 0; i + 1 <= N; i += 2) cv.dl->AddLine(pts[i], pts[i + 1], colMod, cv.d(1.3f));
      }
    }
    char b[32];
    std::snprintf(b, sizeof b, "%s", fmtSec(span).c_str());
    duskx::tag(cv, 952, 181, b, C.textDim, true);
  }
  // Matrix slots in use.
  {
    std::vector<std::string> used;
    for (const DwSlot& s : z.slot)
      if (s.src > 0 && s.dst > 0) {
        const double amt = (2.0 * s.amt - 1.0) * (2.0 * s.amt - 1.0) * (2.0 * s.amt - 1.0);
        char b[96];
        std::snprintf(b, sizeof b, "%s > %s %+d%%", srcName(s.src), dstName(s.dst).c_str(), static_cast<int>(std::lround(amt * 100.0)));
        used.emplace_back(b);
      }
    std::string fx;
    static const char* fxNames[4] = {"ring", "decimator", "bits", "phaser"};
    for (int k = 0; k < 4; ++k)
      if (z.fxOn[k]) fx += std::string(fx.empty() ? "" : ", ") + fxNames[k];
    char right[80];
    std::snprintf(right, sizeof right, "%zu of 16 slots%s%s", used.size(), fx.empty() ? "" : "  inserts: ", fx.c_str());
    dusk::caption(cv, 610, 278, 348, "MATRIX", right);
    for (int i = 0; i < 4 && i < static_cast<int>(used.size()); ++i) {
      const float x = 610.0f + static_cast<float>(i % 2) * 177.0f, y = 296.0f + static_cast<float>(i / 2) * 24.0f;
      const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + 171, y + 20);
      cv.dl->AddRectFilled(p0, p1, theme::withAlpha(colMod, C.dark ? 0.14f : 0.10f), cv.d(3.0f));
      cv.dl->AddRect(p0, p1, theme::withAlpha(colMod, C.dark ? 0.5f : 0.6f), cv.d(3.0f), 0, 1.0f);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(p0.x + cv.d(6.0f), theme::textTop(ImGui::GetFont(), cv.font(9.0f), p0.y, p1.y - p0.y)),
                          p1.x - p0.x - cv.d(10.0f), C.text, used[static_cast<size_t>(i)].c_str());
      ImGui::PopFont();
      ImGui::SetCursorScreenPos(p0);
      ImGui::PushID(i);
      ImGui::InvisibleButton("##slot", ImVec2(p1.x - p0.x, p1.y - p0.y));
      gsf::live::item(("slots/slot[~slot:" + std::to_string(i + 1) + "]").c_str());
      a11ytree::node(a11y::Role::Label, used[static_cast<size_t>(i)]);  // text with a hint, no control
      ImGui::PopID();
      if (ImGui::IsItemHovered()) {
        std::string all;
        for (const std::string& u : used) all += (all.empty() ? "" : "  |  ") + u;
        a.setHint(keycaps::fill(i18n::N_("Matrix slots of this zone: %s"), {all}));
      }
    }
    if (used.empty()) samplerui::line(cv, 610, 300, 348, "no slot in use", C.textDim, 9.5f);
    else if (used.size() > 4) {
      char more[48];
      std::snprintf(more, sizeof more, "+%zu more (point at a slot)", used.size() - 4);
      duskx::tag(cv, 958, 340 - 12, more, C.textDim, true);
    }
  }
}

}  // namespace

void drawWaveProgramEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  static thread_local std::string key;
  static thread_local DwProgram prog;
  static thread_local bool builtin = false, parsed = false;
  if (!parsed || st.data != key) {
    parsed = true;
    key = st.data;
    if (!parseProgram(st.data, prog)) prog = DwProgram{};
    builtin = prog.zones.empty();
    if (builtin) {  // the engine plays one built-in zone when the program has none (dwave_dsp.cpp)
      DwZone z;
      z.path = "builtin:tomlo";
      prog.zones.push_back(z);
    }
  }
  FolioView& v = gView[t.key()];
  v.sel = gl::clampSafe(v.sel, 0, std::max(0, static_cast<int>(prog.zones.size()) - 1));
  ImGui::PushID(kType);
  const dusk::Canvas cv = b2ed::begin(t, width, kW, kH, 40);  // B2: under the plugin header the band is the header's
  const auto& C = cv.c;
  const ImU32 colMaster = C.hot, colDrive = theme::litRole(theme::role::kMute), colMod = theme::litRole(theme::role::kStamp),
              colLfo = theme::litRole(theme::role::kGraph), colDelay = C.hot, colRev = theme::litRole(theme::role::kStamp),
              colCho = theme::litRole(theme::role::kPaint), colQ = C.led;
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  const double tempo = a.doc.song().tempo > 1 ? a.doc.song().tempo : 120.0;
  PluginTarget tt = t;

  // ---- title band: play mode, high quality, automatic glide
  // B2: under the plugin header the switches are on its row (b2ed strip pass) and the band is left out.
  if (b2ed::frame(t)) duskx::titleBand(a, cv, kType, 0, 0, kW, 362);
  if (b2ed::items(t)) {
    if (samplerui::dataToggle(a, cv, "##glauto", 594, 8, 108, 24, "Auto glide",  // K-544: 12 px wider, the whole name
                               prog.glideAuto, colQ,
                              "Automatic glide: notes glide only when they overlap a held note"))
      commitProgram(a, tt, "Folio automatic glide", [](DwProgram& p) { p.glideAuto = !p.glideAuto; });
    if (samplerui::dataToggle(a, cv, "##hq", 710, 8, 64, 24, "HQ", prog.hq, colQ,
                              "High quality: modulation, envelopes and LFOs update every 8 samples instead of every 256"))
      commitProgram(a, tt, "Folio high quality", [](DwProgram& p) { p.hq = !p.hq; });
    static const char* modes[3] = {"Poly", "Mono", "Legato"};
    const int pm = samplerui::dataSeg(a, cv, "##pmode", 782, 8, 186, 24, modes, 3, std::clamp(prog.playMode, 0, 2), C.hot, "Play mode");
    if (pm >= 0) commitProgram(a, tt, "Folio play mode", [pm](DwProgram& p) { p.playMode = pm; });
  }
  if (b2ed::inStrip()) {
    ImGui::PopID();
    return;
  }

  zonesCard(a, t, cv, prog, v, builtin);
  zoneCard(a, cv, prog.zones[static_cast<size_t>(v.sel)], builtin, sr);

  // ---- program: master, glide, drives, mod values (y 358..498)
  {
    const float x = 12, y = 358;
    dusk::card(cv, x, y, 470, 140);
    dusk::cardStripe(cv, x, y, 470, colMaster);
    dusk::cardTitle(cv, x + 10, y + 12, "Program", true, false);
    if (samplerui::dataToggle(a, cv, "##drva", 286, y + 9, 88, 24, "Drive A", prog.driveOn[0], colDrive, "Drive A (soft saturation) on the program output"))
      commitProgram(a, tt, "Folio drive A", [](DwProgram& p) { p.driveOn[0] = !p.driveOn[0]; });
    if (samplerui::dataToggle(a, cv, "##drvb", 382, y + 9, 88, 24, "Drive B", prog.driveOn[1], colDrive, "Drive B (wave folding) on the program output"))
      commitProgram(a, tt, "Folio drive B", [](DwProgram& p) { p.driveOn[1] = !p.driveOn[1]; });
    const float ky = y + 74, step = 56;  // the same row as the LFO knobs beside it
    auto cxAt = [&](int i) { return x + 39.0f + step * static_cast<float>(i); };
    duskx::knobCompact(a, t, cv, DwMaster, cxAt(0), ky, 28, "Master", 54, colMaster, true, false, fmtPct);
    duskx::knobCompact(a, t, cv, DwGlide, cxAt(1), ky, 28, "Glide", 54, colMaster, false, false, [](double q) { return fmtSec(timeOf(q)); });
    duskx::knobCompact(a, t, cv, DwDriveA, cxAt(2), ky, 28, "Drive A", 54, colDrive, false, !prog.driveOn[0], fmtPct);
    duskx::knobCompact(a, t, cv, DwDriveB, cxAt(3), ky, 28, "Drive B", 54, colDrive, false, !prog.driveOn[1], fmtPct);
    for (int k = 0; k < 4; ++k) {
      char lb[8];
      std::snprintf(lb, sizeof lb, "Mod %d", k + 1);
      duskx::knobCompact(a, t, cv, DwModVal1 + k, cxAt(4 + k), ky, 28, lb, 54, colMod, false, false, fmtPct);
    }
    samplerui::line(cv, x + 10, y + 44, 450, "Mod 1 to 4 are sources for the zones' matrix slots", C.textDim, 9.5f);
  }

  // ---- program LFOs (x 490..968, y 358..498)
  {
    const float x = 490, y = 358;
    dusk::card(cv, x, y, 478, 140);
    dusk::cardStripe(cv, x, y, 478, colLfo);
    for (int k = 0; k < 2; ++k) {
      ImGui::PushID(200 + k);
      const float lx = x + 10.0f + 234.0f * static_cast<float>(k), w = 224.0f;
      const DwLfo& L = prog.plfo[k];
      char nm[8];
      std::snprintf(nm, sizeof nm, "LFO %d", k + 1);
      dusk::cardTitle(cv, lx, y + 12, nm, true, false);
      // Wave chooser.
      {
        const int wv = std::clamp(L.wave, 0, 7);
        const bool waveHit = samplerui::actionButton(a, cv, "##wave", lx + 50, y + 9, 106, 24, i18n::tr(kWaveNames[wv]), keycaps::fill(i18n::N_("LFO %s wave: click to choose"), {std::to_string(k + 1)}),  false, 9.6f); gsf::live::item(("lfos/lfo[#lfo:" + std::to_string(k + 1) + "]/wave").c_str()); if (waveHit)
          ImGui::OpenPopup("##wavepop");
        dusk::chevronDown(cv.dl, cv.p(lx + 148, y + 21), cv.d(3.0f), C.textDim);
        if (ImGui::BeginPopup("##wavepop")) {
          for (int i = 0; i < 8; ++i)
            if (ImGui::Selectable(i18n::tr(kWaveNames[i]), i == wv) && i != wv)
              commitProgram(a, tt, "Folio LFO wave", [k, i](DwProgram& p) { p.plfo[k].wave = i; });
          ImGui::EndPopup();
        }
      }
      bool syncHit = false;
      {  // K-482 H1: the name and both sides of the pair under lfos/lfo[#lfo:N]/sync (the sides were one path for both LFOs)
        gsf::live::Scope lfos("lfos"), lfo("lfo", "#lfo:" + std::to_string(k + 1));
        syncHit = samplerui::dataToggle(a, cv, "##sync", lx + w - 60, y + 9, 60, 24, "Sync", L.sync, colLfo, std::string("LFO ") + std::to_string(k + 1) + " tempo sync");
      }
      if (syncHit)
        commitProgram(a, tt, "Folio LFO sync", [k](DwProgram& p) { p.plfo[k].sync = !p.plfo[k].sync; });
      // Curve: two cycles.
      {
        auto [w0, w1] = dusk::well(cv, lx, y + 38, w, 30);
        const float cy = (w0.y + w1.y) * 0.5f, amp = (w1.y - w0.y) * 0.36f;
        dusk::dashedLine(cv.dl, ImVec2(w0.x + cv.d(4.0f), cy), ImVec2(w1.x - cv.d(4.0f), cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
        constexpr int N = 120;
        ImVec2 pts[N + 1];
        const int wv = std::clamp(L.wave, 0, 7);
        for (int i = 0; i <= N; ++i) {
          const double u = 2.0 * i / N, ph = u - std::floor(u);
          double val;
          if (wv >= 6) {  // random steps (a fixed example: the engine draws new values every cycle)
            const int stepI = static_cast<int>(std::floor(u * 4.0));
            static const double ex[9] = {0.4, -0.7, 0.9, -0.2, 0.6, -0.9, 0.1, 0.8, 0.4};
            val = ex[stepI % 9];
            if (wv == 7) {
              const double f = u * 4.0 - std::floor(u * 4.0);
              val = ex[stepI % 9] + (ex[(stepI + 1) % 9] - ex[stepI % 9]) * (0.5 - 0.5 * std::cos(f * kPi));
            }
          } else {
            val = lfoAt(wv, ph);
          }
          pts[i] = ImVec2(w0.x + cv.d(4.0f) + (w1.x - w0.x - cv.d(8.0f)) * static_cast<float>(i) / N, cy - static_cast<float>(val) * amp);
        }
        dusk::glowPoly(cv.dl, pts, N + 1, colLfo, cv.d(1.4f), C.dark);
      }
      const int rate = k == 0 ? DwLfo1Rate : DwLfo2Rate, phase = rate + 1, fade = rate + 2;
      const bool sync = L.sync;
      const auto fmtRate = [sync, tempo](double r) {
        char b[24];
        if (sync) std::snprintf(b, sizeof b, "%d/16", static_cast<int>(std::floor(127.5 * r * r + 1.0)));
        else std::snprintf(b, sizeof b, "%.2f Hz", 20.0 * r * r);
        (void)tempo;
        return std::string(b);
      };
      const float ky = y + 74;
      duskx::knobCompact(a, t, cv, rate, lx + 37, ky, 28, "Rate", 70, colLfo, true, false, fmtRate);
      duskx::knobCompact(a, t, cv, phase, lx + 112, ky, 28, "Phase", 70, colLfo, false, false, [](double p) {
        if (p >= 1.0) return std::string("free");
        return std::to_string(static_cast<int>(std::lround(p * 360.0))) + "\xC2\xB0";
      });
      duskx::knobCompact(a, t, cv, fade, lx + 187, ky, 28, "Fade in", 70, colLfo, false, false, [](double q) { return fmtSec(timeOf(q)); });
      ImGui::PopID();
    }
  }

  // ---- send buses (y 506..632)
  {
    const float y = 506;
    dusk::card(cv, 12, y, 956, 126);
    struct Bus {
      const char* title;
      ImU32 col;
      int first;
      const char* names[4];
    } buses[3] = {{"Delay", colDelay, DwDelayTime, {"Time", "Feedback", "Low cut", "High cut"}},
                  {"Plate reverb", colRev, DwRevRoom, {"Room", "Damping", "Diffusion", "Decay"}},
                  {"Chorus", colCho, DwChoDelay, {"Delay", "Depth", "Rate", "Feedback"}}};
    for (int b = 0; b < 3; ++b) {
      ImGui::PushID(300 + b);
      const float bx = 22.0f + 314.0f * static_cast<float>(b), bw = 304.0f;
      const Bus& B = buses[b];
      dusk::subCard(cv, bx, y + 10, bw, 106, B.col);
      const bool on = b == 0 ? prog.delayOn : b == 1 ? prog.revOn : prog.choOn;
      bool onHit = false;
      {  // K-482 H1: the name and both sides of the pair under buses/bus[#bus:N]/enable (one path per bus, not one for all)
        gsf::live::Scope buses("buses"), bus("bus", "#bus:" + std::to_string(b + 1));
        onHit = samplerui::dataToggle(a, cv, "##enable", bx + 8, y + 18, 120, 24, B.title, on, B.col, std::string(B.title) + " send bus");
      }
      if (onHit)
        commitProgram(a, tt, "Folio send bus", [b](DwProgram& p) {
          bool& f = b == 0 ? p.delayOn : b == 1 ? p.revOn : p.choOn;
          f = !f;
        });
      if (b == 0) {
        const bool ppHit = samplerui::dataToggle(a, cv, "##pp", bx + 136, y + 18, 100, 24, "Ping-pong", prog.pingPong, B.col, "Delay ping-pong: the echoes alternate left and right"); gsf::live::item("pingPong"); if (ppHit)
          commitProgram(a, tt, "Folio delay ping-pong", [](DwProgram& p) { p.pingPong = !p.pingPong; });
      }
      std::function<std::string(double)> fmts[4];
      if (b == 0) {
        fmts[0] = [tempo](double q) {
          char s[24];
          const double beats = q;
          std::snprintf(s, sizeof s, "%.0f ms", std::max(0.001, beats * 60.0 / tempo) * 1000.0);
          return std::string(s);
        };
        fmts[1] = fmtPct;
        fmts[2] = [](double q) { return fmtHz(frq(q)); };
        fmts[3] = fmts[2];
      } else if (b == 1) {
        for (auto& f : fmts) f = fmtPct;
      } else {
        fmts[0] = [](double q) {
          char s[24];
          std::snprintf(s, sizeof s, "%.1f ms", 47.9 * q * q + 0.1);
          return std::string(s);
        };
        fmts[1] = [](double q) {
          char s[24];
          std::snprintf(s, sizeof s, "%.1f ms", 24.0 * q * q);
          return std::string(s);
        };
        fmts[2] = [](double q) {
          char s[24];
          std::snprintf(s, sizeof s, "%.2f Hz", 20.0 * q * q);
          return std::string(s);
        };
        fmts[3] = fmtPct;
      }
      for (int k = 0; k < 4; ++k)
        duskx::knobCompact(a, t, cv, B.first + k, bx + 41.0f + 74.0f * static_cast<float>(k), y + 50, 28, B.names[k], 70, B.col, k == 0, !on, fmts[k]);
      ImGui::PopID();
    }
  }

  dusk::end(cv);
  ImGui::PopID();
}

// B2: the band's switches (auto glide, high quality, play mode) on the plugin header row (b2ed strip pass).
const pui::HeaderPartsReg kHdrFolio(kType, b2ed::stripParts<drawWaveProgramEditor, 606, 968, 20>);

}  // namespace gl::packs::samplers
