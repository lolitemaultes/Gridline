// Gridline — "spacefx" pack: Multi Delay editor (gl.multidelay), 960 x 484 design.
//   title band (wordmark, tagline; delay model on the right);
//   globals: the eight tap buttons with their on lamps (right-click a tap: solo), oversampling and zero time
//     (reference) or tempo sync (legacy), input, feedback scale, dry and wet;
//   the selected tap in six cards on one row grid: Input, Input filter, Feedback, Feedback filter, Grain, Output;
//     the filter cards draw the filter's real response (the engine's biquad cascade, or the legacy state variable filter);
//   the echo timeline of every tap (stems at e x time with gain fb^(e-1), panned as the engine pans them; drag a tap's
//     handle: time sideways, output level up or down) and the tap's character (modulation, diffusion).
// Row grid: cards 8 px apart; in a tap card the switch row sits at +28, the first knob or display row at +58, the
// second at +120; every knob row is spread evenly across its card.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "../../core/KeyCaps.h"  // K-475
#include "../../core/TimeKnob.h"
#include "hb2_row.h"
#include "k401fx_ui.h"
#include "sfx_flcurves.h"
#include "spacefx.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::ed {
double svfResponseDb(int mode, double cutoff, double reso01, double hz, double sr);  // app/PluginEditorsEq.cpp
}

namespace gl::packs::spacefx {

void editorMultiDelayK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 960.0f, kH = 484.0f;
constexpr const char* kType = "gl.multidelay";

struct MdView {
  int sel = 0;
  int drag = -1;
};
std::map<uint64_t, MdView>& views() {
  static std::map<uint64_t, MdView> m;
  return m;
}

ImU32 tapCol(int k) { return theme::litRole(theme::role::kLfo[k & 7]); }

bool refModel(const PluginState& st) { return pv(st, MdModel) >= 0.5f; }
// A tap's time counts in steps (reference: per tap; legacy: the global switch).
bool tapTempo(const PluginState& st, int k) { return refModel(st) ? pv(st, mdExt(k, MdxTempo), 1) >= 0.5f : pv(st, MdSync) >= 0.5f; }
double tapSeconds(const PluginState& st, int k, double tempo) {
  if (!tapTempo(st, k)) return pv(st, mdParam(k, MdTimeMs), 300) * 0.001;
  const double steps = pv(st, mdParam(k, MdSteps), 4);
  if (refModel(st) && pv(st, MdZeroTime) >= 0.5f && steps <= 0.002 + 1e-9) return 0.0;
  return steps * 15.0 / std::max(1.0, tempo);
}

std::string compactHz(double v) {
  char b[16];
  if (v >= 1000.0) std::snprintf(b, sizeof b, v >= 9950.0 ? "%.0fk" : "%.2gk", v / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f", v);
  return b;
}

// The tap filter's response in a well: reference = the engine's cascaded biquads (flc::mdDesign), legacy = the
// state variable filter of the legacy engine (low / band / high).
void filterView(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool ref, int type, double cut, double res, double gain, int stages, ImU32 col) {
  const float x0 = p0.x + cv.d(4.0f), x1 = p1.x - cv.d(4.0f), y0 = p0.y + cv.d(5.0f), y1 = p1.y - cv.d(5.0f);
  constexpr double kTop = 12.0, kBot = -30.0;
  auto Y = [&](double db) { return y0 + (y1 - y0) * static_cast<float>((kTop - std::clamp(db, kBot, kTop)) / (kTop - kBot)); };
  for (double hz : {100.0, 1000.0, 10000.0}) {
    const float x = hzX(hz, x0, x1);
    cv.dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), cv.c.gridSub, 1.0f);
  }
  cv.dl->AddLine(ImVec2(x0, Y(0)), ImVec2(x1, Y(0)), cv.c.gridLine, 1.0f);
  if (type <= 0) {
    tag(cv, (p0.x + p1.x) * 0.5f / cv.s - cv.o.x / cv.s, (p0.y + p1.y) * 0.5f / cv.s - cv.o.y / cv.s - 6.0f, i18n::tr("off"), cv.c.textDim, 0);
    return;
  }
  const flc::Bq q = flc::mdDesign(type, cut, res, gain, stages, 48000.0);
  const int mode = type == 1 ? 0 : type == 2 ? 2 : 1;
  std::vector<ImVec2> pts;
  constexpr int N = 72;
  for (int i = 0; i <= N; ++i) {
    const float x = x0 + (x1 - x0) * static_cast<float>(i) / N;
    const double hz = xHz(x, x0, x1);
    const double db = ref ? flc::bqMagDb(q, stages, hz, 48000.0) : ed::svfResponseDb(mode, cut, res, hz, 48000.0);
    pts.push_back(ImVec2(x, Y(db)));
  }
  curve(cv, pts, y1, col, 1.6f);
}

