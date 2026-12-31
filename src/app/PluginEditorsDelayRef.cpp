// Gridline — Tracer (gl.delay) editor, c080 "Echo stage": the two controls that define a delay (Time,
// Feedback) as a matching pair of hero cards with the echoes they make drawn between them; four
// character cards (Modulation, Diffusion, Drive, Lo-fi) on one knob baseline; a slim Mix strip.
//
// K-261: one view for every engine. A state keeps the engine it was saved with (core/TracerView.h):
// every control binds to the parameter that engine plays for its job; the controls it has no use for
// are dimmed and take no input; the stereo reference engine binds its own normalised controls.
// The echo picture is the engine's own response to one hit (core/TracerEcho.h), rendered by a
// private instance on the UI thread with a per-frame cost cap; the live instance is never touched.
#include "../core/DelayCurves.h"
#include "../core/TimeKnob.h"
#include "../core/TracerEcho.h"
#include "../core/TracerView.h"
#include <map>
#include <memory>
#include <vector>

#include "../core/I18n.h"
#include "../engine/Delay3Ref.h"
#include "../engine/Dsp.h"
#include "../engine/GraphModels.h"
#include "../packs/synths/synths_dusk_ui.h"
#include "DuskGridUi.h"
#include "HeaderPartsTable.h"
#include "PluginEditorsCommon.h"
#include "../core/ClampSafe.h"

namespace gl {

using namespace pp;

namespace {

using namespace ed;
namespace lg = dusk::lg;
using dusk::Canvas;

// Musical divisions of the time menu (ticks of 1/192 beat).
struct Division {
  const char* name;
  int ticks;
};
const Division kDivisions[] = {{"1/64", 12},        {"1/32", 24},       {"1/16", 48},        {"1/8", 96},        {"1/4", 192},
                               {"1/2", 384},        {i18n::N_("1/16 dotted"), 72}, {i18n::N_("1/8 dotted"), 144}, {i18n::N_("1/4 dotted"), 288}, {i18n::N_("1/2 dotted"), 576},
                               {i18n::N_("1/16 triplet"), 32}, {i18n::N_("1/8 triplet"), 64}, {i18n::N_("1/4 triplet"), 128}, {i18n::N_("1/2 triplet"), 256}, {i18n::N_("1 bar"), 768}};

// ---- the parameter each control edits on this state's engine ----
struct Bind {
  int engine = 1;
  bool raw = false;  // engine 3: normalised controls
  int input = 0, sync = 0, keep = 0, timeP = 0, smooth = 0, timeR = 0, type = 0, spread = 0, fb = 0, cutoff = 0, res = 0, filter = 0, rate = 0, bits = 0,
      wet = 0, tone = 0, dry = 0, modRate = 0, modTime = 0, modCut = 0, difLevel = 0, difSpread = 0, distType = 0, thresh = 0, hard = 0, sym = 0;
  // dimmed: the engine has no use for the control
  bool dInput = false, dSync = false, dSmooth = false, dSpread = false, dRes = false, dFilter = false, dLofi = false, dWet = false, dMod = false,
       dRest = false;
  const char* const* typeLabels = nullptr;
  int typeN = 4;
  const char* const* filterLabels = nullptr;
  int filterN = 4;
  const char* const* distLabels = nullptr;
  int distN = 3;
  bool isSync = true;
  bool menu = false;  // the divisions menu applies
  bool anyDead() const { return dInput || dSync || dSmooth || dSpread || dRes || dFilter || dLofi || dWet || dMod || dRest; }
};

Bind bind(const PluginState& st) {
  Bind b;
  b.engine = tracer::engineOf(val(st, DlyModel, 1));
  static const char* types3[4] = {i18n::N_("Fake st."), i18n::N_("Stereo"), i18n::N_("Ping-pong"), i18n::N_("Off")};
  static const char* types0[5] = {i18n::N_("Normal"), i18n::N_("Ping-pong"), C_("flip", "Invert"), i18n::N_("Mono"), i18n::N_("Off")};
  static const char* types2[3] = {i18n::N_("Normal"), i18n::N_("Swap"), i18n::N_("Ping-pong")};
  static const char* filt[4] = {"LP", "HP", "BP", i18n::N_("Off")};
  static const char* filt0[5] = {i18n::N_("Soft"), "LP", "HP", "BP", i18n::N_("Off")};
  static const char* dist3[3] = {i18n::N_("Off"), i18n::N_("Limit"), i18n::N_("Sat")};
  static const char* dist2[2] = {i18n::N_("Limit"), i18n::N_("Sat")};
  if (b.engine == 3) {
    b.raw = true;
    auto R = [](int k) { return DlyD3Raw0 + k; };
    b.input = R(d3ref::PInWet), b.sync = R(d3ref::PSync), b.keep = R(d3ref::PKeepPitch), b.timeP = R(d3ref::PTime), b.smooth = R(d3ref::PSmooth);
    b.timeR = R(d3ref::POffset), b.type = R(d3ref::PType), b.spread = R(d3ref::PSpread), b.fb = R(d3ref::PFeedback), b.cutoff = R(d3ref::PCutoff);
    b.res = R(d3ref::PRes), b.filter = R(d3ref::PFilter), b.rate = R(d3ref::PRate), b.bits = R(d3ref::PBits), b.wet = R(d3ref::POutWet);
    b.tone = R(d3ref::PTone), b.dry = R(d3ref::PDry), b.modRate = R(d3ref::PModRate), b.modTime = R(d3ref::PModTime), b.modCut = R(d3ref::PModCut);
    b.difLevel = R(d3ref::PDifLevel), b.difSpread = R(d3ref::PDifSpread), b.distType = R(d3ref::PDistType), b.thresh = R(d3ref::PThresh);
    b.hard = R(d3ref::PHard), b.sym = R(d3ref::PSym);
    b.typeLabels = types3, b.filterLabels = filt, b.distLabels = dist2, b.distN = 2;
    b.isSync = val(st, b.sync) >= 0.5f;
    return b;
  }
  auto P = [&](int ref) { return tracer::control(b.engine, ref); };
  auto B = [&](int ref) { return P(ref) >= 0 ? P(ref) : ref; };
  b.input = B(DlyInput), b.dInput = P(DlyInput) < 0;
  b.sync = DlySync, b.keep = DlyKeepPitch, b.dSync = P(DlySync) < 0;
  b.isSync = b.engine == 2 || bval(st, DlySync, true);
  b.timeP = b.isSync ? P(DlyTicks) : DlyTimeMs;
  b.menu = b.isSync && b.timeP == DlyTicks;
  b.smooth = DlyTimeSmooth, b.dSmooth = P(DlyTimeSmooth) < 0;
  b.timeR = B(DlyTimeR);
  b.type = B(DlyType3), b.typeLabels = b.engine == 0 ? types0 : b.engine == 2 ? types2 : types3, b.typeN = b.engine == 0 ? 5 : b.engine == 2 ? 3 : 4;
  b.spread = B(DlySpread3), b.dSpread = P(DlySpread3) < 0;
  b.fb = B(DlyFeedback);
  b.cutoff = B(DlyCutoff3);
  b.res = DlyResonance, b.dRes = P(DlyResonance) < 0;
  b.filter = B(DlyFilter3), b.dFilter = P(DlyFilter3) < 0, b.filterLabels = b.engine == 0 ? filt0 : filt, b.filterN = b.engine == 0 ? 5 : 4;
  b.rate = B(DlyRate3), b.bits = DlyBits, b.dLofi = P(DlyRate3) < 0;
  b.wet = DlyWet, b.dWet = P(DlyWet) < 0;
  b.tone = B(DlyTone), b.dry = B(DlyDry);
  b.modRate = B(DlyModRate3), b.modTime = DlyModDepth, b.modCut = DlyModCutoff, b.dMod = P(DlyModRate3) < 0;
  b.difLevel = DlyDiffusion, b.difSpread = DlyDiffSpread, b.distType = DlyDistType, b.thresh = DlyDistThresh, b.hard = DlyDistHardness;
  b.sym = DlyDistSymmetry, b.dRest = P(DlyDiffusion) < 0;
  b.distLabels = dist3, b.distN = 3;
  return b;
}

std::string timeText(const PluginState& st, const Bind& b) {
  char buf[32];
  if (b.raw) {
    const double v = val(st, b.timeP);
    if (b.isSync) {
      const int ticks = static_cast<int>(v * 767 + 0.5) + 1;
      std::snprintf(buf, sizeof buf, "%d:%02d", ticks / 48, ticks % 48);
    } else {
      std::snprintf(buf, sizeof buf, "%.0f ms", d3ref::freeTimeSec(v) * 1000);
    }
    return buf;
  }
  if (const auto tk = timeknob::forParam("gl.delay", b.timeP)) return timeknob::readout(*tk, val(st, b.timeP, b.isSync ? 192 : 300), 0, true);
  if (b.timeP == DlyTime)  // the first engine: a note-value choice
    return timeknob::noteName(static_cast<int>(std::lround(pp::kDelayBeats[std::clamp(ival(st, DlyTime, 3), 0, pp::kDelayBeatCount - 1)] * 192)), true);
  return "";
}
std::string fbText(const PluginState& st, const Bind& b) {
  char buf[24];
  std::snprintf(buf, sizeof buf, "%.0f %%", val(st, b.fb, 0.625f) * (b.raw ? 125 : 100));
  return buf;
}
bool filterOff(const PluginState& st, const Bind& b) {
  const int m = b.raw ? static_cast<int>(val(st, b.filter) * 3 + 0.5) : ival(st, b.filter);
  return (b.engine != 0 && m == 3) || (b.engine == 0 && m == 4);
}
std::string cutText(const PluginState& st, const Bind& b, double v) {
  char buf[24];
  if (filterOff(st, b)) return "off";
  if (b.raw || b.engine == 2) std::snprintf(buf, sizeof buf, "%.0f %%", v * 100);
  else if (v >= 1000) std::snprintf(buf, sizeof buf, "%.1f kHz", v / 1000);
  else std::snprintf(buf, sizeof buf, "%.0f Hz", v);
  return buf;
}

// ---- the echo picture ----
std::map<uint64_t, std::unique_ptr<tracer::EchoPicture>> echoPictures;

const tracer::EchoShape& echoOf(App& a, const PluginTarget& t, const PluginState& st) {
  std::unique_ptr<tracer::EchoPicture>& p = echoPictures[t.key()];
  if (!p) p = std::make_unique<tracer::EchoPicture>();
  p->update(st, a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0, a.doc.song().tempo);
  return p->shown();
}

// The echo picture in a well: L above the centre line, R below, a beat grid, each echo's peak and the
// decay as a dashed line joining them.
void echoView(App& a, const Canvas& cv, float x, float y, float w, float h, const Bind& b, const tracer::EchoShape& e, ImU32 col, ImU32 colR) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  lg::geo("display", "echoes", x, y, w, h);
  const float pw = p1.x - p0.x, ph = p1.y - p0.y;
  const float mid = (p0.y + p1.y) * 0.5f;
  const float lane = ph * 0.5f - cv.d(16.0f);  // room for the beat labels at the bottom
  const float axisY = mid - cv.d(6.0f);
  const float gx0 = p0.x + cv.d(26.0f), gw = pw - cv.d(36.0f);
  cv.dl->PushClipRect(p0, p1, true);
  ImGui::PushFont(app().fontMono, cv.font(10.5f));
  if (e.valid && e.span > 0) {
    const double beat = 60.0 / std::max(20.0, e.tempo);
    double step = beat;
    while (e.span / step > 16) step *= 2;
    while (e.span / step < 3 && step > beat / 8) step *= 0.5;
    int k = 0;
    for (double tt = 0; tt <= e.span + 1e-9; tt += step, ++k) {
      const float gx = gx0 + static_cast<float>(tt / e.span) * gw;
      cv.dl->AddLine(ImVec2(gx, p0.y + cv.d(4.0f)), ImVec2(gx, p1.y - cv.d(18.0f)), k == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
      if (k == 0) continue;
      char buf[24];
      const double beats = tt / beat;
      if (b.isSync) std::snprintf(buf, sizeof buf, std::fabs(beats - std::round(beats)) < 1e-6 ? "%.0f" : "%.2g", beats);
      else std::snprintf(buf, sizeof buf, "%.0f ms", tt * 1000);
      const ImVec2 ts = ImGui::CalcTextSize(buf);
      if (gx + ts.x * 0.5f < p1.x - cv.d(4.0f)) cv.dl->AddText(ImVec2(std::round(gx - ts.x * 0.5f), p1.y - cv.d(15.0f)), cv.c.textFaint, buf);
    }
  }
  cv.dl->AddLine(ImVec2(p0.x + cv.d(4.0f), axisY), ImVec2(p1.x - cv.d(4.0f), axisY), cv.c.gridLine, 1.0f);
  const size_t n = e.l.size();
  auto hOf = [&](float v) { return v > 1e-6f ? std::clamp((20 * std::log10(v) + 48.0f) / 48.0f, 0.0f, 1.08f) : 0.0f; };
  if (e.valid && n > 0) {
    const int cols = std::max(8, static_cast<int>(gw / std::max(1.0f, cv.d(2.0f))));
    static std::vector<ImVec2> up, dn;  // UI thread only; reused frame to frame
    up.clear(), dn.clear();
    for (int c = 0; c < cols; ++c) {
      const size_t i0 = std::min(n, static_cast<size_t>(static_cast<double>(c) / cols * e.span * e.sr));
      const size_t i1 = std::min(n, static_cast<size_t>(static_cast<double>(c + 1) / cols * e.span * e.sr) + 1);
      float ml = 0, mr = 0;
      for (size_t i = i0; i < i1; ++i) ml = std::max(ml, e.l[i]), mr = std::max(mr, e.r[i]);
      const float gx = gx0 + (c + 0.5f) / cols * gw;
      up.push_back(ImVec2(gx, axisY - hOf(ml) * lane));
      dn.push_back(ImVec2(gx, axisY + hOf(mr) * (lane - cv.d(6.0f))));
    }
    dusk::fillUnder(cv.dl, up.data(), static_cast<int>(up.size()), axisY, col, cv.c.dark ? 0.55f : 0.45f, 0.10f, axisY - lane);
    dusk::fillUnder(cv.dl, dn.data(), static_cast<int>(dn.size()), axisY, colR, cv.c.dark ? 0.50f : 0.40f, 0.10f, axisY + lane);
    dusk::glowPoly(cv.dl, up.data(), static_cast<int>(up.size()), col, 1.4f, cv.c.dark);
    dusk::glowPoly(cv.dl, dn.data(), static_cast<int>(dn.size()), colR, 1.4f, cv.c.dark);
    // each echo's peak (the engine's own output around every multiple of the first echo), joined by a
    // dashed line: the feedback's decay
    if (e.tap > 0) {
      for (int ch = 0; ch < 2; ++ch) {
        const std::vector<float>& v = ch == 0 ? e.l : e.r;
        ImVec2 pts[16];
        int np = 0;
        for (int m = 1; m * e.tap < e.span && np < 16; ++m) {
          const size_t c0 = std::min(n, static_cast<size_t>((m - 0.35) * e.tap * e.sr)), c1 = std::min(n, static_cast<size_t>((m + 0.35) * e.tap * e.sr));
          float best = 0;
          size_t at = c0;
          for (size_t i = c0; i < c1; ++i)
            if (v[i] > best) best = v[i], at = i;
          if (hOf(best) <= 0.02f) continue;
          const float gx = gx0 + static_cast<float>(static_cast<double>(at) / e.sr / e.span) * gw;
          pts[np++] = ImVec2(gx, ch == 0 ? axisY - hOf(best) * lane : axisY + hOf(best) * (lane - cv.d(6.0f)));
        }
        const ImU32 cc = ch == 0 ? col : colR;
        for (int i = 0; i + 1 < np; ++i) dusk::dashedLine(cv.dl, pts[i], pts[i + 1], theme::withAlpha(cc, 0.55f), cv.d(3.0f), cv.d(3.0f), 1.0f);
        for (int i = 0; i < np; ++i) dusk::glowDot(cv.dl, pts[i], cv.d(2.6f), cc, cv.c.dark);
      }
    }
  }
  // lane names in the gutter
  cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), axisY - lane * 0.5f - cv.d(7.0f)), col, "L");
  cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), axisY + lane * 0.5f - cv.d(7.0f)), colR, "R");
  if (b.isSync) {
    const char* unit = i18n::tr("beats");
    const ImVec2 ts = ImGui::CalcTextSize(unit), at(p1.x - cv.d(8.0f) - ts.x, p0.y + cv.d(5.0f));
    // K-539: on the well's ground (a beat line or an echo's stem ran through the word)
    cv.dl->AddRectFilled(ImVec2(at.x - cv.d(3.0f), at.y - cv.d(1.0f)), ImVec2(at.x + ts.x + cv.d(3.0f), at.y + ts.y + cv.d(1.0f)), theme::withAlpha(cv.c.wellBg, 0.94f), cv.d(2.0f));
    cv.dl->AddText(at, cv.c.textFaint, unit);
  }
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##trecho", ImVec2(pw, ph));
  if (ImGui::IsItemHovered()) a.setHint(i18n::tr("The echoes this Tracer makes from one hit, computed by its own engine: left above, right below"));
}