// Echo timeline of every tap that is on (the selected one bright, drawn last): stems at e x time (plus the stereo
// offset on its side) with gain out x fb^(e-1), the left lane above, the right below, split by the output pan as the
// legacy and reference engines pan. Dragging a tap's handle moves its time (sideways) and output level (up / down).
void echoView(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, MdView& u, ImVec2 p0, ImVec2 p1) {
  const double tempo = std::max(1.0, a.doc.song().tempo);
  const bool ref = refModel(st);
  const float x0 = p0.x + cv.d(26.0f), x1 = p1.x - cv.d(12.0f), top = p0.y + cv.d(24.0f), bot = p1.y - cv.d(18.0f);
  // K-539: the L lane has the handles' headroom over it (a level up to 1.25 and the handle's radius), so a tap
  // at full level stays under the caption: 1.25 lanes above the middle line, one under it
  const float laneH = (bot - top - cv.d(8.0f)) / 2.25f, mid = bot - laneH;
  double tmax = 0.25;
  bool anyTempo = false;
  for (int k = 0; k < kTaps; ++k)
    if (pv(st, mdParam(k, MdOn)) >= 0.5f) tmax = std::max(tmax, tapSeconds(st, k, tempo)), anyTempo = anyTempo || tapTempo(st, k);
  const double beat = 60.0 / tempo;
  double span = std::clamp(tmax * 3.2, 0.5, 8.0);
  if (anyTempo) span = std::ceil(span / beat) * beat;
  // K-538: the time axis fits the taps, but not while one is dragged (fitted every frame, a tap dragged later
  // stretched the axis under it and ran away from the pointer); it fits again on release.
  static std::map<ImGuiID, double> heldSpan;
  const ImGuiID echoId = ImGui::GetID("##echoes");
  if (const auto h = heldSpan.find(echoId); h != heldSpan.end()) span = h->second;
  auto X = [&](double sec) { return x0 + static_cast<float>(sec / span) * (x1 - x0); };
  // Grid: beats (tempo time) or tenths of a second, labelled under the lanes.
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const double step = anyTempo ? beat * (span / beat > 8 ? 2.0 : 1.0) : (span > 4 ? 0.5 : span > 1.5 ? 0.25 : 0.1);
  for (double s = 0; s <= span + 1e-9; s += step) {
    const float x = X(s);
    cv.dl->AddLine(ImVec2(x, top), ImVec2(x, bot), s == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    char b[24];
    if (anyTempo) std::snprintf(b, sizeof b, "%g", s / beat);
    else std::snprintf(b, sizeof b, "%.0f ms", s * 1000.0);
    const char* const label = anyTempo && s == 0 ? i18n::tr("0 beats") : b;
    const float tw = ui::TextSizeExact(label).x;
    const float lx = s == 0 ? x : std::min(x - tw * 0.5f, x1 - tw);  // the first label starts at its line
    cv.dl->AddText(ImVec2(lx, bot + cv.d(3.0f)), cv.c.textDim, label);
  }
  cv.dl->AddLine(ImVec2(x0, mid), ImVec2(x1, mid), cv.c.gridLine, 1.0f);
  cv.dl->AddText(ImVec2(p0.x + cv.d(10.0f), top), cv.c.textDim, "L");
  cv.dl->AddText(ImVec2(p0.x + cv.d(10.0f), bot - cv.d(12.0f)), cv.c.textDim, "R");
  ImGui::PopFont();
  auto stem = [&](int lane, double sec, double amp, ImU32 col, float wd) {
    if (sec > span || amp < 0.004) return;
    const float x = X(sec), h = static_cast<float>(std::min(1.0, amp)) * laneH;
    if (lane == 0) cv.dl->AddRectFilled(ImVec2(x - wd, mid - h), ImVec2(x + wd, mid), col, cv.d(1.0f));
    else cv.dl->AddRectFilled(ImVec2(x - wd, mid), ImVec2(x + wd, mid + h), col, cv.d(1.0f));
  };
  ImVec2 handle[kTaps];
  bool has[kTaps] = {};
  for (int pass = 0; pass < 2; ++pass)
    for (int k = 0; k < kTaps; ++k) {
      if (pv(st, mdParam(k, MdOn)) < 0.5f) continue;
      const bool sel = k == u.sel;
      if ((pass == 1) != sel) continue;
      const ImU32 col = sel ? tapCol(k) : theme::withAlpha(tapCol(k), 0.42f);
      const float wd = cv.d(sel ? 1.6f : 1.2f);
      const double sec = tapSeconds(st, k, tempo), off = pv(st, mdParam(k, MdOffset)) * 0.001;
      const double out = std::fabs(pv(st, mdParam(k, MdOutLevel))), fb = std::fabs(pv(st, mdParam(k, MdFeedback)) * pv(st, MdFbScale));
      const double pan = pv(st, mdParam(k, MdOutPan));
      const double gl = pan > 0 ? 1 - pan : 1, gr = pan < 0 ? 1 + pan : 1;
      const int mode = iv(st, mdParam(k, MdFbMode));
      const bool alternate = mode == 1 || (ref && mode == 2);
      double amp = out;
      if (ref && mode == MfbOff) {
        stem(0, 0, out * gl, col, wd);
        stem(1, 0, out * gr, col, wd);
        amp = 0;
      } else if (ref && pv(st, mdExt(k, MdxLeaveFirst)) < 0.5f) {
        amp *= fb;  // the first pass runs through the feedback path too
      }
      for (int e = 1; e < 64 && amp >= 0.004; ++e) {
        const double tl = e * sec + std::max(0.0, -off), tr = e * sec + std::max(0.0, off);
        if (std::min(tl, tr) > span) break;
        if (!alternate || e % 2) stem(0, tl, amp * gl, col, wd);
        if (!alternate || !(e % 2)) stem(1, tr, amp * gr, col, wd);
        amp *= fb;
      }
      // K-538: the handle sits at the level its drag sets (the output level, 0 .. 1.25 of the lane), not at the
      // left lane's panned stem: with any pan or a level over 1 it stood away from the pointer that moved it.
      handle[k] = ImVec2(X(sec), mid - static_cast<float>(std::clamp(out, 0.0, 1.25)) * laneH);
      has[k] = sec <= span;
    }
  // K-539: taps at the same time and level would stack their numbered handles (the numbers over each other):
  // one handle shows (and takes the pointer) there, the selected tap's, else the lowest number
  int order[kTaps], n = 0;
  if (u.sel >= 0 && u.sel < kTaps && has[u.sel]) order[n++] = u.sel;
  for (int k = 0; k < kTaps; ++k)
    if (has[k] && k != u.sel) order[n++] = k;
  bool vis[kTaps] = {};
  ImVec2 shown[kTaps];
  int nShown = 0;
  for (int i = 0; i < n; ++i) {
    const int k = order[i];
    bool hidden = false;
    for (int j = 0; j < nShown; ++j)
      if (std::hypot(handle[k].x - shown[j].x, handle[k].y - shown[j].y) < cv.d(18.0f)) hidden = true;
    if (hidden) continue;
    shown[nShown++] = handle[k];
    vis[k] = true;
  }
  // Handles: pick the nearest, drag time and level (one undo step per drag).
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##echoes", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const ImGuiIO& io = ImGui::GetIO();
  int hover = -1;
  float best = cv.d(11.0f);
  for (int k = 0; k < kTaps; ++k)
    if (vis[k]) {
      const float d = std::hypot(io.MousePos.x - handle[k].x, io.MousePos.y - handle[k].y);
      if (d < best || (d < cv.d(11.0f) && k == u.sel)) best = d, hover = k;
    }
  if (!ImGui::IsItemHovered() && !ImGui::IsItemActive()) hover = -1;
  if (ImGui::IsItemActivated() && hover >= 0) u.drag = u.sel = hover, heldSpan[echoId] = span;
  if (!ImGui::IsItemActive()) heldSpan.erase(echoId);
  {  // K-538 (--dev-input "sdlpt / pts / ptat md.taps"): the handles where they are drawn (x seconds, y level)
    pui::DevPoints dp;
    dp.x0 = x0, dp.x1 = x1, dp.y0 = mid - laneH, dp.y1 = mid, dp.span = span, dp.drag = u.drag, dp.hot = hover;
    for (int k = 0; k < kTaps; ++k) {
      dp.pts.push_back({tapSeconds(st, k, tempo), std::fabs(pv(st, mdParam(k, MdOutLevel))), has[k] ? 1.0 : 0.0});
      dp.at.push_back(handle[k]);
    }
    pui::devPointsSet("md.taps", dp);
  }
  if (ImGui::IsItemActive() && u.drag >= 0) {
    const double sec = std::clamp((io.MousePos.x - x0) / (x1 - x0), 0.0f, 1.0f) * span;
    if (tapTempo(st, u.drag)) a.doc.setParam(t.pid(mdParam(u.drag, MdSteps)), std::clamp(std::round(sec * tempo / 15.0 * 4) / 4, 0.25, 64.0), true);
    else a.doc.setParam(t.pid(mdParam(u.drag, MdTimeMs)), std::clamp(sec * 1000.0, 1.0, 5000.0), true);
    a.doc.setParam(t.pid(mdParam(u.drag, MdOutLevel)), std::clamp((mid - io.MousePos.y) / laneH, 0.0f, 1.25f), true);
  }
  if (ImGui::IsItemDeactivated()) {
    u.drag = -1;
    a.doc.endGesture();
  }
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  for (int k = 0; k < kTaps; ++k) {
    if (!vis[k]) continue;
    const bool hot = hover == k || u.drag == k, sel = k == u.sel;
    const float r = cv.d(hot ? 8.0f : 7.0f);
    cv.dl->AddCircleFilled(handle[k], r, cv.c.wellBg, 20);
    cv.dl->AddCircle(handle[k], r, sel || hot ? tapCol(k) : theme::withAlpha(tapCol(k), 0.7f), 20, cv.d(1.5f));
    char b[4];
    std::snprintf(b, sizeof b, "%d", k + 1);
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(handle[k].x - r, handle[k].y - r), ImVec2(handle[k].x + r, handle[k].y + r),
                      sel ? cv.c.textHi : cv.c.text, b);
  }
  ImGui::PopFont();
  if (hover >= 0) {
    char b[24];
    std::snprintf(b, sizeof b, "%.0f", tapSeconds(st, hover, tempo) * 1000.0);
    a.setHint(keycaps::fill(i18n::N_("Tap %s: %s ms   (drag: time sideways, output level up or down)"), {std::to_string(hover + 1), b}));
  }
}