// The loop distortion's transfer curve (the engine's own law).
void distCurve(const Canvas& cv, float x, float y, float w, float h, const PluginState& st, const Bind& b, ImU32 col) {
  std::function<double(double)> f;
  bool off = false;
  if (b.raw) {
    const int type = static_cast<int>(val(st, b.distType) + 0.5);
    const double thr = val(st, b.thresh), hard = val(st, b.hard), sym = val(st, b.sym);
    f = [=](double x) { return graphmodel::delay3Transfer(type, thr, hard, sym, x); };
  } else {
    const int type = ival(st, DlyDistType);
    off = type == 0;
    const double thrN = std::clamp(val(st, DlyDistThresh) / -28.5, 0.0, 1.0);
    const double T = dsp::dbToGain(dly::distThreshDb(thrN)), makeup = dly::distMakeup(thrN);
    const double hard = val(st, DlyDistHardness), sym = val(st, DlyDistSymmetry);
    f = [=](double x) {
      if (type == 1) return gl::clampSafe(x, -T * makeup, T * makeup);
      if (type == 2) {
        double top = T * (x >= 0 ? 1 + sym : 1 - sym), ax = std::fabs(x), lin = hard * top, kk = std::max(1e-11, (1 - hard) * top);
        double yy = ax <= lin ? ax : (ax < lin + 2 * kk ? ax - (ax - lin) * (ax - lin) / (4 * kk) : lin + kk);
        return (x < 0 ? -yy : yy) * makeup;
      }
      return x;
    };
  }
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  lg::geo("display", "curve", x, y, w, h);
  const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
  const float hw = (p1.x - p0.x) * 0.5f - cv.d(5.0f), hh = (p1.y - p0.y) * 0.5f - cv.d(5.0f);
  cv.dl->AddLine(ImVec2(p0.x + 3, c.y), ImVec2(p1.x - 3, c.y), cv.c.gridLine);
  cv.dl->AddLine(ImVec2(c.x, p0.y + 3), ImVec2(c.x, p1.y - 3), cv.c.gridLine);
  constexpr int kPts = 65;
  ImVec2 pts[kPts];
  float ys[kPts], peak = 0;
  for (int i = 0; i < kPts; ++i) {
    ys[i] = static_cast<float>(f((i / (kPts - 1.0) * 2 - 1) * 1.5));
    peak = std::max(peak, std::fabs(ys[i]));
  }
  const float sc = std::max(0.25f, peak * 1.12f);
  for (int i = 0; i < kPts; ++i) pts[i] = ImVec2(c.x + hw * (i / (kPts - 1.0f) * 2 - 1), c.y - hh * std::clamp(ys[i] / sc, -1.0f, 1.0f));
  dusk::glowPoly(cv.dl, pts, kPts, off ? cv.c.textFaint : col, 1.6f, cv.c.dark);
}