// B2: the delay model on the plugin header row.
pui::HeaderParts multiDelayHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row().choice(a, t, MdModel, i18n::N_("Engine"), i18n::N_("Delay model: the legacy engine or the reference")).into(p);
  return p;
}
const pui::HeaderPartsReg kMultiDelayHeader(kType, multiDelayHeader);

}  // namespace

void editorMultiDelayK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  MdView& u = views()[t.key()];
  u.sel = std::clamp(u.sel, 0, kTaps - 1);
  const int k = u.sel;
  auto P = [&](int f) { return mdParam(k, f); };
  auto E = [&](int e) { return mdExt(k, e); };
  const bool ref = refModel(st);
  const double tempo = std::max(1.0, a.doc.song().tempo);
  ImGui::PushID(kType);
  // B2: under the plugin header the model switch is on its row (multiDelayHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? kBand : 0.0f);
  const auto& C = cv.c;
  const ImU32 colTap = tapCol(k), colFilt = theme::litRole(theme::role::kStamp);
  const ImU32 colFb = C.hot, colGrain = theme::litRole(theme::role::kPlay), colOut = theme::litRole(theme::role::kDelete);
  const ImU32 colChar = theme::litRole(theme::role::kPaint);

  // ---- title band: the delay model on the right
  titleBand(a, cv, kType, kW, hdr ? 0 : 200);
  if (!hdr) {
    static const char* kModels[2] = {"Legacy", "Reference"};
    dusk::segSwitch(a, t, cv, MdModel, kW - kPad - 184, 9, 184, kRowH, kModels, 2);
  }

  // ---- globals (y 44..116): tap strip, model switches, levels
  dusk::card(cv, kPad, 44, kW - 2 * kPad, 72);
  for (int i = 0; i < kTaps; ++i) {
    ImGui::PushID(200 + i);
    const float bx = 24.0f + 48.0f * static_cast<float>(i);
    const ImVec2 b0 = cv.p(bx, 54), b1 = cv.p(bx + 40, 78);
    ImGui::SetCursorScreenPos(b0);
    const bool tapHit = ImGui::InvisibleButton("##tap", ImVec2(b1.x - b0.x, b1.y - b0.y)); gsf::live::item(("taps/tap[#tap:" + std::to_string(i + 1) + "]").c_str()); if (tapHit) u.sel = i;
    if (a11ytree::collecting()) {  // K-475 A8c: which tap's controls show (it reads its number)
      a11ytree::node(a11y::Role::Radio, keycaps::fill(i18n::N_("Tap %s"), {std::to_string(i + 1)}));
      if (i == u.sel) a11ytree::states(a11y::state::Checked);
    }
    const bool hov = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
      PluginState ns = st;
      for (int j = 0; j < kTaps; ++j) ns.params[static_cast<size_t>(mdParam(j, MdOn))] = j == i ? 1.f : 0.f;
      setPluginState(a, t, ns, "solo delay tap");
      u.sel = i;
    }
    char nb[4];
    std::snprintf(nb, sizeof nb, "%d", i + 1);
    dusk::segFace(cv, b0, b1, i == u.sel, hov, nb, 11.0f);
    if (hov) a.setHint(keycaps::fill(i18n::N_("Edit tap %s   (right-click: solo it)"), {std::string(nb)}));
    {  // K-542: the tap's switch is an [Off | On] pair under its number, in its colour (it was a lamp)
      dusk::OnOffOpts oo;
      oo.accent = tapCol(i), oo.fontPt = 8.6f;
      const std::string nm = keycaps::fill(i18n::N_("Tap %s"), {std::string(nb)});
      oo.name = nm.c_str();
      dusk::onOff(a, t, cv, mdParam(i, MdOn), bx, 84, 40, 20, "", oo);
    }
    // This tap feeds the next one: a small arrow between the buttons.
    if (i + 1 < kTaps && std::fabs(pv(st, mdParam(i, MdToNext))) > 1e-4f) {
      const ImVec2 c = cv.p(bx + 44, 66);
      cv.dl->AddTriangleFilled(ImVec2(c.x - cv.d(2.5f), c.y - cv.d(3.5f)), ImVec2(c.x + cv.d(2.5f), c.y), ImVec2(c.x - cv.d(2.5f), c.y + cv.d(3.5f)),
                               C.hot);
    }
    ImGui::PopID();
  }
  if (ref) {
    const dusk::OnOffBlock column(424, 164, {"Oversample 2x", "Zero time at min"});  // K-545: one pair width down the column
    dusk::togglePill(a, t, cv, MdOversample, 424, 54, 164, 24, "Oversample 2x");
    dusk::togglePill(a, t, cv, MdZeroTime, 424, 84, 164, 24, "Zero time at min");
  } else {
    dusk::togglePill(a, t, cv, MdSync, 424, 69, 164, 24, "Tempo sync");
  }
  {
    const KnobDef g[4] = {{MdInput, "Input", pct}, {MdFbScale, i18n::N_("Fb scale"), pct}, {MdDry, "Dry", pct}, {MdWet, "Wet", pct}};
    for (int i = 0; i < 4; ++i) knob(a, t, cv, g[i].param, cellX(600, 336, i, 4), 50, g[i].label, C.hot, 80, g[i].fmt);
  }

  // ---- the selected tap (y 124..310): six cards on one grid
  constexpr float y0 = 124, cardH = 186, rowA = y0 + 28, rowM = y0 + 58, rowK = y0 + 120;
  const float xs[6] = {12, 140, 348, 516, 724, 828};
  const float ws[6] = {120, 200, 160, 200, 96, 120};
  // Input: time readout or tempo switch, level, pan, time, offset.
  section(cv, xs[0], y0, ws[0], cardH, keycaps::fill(i18n::N_("INPUT \xC2\xB7 TAP %s"), {std::to_string(k + 1)}).c_str(), colTap);
  const bool tempoTime = tapTempo(st, k);
  const int timeP = tempoTime ? P(MdSteps) : P(MdTimeMs);
  const auto tk = timeknob::forParam(kType, timeP);
  auto timeFmt = [&](double v) {
    if (tempoTime && tk) return timeknob::readout(*tk, v, 0, true);
    return ms(v);
  };
  if (ref) {
    dusk::togglePill(a, t, cv, E(MdxTempo), xs[0] + 10, rowA, ws[0] - 20, kRowH, C_("tempo sync", "Tempo"));
  } else {
    char b[48];
    std::snprintf(b, sizeof b, "%.0f ms", tapSeconds(st, k, tempo) * 1000.0);
    dusk::readout(cv, xs[0] + 10, rowA, ws[0] - 20, kRowH, C_("duration", "Time"), b, 0, 0);
  }
  knobRow(a, t, cv, {{P(MdInLevel), "Level", pct}, {P(MdInPan), "Pan"}}, xs[0] + 4, rowM, ws[0] - 8, colTap);
  knobRow(a, t, cv, {{timeP, C_("duration", "Time"), timeFmt}, {P(MdOffset), "Offset"}}, xs[0] + 4, rowK, ws[0] - 8, colTap);

  // Input filter / feedback filter: type (and post), response, cutoff, resonance, gain and stages.
  auto filterCard = [&](int ci, const char* title, int typeP, int cutP, int resP, int gainP, int stageP, int postP) {
    const float x = xs[ci], w = ws[ci];
    section(cv, x, y0, w, cardH, title, colFilt);
    const int type = gl::clampSafe(iv(st, typeP), 0, ref ? 7 : 3);
    if (postP >= 0 && ref) {
      // K-544: before or after the delay is one of two: one [Pre | Post] segmented control, whole words
      static const char* const kPrePost[2] = {"Pre", "Post"};
      combo(a, t, cv, typeP, x + 10, rowA, w - 104, kRowH);
      dusk::lg::seg(a, t, cv, postP, x + w - 86, rowA, 76, kRowH, kPrePost, 2, false, colFilt, false, "post", 10.0f);
    } else {
      combo(a, t, cv, typeP, x + 10, rowA, w - 20, kRowH, ref ? 0 : 4);  // the legacy engine has the first four types
    }
    auto [w0, w1] = dusk::well(cv, x + 10, rowM, w - 20, 54);
    filterView(cv, w0, w1, ref, type, pv(st, cutP, 2000), pv(st, resP, 0.1f), ref ? pv(st, gainP, 1) : 1.0, ref ? iv(st, stageP, 1) : 1, colFilt);
    if (ref)
      knobRow(a, t, cv, {{cutP, "Cutoff", compactHz}, {resP, "Res", pct}, {gainP, "Gain"}, {stageP, "Stages", [](double v) { return std::to_string(static_cast<int>(std::lround(v))); }}},
              x + 4, rowK, w - 8, colFilt, 28);
    else
      knobRow(a, t, cv, {{cutP, "Cutoff", hz}, {resP, "Res", pct}}, x + 4, rowK, w - 8, colFilt);
  };
  filterCard(1, i18n::tr("INPUT FILTER"), P(MdInFType), P(MdInCut), P(MdInRes), E(MdxInGain), E(MdxInStages), E(MdxInPost));

  // Feedback: mode, amount, pan, stereo separation, leave the first echo (reference).
  section(cv, xs[2], y0, ws[2], cardH, i18n::tr("FEEDBACK"), colFb);
  combo(a, t, cv, P(MdFbMode), xs[2] + 10, rowA, ws[2] - 20, kRowH, ref ? 0 : 3);  // the legacy engine has no Off mode
  knobRow(a, t, cv, {{P(MdFeedback), "Amount", pct}, {P(MdFbPan), "Pan"}}, xs[2] + 4, rowM, ws[2] - 8, colFb);
  if (ref) {
    knob(a, t, cv, P(MdSep), cellX(xs[2] + 4, ws[2] - 8, 0, 2), rowK, "Stereo", colFb, 76, pct);
    cellToggle(a, t, cv, E(MdxLeaveFirst), cellX(xs[2] + 4, ws[2] - 8, 1, 2), rowK, 70, i18n::N_("1st dry"));
  } else {
    knobRow(a, t, cv, {{P(MdSep), "Stereo", pct}}, xs[2] + 4, rowK, ws[2] - 8, colFb);
  }

  filterCard(3, i18n::tr("FEEDBACK FILTER"), P(MdFbFType), P(MdFbCut), P(MdFbRes), E(MdxFbGain), E(MdxFbStages), -1);

  // Grain: the gate's slices per echo and their shape.
  section(cv, xs[4], y0, ws[4], cardH, i18n::tr("GRAIN"), colGrain);
  {
    const int div = iv(st, P(MdGateDiv));
    char b[24];
    if (div <= 0) std::snprintf(b, sizeof b, "%s", i18n::tr("off"));
    else std::snprintf(b, sizeof b, "\xC3\xB7%d", div);
    dusk::readout(cv, xs[4] + 10, rowA, ws[4] - 20, kRowH, "Gate", b, static_cast<float>(div) / 16.0f, colGrain);
  }
  knobRow(a, t, cv, {{P(MdGateDiv), "Slices", [](double v) { return v < 0.5 ? std::string(i18n::tr("off")) : std::to_string(static_cast<int>(std::lround(v))); }}},
          xs[4] + 4, rowM, ws[4] - 8, colGrain);
  knobRow(a, t, cv, {{P(MdGateShape), "Shape", pct}}, xs[4] + 4, rowK, ws[4] - 8, colGrain);

  // Output: the tap's left / right gain (pan law of the echo view), level, pan, to the next tap.
  section(cv, xs[5], y0, ws[5], cardH, i18n::tr("OUTPUT"), colOut);
  {
    const double out = pv(st, P(MdOutLevel)), pan = pv(st, P(MdOutPan));
    const double gl = out * (pan > 0 ? 1 - pan : 1), gr = out * (pan < 0 ? 1 + pan : 1);
    char b[32];
    std::snprintf(b, sizeof b, "%.0f / %.0f", std::fabs(gl) * 100.0, std::fabs(gr) * 100.0);
    dusk::readout(cv, xs[5] + 10, rowA, ws[5] - 20, kRowH, "L / R", b, static_cast<float>(std::min(1.0, std::fabs(out) / 1.91)), colOut);
  }
  knobRow(a, t, cv, {{P(MdOutLevel), "Level", pct}, {P(MdOutPan), "Pan"}}, xs[5] + 4, rowM, ws[5] - 8, colOut);
  if (k + 1 < kTaps) knobRow(a, t, cv, {{P(MdToNext), i18n::N_("To next"), pct}}, xs[5] + 4, rowK, ws[5] - 8, colOut);  // the last tap feeds none
  else tag(cv, xs[5] + ws[5] * 0.5f, rowK + 12, i18n::tr("last tap"), C.textDim, 0);

  // ---- echo timeline (y 318..472) and character
  constexpr float yB = 318, hB = 154;
  {
    const float gw = kW - 2 * kPad - kGap - 232;
    auto [e0, e1] = dusk::well(cv, kPad, yB, gw, hB);
    char msText[24], fbText[24];
    std::snprintf(msText, sizeof msText, "%.0f ms", tapSeconds(st, k, tempo) * 1000.0);
    std::snprintf(fbText, sizeof fbText, "%.0f%%", std::fabs(pv(st, P(MdFeedback)) * pv(st, MdFbScale)) * 100.0);
    const std::string now = keycaps::fill(i18n::N_("tap %s \xC2\xB7 %s \xC2\xB7 fb %s"), {std::to_string(k + 1), msText, fbText});
    heading(cv, kPad + 10, yB + 8, gw - 20, i18n::tr("ECHOES \xC2\xB7 ALL TAPS, SELECTED BRIGHT"), now.c_str(), colTap);
    echoView(a, t, cv, st, u, e0, e1);
  }
  {
    const float x = kW - kPad - 232;
    section(cv, x, yB, 232, hB, keycaps::fill(i18n::N_("CHARACTER \xC2\xB7 TAP %s"), {std::to_string(k + 1)}).c_str(), colChar);
    knobRow(a, t, cv, {{P(MdModRate), i18n::N_("Mod rate")}, {P(MdModDepth), i18n::N_("Mod depth"), pct}, {P(MdDiffuse), i18n::N_("Diffuse"), pct}}, x + 4, yB + 58, 224, colChar);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spacefx