// The time field: the readout, and the divisions menu (its chevron) when it applies.
void timeField(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, const Bind& b, float x, float y, float w, ImU32 col) {
  const std::string tt = timeText(st, b);
  if (lg::field(cv, "##trtime", x, y, w, lg::kCtl, tt.c_str(), b.menu, col, b.menu ? "Set the time to a musical division" : nullptr) && b.menu)
    ImGui::OpenPopup("##trdivs");
  if (ImGui::BeginPopup("##trdivs")) {
    const int cur = ival(st, DlyTicks, 192);
    for (const Division& d : kDivisions)
      if (ImGui::MenuItem(i18n::tr(d.name), nullptr, d.ticks == cur)) a.doc.setParam(t.pid(DlyTicks), d.ticks, false);
    ImGui::EndPopup();
  }
}

// The feedback filter's mode: one joined switch of two rows, as tall as Tempo sync and Keep pitch beside each other's
// rows (K-536: it was four separate raised buttons).
void filterRows(App& a, const PluginTarget& t, const Canvas& cv, const Bind& b, float x, float y, float w, ImU32 tint) {
  const int n = b.filterN, perRow = (n + 1) / 2;
  constexpr float kBlockH = 2 * lg::kCtl + 6;
  dusk::segTrack(cv, cv.p(x, y), cv.p(x + w, y + kBlockH));
  const int cur = lg::choiceOf(a, t, b.filter, n, b.raw);
  ImGui::PushID("##trfilter");
  if (b.dFilter) ImGui::BeginDisabled();
  for (int row = 0; row < 2; ++row) {
    const int i0 = row * perRow, cnt = std::min(perRow, n - i0);
    const float cw = w / static_cast<float>(cnt), ry = y + static_cast<float>(row) * kBlockH * 0.5f;
    const ImVec2 rowBox[2] = {cv.p(x, ry), cv.p(x + w, ry + kBlockH * 0.5f)};
    for (int i = 0; i < cnt; ++i)
      lg::segment(a, t, cv, b.filter, i0 + i, n, cur, x + cw * static_cast<float>(i), ry, cw, kBlockH * 0.5f, b.filterLabels[i0 + i], b.raw, tint, "filter",
                  lg::kFBody, rowBox, nullptr, i, cnt);
  }
  if (b.dFilter) ImGui::EndDisabled();
  ImGui::PopID();
  if (b.dFilter) lg::dimCover(cv, x, y, w, kBlockH);
}

struct Tints {
  ImU32 time, loop, character, mix, echoL, echoR;
};
Tints tints() {
  Tints k;
  k.time = theme::litRole(theme::role::kDraw);
  k.loop = theme::litRole(theme::role::kGraph);
  k.character = theme::litRole(theme::role::kStamp);
  k.mix = theme::litRole(theme::role::kPlay);
  k.echoL = k.loop;
  k.echoR = theme::litRole(theme::role::kPaint);
  return k;
}

const char* engineNote(int engine) {
  switch (engine) {
    case 0: return i18n::N_("Plays the first Tracer engine: dimmed controls are not part of it");
    case 2: return i18n::N_("Plays the classic tempo delay: dimmed controls are not part of it");
    case 3: return i18n::N_("Plays the stereo reference engine");
    default: return "";
  }
}

constexpr float kW = 960;
std::map<uint64_t, float> heights;

// The editor: title row, Time | Echoes | Feedback, the character cards, the Mix strip. Returns its height.
float layout(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, const Bind& b) {
  const Tints k = tints();
  const tracer::EchoShape& e = echoOf(a, t, st);
  // B2: under the plugin header the engine note is on the header row (delayHeader) and the band is left out.
  if (!pui::headerDrawn(t)) {
    packs::synths::duskx::titleBand(a, cv, "gl.delay", 6, 0, cv.w - 12, 440);
    if (const char* n = engineNote(b.engine); *n) lg::textRight(cv, a.fontRegular, lg::kFBody, cv.w - lg::kM, 14, cv.c.textDim, i18n::tr(n));
  }
  const float M = lg::kM, G = lg::kGap, P = lg::kPad, C = lg::kCtl;
  const float y1 = 46, h1 = 192;
  const float sideW = 262;
  const float ky = y1 + 38;               // first control row
  const float fieldY = ky + 116;          // the value fields and the stereo row: one bottom line
  const float rowY2 = ky + 2 * C + 16;    // the small knobs beside the wheels
  // TIME
  {
    const float x = M;
    lg::card(cv, "time", x, y1, sideW, h1, C_("duration", "Time"), k.time, b.isSync ? i18n::tr("synced") : i18n::tr("free"));
    lg::knob(a, t, cv, b.timeP, x + P + 55, ky, 90, "Delay time", 110, k.time, [](double) { return std::string(); });
    timeField(a, t, cv, st, b, x + P, fieldY, 110, k.time);
    const float rx = x + P + 120, rw = sideW - 2 * P - 120;
    dusk::OnOffBlock column(rx, rw, {"Tempo sync", "Keep pitch"});  // K-545: one pair width down the column
    column.even();  // also where only one of the names needs the compact pair (Spanish)
    lg::toggle(a, t, cv, b.sync, rx, ky, rw, C, "Tempo sync", k.time, b.dSync);
    lg::toggle(a, t, cv, b.keep, rx, ky + C + 6, rw, C, "Keep pitch", k.time, b.dSync);
    lg::knob(a, t, cv, b.smooth, rx + rw * 0.25f, rowY2, 40, C_("smoothing", "Smooth"), rw * 0.5f, k.time, {}, b.dSmooth);
    lg::knob(a, t, cv, b.timeR, rx + rw * 0.75f, rowY2, 40, "R/L offset", rw * 0.5f, k.time);
  }
  // FEEDBACK
  {
    const float x = cv.w - M - sideW;
    lg::card(cv, "feedback", x, y1, sideW, h1, "Feedback", k.loop, filterOff(st, b) ? i18n::tr("filter off") : i18n::tr("filtered"));
    lg::knob(a, t, cv, b.fb, x + P + 55, ky, 90, "Feedback", 110, k.loop, [](double) { return std::string(); });
    const std::string ft = fbText(st, b);
    lg::field(cv, "##trfb", x + P, fieldY, 110, C, ft.c_str(), false, k.loop);
    const float rx = x + P + 120, rw = sideW - 2 * P - 120;
    filterRows(a, t, cv, b, rx, ky, rw, k.loop);
    lg::knob(a, t, cv, b.cutoff, rx + rw * 0.25f, rowY2, 40, "Cutoff", rw * 0.5f, k.loop, [&](double v) { return cutText(st, b, v); });
    lg::knob(a, t, cv, b.res, rx + rw * 0.75f, rowY2, 40, "Resonance", rw * 0.5f, k.loop, {}, b.dRes);
  }
  // ECHOES (centre)
  {
    const float x = M + sideW + G, w = cv.w - 2 * (M + sideW + G);
    const std::string note = tracer::echoNote(e, timeText(st, b));
    lg::card(cv, "echoes", x, y1, w, h1, C_("card title", "Echoes"), k.loop, note.c_str());
    echoView(a, cv, x + P, ky, w - 2 * P, fieldY - 10 - ky, b, e, k.echoL, k.echoR);
    const float sw = 236;
    lg::seg(a, t, cv, b.type, x + P, fieldY, sw, C, b.typeLabels, b.typeN, b.raw, k.loop, false, "stereo");
    lg::valueBar(a, t, cv, b.spread, x + P + sw + 8, fieldY, w - 2 * P - sw - 8, C, "Spread", k.loop, {}, b.dSpread);
  }
  // ROW 2: character cards on one knob baseline
  const float y2 = y1 + h1 + G, h2 = 124, ky2 = y2 + lg::kTitleH;
  {
    const float cell = 70;
    float x = M;
    const float wMod = 3 * cell + 2 * P, wDif = 2 * cell + 2 * P, wLo = 2 * cell + 2 * P;
    const float wDist = cv.w - 2 * M - wMod - wDif - wLo - 3 * G;
    lg::card(cv, "mod", x, y2, wMod, h2, "Modulation", k.character);
    lg::knob(a, t, cv, b.modRate, x + P + cell * 0.5f, ky2, 44, "Rate", cell, k.character, {}, b.dMod);
    lg::knob(a, t, cv, b.modTime, x + P + cell * 1.5f, ky2, 44, C_("duration", "Time"), cell, k.character, {}, b.dMod);
    lg::knob(a, t, cv, b.modCut, x + P + cell * 2.5f, ky2, 44, "Cutoff", cell, k.character, {}, b.dMod, "Mod cutoff");
    x += wMod + G;
    lg::card(cv, "diff", x, y2, wDif, h2, "Diffusion", k.character);
    lg::knob(a, t, cv, b.difLevel, x + P + cell * 0.5f, ky2, 44, "Level", cell, k.character, {}, b.dRest);
    lg::knob(a, t, cv, b.difSpread, x + P + cell * 1.5f, ky2, 44, "Spread", cell, k.character, {}, b.dRest, "Diffusion spread");
    x += wDif + G;
    lg::card(cv, "drive", x, y2, wDist, h2, "Drive", k.character);
    {
      const float segW = 60.0f * b.distN;  // the type switch in the card's title row (26 px, centred on the title)
      lg::seg(a, t, cv, b.distType, x + wDist - P - segW, y2 + 4, segW, C, b.distLabels, b.distN, b.raw, k.character, b.dRest, "drive");
    }
    lg::knob(a, t, cv, b.thresh, x + P + cell * 0.5f, ky2, 44, "Threshold", cell, k.character, {}, b.dRest);
    lg::knob(a, t, cv, b.hard, x + P + cell * 1.5f, ky2, 44, "Hardness", cell, k.character, {}, b.dRest);
    lg::knob(a, t, cv, b.sym, x + P + cell * 2.5f, ky2, 44, "Symmetry", cell, k.character, {}, b.dRest);
    distCurve(cv, x + P + 3 * cell + 8, ky2, wDist - 2 * P - 3 * cell - 8, 78, st, b, k.character);
    if (b.dRest) lg::dimCover(cv, x + P + 3 * cell + 8, ky2, wDist - 2 * P - 3 * cell - 8, 78);
    x += wDist + G;
    lg::card(cv, "lofi", x, y2, wLo, h2, "Lo-fi", k.character);
    lg::knob(a, t, cv, b.rate, x + P + cell * 0.5f, ky2, 44, "Rate", cell, k.character, {}, b.dLofi, "Lo-fi rate");
    lg::knob(a, t, cv, b.bits, x + P + cell * 1.5f, ky2, 44, "Bits", cell, k.character, {}, b.dLofi);
  }
  // ROW 3: mix
  const float y3 = y2 + h2 + G, h3 = 46;
  {
    lg::card(cv, "mix", M, y3, cv.w - 2 * M, h3);
    lg::rowCaption(cv, M + P, y3 + 10, C, "Mix", k.mix);
    const float x0 = M + 96, w = cv.w - M - P - x0, bw = (w - 3 * 8) / 4;
    lg::valueBar(a, t, cv, b.input, x0, y3 + 10, bw, C, "Input", k.mix, {}, b.dInput);
    lg::valueBar(a, t, cv, b.dry, x0 + (bw + 8), y3 + 10, bw, C, "Dry", k.mix);
    lg::valueBar(a, t, cv, b.wet, x0 + 2 * (bw + 8), y3 + 10, bw, C, "Wet", k.mix, {}, b.dWet);
    lg::valueBar(a, t, cv, b.tone, x0 + 3 * (bw + 8), y3 + 10, bw, C, b.engine == 2 ? "Pan" : "Tone", k.mix);
  }
  return y3 + h3 + M;
}

// B2: the engine note (a saved older engine plays: why controls are dimmed) on the plugin header row; nothing
// when the current engine plays.
pui::HeaderParts delayHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return p;
  const char* n = engineNote(bind(*sp).engine);
  if (!*n) return p;
  p.switchesW = std::ceil(ImGui::CalcTextSize(i18n::tr(n)).x);
  p.switches = [](App& a2, const PluginTarget& t2) {
    const PluginState* sp2 = t2.state(a2.doc.song());
    const char* n2 = sp2 ? engineNote(bind(*sp2).engine) : "";
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const char* txt = i18n::tr(n2);
    ImGui::GetWindowDrawList()->AddText(ImVec2(at.x, theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), at.y, 22.0f)), theme::pal().textDim, txt);
    ImGui::Dummy(ImVec2(std::ceil(ImGui::CalcTextSize(txt).x), 22.0f));
  };
  return p;
}
constexpr pui::HeaderPartsEntry kHeaderParts[] = {
    {"gl.delay", delayHeader},
};

}  // namespace

pui::HeaderPartsFn delayHeaderParts(const std::string& type) { return pui::findParts(kHeaderParts, type); }

void editorDelayRef(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const Bind b = bind(st);
  float& h = heights[t.key()];
  if (h <= 0) h = 442;
  Canvas cv = dusk::begin(width, kW, h, pui::headerDrawn(t) ? 38.0f : -1.0f);  // B2: the band is the header's
  lg::traceCanvas(cv);
  const float used = layout(a, t, cv, st, b);
  if (std::fabs(used - h) > 0.5f) h = used;  // the next frame sizes the canvas to the layout
  // K-261: a hint over the dimmed controls says why they are dimmed.
  if (b.anyDead() && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(cv.p(0, 0), cv.p(cv.w, cv.h)) &&
      !ImGui::IsAnyItemHovered())
    a.setHint(b.engine == 2 ? i18n::tr("This Tracer plays the classic tempo delay it was saved with: the dimmed controls are not part of it")
                            : i18n::tr("This Tracer plays the first Tracer engine it was saved with: the dimmed controls are not part of it"));
  dusk::end(cv);
}

}  // namespace gl
