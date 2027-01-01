// Gridline — Kerf, the region slicer editor (J-2, J-176, J-181; the stage, region and tabs form).
// One 820-wide form on the Dusk Grid canvas (theme roles, so Dark and Light both follow the theme):
// a top bar (the nine menus, the loop, transport, display modes, keyboard switch), the wave card
// (cutting row, the wave view with its flags and ruler, the sample row), the Region card and the
// tabbed page card (Sound, Amp, Detect, Mod, Env, LFO) side by side, and the keyboard at the foot.
// Display modes hide cards (the form height follows) and the form scales down to fit a short
// channel window. Kerf's own drawing pieces: PluginEditorsInstrSlicerKit.
#include "ToggleLog.h"
#include "app/PluginUI.h"
#include "../core/Motion.h"  // K-475 A1
#include <cstring>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <tuple>
#include "GsfLive.h"
#include "GraphDev.h"
#include "EditorZoomUi.h"
#include "../engine/KerfGrid.h"
#include "SilenceUi.h"
#include "../engine/KerfMarks.h"
#include "../core/SampleWarp.h"
#include "WarpWave.h"
#include "../engine/LoopFile.h"
#include "../engine/SlicexEngine.h"
#include "../core/I18n.h"
#include "../core/PluginBrand.h"
#include "../core/PluginParams.h"
#include "../engine/Slicing.h"
#include "BrowserUi.h"
#include "InstrumentSkin.h"
#include "PluginEditorsCommon.h"
#include "UrlImportUi.h"
#include "PluginEditorsInstrSlicerKit.h"
#include "RunLatch.h"
#include "DevSignal.h"
#include "PlayLights.h"
#include "SmoothScrollUi.h"
#include "../engine/RegionActivity.h"
#include "Widgets.h"
#include "DuskFree.h"
#include "KeyGlide.h"
#include "../core/Platform.h"
#include "../core/XmCompat.h"
#include "../packs/seltmann/seltmann.h"
#include "../engine/ShuttleKerf.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl {

bool drawSlicerEditorJ2(App& a, const PluginTarget& t, float width);

namespace {

using namespace pp;
namespace fs = std::filesystem;

// K-217: slice layers. The editor shows the layer chosen by SlLayer (classic engine); every
// per-slice id goes through it. Layer B keeps its marker names on slots 64.. of the names.
int g_layer = 0;
int lMarker(int k) { return layerPid(g_layer, slMarker(k)); }
int lParam(int s, int f) { return layerPid(g_layer, slParam(s, f)); }
int lParam2(int s, int f) { return layerPid(g_layer, slParam2(s, f)); }
int lParam3(int s, int f) { return layerPid(g_layer, slParam3(s, f)); }
bool layerBCut(const PluginState& st) {  // layer B has markers of its own
  for (int k = 0; k < kMaxSlices; ++k)
    if (ed::val(st, layerPid(1, slMarker(k)), -1) >= 0) return true;
  return false;
}
// The shown layer's slicing mode: layer B with its own markers is cut by hand, else it cuts where A does.
int lMode(const PluginState& st) { return g_layer == 1 && layerBCut(st) ? SlModeManual : ed::ival(st, SlMode); }
std::map<int, std::string> layerNames(const std::string& data) {
  std::map<int, std::string> out;
  for (const auto& [slot, nm] : kerfmarks::namesOf(data))
    if (slot / kMaxSlices == g_layer) out[slot % kMaxSlices] = nm;
  return out;
}
// The data with the shown layer's names replaced (the other layer's names kept).
std::string withLayerNames(const std::string& data, const std::map<int, std::string>& names) {
  std::map<int, std::string> all;
  for (const auto& [slot, nm] : kerfmarks::namesOf(data))
    if (slot / kMaxSlices != g_layer) all[slot] = nm;
  for (const auto& [slot, nm] : names) all[slot + g_layer * kMaxSlices] = nm;
  return kerfmarks::withNames(data, all);
}

// J-110: the deck's Play (one region played at a time, whichever instance);
// J-181: Loop plays it again each time it ends.
struct SlicerPlay {
  RunLatch latch;
  ObjectId ch = kNoId;
  int key = -1;
  bool loop = false;
};
SlicerPlay& slicerPlay() {
  static SlicerPlay p;
  return p;
}
bool slicerSounding(App& a, ObjectId ch) {
  const auto rt = a.builder.channelRuntime(ch);
  return rt && rt->sounding.load(std::memory_order_relaxed);
}
// Stop / panic / focus loss: off at once (the engine released the key); the
// region came to its end: off and its key let go, or (Loop) played again.
void syncSlicerPlay(App& a) {
  SlicerPlay& pl = slicerPlay();
  const RunLatch::End end = pl.latch.sync(a.engine, slicerSounding(a, pl.ch));
  if (end == RunLatch::End::Finished && pl.key >= 0) {
    a.engine.noteOff(pl.ch, pl.key);
    if (pl.loop && pl.latch.seen) {
      a.engine.ownNoteOn(pl.ch, pl.key, 0.9f);
      pl.latch.start(a.engine);
      return;
    }
  }
  if (end != RunLatch::End::None) pl.key = -1;
}

// Per editor instance (UI only, not saved).
struct SlicerUi {
  int slice = 0;
  int drag = -1;                     // marker being dragged (slice index)
  bool pressInWarpLane = false;      // K-248: the wave's press began in the warp lane (the markers take it)
  double viewFrom = 0, viewTo = 1;   // the wave view shown (fractions of the sample)
  double goFrom = 0, goTo = 1;       // where it glides to (smooth zoom / scroll)
  int kbLow = -1;                    // the keyboard's lowest key (follows the selected region)
  int tab = 0;                       // the page card: 0 sound, 1 amp, 2 detect, 3 mod, 4 env, 5 lfo
  int envSet = 0, envKind = 0;       // K-217: env view: the set edited, the envelope (volume, pan, pitch, filter)
  int display = 0;                   // 0 full, 1 no wave card, 2 no region row, 3 compact
  bool keys = true;                  // keyboard card shown
  int kbMenuKey = -1;                // key under the keyboard's context menu
  // J-182: marker editing (snap, ruler and grid are the instance's parameters).
  int64_t follow = -1;               // a marker just moved: select the region starting there
  int64_t lastAdd = -1;              // frame of the marker added last (dev trace)
  int flagMenu = -1;                 // region under the flag menu
  int edit = -1;                     // region whose name / position the popup edits
  bool openRename = false, openPos = false;
  int posUnit = -1;                  // position entry unit (-1: the ruler's)
  bool posBad = false;               // the typed position was not understood
  char nameBuf[80] = {};
  char posBuf[48] = {};
  // K-492: the splitter under the wave card being dragged: the height shown (design px), from where it began
  bool splitDrag = false;
  float splitLive = 0, splitFrom = 0, splitY0 = 0;
};
std::map<uint64_t, SlicerUi> slicerUi;

// J-186: the sounding regions of each editor instance (lit regions, flags, pads, read positions).
struct KerfLights {
  playlight::RegionLights lights;
  int frame = -1;
  double time = 0;
  std::vector<int> reported;  // regions whose "kerf-lit:<region>" dev signal was sent while lit
};
std::map<uint64_t, KerfLights> kerfLights;
const playlight::RegionLights& regionLights(App& a, const PluginTarget& t, int regions) {
  KerfLights& e = kerfLights[t.key()];
  const int frame = ImGui::GetFrameCount();
  if (e.frame == frame) return e.lights;
  const double now = ImGui::GetTime();
  const float dt = e.frame < 0 ? 0.0f : static_cast<float>(std::clamp(now - e.time, 0.0, 0.25));
  if (e.frame != frame - 1) e.lights.primed = false;  // the editor was hidden: no stale flashes
  e.frame = frame, e.time = now;
  const RegionActivity* ra = nullptr;
  if (t.isChannel())
    if (auto rt = a.builder.channelRuntime(t.owner); rt && rt->gen) ra = rt->gen->regionActivity();
  if (ra) {
    e.lights.update(*ra, regions, dt, scrollui::animations());
  } else {
    static const RegionActivity idle;
    e.lights.update(idle, regions, dt, scrollui::animations());
  }
  e.reported.resize(static_cast<size_t>(std::max(0, regions)), 0);
  for (int r = 0; r < regions; ++r) {
    const bool lit = e.lights.lit(r);
    if (lit && !e.reported[static_cast<size_t>(r)]) devsig::reach("kerf-lit:" + std::to_string(r + 1));  // dev checks (waitfor; numbered as the flags)
    e.reported[static_cast<size_t>(r)] = lit;
  }
  return e.lights;
}

// Slice starts (frames) as the engine computes them.
std::vector<int64_t> sliceStarts(const PluginState& st, const Sample* smp) {
  std::vector<int64_t> out;
  if (!smp || smp->frames() == 0) return out;
  if (lMode(st) == SlModeManual) {
    for (int k = 0; k < kMaxSlices; ++k) {
      float m = ed::val(st, lMarker(k), -1);
      if (m >= 0) out.push_back(std::llround(static_cast<double>(m) * static_cast<double>(smp->frames())));  // J-166: nearest frame
    }
    std::sort(out.begin(), out.end());
  } else if (lMode(st) == SlModeWarp) {
    out = warpSlices(st, *smp);  // K-248: the engine's own slices at the warp markers
  } else {
    static std::map<std::string, std::pair<std::array<float, 3>, std::vector<int64_t>>> cache;
    auto& c = cache[smp->path + "#" + std::to_string(smp->frames())];  // (K-248: the warped sample has the file's path)
    const std::array<float, 3> key{static_cast<float>(lMode(st)), ed::val(st, SlSensitivity, 0.5f), ed::val(st, SlMinGap, 0.06f)};
    if (c.first != key || c.second.empty()) c.first = key, c.second = computeSlices(*smp, static_cast<int>(key[0]), key[1], key[2]);
    out = c.second;
    if (out.size() > static_cast<size_t>(kMaxSlices)) out.resize(kMaxSlices);
  }
  return out;
}

// The state with the current slices as manual markers (so they can be edited):
// slice k on marker slot k. J-182: names of earlier hand-set markers go (the slots are new).
PluginState manualState(const PluginState& st, const std::vector<int64_t>& starts, const Sample* smp) {
  PluginState ns = st;
  if (!smp || lMode(st) == SlModeManual) return ns;
  if (g_layer == 0) ns.params[static_cast<size_t>(SlMode)] = SlModeManual;  // (layer B: its own markers)
  for (int k = 0; k < kMaxSlices; ++k)
    ns.params[static_cast<size_t>(lMarker(k))] =
        k < static_cast<int>(starts.size()) ? static_cast<float>(static_cast<double>(starts[static_cast<size_t>(k)]) / static_cast<double>(smp->frames())) : -1.f;
  ns.data = withLayerNames(st.data, {});
  return ns;
}
void makeManual(App& a, const PluginTarget& t, const PluginState& st, const std::vector<int64_t>& starts, const Sample* smp) {
  if (!smp || lMode(st) == SlModeManual) return;
  setPluginState(a, t, manualState(st, starts, smp), "edit slices by hand");
}

// J-166: the region engine (SlEngine 1, loops brought in from project files):
// the regions exactly as they play: model starts in list order (not sorted),
// ends (deck A end parameter, else the region length, else the next region /
// the end of the loop), names and keys (explicit, else automatic).
struct RegionView {
  bool on = false;
  slicex::Model md;
  slicex::KeyMap km;
  std::vector<int64_t> starts, ends;
};
RegionView regionView(const PluginState& st, const Sample* smp) {
  RegionView v;
  const float eng = ed::val(st, SlEngine, 0);
  if (eng < 0.5f || eng >= SlEngineProcessed - 0.5f || !slicex::modelOf(st.data, v.md)) return v;
  v.on = true;
  v.km = slicex::buildKeyMap(v.md, &st);
  const auto& regs = v.md.decks[0].regions;
  const int64_t frames = smp ? static_cast<int64_t>(smp->frames()) : 0;
  for (size_t k = 0; k < regs.size(); ++k) {
    const int64_t s = regs[k].start;
    int64_t e = regs[k].length >= 0 ? s + regs[k].length : (k + 1 < regs.size() ? regs[k + 1].start : frames);
    const float pe = k < static_cast<size_t>(kMaxSlices) ? ed::val(st, lParam2(static_cast<int>(k), SliceEnd), -1) : -1.0f;
    if (pe >= 0 && frames > 0) e = std::llround(static_cast<double>(pe) * static_cast<double>(frames));
    v.starts.push_back(s);
    v.ends.push_back(gl::clampSafe<int64_t>(e, s + 1, std::max<int64_t>(s + 1, frames)));
  }
  return v;
}

// Moves region `r`'s start (region engine): the model's region and, for the
// first 64 regions, the marker parameter (one undo step).
void moveRegionStart(App& a, const PluginTarget& t, const PluginState& st, const RegionView& rv, int r, int64_t start, const Sample* smp) {
  if (!smp || r < 0 || static_cast<size_t>(r) >= rv.md.decks[0].regions.size()) return;
  slicex::Model md = rv.md;
  auto& rg = md.decks[0].regions[static_cast<size_t>(r)];
  const int64_t frames = static_cast<int64_t>(smp->frames());
  start = gl::clampSafe<int64_t>(start, 0, std::max<int64_t>(0, frames - 1));
  if (rg.length >= 0) rg.length = std::max<int64_t>(1, rg.start + rg.length - start);  // keep its end
  rg.start = start;
  PluginState ns = st;
  ns.data = slicex::sampleOf(st.data) + "\n" + slicex::writeText(md);
  if (r < kMaxSlices && ns.params.size() > static_cast<size_t>(lMarker(r)))
    ns.params[static_cast<size_t>(lMarker(r))] = static_cast<float>(static_cast<double>(start) / static_cast<double>(std::max<int64_t>(1, frames)));
  setPluginState(a, t, ns, "move region start");
}

int markerParamAt(const PluginState& st, double pos) {
  for (int m = 0; m < kMaxSlices; ++m)
    if (std::fabs(ed::val(st, lMarker(m), -1) - pos) < 1e-6) return m;
  return -1;
}
// The marker parameter nearest to a position (fractions are stored, starts are frames).
int nearestMarkerParam(const PluginState& st, double pos) {
  int mp = markerParamAt(st, pos);
  double best = 1e9;
  for (int q = 0; mp < 0 && q < kMaxSlices; ++q) {
    const double v = ed::val(st, lMarker(q), -1);
    if (v >= 0 && std::fabs(v - pos) < best) best = std::fabs(v - pos), mp = q;
  }
  return mp;
}

std::string fmtTime(double s) {
  char b[32];
  if (s < 10) std::snprintf(b, sizeof b, "%.3f s", s);
  else std::snprintf(b, sizeof b, "%.2f s", s);
  return b;
}

// Kerf's parameter controls in the Dusk look (dusk::valueBar, togglePill, segSwitch), every word of a
// control on the one baseline its row shares (duskfree::rowTop over the whole box, lit or not), so
// the caption and the value of a field, a lit pill and its neighbours all line up.
namespace kd {
using dusk::Canvas;

float top(const Canvas& cv, ImFont* f, float pt, ImVec2 p0, ImVec2 p1) { return duskfree::rowTop(f, cv.font(pt), p0.y, p1.y - p0.y); }

// (The Off | On pairs beside a field stand on the fields' line: togglePill gives them rowTextTop.)
bool valueBar(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label, ImU32 accentCol = 0,
              const std::function<std::string(double)>& fmt = {}) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##kvb", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const float r = cv.d(3.0f);
  const theme::BarLook look = dusk::barField(cv, p0, p1, r, *desc, norm, accentCol, hov, act, false, 0, true, &fmt);
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  constexpr float pt = 10.0f;
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(pt));
  cv.dl->AddText(ImVec2(p0.x + cv.d(dusk::kBarPad), top(cv, ImGui::GetFont(), pt, p0, p1)), look.name, lbl);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(pt));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  dusk::noteBar(cv, p0, p1, lbl, pt, vsz.x);
  cv.dl->AddText(ImVec2(p1.x - cv.d(dusk::kBarPad) - vsz.x, top(cv, ImGui::GetFont(), pt, p0, p1)), look.value, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

bool togglePill(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* label, bool withLed = true) {
  if (withLed) {  // K-542 (user 2026-12-17): an [Off | On] pair, no LED dot; its words on Kerf's row baseline (kd::valueBar's)
    dusk::OnOffOpts o;
    o.textTop = &dusk::rowTextTop;
    return dusk::onOff(a, t, cv, param, x, y, w, h, label, o);
  }
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc) return false;
  const bool on = getParam(s, pid).value_or(0.0) >= 0.5;
  ImGui::PushID(param);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##ktog", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
  const theme::FaceLook fl = duskfree::face(cv, p0, p1, on, hov, false);  // K-542: the switch face (the LED form is the On/Off pair above)
  constexpr float pt = 10.0f;
  const char* lbl = label ? i18n::tr(label) : desc->name.c_str();
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(pt));
  const float tw = ui::TextSizeExact(lbl).x;
  cv.dl->AddText(ImVec2(std::round((p0.x + p1.x - tw) * 0.5f), top(cv, ImGui::GetFont(), pt, p0, p1)), on ? fl.text : hov ? cv.c.text : cv.c.textOff, lbl);
  ImGui::PopFont();
  if (hov) a.setHint(keycaps::fill(on ? i18n::N_("%s: on   (click to switch)") : i18n::N_("%s: off   (click to switch)"), {i18n::trParam(desc->name)}));
  ImGui::PopID();
  return clicked;
}

bool segSwitch(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels, int count) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  constexpr float pt = 10.0f;
  dusk::segTrack(cv, cv.p(x, y), cv.p(x + w, y + h));  // K-544: one track, its segments inside (not boxes butted together)
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool segHit = ImGui::InvisibleButton("##kseg", ImVec2(cv.p(sx + cw, 0).x - p0.x, p1.y - p0.y));
    pui::nameParamItem(pid, i);  // K-482 H1
    if (segHit && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = i == cur;
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);
    const theme::FaceLook look = dusk::segCell(cv, p0, p1, on, hov, 0, "kerf::segSwitch");
    const char* lb = labels ? i18n::tr(labels[i]) : desc->choices[static_cast<size_t>(i)].c_str();
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(pt));
    const std::string fit = theme::fitText(lb, p1.x - p0.x - 4);
    const float tw = ui::TextSizeExact(fit.c_str()).x;
    cv.dl->AddText(ImVec2(std::round((p0.x + p1.x - tw) * 0.5f), top(cv, ImGui::GetFont(), pt, p0, p1)), look.text,
                   fit.c_str());
    ImGui::PopFont();
    if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + i18n::tr(desc->choices[static_cast<size_t>(i)].c_str()));
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}
}  // namespace kd

// The form (design units; J-183: the form scales down to fit, never below kMinScale).
constexpr float kFormW = 820;
constexpr float kMinScale = 0.86f;  // smallest scale of the form (below it the window scrolls)

void editorSlicex(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  SlicerUi& ui = slicerUi[t.key()];
  const std::string file = slicex::sampleOf(st.data);  // J-41: region-model data starts with the sample
  const SamplePtr smpLoaded = file.empty() ? nullptr : sampleCache().get(file);
  // K-248: with warp markers playing, Kerf slices (and shows) the warped sample, as its voices play it.
  const bool regionModel = st.data.find('\n') != std::string::npos && !kerfmarks::hasNames(st.data);
  SamplePtr smp = regionModel ? smpLoaded : warpwave::shownSample(sampleWarpOf(st), smpLoaded);
  g_layer = ed::val(st, SlEngine, 0) < 0.5f && ed::ival(st, SlLayer) == 1 ? 1 : 0;  // K-217
  const RegionView rv = regionView(st, smp.get());
  // J-190: slices on the beat grid (the detected beats; the loop-length grid while the analysis runs).
  const bool gridMode = !rv.on && lMode(st) == SlModeGrid;
  const kerfgrid::ResultPtr kg = smp && gridMode ? kerfgrid::resultFor(st, smp, false) : nullptr;
  const std::vector<int64_t> starts = rv.on ? rv.starts : gridMode && kg ? kg->cuts : sliceStarts(st, smp.get());
  if (gridMode && kg && !kg->analysing) devsig::reach("kerf-grid-ready");  // dev checks (waitfor): the analysis is in
  const int nSl = static_cast<int>(starts.size());
  if (smp && nSl > 0 && (!gridMode || (kg && !kg->analysing))) {  // dev checks (waitfor): a loaded loop, sliced
    devsig::reach("kerf-regions");
    if (const auto& prog = a.engine.program(); prog && t.isChannel())  // ... and the engine plays it
      for (const ProgChannel& c : prog->channels)
        if (c.id == t.owner && c.aux.sample() && c.aux.sample()->path == smp->path) devsig::reach("kerf-engine-ready");
  }
  if (ui.follow >= 0) {  // J-182: a moved marker keeps its region selected (markers may have changed order)
    for (int s = 0; s < nSl; ++s)
      if (std::llabs(starts[static_cast<size_t>(s)] - ui.follow) <= 1) {
        ui.slice = s;
        break;
      }
    ui.follow = -1;
  }
  // Region engine: every region can be selected (the per-region parameters cover the first 64).
  ui.slice = gl::clampSafe(ui.slice, 0, std::max(0, (rv.on ? nSl : std::min(nSl, kMaxSlices)) - 1));
  const int k = ui.slice;
  const bool hasParams = k < kMaxSlices;
  const int kp = std::min(k, kMaxSlices - 1);  // parameter slot of the selected region
  const int base = ed::ival(st, SlBaseNote, 60);
  const bool classic = !rv.on;
  const bool manual = classic && lMode(st) == SlModeManual;
  // A loop that brought its own regions plays them as stored: only the Sound page applies to it.
  ui.tab = rv.on ? 0 : std::clamp(ui.tab, 0, 5);
  // Keys of every region (region engine: from the key map, one pass).
  std::vector<int> keyOf(static_cast<size_t>(nSl), -1);
  if (rv.on) {
    for (int kk = 127; kk >= 0; --kk)
      for (int e : rv.km[0][static_cast<size_t>(kk)])
        if (e >= 0 && e < nSl) keyOf[static_cast<size_t>(e)] = kk;
  } else {
    for (int s = 0; s < nSl; ++s) {
      const int kk = ed::ival(st, lParam2(s, SliceKey), -1);
      keyOf[static_cast<size_t>(s)] = kk >= 0 ? kk : base + s;
    }
  }
  auto sliceKey = [&](int s) { return s >= 0 && s < nSl ? keyOf[static_cast<size_t>(s)] : -1; };
  const playlight::RegionLights& play = regionLights(a, t, nSl);  // J-186: the regions sounding now
  const double frames = smp ? static_cast<double>(smp->frames()) : 1.0;
  const double rate = smp && smp->sampleRate > 0 ? smp->sampleRate : 44100.0;
  // Region end (frames) for the shading.
  auto sliceEnd = [&](int s) {
    if (rv.on) return static_cast<double>(rv.ends[static_cast<size_t>(s)]);
    double s1 = s + 1 < nSl ? static_cast<double>(starts[static_cast<size_t>(s + 1)]) : frames;
    float e = ed::val(st, lParam2(s, SliceEnd), -1);
    if (e >= 0) s1 = std::min(s1, static_cast<double>(e) * frames);
    return s1;
  };
  auto keyName = [&](int s) {
    const int kk = sliceKey(s);
    return kk >= 0 ? ed::noteName(kk) : std::string("-");
  };
  // J-182: classic engine names belong to hand-set markers (marker slot -> name, kept after the sample path).
  const std::map<int, std::string> classicNames = manual ? layerNames(st.data) : std::map<int, std::string>();
  auto regionName = [&](int s) {
    if (rv.on) return static_cast<size_t>(s) < rv.md.decks[0].regions.size() ? rv.md.decks[0].regions[static_cast<size_t>(s)].name : std::string();
    if (classicNames.empty() || s < 0 || s >= nSl) return std::string();
    const auto it = classicNames.find(nearestMarkerParam(st, static_cast<double>(starts[static_cast<size_t>(s)]) / frames));
    return it == classicNames.end() ? std::string() : it->second;
  };
  auto regionLabel = [&](int s) {  // "12  Kick  ·  D5"
    std::string l = std::to_string(s + 1);
    const std::string nm = regionName(s);
    if (!nm.empty()) l += "  " + nm;
    return l + "  \xC2\xB7  " + keyName(s);
  };
  auto audition = [&](int s) {
    const int key = sliceKey(s);
    if (t.isChannel() && key >= 0) a.engine.noteOn(t.owner, key, 0.9f), a.engine.noteOff(t.owner, key);
  };
  // ---- the wave view: target (goFrom..goTo) and the shown view gliding to it.
  auto sane = [](double& f, double& to) {
    if (!(to - f > 1e-9) || f < 0 || to > 1) f = 0, to = 1;
  };
  sane(ui.viewFrom, ui.viewTo), sane(ui.goFrom, ui.goTo);
  {
    const double e = 1.0 - std::exp(-static_cast<double>(ImGui::GetIO().DeltaTime) * 22.0);
    ui.viewFrom += (ui.goFrom - ui.viewFrom) * e, ui.viewTo += (ui.goTo - ui.viewTo) * e;
    if (std::fabs(ui.viewFrom - ui.goFrom) + std::fabs(ui.viewTo - ui.goTo) < 1e-7 * (ui.goTo - ui.goFrom) + 1e-12) ui.viewFrom = ui.goFrom, ui.viewTo = ui.goTo;
  }
  auto setView = [&](double from, double to) {
    const double minW = smp && smp->frames() > 64 ? 32.0 / frames : 0.001;
    double w = gl::clampSafe(to - from, minW, 1.0);
    from = gl::clampSafe(from, 0.0, 1.0 - w);
    ui.goFrom = from, ui.goTo = from + w;
  };
  auto jumpView = [&](double from, double to) {
    setView(from, to);
    ui.viewFrom = ui.goFrom, ui.viewTo = ui.goTo;
  };
  auto zoom = [&](double factor, double around) {  // around: fraction of the sample kept in place
    const double w = (ui.goTo - ui.goFrom) * factor;
    const double rel = (around - ui.goFrom) / std::max(1e-12, ui.goTo - ui.goFrom);
    setView(around - rel * w, around - rel * w + w);
  };
  auto regionSpan = [&](int s) {
    return std::make_pair(static_cast<double>(starts[static_cast<size_t>(s)]) / frames, sliceEnd(s) / frames);
  };
  auto showRegion = [&](int s) {  // scrolls the region into view (zoom kept unless it does not fit)
    if (s < 0 || s >= nSl || !smp) return;
    const auto [a0, a1] = regionSpan(s);
    if (a0 >= ui.goFrom && a1 <= ui.goTo) return;
    const double w = std::max(ui.goTo - ui.goFrom, (a1 - a0) * 1.2);
    setView((a0 + a1) * 0.5 - w * 0.5, (a0 + a1) * 0.5 + w * 0.5);
  };
  auto fitRegion = [&](int s) {
    if (s < 0 || s >= nSl || !smp) return;
    const auto [a0, a1] = regionSpan(s);
    setView(a0 - (a1 - a0) * 0.15, a1 + (a1 - a0) * 0.15);
  };
  auto selectRegion = [&](int s) {
    ui.slice = gl::clampSafe(s, 0, std::max(0, nSl - 1));
    showRegion(ui.slice);
  };
  // ---- actions shared by buttons and menus.
  auto loadLoop = [&]() {
    PluginTarget tt = t;
    a.fileDialog = {};
    a.fileDialog.open = true;
    a.fileDialog.title = "Load loop";
    const char* h = gl::platform::homeEnv();
    a.fileDialog.dir = file.empty() ? (h ? h : ".") : fs::path(file).parent_path().string();
    a.fileDialog.exts = audioFileExtensions();
    a.fileDialog.onOk = [&a, tt](const std::string& p) { urlimportui::loadPluginSample(a, tt, p); };
  };
  // K-217: layer B is cut by its own markers: slicing it writes them (A's mode stays).
  auto setLayerCuts = [&](const std::vector<int64_t>& cuts, const char* what) {
    if (!smp) return;
    PluginState ns = st;
    for (int m = 0; m < kMaxSlices; ++m)
      ns.params[static_cast<size_t>(lMarker(m))] =
          m < static_cast<int>(cuts.size()) ? static_cast<float>(static_cast<double>(cuts[static_cast<size_t>(m)]) / frames) : -1.f;
    ns.data = withLayerNames(st.data, {});
    setPluginState(a, t, ns, what);
  };
  // J-190: the beat grid's cell (choosing one slices on the grid), meter and options.
  auto setGridDiv = [&](int div) {
    if (g_layer == 1) {  // K-217: layer B: the grid's cuts become its markers (once the beat is found)
      PluginState gs = st;
      gs.params[static_cast<size_t>(SlGridDiv)] = static_cast<float>(div);
      gs.params[static_cast<size_t>(SlMode)] = static_cast<float>(SlModeGrid);
      const kerfgrid::ResultPtr r = smp ? kerfgrid::resultFor(gs, smp, false) : nullptr;
      if (r && !r->analysing) setLayerCuts(r->cuts, "slice layer B on the beat grid");
      else a.notify(i18n::tr("Finding the beat of the loop... try again in a moment"), true);
      return;
    }
    PluginState ns = st;
    ns.params[static_cast<size_t>(SlGridDiv)] = static_cast<float>(div);
    ns.params[static_cast<size_t>(SlMode)] = static_cast<float>(SlModeGrid);
    setPluginState(a, t, ns, "slice on the beat grid");
  };
  auto setMode = [&](int mode) {
    if (g_layer == 1 && smp && mode != SlModeManual) {  // K-217: layer B is sliced into its own markers
      if (mode == SlModeGrid) setGridDiv(kerfgrid::settingsOf(st).division);
      else setLayerCuts(computeSlices(*smp, mode, ed::val(st, SlSensitivity, 0.5f), ed::val(st, SlMinGap, 0.06f)), "slice layer B");
      return;
    }
    a.doc.setParam(t.pid(SlMode), mode, false);
  };
  auto clearMarkers = [&]() {
    PluginState ns = st;
    for (int m = 0; m < kMaxSlices; ++m) ns.params[static_cast<size_t>(lMarker(m))] = m == 0 ? 0.f : -1.f;
    ns.data = withLayerNames(st.data, {});  // J-182: their names go with them
    setPluginState(a, t, ns, "clear slice markers");
  };
  auto addMarkerAt = [&](int64_t frame) {  // classic engine: a manual marker at a frame (one undo step)
    if (!smp) return;
    for (int s = 0; s < nSl; ++s)
      if (std::llabs(starts[static_cast<size_t>(s)] - frame) <= 1) {  // J-182: a marker is there already (snapping lands on it): select it
        ui.slice = s;
        return;
      }
    PluginState ns = manualState(st, starts, smp.get());
    auto names = layerNames(ns.data);
    for (int q = 0; q < kMaxSlices; ++q)
      if (ns.params[static_cast<size_t>(lMarker(q))] < 0) {
        ns.params[static_cast<size_t>(lMarker(q))] = static_cast<float>(static_cast<double>(frame) / frames);
        names.erase(q);  // a free slot keeps no old name
        ns.data = withLayerNames(ns.data, names);
        ui.lastAdd = frame;
        ui.follow = frame;
        setPluginState(a, t, ns, "add slice marker");
        return;
      }
    a.notify(i18n::tr("Every marker is in use (64)"), true);
  };
  auto setLayer = [&](int l) { a.doc.setParam(t.pid(SlLayer), l, false); };
  // K-217: layer A's cuts, settings and marker names onto layer B (one undo step); B shown.
  auto copyAToB = [&]() {
    PluginState ns = st;
    const int saved = g_layer;
    g_layer = 0;
    const bool gridA = ed::ival(st, SlMode) == SlModeGrid;
    const kerfgrid::ResultPtr ka = gridA && smp ? kerfgrid::resultFor(st, smp, false) : nullptr;
    const std::vector<int64_t> cutsA = gridA ? (ka && !ka->analysing ? ka->cuts : std::vector<int64_t>()) : sliceStarts(st, smp.get());
    const bool manualA = ed::ival(st, SlMode) == SlModeManual;
    g_layer = saved;
    for (int q = 0; q < kMaxSlices; ++q) {
      float m = -1.f;
      if (manualA) m = ed::val(st, slMarker(q), -1);
      else if (smp && q < static_cast<int>(cutsA.size())) m = static_cast<float>(static_cast<double>(cutsA[static_cast<size_t>(q)]) / frames);
      ns.params[static_cast<size_t>(layerPid(1, slMarker(q)))] = m;
      for (int f = 0; f < SliceFields; ++f) ns.params[static_cast<size_t>(layerPid(1, slParam(q, f)))] = ed::val(st, slParam(q, f));
      for (int f = 0; f < SliceFields2; ++f) ns.params[static_cast<size_t>(layerPid(1, slParam2(q, f)))] = ed::val(st, slParam2(q, f));
      for (int f = 0; f < SliceFields3; ++f) ns.params[static_cast<size_t>(layerPid(1, slParam3(q, f)))] = ed::val(st, slParam3(q, f));
    }
    std::map<int, std::string> names;
    for (const auto& [slot, nm] : kerfmarks::namesOf(st.data))
      if (slot < kMaxSlices) names[slot] = nm, names[slot + kMaxSlices] = manualA ? nm : std::string();
    ns.data = kerfmarks::withNames(st.data, names);
    ns.params[static_cast<size_t>(SlLayer)] = 1.f;
    setPluginState(a, t, ns, "copy layer A to B");
  };
  auto clearLayerB = [&]() {  // layer B cuts where A does again
    PluginState ns = st;
    for (int q = 0; q < kMaxSlices; ++q) ns.params[static_cast<size_t>(layerPid(1, slMarker(q)))] = -1.f;
    std::map<int, std::string> names;
    for (const auto& [slot, nm] : kerfmarks::namesOf(st.data))
      if (slot < kMaxSlices) names[slot] = nm;
    ns.data = kerfmarks::withNames(st.data, names);
    setPluginState(a, t, ns, "layer B cuts where A does");
  };
  auto layerMenuItems = [&]() {
    const bool on = classic && ed::val(st, SlEngine, 0) < 0.5f;
    if (ImGui::MenuItem(i18n::tr("Show and play layer A"), nullptr, g_layer == 0, on)) setLayer(0);
    if (ImGui::MenuItem(i18n::tr("Show and play layer B"), nullptr, g_layer == 1, on)) setLayer(1);
    if (ImGui::MenuItem(i18n::tr("Copy layer A to B"), nullptr, false, on && smp)) copyAToB();
    if (ImGui::MenuItem(i18n::tr("Layer B cuts where A does"), nullptr, false, on && layerBCut(st))) clearLayerB();
    const int lk = ed::ival(st, SlLayerKey, -1);
    if (ImGui::BeginMenu(i18n::tr("Layer switch keys"), on)) {
      if (ImGui::MenuItem(i18n::tr("Off"), nullptr, lk < 0)) a.doc.setParam(t.pid(SlLayerKey), -1, false);
      for (int kk = 0; kk < 48; ++kk) {
        const std::string lb = ed::noteName(kk) + " (A) / " + ed::noteName(kk + 1) + " (B)##lk" + std::to_string(kk);
        if (ImGui::MenuItem(lb.c_str(), nullptr, lk == kk)) a.doc.setParam(t.pid(SlLayerKey), kk, false);
      }
      ImGui::EndMenu();
    }
  };
  auto resetKeys = [&]() {  // every region back on its automatic key (base note upwards)
    PluginState ns = st;
    for (int s = 0; s < kMaxSlices; ++s) ns.params[static_cast<size_t>(lParam2(s, SliceKey))] = -1.f;
    setPluginState(a, t, ns, "map regions from the base note");
  };
  auto resetRegion = [&](int s, bool all) {  // per-region settings back to their defaults
    const PluginInfo* info = findPlugin("gl.slicer");
    if (!info) return;
    PluginState ns = st;
    for (int q = all ? 0 : s; q <= (all ? kMaxSlices - 1 : s); ++q) {
      for (int f = 0; f < SliceFields; ++f)
        ns.params[static_cast<size_t>(lParam(q, f))] = static_cast<float>(info->params[static_cast<size_t>(lParam(q, f))].def);
      for (int f = 0; f < SliceFields2; ++f)
        ns.params[static_cast<size_t>(lParam2(q, f))] = static_cast<float>(info->params[static_cast<size_t>(lParam2(q, f))].def);
    }
    setPluginState(a, t, ns, all ? "reset every region" : "reset region");
  };
  auto assignKey = [&](int s, int key) {
    if (s < 0 || s >= kMaxSlices || key < 0 || key > 127) return;
    a.doc.setParam(t.pid(lParam2(s, SliceKey)), key, false);
  };
  // Region s in song ticks (start, length): at the loop's own speed, or stretched to its beats (Fit tempo).
  auto regionTicks = [&](int s) {
    const Song& song = a.doc.song();
    const double s0 = static_cast<double>(starts[static_cast<size_t>(s)]), s1 = sliceEnd(s);
    const double beatsPerFrame = classic && ed::bval(st, SlFitTempo) ? ed::val(st, SlLoopBeats, 4) / frames : song.tempo / 60.0 / rate;
    const double ppq = static_cast<double>(song.ppq);
    return std::make_pair(static_cast<Tick>(std::llround(s0 * beatsPerFrame * ppq)), static_cast<Tick>(std::max(1.0, std::round((s1 - s0) * beatsPerFrame * ppq))));
  };
  auto dumpScore = [&]() {  // every region as a note at its place in the loop, into the current pattern
    if (!t.isChannel() || nSl == 0) return;
    if (a.curPattern == kNoId) {
      a.notify(i18n::tr("Select a pattern first"), true);
      return;
    }
    std::vector<Note> notes;
    for (int s = 0; s < nSl; ++s) {
      const int key = sliceKey(s);
      if (key < 0 || key > 127) continue;
      Note n;
      std::tie(n.start, n.length) = regionTicks(s);
      n.pitch = key;
      notes.push_back(n);
    }
    a.doc.setNotes(a.curPattern, t.owner, notes, "dump regions to the piano roll");
    a.notify(i18n::tr("Regions written to the piano roll"));
  };
  const double loopBeats = ed::val(st, SlLoopBeats, 4);
  // Tempo of the loop: at its length in beats (Fit tempo), else the power-of-two
  // beat count that lands between 80 and 160 BPM.
  // The part of the file that loops: a loop file's own loop region, else all of it.
  const double loopLen = smp ? static_cast<double>(loopfile::loopFramesOf(smp->path, static_cast<int64_t>(smp->frames()))) : 0.0;
  const double loopSecs = smp && smp->sampleRate > 0 ? loopLen / smp->sampleRate : 0.0;
  const double gridBeats = smp ? kerfmarks::loopBeats(loopSecs, classic && ed::bval(st, SlFitTempo), loopBeats) : 0.0;
  // J-190: on the beat grid, the grid it cuts on (detected beats, or the loop-length grid in its meter).
  const bool detectedGrid = gridMode && kg && kg->source == kerfgrid::SourceDetected;
  const double tempoEst = gridMode && kg ? kg->bpm : loopSecs > 0 ? gridBeats * 60.0 / loopSecs : 0.0;

  // ---- J-182: the loop's grid (4/4 over its beats), snapping, ruler and positions.
  const kerfmarks::Grid tg = gridMode && kg ? kg->timeGrid() : kerfmarks::straightGrid(smp ? kerfmarks::framesPerBeat(loopLen, gridBeats) : 0.0);
  const double fpb = tg.fpb;
  const int bpb = std::max(1, tg.beatsPerBar);
  // K-505: the loop to Seltmann (a new channel after this one, or a Seltmann channel it fills; one
  // undo step): its regions with the same starts and ends, its tempo (detected beats, warp markers)
  // as Seltmann's beat grid, the sequence playing every region once, in order. Kerf stays as it is.
  auto sendSeltmann = [&](ObjectId target) {
    if (!t.isChannel() || nSl == 0 || !smpLoaded) return;
    std::string why;
    if (target == kNoId && (!xm::canAddChannel(a.doc.song(), &why) || !xm::canUseInstrument(a.doc.song(), packs::seltmann::kType, &why))) {
      a.notify(why, true);
      return;
    }
    packs::seltmann::KerfLoop kl;
    kl.cuts = starts;
    kl.end = static_cast<int64_t>(std::llround(sliceEnd(nSl - 1)));
    kl.bpm = tempoEst;
    kl.beatsPerBar = bpb;
    if (gridMode && kg && !kg->analysing && kg->source == kerfgrid::SourceDetected) kl.beats = kg->grid;
    if (!regionModel) {
      const SampleWarp sw = sampleWarpOf(st);
      if (sw.active()) kl.warp = sw.markers;
    }
    if (classic)
      for (int s = 0; s < nSl && s < kMaxSlices; ++s) {
        kl.pitch.push_back(ed::val(st, lParam(s, SlicePitch), 0));
        kl.gain.push_back(ed::val(st, lParam(s, SliceGain), 0));
        kl.reverse.push_back(ed::bval(st, lParam(s, SliceReverse)));
      }
    packs::seltmann::Model m;
    if (!packs::seltmann::modelFromKerf(*smpLoaded, kl, m)) {
      a.notify(i18n::tr("Nothing to send: the loop has no regions"), true);
      return;
    }
    const ObjectId kerfId = t.owner;
    a.later([&a, kerfId, target, path = file, m] {  // next frame: the step adds a channel, and this editor holds its state
      const ObjectId id = packs::seltmann::sendKerfLoop(a.doc, kerfId, target, path, m);
      if (id == kNoId) return;
      a.openChannelWindow(id);
      a.notify(i18n::tr("Sent to Seltmann: the regions play in order, ready to rearrange"));
    });
  };
  // K-504: a Shuttle on this channel's mixer track (or one picked) that follows these regions: its
  // volume slot 36 opens on every region start, as long as the loop's bars (one undo step).
  auto sendShuttle = [&](ObjectId track, int slot) {
    if (!t.isChannel() || nSl == 0 || !smpLoaded) return;
    const ObjectId kerfId = t.owner;
    a.later([&a, kerfId, track, slot] {  // next frame: the step changes the mixer
      std::string why;
      const Channel* kc = a.doc.song().channel(kerfId);
      const ObjectId to = slot >= 0 ? track : (kc && kc->mixerTrack != kNoId ? kc->mixerTrack : a.doc.song().masterId());
      const int used = shuttlekerf::sendToShuttle(a.doc, kerfId, track, slot, false, &why);
      if (used < 0) {
        a.notify(i18n::tr(why.c_str()), true);
        return;
      }
      a.fxEditor = {to, used};
      a.focusWindow = "###fxeditor";
      a.notify(i18n::tr("Sent to Shuttle: its gate opens on every region start"));
    });
  };
  const int snap = std::clamp(ed::ival(st, SlSnap), 0, kerfmarks::SnapCount - 1);
  const bool snapZero = ed::bval(st, SlSnapZero);
  const bool barsRuler = ed::ival(st, SlRuler) == kerfmarks::RulerBars;
  const bool gridShown = ed::bval(st, SlGridLines, true);
  const int rulerUnit = barsRuler ? kerfmarks::UnitBars : kerfmarks::UnitSeconds;
  auto posText = [&](double f) { return kerfmarks::formatPosition(f, rulerUnit, rate, tg); };
  auto snapped = [&](double f, bool bypass) {
    // Alt ("free") bypasses every snap, the zero crossings too, so the marker lands under the pointer (snapFrame already
    // returns at SnapOff before its zero step; K-538 case kerf_alt_free)
    return kerfmarks::snapFrame(smp.get(), std::llround(f), bypass ? static_cast<int>(kerfmarks::SnapOff) : snap, snapZero && !bypass, tg);
  };
  // Markers that can move: every region start (region engine), the cuts after the first (classic).
  auto canMove = [&](int s) { return smp && s >= 0 && s < nSl && (rv.on || (s > 0 && s < kMaxSlices)); };
  // Moves region s's start marker to a frame (one undo step) and keeps the region selected.
  auto moveMarker = [&](int s, int64_t to) {
    if (!canMove(s)) return;
    to = gl::clampSafe<int64_t>(to, 0, static_cast<int64_t>(frames) - 1);
    if (to == starts[static_cast<size_t>(s)]) return;
    if (rv.on) {
      moveRegionStart(a, t, st, rv, s, to, smp.get());
    } else if (manual) {
      const int mp = nearestMarkerParam(st, static_cast<double>(starts[static_cast<size_t>(s)]) / frames);
      if (mp < 0) return;
      a.doc.setParam(t.pid(lMarker(mp)), static_cast<float>(static_cast<double>(to) / frames), false);
    } else {
      PluginState ns = manualState(st, starts, smp.get());
      ns.params[static_cast<size_t>(lMarker(s))] = static_cast<float>(static_cast<double>(to) / frames);
      setPluginState(a, t, ns, "move slice marker");
    }
    ui.follow = to;
  };
  auto nudge = [&](int s, int dir) {
    if (canMove(s)) moveMarker(s, kerfmarks::nudgeFrame(smp.get(), starts[static_cast<size_t>(s)], dir, snap, snapZero, tg));
  };
  auto canRename = [&](int s) { return smp && s >= 0 && s < nSl && (rv.on || s < kMaxSlices); };
  auto renameRegion = [&](int s, const std::string& typed) {
    if (!canRename(s)) return;
    const std::string nm = kerfmarks::cleanName(typed);
    if (nm == regionName(s)) return;
    if (rv.on) {
      slicex::Model md = rv.md;
      md.decks[0].regions[static_cast<size_t>(s)].name = nm;
      PluginState ns = st;
      ns.data = slicex::sampleOf(st.data) + "\n" + slicex::writeText(md);
      setPluginState(a, t, ns, "rename region");
      return;
    }
    // Classic: the name belongs to the region's marker (hand-set markers first, one undo step).
    PluginState ns = manualState(st, starts, smp.get());
    const int slot = manual ? nearestMarkerParam(ns, static_cast<double>(starts[static_cast<size_t>(s)]) / frames) : s;
    if (slot < 0) return;
    auto names = layerNames(ns.data);
    if (nm.empty()) names.erase(slot);
    else names[slot] = nm;
    ns.data = withLayerNames(ns.data, names);
    setPluginState(a, t, ns, "rename region");
  };
  auto removeMarker = [&](int s) {  // classic hand-set marker (and its name)
    if (!manual || !canMove(s)) return;
    const int mp = nearestMarkerParam(st, static_cast<double>(starts[static_cast<size_t>(s)]) / frames);
    if (mp < 0) return;
    PluginState ns = st;
    ns.params[static_cast<size_t>(lMarker(mp))] = -1.f;
    auto names = layerNames(ns.data);
    names.erase(mp);
    ns.data = withLayerNames(ns.data, names);
    setPluginState(a, t, ns, "remove slice marker");
  };
  auto beginRename = [&](int s) {
    if (!canRename(s)) return;
    ui.edit = s, ui.openRename = true;
    std::snprintf(ui.nameBuf, sizeof ui.nameBuf, "%s", regionName(s).c_str());
  };
  auto beginPosition = [&](int s) {
    if (!canMove(s)) return;
    ui.edit = s, ui.openPos = true, ui.posBad = false;
    ui.posUnit = -1;
    std::snprintf(ui.posBuf, sizeof ui.posBuf, "%s", posText(static_cast<double>(starts[static_cast<size_t>(s)])).c_str());
  };
  auto setSnap = [&](int m) { a.doc.setParam(t.pid(SlSnap), m, false); };

  // ======================================================================= the form
  // One grid (form units, 820 wide): margins 12, cards 8 apart, card insets 10, one control
  // height (24; the top bar 26), knob rows on shared centre lines.
  //   top bar (10, 26 high): the nine menus, the loop, transport, display modes, keyboard switch;
  //   wave card (262 high): cutting row (mode, grid, layer, tools), the wave view (flags, wave,
  //     ruler), the sample row (read-outs, ruler unit, snap, length, zoom);
  //   Region card (300 wide) and the page card beside it (268 high);
  //   keyboard card (52 high). Display modes hide the wave card or the region row; compact keeps one row.
  constexpr float W = kFormW, L = 12, R = kFormW - 12, kIn = 10;
  constexpr float kWaveLo = 190, kWaveHi = 620;  // K-492: the splitter's range for the wave card (design px)
  constexpr float kTopH = 26, kWaveMinH = 262, kPanelH = 268, kKeysH = 52, kCompactH = 78, kGap = 8, kRegionW = 300;
  const bool waveOn = ui.display == 0 || ui.display == 2;
  const bool panelOn = ui.display == 0 || ui.display == 1;
  const bool compactOnly = ui.display == 3;
  float H = 10 + kTopH + kGap;
  if (compactOnly) {
    H += kCompactH + kGap;
  } else {
    if (waveOn) H += kWaveMinH + kGap;
    if (panelOn) H += kPanelH + kGap;
  }
  if (ui.keys) H += kKeysH + kGap;
  H += 2;
  // K-492: the wave card is as tall as the user set it with the splitter under it (kept on this computer, design px;
  // 0 = the form's 262), never more than its window has room for. It no longer takes all the window's height (in a
  // tall window it ballooned to the screen's height): extra room is left under the form, the cards at their size.
  float waveH = kWaveMinH;
  if (waveOn && !compactOnly && !browserui::thumbMode()) {
    const double set = a.settings.getNumber("kerf.waveHeight");
    float want = ui.splitDrag ? ui.splitLive : set > 0 ? static_cast<float>(set) : kWaveMinH;
    if (!std::isfinite(want)) want = kWaveMinH;
    waveH = std::clamp(std::round(want), kWaveLo, kWaveHi);
    H += waveH - kWaveMinH;
    const float room = edzoomui::roomBelow();  // the plugin window's room (design px below here), 0 elsewhere
    if (room > 0) {
      const float over = H - std::floor(room * W / width - 2);
      if (over > 0) {
        const float give = std::min(over, waveH - std::min(waveH, kWaveMinH));
        waveH -= give, H -= give;
      }
      // the height past the form's is the editor's stretch: its zoom is fitted to the form at 262, so a taller wave
      // card never makes the editor smaller (it gives way to the room instead)
      edzoomui::stretched(std::max(0.0f, waveH - kWaveMinH) * width / W);
    }
  }
  // Scaled down to fit a short window (J-181), never below kMinScale (J-183: under that the window scrolls); a wave
  // card taller than the form's gives its extra height first.
  float w = width;
  if (!browserui::thumbMode()) {
    const float avail = ui::EditorArea().y - ImGui::GetCursorPosY() - ImGui::GetStyle().WindowPadding.y - 2;
    if (H * width / W > avail && avail > 0) {
      if (waveOn && !compactOnly) {
        const float give = std::min(H - std::floor(avail * W / width), waveH - std::min(waveH, kWaveMinH));
        if (give > 0) waveH -= give, H -= give;
      }
      if (H * width / W > avail) {
        w = std::max(width * kMinScale, std::floor(avail * W / H));
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x + std::floor((width - w) * 0.5f), ImGui::GetCursorScreenPos().y));
      }
    }
  }
  const dusk::Canvas cv = dusk::begin(w, W, H);
  ImDrawList* dl = cv.dl;
  iskin::Skin root;  // the same canvas for the layout audit and the traced places
  root.o = cv.o;
  root.s = cv.s;
  const bool dark = cv.c.dark;
  const ImU32 cSlice = theme::litRole(theme::role::kSlice), cGraph = theme::litRole(theme::role::kGraph), cMod = theme::litRole(theme::role::kPaint),
              cLfo = theme::litRole(theme::role::kLfo[0]), cEnv = theme::litRole(theme::role::kDraw), cWarp = theme::litRole(theme::role::kWarp);
  const ImU32 cLit = theme::mix(cv.c.hot, cv.c.textHi, 0.35f);  // J-186: a sounding region
  const ImU32 flagInk = dark ? cv.c.stageBg : theme::pal().paper;
  static const bool trace = std::getenv("GRIDLINE_KERF_TRACE") != nullptr;
  kerf::auditBegin(trace && !browserui::thumbMode());
  // A control's box for the layout audit: controls with the same top share one row (and its height).
  auto ctl = [&](const char* id, float x, float y, float bw, float bh) { kerf::auditBox(id, root, x, y, bw, bh, 9000 + static_cast<int>(y)); };
  auto kctl = [&](const char* id, float x, float y, float bw, float bh) { kerf::auditBox(id, root, x, y, bw, bh, -1); };
  std::string traceLine;
  auto traceRect = [&](const char* name, ImVec2 p, ImVec2 q) {
    if (!trace) return;
    char b[96];
    std::snprintf(b, sizeof b, " %s=%.0f,%.0f,%.0f,%.0f", name, static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(q.x),
                  static_cast<double>(q.y));
    traceLine += b;
  };
  auto traceBox = [&](const char* name, float x, float y, float bw, float bh) { traceRect(name, cv.p(x, y), cv.p(x + bw, y + bh)); };
  // Text in a box (registered with the audit: its ink against its box).
  auto text = [&](float x, float y, float bw, float bh, const char* s, ImU32 col, float pt = 10.0f, int align = 0, ImFont* font = nullptr) {
    if (!s || !*s) return;
    duskfree::label(cv, x, y, bw, bh, s, col, pt, align, font);
    if (kerf::auditOn()) {
      ImGui::PushFont(font, cv.font(pt));
      const float ink = ui::TextSizeExact(s).x;
      ImGui::PopFont();
      kerf::auditText(s, cv.p(x, y), cv.p(x + bw, y + bh), ink, cv.font(pt));
    }
  };
  auto caps = [&](float x, float y, float bw, const char* s) { text(x, y, bw, 12, s, cv.c.textDim, 9.6f, 0, app().fontMonoBold); };  // K-492: AA (faint is for disabled)
  // A knob of a parameter in a cell `cellW` wide (centre cx, top y); its label is checked against the cell.
  auto knob = [&](const char* id, int param, float cx, float y, float diam, float cellW, const char* lbl, ImU32 tint,
                  const std::function<std::string(double)>& fmt = {}) {
    dusk::tintKnob(a, t, cv, param, cx, y, diam, lbl, cellW, tint, false, fmt);
    kctl(id, cx - cellW * 0.5f, y, cellW, diam + 30);
    if (kerf::auditOn() && lbl) {
      const char* s = i18n::tr(lbl);
      ImGui::PushFont(nullptr, cv.font(9.8f));
      const float ink = ui::TextSizeExact(s).x;
      ImGui::PopFont();
      kerf::auditText(s, cv.p(cx - cellW * 0.5f, y + diam + 3), cv.p(cx + cellW * 0.5f, y + diam + 16), ink, cv.font(9.8f));
    }
  };
  // A faded veil over a part that does nothing in the current engine (its controls are disabled by the caller).
  auto veil = [&](float x, float y, float bw, float bh) { dl->AddRectFilled(cv.p(x, y), cv.p(x + bw, y + bh), theme::withAlpha(cv.c.cardBot, 0.62f), cv.d(3)); };
  using duskfree::field;
  using duskfree::iconBtn;
  using duskfree::seg;
  using duskfree::textBtn;
  // The detected meter as text ("4/4", "3/4", "6/8"; "" when the grid is not a detected one).
  auto detectedMeter = [&]() -> std::string {
    if (!kg || kg->source != kerfgrid::SourceDetected || !kg->grid) return std::string();
    return kg->compound && kg->beatsPerBar == 2 ? std::string("6/8") : std::to_string(kg->beatsPerBar) + "/4";
  };
  // The beat grid menu (the grid field and the Regions menu): cells, meter, options, status.
  auto gridMenuItems = [&]() {
    const kerfgrid::Settings gs = kerfgrid::settingsOf(st);
    ImGui::TextDisabled("%s", i18n::tr("Slice on the beat grid"));
    for (int d = 0; d < kerfgrid::DivCount; ++d) {
      if (d == kerfgrid::Div4T) ImGui::Separator();
      char lb[48];
      std::snprintf(lb, sizeof lb, "%s##griddiv%d", kerfgrid::divisionName(d), d);
      if (ImGui::MenuItem(lb, nullptr, gridMode && gs.division == d, classic && smp)) setGridDiv(d);
      char id[24];
      std::snprintf(id, sizeof id, "griddiv%d", d);
      traceRect(id, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    }
    ImGui::Separator();
    if (ImGui::BeginMenu(i18n::tr(C_("time signature", "Meter")), classic)) {
      for (int m = 0; m < kerfgrid::MeterCount; ++m) {
        std::string lb = m == kerfgrid::MeterDetected ? std::string(i18n::tr("As detected")) : std::string(kerfgrid::meterName(m));
        if (m == kerfgrid::MeterDetected && gs.meter == kerfgrid::MeterDetected && !detectedMeter().empty()) lb += " (" + detectedMeter() + ")";
        lb += "##gridmeter" + std::to_string(m);
        if (ImGui::MenuItem(lb.c_str(), nullptr, gs.meter == m)) a.doc.setParam(t.pid(SlGridMeter), m, false);
      }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Move the cuts onto the nearest hits"), nullptr, gs.hits, classic)) a.doc.setParam(t.pid(SlGridHits), gs.hits ? 0 : 1, false);
    if (ImGui::MenuItem(i18n::tr("Then the nearest zero crossing"), nullptr, gs.zero, classic)) a.doc.setParam(t.pid(SlGridZero), gs.zero ? 0 : 1, false);
    if (ImGui::MenuItem(i18n::tr("Follow the detected beats"), nullptr, gs.follow, classic)) a.doc.setParam(t.pid(SlGridFollow), gs.follow ? 0 : 1, false);
    ImGui::Separator();
    if (!smp) {
      ImGui::TextDisabled("%s", i18n::tr("No loop loaded"));
    } else if (kg && kg->analysing) {
      ImGui::TextDisabled("%s %.0f%%", i18n::tr("Finding the beat..."), static_cast<double>(kg->progress() * 100.0f));
    } else if (kg && kg->source == kerfgrid::SourceDetected) {
      ImGui::TextDisabled("%s: %.1f BPM", i18n::tr("Detected beat"), kg->bpm);
    } else if (kg) {
      ImGui::TextDisabled("%s: %.1f BPM", kg->failed ? i18n::tr("No beat found, the loop length") : i18n::tr("The loop length"), kg->bpm);
    }
    if (kg && kg->found > kMaxSlices) ImGui::TextDisabled("%s", i18n::tr("Only the first 64 slices are kept"));
  };
  // J-182: snapping (grid sizes of the loop, zero crossings), then the zero crossing, the grid lines.
  auto snapMenuItems = [&](bool traced) {
    static const char* const names[kerfmarks::SnapCount] = {i18n::N_("No snapping"), i18n::N_("Zero crossings"), i18n::N_("Bar"),
                                                            i18n::N_("Half bar"), i18n::N_("Beat"), i18n::N_("1/2 beat"),
                                                            i18n::N_("1/3 beat (triplets)"), i18n::N_("1/4 beat"),
                                                            i18n::N_("1/6 beat (triplets)"), i18n::N_("1/8 beat")};
    for (int m = 0; m < kerfmarks::SnapCount; ++m) {
      if (m == kerfmarks::SnapBar) ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr(names[m]), nullptr, snap == m, m < kerfmarks::SnapBar || fpb > 0)) setSnap(m);
      if (traced) {
        char id[16];
        std::snprintf(id, sizeof id, "snapitem%d", m);
        traceRect(id, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
      }
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Then the nearest zero crossing"), nullptr, snapZero, kerfmarks::isGrid(snap)))
      a.doc.setParam(t.pid(SlSnapZero), snapZero ? 0 : 1, false);
    if (ImGui::MenuItem(i18n::tr("Beat grid lines"), nullptr, gridShown)) a.doc.setParam(t.pid(SlGridLines), gridShown ? 0 : 1, false);
    ImGui::Separator();
    ImGui::TextDisabled("%s", i18n::tr("Hold Alt while dragging: no snapping"));
  };
  auto removeLoop = [&]() {
    PluginState ns = st;
    ns.data.clear();
    setPluginState(a, t, ns, "remove loop");
  };
  auto addMarkerMid = [&]() {  // a marker in the middle of the selected region (snapped)
    if (smp && nSl > 0) addMarkerAt(snapped((static_cast<double>(starts[static_cast<size_t>(k)]) + sliceEnd(k)) * 0.5, false));
  };

  // ---------------------------------------------------------------- top bar: the nine menus
  auto menuBar = [&](float x, float y, float cellW, float h) {
    static const char* const names[9] = {i18n::N_("File"), i18n::N_("Sample"), i18n::N_("Edit"), i18n::N_("Tools"), i18n::N_("Regions"),
                                         i18n::N_("View"), i18n::N_("Snap"), i18n::N_("Select"), i18n::N_("Zoom")};
    // K-491: each word's cell is its width plus one even share of the room, so the gaps between the words are
    // equal (equal cells left short words floating in wide gaps and long ones close together).
    // K-544 / Q-16 (B1): at least one em between words (8 px let fr "Affichage" and "Magnétisme" run together); when
    // the words do not fit at that, the row's type steps down (to 9.5 pt at the least) rather than crowd them
    float tws[9], sumW = 0, pt = 11.0f;
    for (;;) {
      sumW = 0;
      ImGui::PushFont(nullptr, cv.font(pt));
      for (int m = 0; m < 9; ++m) sumW += tws[m] = ui::TextSizeExact(i18n::tr(names[m])).x / cv.s;
      ImGui::PopFont();
      if (sumW + 9 * cv.font(pt) / cv.s <= cellW * 9 || pt <= 9.5f) break;
      pt -= 0.25f;
    }
    const float share = std::max(cv.font(pt) / cv.s, (cellW * 9 - sumW) / 9);
    {  // K-544: the menu bar is one control (its titles touch, words with no boxes)
      float barW = 0;
      for (int m = 0; m < 9; ++m) barW += std::floor(tws[m] + share);
      audit::track(cv.p(x, y), cv.p(x + barW, y + h));
    }
    float mx = x;
    for (int m = 0; m < 9; ++m) {
      char id[24], pid[24];
      std::snprintf(id, sizeof id, "##km%d", m);
      std::snprintf(pid, sizeof pid, "##kmp%d", m);
      const float mw = std::floor(tws[m] + share), cx0 = mx;
      mx += mw;
      const bool kmHit = textBtn(cv, id, cx0, y, mw, h, i18n::tr(names[m]), ImGui::IsPopupOpen(pid), true, nullptr, true, pt); gsf::live::item(("menus/menu[#menu:" + std::to_string(m + 1) + "]").c_str()); if (kmHit) ImGui::OpenPopup(pid);
      ctl(id, cx0, y, mw, h);
      if (m == 3) traceBox("menu_tools", cx0, y, mw, h);  // K-505 dev check: the Tools menu (Send to Seltmann)
      if (m == 4) traceBox("menu_regions", cx0, y, mw, h);
      ImGui::SetNextWindowPos(cv.p(cx0, y + h + 2));
      if (!ImGui::BeginPopup(pid)) continue;
      switch (m) {
        case 0:  // File
          if (ImGui::MenuItem(i18n::tr("Load a loop..."))) loadLoop();
          if (ImGui::MenuItem(i18n::tr("Import from URL..."))) urlimportui::openForPlugin(a, t, 0);
          if (ImGui::MenuItem(i18n::tr("Remove the loop"), nullptr, false, !file.empty())) removeLoop();
          break;
        case 1:  // Sample
          if (smp) {
            ImGui::TextDisabled("%s", fs::path(file).filename().string().c_str());
            ImGui::Text("%s: %.0f Hz", i18n::tr("Rate"), rate);
            ImGui::Text("%s: %s", i18n::tr("Channels"), smp->monoFile() ? i18n::tr("mono") : i18n::tr("stereo"));
            ImGui::Text("%s: %s", i18n::tr("Length"), fmtTime(smp->seconds()).c_str());
            ImGui::Text("%s: %.1f BPM (%.0f beats)", i18n::tr("Tempo"), tempoEst, loopBeats);
          } else {
            ImGui::TextDisabled("%s", i18n::tr("No loop loaded"));
          }
          break;
        case 2:  // Edit. Next frame (App::later): the step may replace the channels, and this editor holds its plugin state.
          if (ImGui::MenuItem(i18n::tr("Undo"))) a.later([&a] { a.doc.undo(); });
          if (ImGui::MenuItem(i18n::tr("Redo"))) a.later([&a] { a.doc.redo(); });
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Edit the cuts by hand"), nullptr, manual, classic && smp)) makeManual(a, t, st, starts, smp.get());
          if (ImGui::MenuItem(i18n::tr("Clear the markers"), nullptr, false, manual)) clearMarkers();
          if (t.isChannel() && smp) {  // K-253: the loop's silence (a new file; the markers move with the audio)
            ImGui::Separator();
            silenceui::channelItems(a, t.owner);
          }
          break;
        case 3:  // Tools: the macros
          if (ImGui::MenuItem(i18n::tr("Write the regions to the piano roll"), nullptr, false, nSl > 0 && t.isChannel())) dumpScore();
          {  // K-505: the loop to Seltmann (a new channel, or one that is there)
            const bool can = nSl > 0 && t.isChannel() && smpLoaded;
            std::vector<std::pair<ObjectId, std::string>> selts;
            for (const auto& ch : a.doc.song().channels)
              if (ch.plugin.type == packs::seltmann::kType) selts.emplace_back(ch.id, ch.name);
            if (selts.empty()) {
              if (ImGui::MenuItem(i18n::tr("Send to Seltmann"), nullptr, false, can)) sendSeltmann(kNoId);
            } else if (ImGui::BeginMenu(i18n::tr("Send to Seltmann"), can)) {
              if (ImGui::MenuItem(i18n::tr("A new Seltmann channel"))) sendSeltmann(kNoId);
              ImGui::Separator();
              for (const auto& [cid, cname] : selts) {
                ImGui::PushID(static_cast<int>(cid));
                if (ImGui::MenuItem(cname.c_str())) sendSeltmann(cid);
                ImGui::PopID();
              }
              ImGui::EndMenu();
            }
          }
          {  // K-504: a Shuttle that gates on these regions (a new one on this channel's mixer track, or one there is)
            const bool can = nSl > 0 && t.isChannel() && smpLoaded;
            const std::vector<shuttlekerf::ShuttleRef> shs = shuttlekerf::shuttles(a.doc.song());
            if (shs.empty()) {
              if (ImGui::MenuItem(i18n::tr("Send to Shuttle"), nullptr, false, can)) sendShuttle(kNoId, -1);
            } else if (ImGui::BeginMenu(i18n::tr("Send to Shuttle"), can)) {
              if (ImGui::MenuItem(i18n::tr("A new Shuttle on this channel's mixer track"))) sendShuttle(kNoId, -1);
              ImGui::Separator();
              for (const auto& r : shs) {
                ImGui::PushID(static_cast<int>(r.track) * 16 + r.slot);
                if (ImGui::MenuItem(r.label.c_str())) sendShuttle(r.track, r.slot);
                ImGui::PopID();
              }
              ImGui::EndMenu();
            }
          }
          if (ImGui::MenuItem(i18n::tr("Map regions upwards from the base note"), nullptr, false, classic && nSl > 0)) resetKeys();
          if (ImGui::MenuItem(i18n::tr("Reset every region's settings"), nullptr, false, classic && nSl > 0)) resetRegion(0, true);
          break;
        case 4: {  // Regions: slicing, markers, layers, the selected region's marker
          const int md = lMode(st);
          if (ImGui::MenuItem(i18n::tr("Slice at the hits"), nullptr, classic && md == 0, classic)) setMode(0);
          if (ImGui::MenuItem(i18n::tr("Even slices: 4"), nullptr, classic && md == 1, classic)) setMode(1);
          if (ImGui::MenuItem(i18n::tr("Even slices: 8"), nullptr, classic && md == 2, classic)) setMode(2);
          if (ImGui::MenuItem(i18n::tr("Even slices: 16"), nullptr, classic && md == 3, classic)) setMode(3);
          if (ImGui::MenuItem(i18n::tr("Even slices: 32"), nullptr, classic && md == 4, classic)) setMode(4);
          if (ImGui::BeginMenu(i18n::tr("On the beat grid"), classic)) {  // J-190
            gridMenuItems();
            ImGui::EndMenu();
          }
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Edit markers by hand"), nullptr, manual, classic)) makeManual(a, t, st, starts, smp.get());
          if (ImGui::MenuItem(i18n::tr("Add a marker in the selected region"), nullptr, false, classic && nSl > 0 && smp)) addMarkerMid();
          if (ImGui::MenuItem(i18n::tr("Clear markers"), nullptr, false, manual)) clearMarkers();
          {  // K-248: the slices at the warp markers (the warp lane under the wave)
            const bool haveWarp = !regionModel && sampleWarpOf(st).markers.size() >= 2;
            if (ImGui::MenuItem(i18n::tr("Slice at warp markers"), nullptr, classic && md == SlModeWarp, classic && haveWarp)) setMode(SlModeWarp);
          }
          ImGui::Separator();
          layerMenuItems();  // K-217
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Rename the region..."), nullptr, false, canRename(k))) beginRename(k);
          if (ImGui::MenuItem(i18n::tr("Type the marker's position..."), nullptr, false, canMove(k))) beginPosition(k);
          if (ImGui::MenuItem(i18n::tr("Nudge the marker left"), nullptr, false, canMove(k))) nudge(k, -1);
          if (ImGui::MenuItem(i18n::tr("Nudge the marker right"), nullptr, false, canMove(k))) nudge(k, 1);
          break;
        }
        case 5: {  // View: display modes, keyboard, ruler units, grid lines
          static const char* const dn[4] = {i18n::N_("Everything"), i18n::N_("No wave editor"), i18n::N_("No region panel"), i18n::N_("Compact")};
          for (int d = 0; d < 4; ++d)
            if (ImGui::MenuItem(i18n::tr(dn[d]), nullptr, ui.display == d)) ui.display = d;
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Keyboard"), nullptr, ui.keys)) ui.keys = !ui.keys;
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Ruler in seconds"), nullptr, !barsRuler)) a.doc.setParam(t.pid(SlRuler), kerfmarks::RulerSeconds, false);
          if (ImGui::MenuItem(i18n::tr("Ruler in bars and beats"), nullptr, barsRuler)) a.doc.setParam(t.pid(SlRuler), kerfmarks::RulerBars, false);
          if (ImGui::MenuItem(i18n::tr("Beat grid lines"), nullptr, gridShown)) a.doc.setParam(t.pid(SlGridLines), gridShown ? 0 : 1, false);
          break;
        }
        case 6:  // Snap
          snapMenuItems(false);
          break;
        case 7:  // Select
          if (ImGui::MenuItem(i18n::tr("First region"), nullptr, false, nSl > 0)) selectRegion(0);
          if (ImGui::MenuItem(i18n::tr("Previous region"), nullptr, false, k > 0)) selectRegion(k - 1);
          if (ImGui::MenuItem(i18n::tr("Next region"), nullptr, false, k + 1 < nSl)) selectRegion(k + 1);
          if (ImGui::MenuItem(i18n::tr("Last region"), nullptr, false, nSl > 0)) selectRegion(nSl - 1);
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Play region"), nullptr, false, nSl > 0 && sliceKey(k) >= 0)) audition(k);
          break;
        default: {  // Zoom
          const double mid = (ui.goFrom + ui.goTo) * 0.5;
          if (ImGui::MenuItem(i18n::tr("Zoom in"))) zoom(0.5, mid);
          if (ImGui::MenuItem(i18n::tr("Zoom out"))) zoom(2.0, mid);
          if (ImGui::MenuItem(i18n::tr("Show the whole loop"))) setView(0, 1);
          if (ImGui::MenuItem(i18n::tr("Show the selected region"), nullptr, false, nSl > 0 && smp)) fitRegion(k);
          break;
        }
      }
      ImGui::EndPopup();
    }
  };

  // ---------------------------------------------------------------- top bar: transport, display modes, keyboard
  // J-110: Play follows what sounds: the engine's Stop / panic / focus loss (stop epoch) and the region
  // ending by itself (the channel falls silent). J-181: Loop plays it again each time it ends.
  auto transport = [&](float x, float y, float bw, float h) {
    SlicerPlay& pl = slicerPlay();
    syncSlicerPlay(a);
    const bool playing = pl.latch.on && pl.ch == t.owner;
    auto stopPlay = [&]() {
      if (pl.key >= 0) a.engine.noteOff(pl.ch, pl.key);
      pl.latch.stop();
      pl.key = -1;
    };
    const bool loopHit = iconBtn(cv, "##loop", x, y, bw, h, ui::Icon::LoopArrows, pl.loop, true, i18n::N_("Loop: play the region again each time it ends")); gsf::live::item("loopPlayback"); if (loopHit) pl.loop = !pl.loop;
    ctl("##loop", x, y, bw, h);
    const float px = x + bw + 3;
    const bool playHit = iconBtn(cv, "##play", px, y, bw, h, ui::Icon::Play, playing, t.isChannel() && (playing || nSl > 0), i18n::N_("Play the selected region / stop")); gsf::live::item("play"); if (playHit && (playing || sliceKey(k) >= 0)) {
      if (playing) {
        stopPlay();
      } else {
        if (pl.latch.on) stopPlay();  // (another instance's region)
        pl.ch = t.owner;
        pl.key = sliceKey(k);
        a.engine.ownNoteOn(pl.ch, pl.key, 0.9f);  // J-112: the editor's own Play (plugin playback)
        pl.latch.start(a.engine);
      }
    }
    ctl("##play", px, y, bw, h);
    if (trace) {  // J-110 dev check: the play button's place and state (printed when it changes)
      static std::string last;
      const ImVec2 pc = cv.p(px + bw * 0.5f, y + h * 0.5f);
      char b[96];
      std::snprintf(b, sizeof b, "kerf: play %.0f %.0f on %d", static_cast<double>(pc.x), static_cast<double>(pc.y), pl.latch.on && pl.ch == t.owner ? 1 : 0);
      if (last != b) {
        last = b;
        std::printf("%s\n", b);
        std::fflush(stdout);
      }
    }
    const bool stopHit = iconBtn(cv, "##stop", px + bw + 3, y, bw, h, ui::Icon::Stop, false, true, i18n::N_("Stop")); gsf::live::item("stop"); if (stopHit && playing && t.isChannel()) stopPlay();
    ctl("##stop", px + bw + 3, y, bw, h);
  };
  auto displaySeg = [&](float x, float y, float cw, float h) {  // four band glyphs, then the keyboard switch
    static const char* const hints[4] = {i18n::N_("Display: everything"), i18n::N_("Display: no wave editor"), i18n::N_("Display: no region panel"),
                                         i18n::N_("Display: compact (one row)")};
    dusk::segTrack(cv, cv.p(x, y), cv.p(x + 4 * cw, y + h));  // K-544: one track for the four displays
    for (int m = 0; m < 4; ++m) {
      const ImVec2 p0 = cv.p(x + static_cast<float>(m) * cw, y), p1 = cv.p(x + static_cast<float>(m + 1) * cw - (m < 3 ? 1.0f : 0.0f), y + h);
      ImGui::PushID(m);
      ImGui::SetCursorScreenPos(p0);
      const bool dispHit = ImGui::InvisibleButton("##kdisp", ImVec2(std::max(1.0f, cv.p(x + static_cast<float>(m + 1) * cw, 0).x - p0.x), std::max(1.0f, p1.y - p0.y)));
      gsf::live::item(("display[#option:" + std::to_string(m) + "]").c_str());  // K-482 H1
      if (dispHit) ui.display = m;
      const bool hov = ImGui::IsItemHovered();
      if (hov) a.setHint(i18n::tr(hints[m]));
      ImGui::PopID();
      dusk::segCell(cv, p0, p1, ui.display == m, hov, 0, "kerf::display");
      const float gx = std::round((p0.x + p1.x) * 0.5f), gy = std::round((p0.y + p1.y) * 0.5f);
      kerf::bandGlyph(dl, ImVec2(gx - cv.d(6), gy - cv.d(7)), ImVec2(gx + cv.d(6), gy + cv.d(6)), m, ui.display == m ? cv.c.hot : cv.c.text,
                      theme::withAlpha(cv.c.textFaint, 0.8f));
    }
    ctl("##display", x, y, 4 * cw, h);
    traceBox("display", x, y, 4 * cw, h);
    const float kx = x + 4 * cw + 6;
    if (iconBtn(cv, "##kbbtn", kx, y, cw, h, ui::Icon::Piano, ui.keys, true, i18n::N_("Show or hide the keyboard"))) ui.keys = !ui.keys;
    ctl("##kbbtn", kx, y, cw, h);
  };
  auto topBar = [&](float y) {
    constexpr float cellW = 46, bw = 28, dispW = 4 * kTopH + 6 + kTopH;
    menuBar(L, y, cellW, kTopH);
    displaySeg(R - dispW, y, kTopH, kTopH);
    const float trX = R - dispW - 16 - (3 * bw + 6);
    transport(trX, y, bw, kTopH);
    const float nx = L + 9 * cellW + 8;  // the loop between the menus and the transport (click: load another)
    const std::string nm = smp ? fs::path(file).filename().string() : std::string(i18n::tr("No loop"));
    if (field(cv, "##loopname", nx, y, trX - 8 - nx, kTopH, nullptr, nm.c_str(), smp ? cv.c.textHi : cv.c.textDim, true, true,
              i18n::N_("The loop: click to load another (or drop one on the wave view)")))
      loadLoop();
    ctl("##loopname", nx, y, trX - 8 - nx, kTopH);
  };

  // ---------------------------------------------------------------- the cutting row
  auto modeSeg = [&](float x, float y, float sw, float h) {
    // Cells: hits, 4, 8, 16, 32, the beat grid (J-190), by hand. Cell 5 is mode 6 and cell 6 mode 5.
    static const char* const labels[7] = {i18n::N_("Hits"), "4", "8", "16", "32", i18n::N_("Grid"), i18n::N_("Hand")};
    static const char* const hints[7] = {i18n::N_("Slice at the hits (transients)"), i18n::N_("Four even slices"), i18n::N_("Eight even slices"),
                                         i18n::N_("Sixteen even slices"), i18n::N_("Thirty-two even slices"),
                                         i18n::N_("Slice on the beat grid (the size: the grid field)"), i18n::N_("Slice at the markers set by hand")};
    const char* shown[7];
    for (int i = 0; i < 7; ++i) shown[i] = i18n::tr(labels[i]);
    const int md = lMode(st);
    const int cur = !classic || md == SlModeWarp ? -1 : md == SlModeGrid ? 5 : md == SlModeManual ? 6 : md;  // (K-248: warp markers: the Regions menu)
    const int mc = seg(cv, "##slmode", x, y, sw, h, shown, 7, cur, classic, hints, 10.0f);
    if (mc >= 0) {
      const int mode = mc == 5 ? SlModeGrid : mc == 6 ? SlModeManual : mc;
      if (mode == SlModeManual) makeManual(a, t, st, starts, smp.get());
      if (mode != SlModeManual || !smp) setMode(mode);
    }
    ctl("##slmode", x, y, sw, h);
    traceBox("slmode", x, y, sw, h);
    traceBox("slgrid", x + sw * 5 / 7, y, sw / 7, h);
  };
  auto gridField = [&](const char* id, float x, float y, float gw, float h, bool traced) {  // J-190: the beat grid's cell and meter
    const kerfgrid::Settings gs = kerfgrid::settingsOf(st);
    const bool on = classic && gridMode;
    const std::string meter = gs.meter != kerfgrid::MeterDetected ? std::string(kerfgrid::meterName(gs.meter)) : detectedMeter();
    const std::string val = std::string(kerfgrid::divisionName(gs.division)) + (meter.empty() ? "" : " " + meter);
    if (field(cv, id, x, y, gw, h, i18n::tr("Grid"), val.c_str(), on ? cv.c.hotText : cv.c.textDim, true, true,
              on && kg && kg->analysing ? i18n::N_("Finding the beat of the loop...") : i18n::N_("Beat grid: slice size and meter (click to choose)")))
      ImGui::OpenPopup("##gridmenu");
    if (on && kg && kg->analysing) {  // busy: a sweep along the field's foot while the beat is found
      const float ph = motion::sweep(ImGui::GetTime(), 0.8, 0.35f);  // K-475 A1: still under reduced motion
      const ImVec2 f0 = cv.p(x + 3, y + h - 3), f1 = cv.p(x + gw - 3, y + h - 1.5f);
      const float sw = (f1.x - f0.x) * 0.3f, x0 = f0.x + (f1.x - f0.x - sw) * ph;
      dl->AddRectFilled(ImVec2(x0, f0.y), ImVec2(x0 + sw, f1.y), cv.c.hot);
    }
    ctl(id, x, y, gw, h);
    if (traced) traceBox("gridfield", x, y, gw, h);
    ImGui::SetNextWindowPos(cv.p(x, y + h + 2));
    if (ImGui::BeginPopup("##gridmenu")) {
      gridMenuItems();
      ImGui::EndPopup();
    }
  };
  auto layerSeg = [&](float x, float y, float lw, float h) {  // K-217: slice layer A / B (right-click: the layer menu)
    static const char* const labels[2] = {"A", "B"};
    static const char* const hints[2] = {i18n::N_("Slice layer A (right-click: layer options)"),
                                         i18n::N_("Slice layer B: its own cuts and settings (right-click: layer options)")};
    const bool on = classic && ed::val(st, SlEngine, 0) < 0.5f;
    const int c = seg(cv, "##layer", x, y, lw, h, labels, 2, on ? g_layer : -1, on, hints, 10.0f);
    if (c >= 0 && c != g_layer) setLayer(c);
    if (on && ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows) && ImGui::IsMouseHoveringRect(cv.p(x, y), cv.p(x + lw, y + h)) &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Right))
      ImGui::OpenPopup("##layermenu");
    if (ImGui::BeginPopup("##layermenu")) {
      layerMenuItems();
      ImGui::EndPopup();
    }
    ctl("##layer", x, y, lw, h);
    traceBox("layersw", x, y, lw, h);
    traceBox("layerb", x + lw * 0.5f, y, lw * 0.5f, h);
  };
  // Tools: undo, redo | nudge left / right, the marker | hand, add, clear | dump, drag out.
  constexpr float kToolW = 24, kToolGap = 3, kToolGroup = 9;
  constexpr int kToolN = 10;
  constexpr float kToolsW = kToolN * kToolW + (kToolN - 1) * kToolGap + 3 * (kToolGroup - kToolGap);
  auto tools = [&](float x, float y, float h) {
    struct TDef {
      const char* id;
      ui::Icon icon;
      const char* hint;
      int group;
    };
    static const TDef kT[kToolN] = {
        {"##undo", ui::Icon::Undo, i18n::N_("Undo"), 0},
        {"##redo", ui::Icon::Redo, i18n::N_("Redo"), 0},
        {"##nudgel", ui::Icon::Left, i18n::N_("Nudge the marker left by one snap step (Left arrow over the wave)"), 1},
        {"##nudger", ui::Icon::Right, i18n::N_("Nudge the marker right by one snap step (Right arrow over the wave)"), 1},
        {"##marker", ui::Icon::ListBullets, i18n::N_("The selected region's marker: name, position"), 1},
        {"##hand", ui::Icon::ToolDraw, i18n::N_("Edit the markers by hand (double-click the wave: add, right-click a marker: remove)"), 2},
        {"##add", ui::Icon::Flag, i18n::N_("Add a marker in the middle of the selected region"), 2},
        {"##clear", ui::Icon::Trash, i18n::N_("Clear the markers"), 2},
        {"##dump", ui::Icon::Piano, i18n::N_("Write the regions to the piano roll (current pattern)"), 3},
        {"##drag", ui::Icon::GripDots, i18n::N_("Drag the loop out (to the playlist, a channel or the browser; right-click: more)"), 3},
    };
    static const char* const kToolSeg[kToolN] = {"undo", "redo", "nudgeLeft", "nudgeRight", "marker", "byHand", "addMarker", "clearMarkers", "toPianoRoll", "dragOut"};
    for (int i = 0; i < kToolN; ++i) {
      if (i > 0 && kT[i].group != kT[i - 1].group) x += kToolGroup - kToolGap;
      bool en = true, lit = false;
      switch (i) {
        case 2:
        case 3: en = canMove(k); break;
        case 4: en = canRename(k) || canMove(k); break;
        case 5: en = classic && smp, lit = manual; break;
        case 6: en = classic && smp && nSl > 0; break;
        case 7: en = manual; break;
        case 8: en = nSl > 0 && t.isChannel(); break;
        case 9: en = !file.empty(); break;
        default: break;
      }
      const bool toolHit = iconBtn(cv, kT[i].id, x, y, kToolW, h, kT[i].icon, lit, en, kT[i].hint, nullptr, 0, 13.0f); gsf::live::item((std::string("tools/") + kToolSeg[i]).c_str()); if (toolHit) {
        switch (i) {
          case 0: a.later([&a] { a.doc.undo(); }); break;  // next frame, as in the Edit menu
          case 1: a.later([&a] { a.doc.redo(); }); break;
          case 2: nudge(k, -1); break;
          case 3: nudge(k, 1); break;
          case 4: ImGui::OpenPopup("##kmarker"); break;
          case 5: makeManual(a, t, st, starts, smp.get()); break;
          case 6: addMarkerMid(); break;
          case 7: clearMarkers(); break;
          case 8: dumpScore(); break;
          default: break;
        }
      }
      if (i == 9 && en) {
        browserui::fileDragSource(file);
        if (ImGui::BeginPopupContextItem("##dragmenu")) {  // K-445: the loop without a drag
          if (ImGui::MenuItem(browserui::playlistAddText(a))) browserui::addFileToPlaylist(a, file);
          if (ImGui::MenuItem(i18n::tr(browserui::revealText()))) browserui::revealInFileManager(a, file);
          ImGui::EndPopup();
        }
      }
      if (i == 4) ImGui::SetNextWindowPos(cv.p(x, y + h + 2));
      if (i == 4 && ImGui::BeginPopup("##kmarker")) {
        if (nSl > 0) ImGui::TextDisabled("%s", regionLabel(k).c_str());
        if (ImGui::MenuItem(i18n::tr("Rename the region..."), nullptr, false, canRename(k))) beginRename(k);
        if (ImGui::MenuItem(i18n::tr("Type the marker's position..."), nullptr, false, canMove(k))) beginPosition(k);
        if (ImGui::MenuItem(i18n::tr("Snap the marker"), nullptr, false, canMove(k) && snap != kerfmarks::SnapOff))
          moveMarker(k, snapped(static_cast<double>(starts[static_cast<size_t>(k)]), false));
        if (ImGui::MenuItem(i18n::tr("Remove the marker"), nullptr, false, manual && canMove(k))) removeMarker(k);
        ImGui::EndPopup();
      }
      ctl(kT[i].id, x, y, kToolW, h);
      if (i == 8) traceBox("dump", x, y, kToolW, h);
      x += kToolW + kToolGap;
    }
  };

  // ---------------------------------------------------------------- the wave view
  // In a well (x, y, ww, wh): region flags on top (16), the wave, the ruler at the foot (16).
  // Empty: a drop zone with Load and From URL. The whole well takes dropped files (GL_FILE).
  auto waveView = [&](float x, float y, float ww, float wh) {
    const auto well = dusk::well(cv, x, y, ww, wh);
    const ImVec2 w0 = well.first, w1 = well.second;
    constexpr float ovH = 14, flagH = ovH + 16, rulerH = 16;  // the overview on top, the flags under it
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 m = io.MousePos;
    if (!smp) {  // ---- empty: the drop zone
      const float zx = x + 10, zy = y + 10, zw = ww - 20, zh = wh - 20;
      const ImVec2 z0 = cv.p(zx, zy), z1 = cv.p(zx + zw, zy + zh);
      ImGui::SetCursorScreenPos(z0);
      ImGui::SetNextItemAllowOverlap();  // (the buttons inside take their own clicks)
      const bool hit = ImGui::InvisibleButton("##drop", ImVec2(z1.x - z0.x, z1.y - z0.y));
      gsf::live::item("dropZone");
      a11ytree::node(a11y::Role::Button, i18n::tr("Choose a loop"));  // K-475 A8g
      const ImGuiPayload* pl = ImGui::GetDragDropPayload();
      const bool dragging = pl && pl->IsDataType("GL_FILE");
      const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) || (dragging && ImGui::IsMouseHoveringRect(z0, z1));
      if (hov && !dragging) a.setHint(i18n::tr("Drop a loop here, or click to choose one"));
      if (hit) loadLoop();
      traceRect("dropzone", z0, z1);
      const ImU32 line = theme::withAlpha(cSlice, hov || dragging ? 1.0f : 0.6f);
      if (hov || dragging) dl->AddRectFilled(z0, z1, theme::withAlpha(cSlice, 0.06f), cv.d(4));
      const float dsh = cv.d(5), gp = cv.d(4);
      dusk::dashedLine(dl, z0, ImVec2(z1.x, z0.y), line, dsh, gp);
      dusk::dashedLine(dl, ImVec2(z0.x, z1.y), z1, line, dsh, gp);
      dusk::dashedLine(dl, z0, ImVec2(z0.x, z1.y), line, dsh, gp);
      dusk::dashedLine(dl, ImVec2(z1.x, z0.y), z1, line, dsh, gp);
      const float cy = y + wh * 0.5f;
      ui::drawIcon(dl, ui::Icon::SliceWave, cv.p(x + ww * 0.5f, cy - 40), cv.d(22), cSlice);
      text(x + 20, cy - 26, ww - 40, 18, i18n::tr("Drop a loop here"), cv.c.textHi, 12.0f, 1, app().fontBold);
      text(x + 20, cy - 6, ww - 40, 16, i18n::tr("or click to load one: WAV, FLAC, MP3, Ogg, WavPack"), cv.c.textDim, 10.0f, 1);
      constexpr float bw = 130, bh = 26, bg = 8;
      const float bx = x + ww * 0.5f - bw - bg * 0.5f, by = cy + 18;
      if (textBtn(cv, "##loadbig", bx, by, bw, bh, i18n::tr("Load a loop"), false, true, i18n::N_("Load a loop"), false, 10.5f, ui::Icon::Open)) loadLoop();
      ctl("##loadbig", bx, by, bw, bh);
      traceBox("loadbig", bx, by, bw, bh);
      if (textBtn(cv, "##urlbig", bx + bw + bg, by, bw, bh, i18n::tr("From URL"), false, true, i18n::N_("Import from URL: a web link's audio as the loop"), false,
                  10.5f, ui::Icon::Download))
        urlimportui::openForPlugin(a, t, 0);
      ctl("##urlbig", bx + bw + bg, by, bw, bh);
      traceBox("urlbig", bx + bw + bg, by, bw, bh);
    } else {
      const ImVec2 top = cv.p(x + 2, y + ovH + 1), p0 = cv.p(x + 2, y + flagH), p1 = cv.p(x + ww - 2, y + wh - rulerH);
      {  // K-538 (--dev-input "devview kerf.wave <marker> <frames per px>"): a test zooms to a marker
        double dm = 0, dfp = 0;
        if (pui::devViewTake("kerf.wave", dm, dfp) && smp && nSl > 0) {
          const double c = static_cast<double>(starts[static_cast<size_t>(gl::clampSafe(static_cast<int>(dm), 0, nSl - 1))]) / frames;
          const double half = 0.5 * std::max(1e-3, dfp) * static_cast<double>(p1.x - p0.x) / frames;
          jumpView(c - half, c + half);
        }
      }
      const double f0 = ui.viewFrom * frames, f1 = ui.viewTo * frames;
      auto fx = [&](double f) { return p0.x + static_cast<float>((f - f0) / std::max(1e-9, f1 - f0)) * (p1.x - p0.x); };
      auto frameAt = [&](float px) { return f0 + std::clamp((px - p0.x) / (p1.x - p0.x), 0.0f, 1.0f) * (f1 - f0); };
      const float labelPx = std::max(kerf::kMinTextPx, cv.d(9.5f));
      // Dense markers (hundreds of regions at once): drawn faint so the audio shows,
      // and grabbed for moving only once zoomed in far enough.
      int visible = 0;
      for (int s = 0; s < nSl; ++s) visible += static_cast<double>(starts[static_cast<size_t>(s)]) >= f0 && static_cast<double>(starts[static_cast<size_t>(s)]) <= f1;
      const float spacing = (p1.x - p0.x) / static_cast<float>(std::max(1, visible));
      const float markerAlpha = std::clamp(spacing / cv.d(24), 0.10f, 0.7f);
      const bool grabMarkers = spacing >= cv.d(6);
      const bool hovWave = ImGui::IsMouseHoveringRect(top, p1) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
      auto regionAt = [&](double f) {  // the region under a frame
        int s = -1;
        if (rv.on) {  // regions may overlap or be out of order: the latest start whose region holds the point
          for (int q = 0; q < nSl; ++q)
            if (static_cast<double>(starts[static_cast<size_t>(q)]) <= f && f < sliceEnd(q) && (s < 0 || starts[static_cast<size_t>(q)] >= starts[static_cast<size_t>(s)]))
              s = q;
        } else if (nSl > 0) {
          s = 0;
          while (s + 1 < nSl && static_cast<double>(starts[static_cast<size_t>(s + 1)]) <= f) ++s;
        }
        return s;
      };
      const int hovRegion = hovWave && m.y >= p0.y ? regionAt(frameAt(m.x)) : -1;
      struct FlagRect {
        float x0, x1;
        int s;
      };
      std::vector<FlagRect> flagRects;  // J-182: the flags as drawn (right-click: the region's menu)
      dl->PushClipRect(top, p1, true);
      for (int s = 0; s < nSl; ++s) {  // region shading (J-166: region engine: the region's own end)
        const double s0 = static_cast<double>(starts[static_cast<size_t>(s)]), s1 = sliceEnd(s);
        if (s1 < f0 || s0 > f1) continue;
        const bool muted = classic && s < kMaxSlices && ed::bval(st, lParam(s, SliceMute));
        const ImVec2 r0(fx(s0), p0.y), r1(fx(s1), p1.y);
        if (s == k) {
          const ImU32 c0 = theme::withAlpha(cv.c.hot, dark ? 0.18f : 0.16f), c1 = theme::withAlpha(cv.c.hot, dark ? 0.06f : 0.05f);
          dl->AddRectFilledMultiColor(r0, r1, c0, c0, c1, c1);
          dl->AddLine(ImVec2(r0.x, p0.y + 0.5f), ImVec2(r1.x, p0.y + 0.5f), theme::withAlpha(cv.c.hot, 0.8f), 2.0f);
        } else if (muted) {
          dl->AddRectFilled(r0, r1, theme::withAlpha(cv.c.danger, 0.12f));
        } else if (s % 2) {
          dl->AddRectFilled(r0, r1, theme::withAlpha(cv.c.text, 0.035f));
        }
        if (s == hovRegion && s != k) dl->AddRectFilled(r0, r1, theme::withAlpha(cv.c.text, 0.04f));
        if (const float pl = play.light(s); pl > 0.003f) {  // J-186: sounding: lit from the top, a bright rim
          const ImU32 c0 = theme::withAlpha(cLit, 0.26f * pl), c1 = theme::withAlpha(cLit, 0.07f * pl);
          dl->AddRectFilledMultiColor(r0, r1, c0, c0, c1, c1);
          dl->AddLine(ImVec2(r0.x, p0.y + 1.0f), ImVec2(r1.x, p0.y + 1.0f), theme::withAlpha(cLit, 0.95f * pl), 2.0f);
        }
      }
      // J-182: the beat grid at the snap size (or beats under a bars:beats ruler): bars over beats over
      // subdivisions, each level fading out as its lines close up.
      // J-190: on the beat grid, the lines follow the detected beats (and show its cell when no snap is set).
      const double gStep = kerfmarks::isGrid(snap) ? kerfmarks::stepBeats(snap, bpb)
                           : gridMode && kg ? kerfgrid::cellBeats(kerfgrid::settingsOf(st).division, bpb, kg->compound)
                                            : (barsRuler ? 1.0 : 0.0);
      if (gridShown && gStep > 0 && fpb > 0 && f1 > f0) {
        const double pxPerBeat = static_cast<double>(p1.x - p0.x) / ((f1 - f0) / fpb);
        auto fade = [](double px) { return static_cast<float>(std::clamp((px - 4.0) / 10.0, 0.0, 1.0)); };
        const float aBar = 0.26f * fade(pxPerBeat * bpb), aBeat = 0.14f * fade(pxPerBeat), aSub = 0.08f * fade(pxPerBeat * gStep);
        double each = gStep;  // the finest level still shown
        if (each < 1 && aSub <= 0) each = 1;
        if (each <= 1 && aBeat <= 0) each = bpb;
        if (each < bpb && fade(pxPerBeat * each) <= 0) each = bpb;
        if (aBar > 0 || each < bpb) {
          const double b0 = tg.beatAt(f0), b1 = tg.beatAt(f1);
          for (long long i = static_cast<long long>(std::ceil(b0 / each - 1e-9)); static_cast<double>(i) * each <= b1 + 1e-9; ++i) {
            const double beat = static_cast<double>(i) * each;
            const bool onBeat = std::fabs(beat - std::round(beat)) < 1e-6;
            const bool onBar = onBeat && ((std::llround(beat) % bpb) + bpb) % bpb == 0;
            const float al = onBar ? aBar : onBeat ? aBeat : aSub;
            if (al < 0.004f) continue;
            const float gx = std::round(fx(tg.frameAt(beat))) + 0.5f;
            dl->AddLine(ImVec2(gx, p0.y), ImVec2(gx, p1.y), onBar ? theme::withAlpha(cSlice, al * 1.4f) : theme::withAlpha(cv.c.text, al));
          }
        }
      }
      kerf::WaveStyle ws;
      ws.peak = theme::withAlpha(cv.c.text, dark ? 0.42f : 0.38f);
      ws.rms = theme::withAlpha(cv.c.textHi, dark ? 0.80f : 0.72f);
      ws.centre = cv.c.gridSub;
      kerf::drawWave(dl, smp.get(), p0, p1, f0, f1, ws);
      if (nSl > 0) {  // the selected region's audio in the accent colour
        const double s0 = static_cast<double>(starts[static_cast<size_t>(k)]), s1 = sliceEnd(k);
        if (s1 > f0 && s0 < f1) {
          dl->PushClipRect(ImVec2(std::max(p0.x, fx(s0)), p0.y), ImVec2(std::min(p1.x, fx(s1)), p1.y), true);
          kerf::WaveStyle wsel;
          // K-491: in the lit colour, taken only as far as it must go to stand out from the well (3:1, a graphic) with
          // any lit colour the theme has (a dark red one sank into the well).
          const ImU32 selInk = theme::readableOn(cv.c.hot, cv.c.wellBg, 3.0f);
          wsel.peak = theme::withAlpha(selInk, 0.55f), wsel.rms = selInk, wsel.edge = theme::withAlpha(selInk, 0.45f);
          kerf::drawWave(dl, smp.get(), p0, p1, f0, f1, wsel);
          dl->PopClipRect();
        }
      }
      for (int h = 0; h < play.headCount; ++h) {  // J-186: the read position of each voice, in its region
        const auto& hd = play.heads[h];
        if (hd.region >= nSl || static_cast<double>(hd.frame) < f0 || static_cast<double>(hd.frame) > f1) continue;
        const float hx = std::round(fx(static_cast<double>(hd.frame))) + 0.5f, pl = play.light(hd.region);
        dl->AddLine(ImVec2(hx, p0.y), ImVec2(hx, p1.y), theme::withAlpha(cv.c.textHi, 0.35f + 0.55f * pl), 1.0f);
      }
      // Flags: a tag on the marker with the number and name (number only, or a bare
      // handle, when there is no room before the next region's flag).
      for (int s = 0; s < nSl; ++s) {
        const double s0 = static_cast<double>(starts[static_cast<size_t>(s)]);
        if (s0 > f1) continue;
        double next = f1;
        for (int q = s + 1; q < nSl && q < s + 8; ++q)
          if (static_cast<double>(starts[static_cast<size_t>(q)]) > s0) {
            next = std::min(next, static_cast<double>(starts[static_cast<size_t>(q)]));
            break;
          }
        if (next < f0) continue;
        const float mx = std::round(fx(s0)), room = fx(next) - std::max(mx, p0.x) - 3;
        std::string lbl = std::to_string(s + 1);
        const std::string rn = regionName(s);
        auto fits = [&](const std::string& tx) { return app().fontMonoBold->CalcTextSizeA(labelPx, FLT_MAX, 0, tx.c_str()).x + cv.d(8) <= room; };
        if (!rn.empty() && fits(lbl + " " + rn)) lbl += " " + rn;
        if (!fits(lbl)) lbl.clear();
        const bool sel = s == k, hv = s == hovRegion;
        const float tw = lbl.empty() ? gl::clampSafe(spacing * 0.35f, 1.0f, cv.d(4)) : app().fontMonoBold->CalcTextSizeA(labelPx, FLT_MAX, 0, lbl.c_str()).x + cv.d(8);
        const ImVec2 t0(mx, top.y + cv.d(1)), t1(mx + tw, p0.y - cv.d(2));
        flagRects.push_back({mx - 2, std::max(mx + tw, mx + 3), s});
        const float pl = play.light(s);  // J-186: a sounding region's flag lights up
        ImU32 fc = sel ? cv.c.hot : hv ? theme::mix(cSlice, cv.c.textHi, 0.25f) : theme::withAlpha(cSlice, lbl.empty() ? std::min(0.8f, markerAlpha * 1.6f) : 0.9f);
        if (pl > 0.003f) {
          fc = theme::mix(fc, cLit, pl);
          dl->AddRectFilled(ImVec2(mx - cv.d(1.5f), t0.y - cv.d(1)), ImVec2(t1.x + cv.d(1.5f), t1.y + cv.d(1)), theme::withAlpha(cLit, 0.30f * pl), cv.d(3));
        }
        dl->AddRectFilled(t0, t1, fc, cv.d(2), ImDrawFlags_RoundCornersRight);
        if (!lbl.empty()) dl->AddText(app().fontMonoBold, labelPx, ImVec2(mx + cv.d(4), std::round((t0.y + t1.y - labelPx) * 0.5f)), flagInk, lbl.c_str());
      }
      dl->PopClipRect();
      ImGui::SetCursorScreenPos(top);
      ImGui::SetNextItemAllowOverlap();  // K-248: the warp lane's Warp button, drawn over the wave, takes its own clicks
      ImGui::InvisibleButton("##wave", ImVec2(p1.x - top.x, p1.y - top.y));
      traceRect("wave", p0, p1);
      ctl("##wave", x + 2, y + ovH + 1, ww - 4, wh - rulerH - ovH - 1);
      // K-248: in warp mode the warp lane at the wave's bottom belongs to the warp markers: a click,
      // double-click or right-click there never selects, adds or removes a region.
      const bool warpLaneOn = smpLoaded && !regionModel && t.isChannel() && sampleWarpOf(st).on;
      const float warpLaneH = cv.d(12);
      const bool inWarpLane = warpLaneOn && m.y >= p1.y - warpLaneH && m.y < p1.y;
      if (warpLaneOn) traceRect("warplane", ImVec2(p0.x, p1.y - warpLaneH), p1);
      const bool hov = ImGui::IsItemHovered();
      const bool hovRegions = hov && !inWarpLane;  // the pointer over the regions (not the warp lane)
      // This item's state now: the warp lane's own button comes after it.
      const bool waveActivated = ImGui::IsItemActivated(), waveDeactivated = ImGui::IsItemDeactivated();
      if (waveActivated) ui.pressInWarpLane = inWarpLane;
      int hoverMarker = -1;
      // J-182: a dragged marker is shown where it will land (snapped unless Alt is held) and moves on release (one undo step).
      const bool dragging = ui.drag >= 0 && ui.drag < nSl && ImGui::IsItemActive();
      const int64_t dragTo = dragging ? snapped(frameAt(m.x), io.KeyAlt) : -1;
      dl->PushClipRect(top, p1, true);
      // (K-538: a marker is drawn in the middle of the pixel its frame is in: floor, not round, so it is never more than
      // half a pixel from its place; round put it up to a whole pixel right, 1.5 screen pixels at 150 %)
      for (int s = 0; s < nSl; ++s) {
        float mx = std::floor(fx(static_cast<double>(starts[static_cast<size_t>(s)]))) + 0.5f;
        if (dragging && s == ui.drag) mx = std::floor(fx(static_cast<double>(dragTo))) + 0.5f;
        if (mx < p0.x - 1 || mx > p1.x + 1) continue;
        if (s == 1) traceRect("mk1", ImVec2(mx, p0.y), ImVec2(mx, p1.y));
        const bool near = grabMarkers && hovRegions && std::fabs(m.x - mx) < 4 && canMove(s);
        if (near) hoverMarker = s;
        if (s != k)
          dl->AddLine(ImVec2(mx, p0.y), ImVec2(mx, p1.y), near ? theme::withAlpha(cv.c.textHi, 0.9f) : theme::withAlpha(cSlice, std::min(1.0f, markerAlpha + 0.2f)),
                      near ? 2.0f : 1.0f);
      }
      if (k < nSl) {  // the selected region's marker on top
        float mx = std::floor(fx(static_cast<double>(starts[static_cast<size_t>(k)]))) + 0.5f;
        if (dragging && k == ui.drag) mx = std::floor(fx(static_cast<double>(dragTo))) + 0.5f;
        dl->AddLine(ImVec2(mx, p0.y), ImVec2(mx, p1.y), cv.c.hot, hoverMarker == k ? 2.0f : 1.4f);
      }
      if (dragging) {  // where it lands, in the ruler's unit
        const float mx = std::floor(fx(static_cast<double>(dragTo))) + 0.5f;
        const std::string lt = posText(static_cast<double>(dragTo)) + (io.KeyAlt && snap != kerfmarks::SnapOff ? "  (free)" : "");
        const ImVec2 ts = app().fontMono->CalcTextSizeA(labelPx, FLT_MAX, 0, lt.c_str());
        const float bx = gl::clampSafe(mx + cv.d(5), p0.x + 2, p1.x - ts.x - cv.d(8));
        const ImVec2 b0(bx, p0.y + cv.d(4)), b1(bx + ts.x + cv.d(8), p0.y + cv.d(4) + ts.y + cv.d(4));
        ui::face::tag(dl, b0, b1, cv.d(3));
        dl->AddText(app().fontMono, labelPx, ImVec2(bx + cv.d(4), p0.y + cv.d(6)), cv.c.hot, lt.c_str());
      }
      if (hovRegions && hoverMarker < 0 && m.y >= p0.y) dl->AddLine(ImVec2(m.x, p0.y), ImVec2(m.x, p1.y), theme::withAlpha(cv.c.textHi, 0.18f));  // hover cursor
      {  // K-538 (--dev-input "pts kerf.marks" / "ptat kerf.marks <i>"): every marker where it is drawn (a dragged one where
         // it will land), index = region; v 0.5 = the wave's middle
        pui::DevPoints dp;
        dp.x0 = p0.x, dp.x1 = p1.x, dp.y0 = p0.y, dp.y1 = p1.y;
        const float midY = (p0.y + p1.y) * 0.5f;
        for (int s = 0; s < nSl; ++s) {
          const int64_t f = dragging && s == ui.drag ? dragTo : starts[static_cast<size_t>(s)];
          const float mx = std::floor(fx(static_cast<double>(f))) + 0.5f;
          dp.pts.push_back({static_cast<double>((mx - p0.x) / std::max(1.0f, p1.x - p0.x)), 0.5, static_cast<double>(f)});
          dp.at.emplace_back(mx, midY);
        }
        dp.drag = dragging ? ui.drag : -1;
        pui::devPointsSet("kerf.marks", dp);
      }
      dl->PopClipRect();
      // Mouse wheel: zoom around the pointer; Shift + wheel (or a sideways wheel): scroll.
      if (hov && io.MouseWheel != 0) {
        if (io.KeyShift) {
          const double wv = ui.goTo - ui.goFrom;
          setView(ui.goFrom - io.MouseWheel * wv * 0.15, ui.goTo - io.MouseWheel * wv * 0.15);
        } else {
          zoom(io.MouseWheel > 0 ? 0.8 : 1.25, frameAt(m.x) / frames);
        }
      }
      if (hov && io.MouseWheelH != 0) {
        const double wv = ui.goTo - ui.goFrom;
        setView(ui.goFrom - io.MouseWheelH * wv * 0.15, ui.goTo - io.MouseWheelH * wv * 0.15);
      }
      if (waveActivated && !ui.pressInWarpLane) {
        ui.drag = hoverMarker;
        if (ui.drag < 0) {
          const int s = regionAt(frameAt(m.x));
          if (s >= 0 && s < nSl) {
            ui.slice = s;
            audition(s);
          }
        }
      }
      if (ui.drag >= 0 && waveDeactivated && ui.drag < nSl) {
        // Released: the marker moves (one undo step; classic slicing becomes hand-set markers); a click without moving selects.
        const int64_t to = snapped(frameAt(m.x), io.KeyAlt);
        if (std::fabs(fx(static_cast<double>(to)) - fx(static_cast<double>(starts[static_cast<size_t>(ui.drag)]))) >= 2.0f)
          moveMarker(ui.drag, to);
        else
          ui.slice = ui.drag;
      }
      if (waveDeactivated) ui.drag = -1, ui.pressInWarpLane = false;
      if (hovRegions && classic && m.y >= p0.y && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) addMarkerAt(snapped(frameAt(m.x), io.KeyAlt));
      if (hovRegions && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        if (m.y < p0.y) {  // a flag: the region's menu
          for (auto it = flagRects.rbegin(); it != flagRects.rend(); ++it)
            if (m.x >= it->x0 && m.x < it->x1) {
              ui.flagMenu = it->s;
              ImGui::OpenPopup("##kflag");
              break;
            }
        } else if (hoverMarker > 0 && manual) {
          removeMarker(hoverMarker);
        }
      }
      if (ImGui::BeginPopup("##kflag")) {
        const int s = ui.flagMenu;
        if (s >= 0 && s < nSl) {
          ImGui::TextDisabled("%s", regionLabel(s).c_str());
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Rename..."), nullptr, false, canRename(s))) beginRename(s);
          if (ImGui::MenuItem(i18n::tr("Type the position..."), nullptr, false, canMove(s))) beginPosition(s);
          if (ImGui::MenuItem(i18n::tr("Nudge left by one snap step"), nullptr, false, canMove(s))) nudge(s, -1);
          if (ImGui::MenuItem(i18n::tr("Nudge right by one snap step"), nullptr, false, canMove(s))) nudge(s, 1);
          if (ImGui::MenuItem(i18n::tr("Snap the marker"), nullptr, false, canMove(s) && snap != kerfmarks::SnapOff))
            moveMarker(s, snapped(static_cast<double>(starts[static_cast<size_t>(s)]), false));
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Select"), nullptr, s == k)) selectRegion(s);
          if (ImGui::MenuItem(i18n::tr("Play"), nullptr, false, sliceKey(s) >= 0)) audition(s);
          if (ImGui::MenuItem(i18n::tr("Show the whole region"))) fitRegion(s);
          if (ImGui::MenuItem(i18n::tr("Remove the marker"), nullptr, false, manual && canMove(s))) removeMarker(s);
        }
        ImGui::EndPopup();
      }
      // Arrow keys over the wave view: the selected region's marker by one snap step.
      if (hovWave && nSl > 0 && !io.WantTextInput && !ImGui::IsAnyItemActive()) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) nudge(k, -1);
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) nudge(k, 1);
      }
      if (smpLoaded && !regionModel && t.isChannel()) {  // K-248: the warp lane under the wave, its Warp button at the top right
        // (after the wave's own item checks: the button is the last item from here)
        const double srate = std::max(1.0, smp->sampleRate);
        warpwave::WellOpts wo;
        wo.slicer = true;
        bool sliceNow = false;
        wo.sliceAtMarkers = &sliceNow;
        wo.xOf = [&](double sec) { return fx(sec * srate); };
        wo.wOf = [&](float px) { return frameAt(px) / srate; };
        wo.laneH = warpLaneH;
        wo.buttonRight = cv.d(8);
        warpwave::sampleWell(a, t.owner, "##kerfwarp", p0, p1, smpLoaded, cWarp, wo);
        if (sliceNow) setMode(SlModeWarp);
      }
      if (hov && rv.on)
        a.setHint(std::to_string(nSl) + " " +
                  i18n::tr("regions \xC2\xB7 click: select + play \xC2\xB7 drag a marker: move the region's start (Alt: no snap) \xC2\xB7 right-click a flag: rename, position \xC2\xB7 "
                           "arrows: nudge \xC2\xB7 wheel: zoom, Shift+wheel: scroll"));
      else if (hov)
        a.setHint(std::to_string(nSl) + " " +
                  i18n::tr("regions \xC2\xB7 click: select + play \xC2\xB7 drag a marker (Alt: no snap) \xC2\xB7 double-click: add marker \xC2\xB7 right-click a marker: remove, a flag: "
                           "rename, position \xC2\xB7 arrows: nudge \xC2\xB7 wheel: zoom, Shift+wheel: scroll"));
      // The overview on top: the whole loop with the visible part; drag to scroll, the arrows step.
      {
        const double wv = ui.goTo - ui.goFrom;
        if (iconBtn(cv, "##ovl", x + 2, y + 1, 16, ovH - 1, ui::Icon::ChevronLeft, false, true, i18n::N_("Scroll left"), nullptr, 0, 10.0f))
          setView(ui.goFrom - wv * 0.25, ui.goTo - wv * 0.25);
        ctl("##ovl", x + 2, y + 1, 16, ovH - 1);
        if (iconBtn(cv, "##ovr", x + ww - 18, y + 1, 16, ovH - 1, ui::Icon::Chevron, false, true, i18n::N_("Scroll right"), nullptr, 0, 10.0f))
          setView(ui.goFrom + wv * 0.25, ui.goTo + wv * 0.25);
        ctl("##ovr", x + ww - 18, y + 1, 16, ovH - 1);
        const ImVec2 q0 = cv.p(x + 21, y + 1), q1 = cv.p(x + ww - 21, y + ovH);
        kerf::WaveStyle ows;
        ows.peak = theme::withAlpha(cv.c.text, 0.28f), ows.rms = theme::withAlpha(cv.c.text, 0.45f), ows.centre = 0;
        kerf::drawWave(dl, smp.get(), q0, q1, 0, frames, ows);
        for (int s = 0; s < nSl; ++s) {
          const float sx = std::round(q0.x + static_cast<float>(static_cast<double>(starts[static_cast<size_t>(s)]) / frames) * (q1.x - q0.x)) + 0.5f;
          dl->AddLine(ImVec2(sx, q0.y), ImVec2(sx, q0.y + cv.d(4)), s == k ? cv.c.hot : theme::withAlpha(cSlice, 0.6f));
        }
        const float v0 = q0.x + static_cast<float>(ui.viewFrom) * (q1.x - q0.x), v1 = q0.x + static_cast<float>(ui.viewTo) * (q1.x - q0.x);
        const bool full = ui.viewFrom <= 1e-6 && ui.viewTo >= 1 - 1e-6;
        dl->AddRectFilled(ImVec2(v0, q0.y), ImVec2(std::max(v1, v0 + 3), q1.y), theme::withAlpha(cv.c.textHi, full ? 0.05f : 0.12f), cv.d(2));
        dl->AddRect(ImVec2(v0, q0.y), ImVec2(std::max(v1, v0 + 3), q1.y), theme::withAlpha(cv.c.textHi, full ? 0.22f : 0.55f), cv.d(2));
        dl->AddLine(ImVec2(w0.x + 1, q1.y + 0.5f), ImVec2(w1.x - 1, q1.y + 0.5f), cv.c.gridLine);
        ImGui::SetCursorScreenPos(q0);
        ImGui::InvisibleButton("##scroll", ImVec2(q1.x - q0.x, q1.y - q0.y));
        if (ImGui::IsItemActive()) {
          const double c = (io.MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x);
          jumpView(c - wv * 0.5, c + wv * 0.5);
        }
        if (ImGui::IsItemHovered()) {
          a.setHint(i18n::tr("Drag to scroll the wave view, wheel to zoom"));
          if (io.MouseWheel != 0) zoom(io.MouseWheel > 0 ? 0.8 : 1.25, (ui.goFrom + ui.goTo) * 0.5);
        }
        ctl("##scroll", x + 21, y + 1, ww - 42, ovH - 1);
      }
      // Ruler: time ticks under the waveform (J-182: seconds or bars:beats; a click switches).
      {
        const ImVec2 r0 = cv.p(x + 2, y + wh - rulerH), r1 = cv.p(x + ww - 2, y + wh - 1);
        dl->AddLine(ImVec2(w0.x + 1, r0.y), ImVec2(w1.x - 1, r0.y), cv.c.gridLine);
        traceRect("ruler", r0, r1);
        ctl("##ruler", x + 2, y + wh - rulerH, ww - 4, rulerH - 1);
        const float fsz = std::max(kerf::kMinTextPx, cv.d(9.0f));
        const double pxPerFrame = static_cast<double>(p1.x - p0.x) / std::max(1e-9, f1 - f0);
        dl->PushClipRect(r0, r1, true);
        auto tick = [&](double f, const char* lb, bool major) {
          const float tx = std::round(fx(f)) + 0.5f;
          dl->AddLine(ImVec2(tx, r0.y), ImVec2(tx, r0.y + cv.d(major ? 5 : 3)), major ? cv.c.textDim : cv.c.textFaint);
          // The last time is left out when it does not fit whole.
          if (lb && tx + cv.d(3) + app().fontMono->CalcTextSizeA(fsz, FLT_MAX, 0.0f, lb).x <= r1.x)
            dl->AddText(app().fontMono, fsz, ImVec2(tx + cv.d(3), std::round(r0.y + (r1.y - r0.y - fsz) * 0.5f)), major ? cv.c.textDim : cv.c.textFaint, lb);
        };
        if (barsRuler && fpb > 0) {  // J-182: bars:beats (over the loop's beats; J-190: or its detected beats); ticks between the labels
          const double pxPerBeat = pxPerFrame * fpb;
          const double step = kerfmarks::rulerStepBeats(pxPerBeat, cv.d(54));
          // J-190: label steps of a bar or more are whole bars of the meter.
          const double barStep = step >= kerfmarks::kBeatsPerBar ? std::ceil(step / bpb) * bpb : step;
          const double minor = barStep >= bpb ? (pxPerBeat * bpb >= cv.d(6) ? static_cast<double>(bpb) : barStep) : step / 2;
          const double b0 = tg.beatAt(f0), b1 = tg.beatAt(f1);
          for (long long i = static_cast<long long>(std::ceil(b0 / minor - 1e-9)); static_cast<double>(i) * minor <= b1 + 1e-9; ++i) {
            const double beat = static_cast<double>(i) * minor;
            const bool labelled = std::fabs(beat / barStep - std::round(beat / barStep)) < 1e-6;
            const bool onBar = std::fabs(beat / bpb - std::round(beat / bpb)) < 1e-6;
            std::string lb;
            if (labelled) lb = barStep >= bpb ? std::to_string(static_cast<long long>(std::floor(beat / bpb + 1e-6)) + 1) : kerfmarks::barsBeats(tg.frameAt(beat), tg, step < 1);
            tick(tg.frameAt(beat), labelled ? lb.c_str() : nullptr, onBar);
          }
        } else {
          const double t0 = f0 / rate, t1 = f1 / rate;
          const double step = kerfmarks::rulerStepSeconds(pxPerFrame * rate, cv.d(54));
          for (long long i = static_cast<long long>(std::ceil(t0 / step - 1e-9)); static_cast<double>(i) * step <= t1 + 1e-9; ++i) {
            const double tt = static_cast<double>(i) * step;
            char b[24];
            if (step < 0.01) std::snprintf(b, sizeof b, "%.3f", tt);
            else if (step < 0.1) std::snprintf(b, sizeof b, "%.2f", tt);
            else if (step < 1) std::snprintf(b, sizeof b, "%.1f", tt);
            else std::snprintf(b, sizeof b, "%.0f s", tt);
            tick(tt * rate, b, true);
          }
        }
        dl->PopClipRect();
        // A click on the ruler switches its unit (also the Sec / Bar switch and the View menu).
        ImGui::SetCursorScreenPos(r0);
        if (ImGui::InvisibleButton("##ruler", ImVec2(r1.x - r0.x, r1.y - r0.y)))
          a.doc.setParam(t.pid(SlRuler), barsRuler ? kerfmarks::RulerSeconds : kerfmarks::RulerBars, false);
        if (ImGui::IsItemHovered())
          a.setHint(barsRuler ? i18n::tr("Ruler in bars and beats (4/4 over the loop's beats): click for seconds") : i18n::tr("Ruler in seconds: click for bars and beats"));
      }
    }
    // Dropped audio files load (the whole well, with or without a loop).
    if (ImGui::BeginDragDropTargetCustom(ImRect(w0, w1), ImGui::GetID("##kerfdrop"))) {
      if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
        std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
        if (isAudioFile(path)) {
          PluginState ns = st;
          ns.data = path;
          setPluginState(a, t, ns, "load loop");
          ui.viewFrom = ui.goFrom = 0, ui.viewTo = ui.goTo = 1;
        }
      }
      ImGui::EndDragDropTarget();
    }
  };

  // ---------------------------------------------------------------- the sample row under the wave
  // Rate, channels, tempo | ruler unit | snap | the region's length / the loop's | zoom.
  constexpr float kZoomW = 4 * 24 + 3 * 3;
  auto sampleRow = [&](float x, float y, float rw, float h) {
    char b[64];
    std::snprintf(b, sizeof b, "%d Hz", static_cast<int>(rate));
    float fx2 = x;
    field(cv, nullptr, fx2, y, 92, h, nullptr, smp ? b : "--", cv.c.textDim);
    fx2 += 98;
    field(cv, nullptr, fx2, y, 66, h, nullptr, smp ? (smp->monoFile() ? i18n::tr("mono") : i18n::tr("stereo")) : "--", cv.c.textDim);
    fx2 += 72;
    std::snprintf(b, sizeof b, "%.1f BPM", tempoEst);
    field(cv, "##tempo", fx2, y, 84, h, nullptr, smp ? b : "--", cv.c.textDim, false, false, i18n::N_("Tempo of the loop at its length in beats (Fit tempo)"));
    gsf::live::item("tempoReadout");
    ctl("##tempo", fx2, y, 84, h);
    fx2 += 90;
    {  // J-182: the ruler's unit (also a click on the ruler and the View menu)
      const char* units[2] = {i18n::tr("Sec"), i18n::tr("Bar")};
      static const char* const uh[2] = {i18n::N_("Ruler and positions in seconds"), i18n::N_("Ruler and positions in bars and beats")};
      const int uc = seg(cv, "##rulerunit", fx2, y, 72, h, units, 2, barsRuler ? 1 : 0, true, uh, 10.0f);
      if (uc >= 0) a.doc.setParam(t.pid(SlRuler), uc == 1 ? kerfmarks::RulerBars : kerfmarks::RulerSeconds, false);
      ctl("##rulerunit", fx2, y, 72, h);
    }
    fx2 += 78;
    {  // J-182: snapping (the popup holds the zero crossing and the grid lines)
      static const char* const shortNames[kerfmarks::SnapCount] = {i18n::N_("Off"), i18n::N_("Zero crossing"), i18n::N_("Bar"), i18n::N_("1/2 bar"),
                                                                   i18n::N_("Beat"), "1/2", "1/3", "1/4", "1/6", "1/8"};
      std::string sv = std::string(i18n::tr(shortNames[snap])) + (snap >= kerfmarks::SnapBeat + 1 ? " " + std::string(i18n::tr("beat")) : std::string());
      if (snapZero && kerfmarks::isGrid(snap)) sv += " +0";
      if (field(cv, "##snapbtn", fx2, y, 140, h, i18n::tr("Snap"), sv.c_str(), snap ? cv.c.hotText : cv.c.textDim, true, true,
                i18n::N_("Snap: where moved and added markers land (hold Alt while dragging: no snapping)")))
        ImGui::OpenPopup("##ksnap");
      ctl("##snapbtn", fx2, y, 140, h);
      traceBox("snapbtn", fx2, y, 140, h);
      ImGui::SetNextWindowPos(cv.p(fx2, y + h + 2));
      if (ImGui::BeginPopup("##ksnap")) {
        snapMenuItems(true);
        ImGui::EndPopup();
      }
    }
    fx2 += 146;
    std::string len = "--";
    if (nSl > 0 && smp) {
      const double s0 = static_cast<double>(starts[static_cast<size_t>(k)]), s1 = sliceEnd(k);
      kerfmarks::Grid dur = kerfmarks::straightGrid(fpb);  // a length: in mean beats of the grid
      dur.beatsPerBar = bpb;
      len = (barsRuler ? kerfmarks::barsBeats(s1 - s0, dur, true) : fmtTime((s1 - s0) / rate)) + " / " +
            (barsRuler ? kerfmarks::barsBeats(frames, dur, true) : fmtTime(smp->seconds()));
    }
    field(cv, nullptr, fx2, y, x + rw - fx2, h, nSl > 0 ? i18n::tr("Region / loop") : nullptr, len.c_str(), nSl > 0 ? cv.c.hotText : cv.c.textDim);
  };
  auto zoomBtns = [&](float x, float y, float h) {
    const double mid = (ui.goFrom + ui.goTo) * 0.5;
    if (iconBtn(cv, "##zout", x, y, 24, h, ui::Icon::Minus, false, smp != nullptr, i18n::N_("Zoom out (or the mouse wheel over the wave)"), nullptr, 0, 12.0f)) zoom(2.0, mid);
    if (iconBtn(cv, "##zin", x + 27, y, 24, h, ui::Icon::Plus, false, smp != nullptr, i18n::N_("Zoom in (or the mouse wheel over the wave)"), nullptr, 0, 12.0f)) zoom(0.5, mid);
    if (iconBtn(cv, "##zall", x + 54, y, 24, h, ui::Icon::Zoom, false, smp != nullptr, i18n::N_("Show the whole loop"), nullptr, 0, 12.0f)) setView(0, 1);
    if (iconBtn(cv, "##zreg", x + 81, y, 24, h, ui::Icon::ScrollTo, false, nSl > 0, i18n::N_("Show the selected region"), nullptr, 0, 12.0f)) fitRegion(k);
    ctl("##zout", x, y, 24, h), ctl("##zin", x + 27, y, 24, h), ctl("##zall", x + 54, y, 24, h), ctl("##zreg", x + 81, y, 24, h);
  };

  // ---------------------------------------------------------------- the selected region
  // Previous | the region (click: the list, wheel: step) | next | play it.
  auto regionSelector = [&](float x, float y, float sw, float h) {
    if (iconBtn(cv, "##rpv", x, y, h, h, ui::Icon::ChevronLeft, false, k > 0, i18n::N_("Previous region"), nullptr, 0, 12.0f)) selectRegion(k - 1);
    ctl("##rpv", x, y, h, h);
    const std::string lb = nSl > 0 ? regionLabel(k) : std::string(smp ? i18n::tr("No regions") : i18n::tr("No loop loaded"));
    char cnt[24];
    std::snprintf(cnt, sizeof cnt, "%d / %d", nSl > 0 ? k + 1 : 0, nSl);
    const float fx0 = x + h + 3, fw = sw - 3 * h - 9;
    if (field(cv, "##rsel", fx0, y, fw, h, lb.c_str(), cnt, cv.c.textDim, nSl > 0, true, i18n::N_("Current region: click for the list, mouse wheel to step")) && nSl > 0)
      ImGui::OpenPopup("##regionlist");
    if (ImGui::IsItemHovered()) {
      const float wh = ImGui::GetIO().MouseWheel;
      if (wh != 0 && nSl > 0) selectRegion(k + (wh > 0 ? -1 : 1));
    }
    ctl("##rsel", fx0, y, fw, h);
    ImGui::SetNextWindowPos(cv.p(fx0, y + h + 2));
    if (ImGui::BeginPopup("##regionlist")) {
      const float rowH = ImGui::GetTextLineHeightWithSpacing();
      ImGui::BeginChild("##rlist", ImVec2(std::max(cv.d(fw), 220.0f), static_cast<float>(std::min(16, std::max(1, nSl))) * rowH + 4), ImGuiChildFlags_None);
      ImGuiListClipper clip;
      clip.Begin(nSl, rowH);
      if (ImGui::IsWindowAppearing()) clip.IncludeItemByIndex(k);
      while (clip.Step())
        for (int s = clip.DisplayStart; s < clip.DisplayEnd; ++s) {
          ImGui::PushID(s);
          if (ImGui::Selectable(regionLabel(s).c_str(), s == k)) {
            selectRegion(s);
            ImGui::CloseCurrentPopup();
          }
          if (ImGui::IsWindowAppearing() && s == k) ImGui::SetScrollHereY();
          ImGui::PopID();
        }
      ImGui::EndChild();
      ImGui::EndPopup();
    }
    if (iconBtn(cv, "##rnx", x + sw - 2 * h - 3, y, h, h, ui::Icon::Chevron, false, k + 1 < nSl, i18n::N_("Next region"), nullptr, 0, 12.0f)) selectRegion(k + 1);
    ctl("##rnx", x + sw - 2 * h - 3, y, h, h);
    if (iconBtn(cv, "##rplay", x + sw - h, y, h, h, ui::Icon::Play, false, nSl > 0 && sliceKey(k) >= 0, i18n::N_("Play the region"), nullptr, 0, 12.0f)) audition(k);
    ctl("##rplay", x + sw - h, y, h, h);
  };
  auto endFmt = [](double v) {
    if (v < 0) return std::string("next");
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100);
    return std::string(b);
  };
  // The Region card: title, selector; nine knobs (5 + 4, with Reset / Auto key in the tenth cell);
  // key, choke, envelope set | name, position, reverse, mute.
  auto regionCard = [&](float x, float y, float rw, float rh) {
    dusk::card(cv, x, y, rw, rh);
    dusk::cardStripe(cv, x, y, rw, cSlice);
    text(x + kIn, y + 6, rw - 2 * kIn, 18, i18n::tr("Region"), cv.c.textHi, 11.0f, 0, app().fontBold);
    const float ix = x + kIn, iw = rw - 2 * kIn;
    regionSelector(ix, y + 30, iw, 24);
    const float row1 = y + 61, row2 = row1 + 66;
    // K-544 (Q-16 de "Zurücksetzen"): the fifth column holds Reset / Auto key under Cutoff: as wide as its button words
    // need in the language shown (4 px inside, 2 px outside each side), the four knob columns share the rest (at least
    // 46 px each, a knob and its label); in English the columns stay equal
    const float btnNeed = std::max(dusk::lg::textW(cv, nullptr, 9.8f, i18n::tr("Reset")), dusk::lg::textW(cv, nullptr, 9.8f, i18n::tr("Auto key"))) + 12.0f;
    const float lastW = std::min(std::max(iw / 5, std::ceil(btnNeed)), iw - 4 * 46.0f), cellW = (iw - lastW) / 4;
    auto colX = [&](int c) { return ix + cellW * static_cast<float>(c); };
    auto colW = [&](int c) { return c == 4 ? lastW : cellW; };
    if (hasParams || nSl == 0) {
      struct RK {
        const char* id;
        int param;
        const char* label;
        bool classicOnly;
      };
      const RK rk[9] = {{"##rvol", lParam(kp, SliceGain), i18n::N_("Level"), false},     {"##rpan", lParam(kp, SlicePan), i18n::N_("Pan"), false},
                        {"##rpitch", lParam(kp, SlicePitch), i18n::N_("Pitch"), false},  {"##rspeed", lParam3(kp, SliceSpeed), i18n::N_("Speed"), true},
                        {"##rcut", lParam(kp, SliceCutoff), i18n::N_("Cutoff"), true},   {"##rres", lParam2(kp, SliceReso), i18n::N_("Res"), true},
                        {"##rstart", lParam(kp, SliceStart), C_("start position", "Start"), true},   {"##rend", lParam2(kp, SliceEnd), i18n::N_("End"), false},
                        {"##rdelay", lParam2(kp, SliceDelay), i18n::N_("Delay"), false}};
      for (int i = 0; i < 9; ++i) {
        const float cx = colX(i % 5) + colW(i % 5) * 0.5f, ky = i < 5 ? row1 : row2;
        const bool off = rk[i].classicOnly && rv.on;
        ImGui::BeginDisabled(nSl == 0 || off);
        knob(rk[i].id, rk[i].param, cx, ky, 32, colW(i % 5), rk[i].label, cSlice, i == 7 ? std::function<std::string(double)>(endFmt) : std::function<std::string(double)>());
        ImGui::EndDisabled();
        if (off) veil(cx - colW(i % 5) * 0.5f, ky, colW(i % 5), 62);
      }
      // The tenth cell: this region's settings back to their defaults; back to its automatic key.
      // Two buttons of the editor's button rows (24 high, 6 apart), the first on the knob row's top; Auto key's
      // word sits on the knob labels' line (their face, size and top), Reset's 30 above it.
      const bool on = classic && nSl > 0 && hasParams;
      const float bx = colX(4) + 2, bw = lastW - 4;
      auto cellBtn = [&](const char* id, float by, const char* lbl, const char* hint) {
        const ImVec2 b0 = cv.p(bx, by), b1 = cv.p(bx + bw, by + 24);
        ImGui::SetCursorScreenPos(b0);
        ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, b1.x - b0.x), std::max(1.0f, b1.y - b0.y)));
        a11ytree::node(a11y::Role::Button, a11y::labelText(lbl));  // K-475 A8g
        a11ytree::states(on ? 0 : a11y::state::Disabled);
        const bool hv = ImGui::IsItemHovered() && on, ac = ImGui::IsItemActive() && on;
        const ui::FaceMark fm = ui::markFace(dl);
        duskfree::face(cv, b0, b1, false, hv, ac);
        // K-544 (Q-16 de "Zurücksetzen"): the word whole, 4 px inside the face: the size steps down from 9.8 as far as
        // the editor's smallest text (kMinTextPx) if it must; only past that does it end in an ellipsis
        const float room = b1.x - b0.x - cv.d(6.0f);  // 3 px inside each side of the face
        ImGui::PushFont(nullptr, cv.font(9.8f));
        float px = cv.font(9.8f);
        if (const float w0 = ui::TextSizeExact(lbl).x; w0 > room) px = std::max(cv.font(kerf::kMinTextPx), std::floor(px * room / w0 * 10.0f) / 10.0f);
        ImGui::PopFont();
        ImGui::PushFont(nullptr, px);
        // (measured here at the size drawn: the whole word when it fits, an ellipsis only past the smallest size)
        const char* shown = ui::TextSizeExact(lbl).x <= room ? lbl : theme::fitText(lbl, room);
        togglelog::noteFit("kerf::cellBtn", lbl, std::strcmp(shown, lbl) == 0);
        const float tw = ui::TextSizeExact(shown).x;
        // K-492: at AA on the face as drawn (its gradient, hover and held faces), whatever the theme
        const ImU32 ink = !on ? cv.c.textFaint : ui::inkOnDrawn(fm, b0, b1, hv ? cv.c.textHi : cv.c.text, cv.c.cardTop);
        dl->AddText(ImVec2(std::round((b0.x + b1.x - tw) * 0.5f), std::round(cv.p(0, by + 5).y + (cv.font(9.8f) - px) * 0.5f)), ink, shown);
        ImGui::PopFont();
        kerf::auditText(shown, b0, b1, tw, px);
        if (ImGui::IsItemHovered()) a.setHint(i18n::tr(hint));
        ctl(id, bx, by, bw, 24);
        return on && ImGui::IsItemClicked(ImGuiMouseButton_Left);
      };
      if (cellBtn("##rreset", row2, i18n::tr("Reset"), i18n::N_("Reset this region's settings"))) resetRegion(kp, false);
      if (cellBtn("##rauto", row2 + 30, i18n::tr("Auto key"), i18n::N_("Back to its automatic key"))) a.doc.setParam(t.pid(lParam2(kp, SliceKey)), -1, false);
    } else {  // regions past the 64 slice parameters: their imported settings play as they are
      text(ix, row1 + 10, iw, 18, i18n::tr("This region plays with its imported settings."), cv.c.textDim, 10.0f, 1);
      text(ix, row1 + 30, iw, 18, i18n::tr("Regions 1 to 64 can be edited here."), cv.c.textDim, 10.0f, 1);
    }
    // Fields: three equal cells in two rows (the last cell of the second row: reverse | mute).
    const float g = 5, cw = (iw - 2 * g) / 3, fy0 = y + rh - 8 - 24 - 30, fy1 = y + rh - 8 - 24;
    const bool edit = nSl > 0 && hasParams;
    ImGui::BeginDisabled(!edit);
    kd::valueBar(a, t, cv, lParam2(kp, SliceKey), ix, fy0, cw, 24, i18n::N_("Key"), cSlice, [&](double v) {
      const int n = static_cast<int>(std::lround(v));
      return n < 0 ? keyName(k) + "*" : ed::noteName(n);  // automatic (*): the key the region gets
    });
    ctl("##key", ix, fy0, cw, 24);
    kd::valueBar(a, t, cv, lParam2(kp, SliceCut), ix + cw + g, fy0, cw, 24, i18n::N_("Choke"), cSlice, [](double v) {
      const int n = static_cast<int>(std::lround(v));
      return n <= 0 ? std::string("-") : std::to_string(n);
    });
    ctl("##cut", ix + cw + g, fy0, cw, 24);
    kd::valueBar(a, t, cv, lParam3(kp, SliceEnvSet), ix + 2 * (cw + g), fy0, cw, 24, i18n::N_("Env"), cEnv, [](double v) {
      const int e = std::clamp(static_cast<int>(std::lround(v)), 0, kEnvSets - 1);
      return e == 0 ? std::string(i18n::tr("Main")) : std::string(i18n::tr("Set")) + " " + std::to_string(e + 1);
    });
    ctl("##envset", ix + 2 * (cw + g), fy0, cw, 24);
    ImGui::EndDisabled();
    {
      const std::string nm = nSl > 0 ? regionName(k) : std::string();
      if (field(cv, "##namefld", ix, fy1, cw, 24, i18n::tr("Name"), nm.empty() ? "-" : nm.c_str(), nm.empty() ? cv.c.textFaint : cv.c.textHi, canRename(k), false,
                i18n::N_("Click: name the region (shown on its flag)")))
        beginRename(k);
      ctl("##namefld", ix, fy1, cw, 24);
      traceBox("namefld", ix, fy1, cw, 24);
      const std::string ps = canMove(k) ? posText(static_cast<double>(starts[static_cast<size_t>(k)])) : std::string(nSl > 0 ? i18n::tr("start") : "-");
      if (field(cv, "##posfld", ix + cw + g, fy1, cw, 24, i18n::tr("Pos"), ps.c_str(), canMove(k) ? cv.c.text : cv.c.textFaint, canMove(k), false,
                canMove(k) ? i18n::N_("Click: type the marker's exact position") : i18n::N_("The first region is fixed at the start")))
        beginPosition(k);
      ctl("##posfld", ix + cw + g, fy1, cw, 24);
      traceBox("posfld", ix + cw + g, fy1, cw, 24);
    }
    ImGui::BeginDisabled(!(edit && classic));
    const float hw = (cw - g) * 0.5f, px = ix + 2 * (cw + g);
    kd::togglePill(a, t, cv, lParam(kp, SliceReverse), px, fy1, hw, 24, i18n::N_("Rev"), false);
    ctl("##rrev", px, fy1, hw, 24);
    kd::togglePill(a, t, cv, lParam(kp, SliceMute), px + hw + g, fy1, hw, 24, i18n::N_("Mute"), false);
    ctl("##rmute", px + hw + g, fy1, hw, 24);
    ImGui::EndDisabled();
  };

  // ---------------------------------------------------------------- the pages
  // Each page fills (x, y, w, h = 216). The graph pages share one plan: a graph 108 high, the knob row at y + 122.
  constexpr float kGraphH = 108, kKnobY = 122;
  auto pill = [&](const char* id, int param, float x, float y, float pw, float ph, const char* lbl) {
    kd::togglePill(a, t, cv, param, x, y, pw, ph, lbl);
    ctl(id, x, y, pw, ph);
  };
  auto filterCurve = [&](ImVec2 p0, ImVec2 p1) {  // a sketch of the filter at its cutoff and resonance
    const int ft = ed::ival(st, SlFilterType);
    const double fc = ed::val(st, SlCutoff, 20000), q = ed::val(st, SlReso, 0);
    const double lc = std::log(20.0), hc = std::log(20000.0);
    const double xc = (std::log(std::clamp(fc, 20.0, 20000.0)) - lc) / (hc - lc);
    std::vector<ImVec2> pts;
    for (int i = 0; i <= 72; ++i) {
      const double u = i / 72.0, r = std::exp((u - xc) * (hc - lc));  // f / fc
      double g = 1;
      const double peak = 1 + q * 3.0 / (1 + std::pow((r - 1) * 4.0, 2));
      if (ft == 1) g = 1 / std::sqrt(1 + std::pow(r, 4)) * peak;
      else if (ft == 2) g = 1 / std::sqrt(1 + std::pow(1 / std::max(1e-6, r), 4)) * peak;
      else if (ft == 3) g = 1 / std::sqrt(1 + std::pow((r - 1 / std::max(1e-6, r)) * (1.2 - q), 2)) * (1 + q);
      const double db = std::clamp(20 * std::log10(std::max(1e-6, g)), -30.0, 12.0);
      pts.push_back(ImVec2(p0.x + static_cast<float>(u) * (p1.x - p0.x), p0.y + cv.d(2) + static_cast<float>((12 - db) / 42.0) * (p1.y - p0.y - cv.d(4))));
    }
    const ImU32 cc = ft == 0 ? cv.c.textFaint : cGraph;
    dl->PushClipRect(p0, p1, true);
    dusk::fillUnder(dl, pts.data(), static_cast<int>(pts.size()), p1.y, cc, 0.18f, 0.0f);
    dusk::glowPoly(dl, pts.data(), static_cast<int>(pts.size()), cc, 1.5f, dark);
    dl->PopClipRect();
  };
  auto pageSound = [&](float x, float y, float pw) {  // master and filter knobs, the filter's type and curve, playback
    const float cw = pw / 6;
    caps(x, y, cw * 4, i18n::tr("MASTER"));
    caps(x + 4 * cw, y, cw * 2, i18n::tr("FILTER"));
    knob("##slv", rv.on ? SlMaster : SlVolume, x + cw * 0.5f, y + 16, 34, cw, i18n::N_("Level"), cv.c.hot);
    ImGui::BeginDisabled(rv.on);
    knob("##sfn", SlFine, x + cw * 1.5f, y + 16, 34, cw, i18n::N_("Fine"), cv.c.hot);
    knob("##spn", SlPan, x + cw * 2.5f, y + 16, 34, cw, i18n::N_("Pan"), cv.c.hot);
    ImGui::EndDisabled();
    knob("##spt", SlPitch, x + cw * 3.5f, y + 16, 34, cw, i18n::N_("Pitch"), cv.c.hot);
    ImGui::BeginDisabled(rv.on);
    knob("##fcut", SlCutoff, x + cw * 4.5f, y + 16, 34, cw, i18n::N_("Cutoff"), cGraph);
    knob("##fres", SlReso, x + cw * 5.5f, y + 16, 34, cw, i18n::N_("Res"), cGraph);
    const float fy = y + 88, hw = (pw - 6) * 0.5f;
    static const char* const types[4] = {i18n::N_("Off"), i18n::N_("Low pass"), i18n::N_("High pass"), i18n::N_("Band pass")};
    kd::segSwitch(a, t, cv, SlFilterType, x, fy, hw, 24, types, 4);
    ctl("##ftype", x, fy, hw, 24);
    const auto fw = dusk::well(cv, x + hw + 6, fy, hw, 24);
    filterCurve(fw.first, fw.second);
    const float py = y + 128, g = 6, ph = 24;
    caps(x, py, pw, i18n::tr("PLAYBACK"));
    // K-545 (coordinator 12-18): each column as wide as its translated names need (the name drawn bold when on, 8 px,
    // the compact Off | On pair), the spare shared out; one set of columns for both rows while they fit, else each row
    // its own (German cut "Play to end", "Reverse all", "Fit tempo" and "Keep pitch" in four equal columns)
    static const char* const r1[4] = {i18n::N_("Hold key"), i18n::N_("Play to end"), i18n::N_("Mono"), i18n::N_("Declick")};
    static const char* const r2[3] = {i18n::N_("Reverse all"), i18n::N_("Fit tempo"), i18n::N_("Keep pitch")};
    const float pairC = dusk::onOffCompactW(cv, 10.0f);
    auto need = [&](const char* l) { return std::ceil(dusk::textWAt(app().fontBold ? app().fontBold : ImGui::GetFont(), cv.font(10.0f), i18n::tr(l)) / std::max(0.01f, cv.d(1.0f))) + 8.0f + pairC; };
    const float beatsNeed = 64.0f;  // the beats field: its name and two digits
    float n1[4], n2[4], shared[4];
    for (int i = 0; i < 4; ++i) n1[i] = need(r1[i]);
    for (int i = 0; i < 3; ++i) n2[i] = need(r2[i]);
    n2[3] = beatsNeed;
    for (int i = 0; i < 4; ++i) shared[i] = std::max(n1[i], n2[i]);
    auto spread = [&](const float* nd, float* out) {  // the spare shared out evenly (or the lack taken evenly)
      const float extra = (pw - 3 * g - (nd[0] + nd[1] + nd[2] + nd[3])) / 4.0f;
      for (int i = 0; i < 4; ++i) out[i] = nd[i] + extra;
    };
    float w1[4], w2[4];
    if (shared[0] + shared[1] + shared[2] + shared[3] + 3 * g <= pw) {
      spread(shared, w1);
      std::copy(w1, w1 + 4, w2);
    } else {
      spread(n1, w1);
      spread(n2, w2);
    }
    float x1[4], x2[4];
    x1[0] = x2[0] = x;
    for (int i = 1; i < 4; ++i) x1[i] = x1[i - 1] + w1[i - 1] + g, x2[i] = x2[i - 1] + w2[i - 1] + g;
    pill("##hold", SlHold, x1[0], py + 16, w1[0], ph, r1[0]);
    pill("##toend", SlPlayToEnd, x1[1], py + 16, w1[1], ph, r1[1]);
    pill("##mono", SlMono, x1[2], py + 16, w1[2], ph, r1[2]);
    pill("##declick", SlDeclick, x1[3], py + 16, w1[3], ph, r1[3]);
    pill("##revall", SlReverse, x2[0], py + 46, w2[0], ph, r2[0]);
    pill("##fittempo", SlFitTempo, x2[1], py + 46, w2[1], ph, r2[1]);
    ImGui::BeginDisabled(!ed::bval(st, SlFitTempo));  // K-239: the fit through the stretch (the pitch stays), or by speed
    pill("##keeppitch", SlFitKeepPitch, x2[2], py + 46, w2[2], ph, r2[2]);
    ImGui::EndDisabled();
    kd::valueBar(a, t, cv, SlLoopBeats, x2[3], py + 46, w2[3], ph, i18n::N_("Beats"), cv.c.hot, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.0f", v);
      return std::string(b);
    });
    ctl("##beats", x2[3], py + 46, w2[3], ph);
    ImGui::EndDisabled();
    if (rv.on) {  // the loop's own regions play as stored: the classic engine's settings are veiled
      veil(x + cw, y + 14, cw * 2, 66);
      veil(x + 4 * cw, y + 14, cw * 2, 66);
      veil(x, fy - 2, pw, py + 72 - fy);
    }
  };
  auto graphPoly = [&](std::vector<ImVec2>& pts, ImVec2 g1, ImU32 col, bool fill) {
    if (fill) dusk::fillUnder(dl, pts.data(), static_cast<int>(pts.size()), g1.y, col, 0.22f, 0.0f);
    dusk::glowPoly(dl, pts.data(), static_cast<int>(pts.size()), col, 1.6f, dark);
  };
  auto pageAmp = [&](float x, float y, float pw) {  // the shape of every region (attack, release, fades), velocity, chromatic
    const auto gw = dusk::well(cv, x, y, pw, kGraphH);
    const ImVec2 g0(gw.first.x + cv.d(6), gw.first.y + cv.d(16)), g1(gw.second.x - cv.d(6), gw.second.y - cv.d(4));
    auto X = [&](double u) { return g0.x + static_cast<float>(u) * (g1.x - g0.x); };
    auto Y = [&](double v) { return g1.y - static_cast<float>(v) * (g1.y - g0.y); };
    const double at = ed::val(st, SlAttack, 0.001f), re = ed::val(st, SlRelease, 0.01f), fi = ed::val(st, SlFadeIn), fo = ed::val(st, SlFadeOut);
    // Width shares: attack and release grow with their times (so short ones stay visible).
    const double fa = 0.06 + 0.22 * std::sqrt(std::clamp(at / 0.5, 0.0, 1.0));
    const double fr = 0.06 + 0.22 * std::sqrt(std::clamp(re / 1.0, 0.0, 1.0));
    const double fb = 1.0 - fa - fr;
    std::vector<ImVec2> pts;
    for (int i = 0; i <= 120; ++i) {
      const double u = i / 120.0;
      double v;
      if (u < fa) {
        v = u / fa;
      } else if (u < fa + fb) {
        const double rel = (u - fa) / fb;
        v = 1;
        if (fi > 0 && rel < fi) v *= rel / fi;
        if (fo > 0 && rel > 1 - fo) v *= (1 - rel) / fo;
      } else {
        v = fo > 0 ? 0.0 : 1.0 - (u - fa - fb) / fr;
      }
      pts.push_back(ImVec2(X(u), Y(std::clamp(v, 0.0, 1.0))));
    }
    dusk::dashedLine(dl, ImVec2(X(fa), g0.y), ImVec2(X(fa), g1.y), cv.c.gridLine, cv.d(3), cv.d(3));
    dusk::dashedLine(dl, ImVec2(X(fa + fb), g0.y), ImVec2(X(fa + fb), g1.y), cv.c.gridLine, cv.d(3), cv.d(3));
    graphPoly(pts, g1, cv.c.hot, true);
    caps(x + 6, y + 3, 120, i18n::tr("ATTACK"));
    {
      const char* rel = i18n::tr("RELEASE");
      ImGui::PushFont(app().fontMonoBold, cv.font(9.6f));
      const float rwid = ui::TextSizeExact(rel).x / cv.s;
      ImGui::PopFont();
      caps(x + pw - 6 - rwid - 1, y + 3, rwid + 1, rel);
    }
    const float cw = pw / 6;
    const int ps[6] = {SlAttack, SlRelease, SlFadeIn, SlFadeOut, SlVelocity, SlChromatic};
    static const char* const ids[6] = {"##katt", "##krel", "##kfin", "##kfout", "##kvel", "##kchr"};
    static const char* const ls[6] = {i18n::N_("Attack"), i18n::N_("Release"), i18n::N_("Fade in"), i18n::N_("Fade out"), i18n::N_("Velocity"), i18n::N_("Chromatic")};
    for (int i = 0; i < 6; ++i) knob(ids[i], ps[i], x + cw * (static_cast<float>(i) + 0.5f), y + kKnobY, 34, cw, ls[i], i < 4 ? cv.c.hot : cMod);
    traceBox("part_vel", x + cw * 4, y + kKnobY, cw, 64);
    text(x, y + 196, pw, 16, i18n::tr("Attack and release shape every region; the fades soften its edges."), cv.c.textFaint, 9.6f, 1);
  };
  auto pageDetect = [&](float x, float y, float pw) {  // the loop with its cuts; sensitivity, gap; the grid's options; by hand
    const auto gw = dusk::well(cv, x, y, pw, kGraphH);
    const ImVec2 g0(gw.first.x + 1, gw.first.y + 1), g1(gw.second.x - 1, gw.second.y - 1);
    if (smp) {
      kerf::WaveStyle ws;
      ws.peak = theme::withAlpha(cv.c.text, 0.35f), ws.rms = theme::withAlpha(cv.c.text, 0.65f), ws.centre = cv.c.gridSub;
      kerf::drawWave(dl, smp.get(), g0, g1, 0, frames, ws);
      if (gridMode && tg.valid()) {  // J-190: the bars of the grid it cuts on
        for (double bt = std::ceil(tg.beatAt(0) / bpb) * bpb; tg.frameAt(bt) < frames; bt += bpb) {
          const float gx = std::round(g0.x + static_cast<float>(tg.frameAt(bt) / frames) * (g1.x - g0.x)) + 0.5f;
          dl->AddLine(ImVec2(gx, g0.y), ImVec2(gx, g1.y), theme::withAlpha(cSlice, 0.3f));
        }
      }
      for (int s = 0; s < nSl; ++s) {
        const float mx = std::round(g0.x + static_cast<float>(static_cast<double>(starts[static_cast<size_t>(s)]) / frames) * (g1.x - g0.x)) + 0.5f;
        dl->AddLine(ImVec2(mx, g0.y), ImVec2(mx, g1.y), s == k ? cv.c.hot : theme::withAlpha(cSlice, 0.8f));
      }
      if (ImGui::IsMouseHoveringRect(gw.first, gw.second)) {
        char b[96];
        std::snprintf(b, sizeof b, "%s  \xC2\xB7  %.1f BPM  \xC2\xB7  %s", i18n::plural(nSl, "%d slice", "%d slices").c_str(), tempoEst,
                      lMode(st) == 0 ? i18n::tr("cut at the hits") : manual ? i18n::tr("cut at the markers")
                      : !gridMode                ? i18n::tr("even slices")
                      : kg && kg->analysing      ? i18n::tr("finding the beat...")
                      : detectedGrid             ? i18n::tr("on the detected beat")
                                                 : i18n::tr("on the loop-length grid"));
        a.setHint(b);
      }
    } else {
      text(x, y, pw, kGraphH, i18n::tr("Load a loop to see where it is cut"), cv.c.textFaint, 10.0f, 1);
    }
    const float cw = 72;
    const bool detect = lMode(st) == 0;
    ImGui::BeginDisabled(!detect);
    knob("##ksens", SlSensitivity, x + cw * 0.5f, y + kKnobY, 34, cw, i18n::N_("Sensitivity"), cSlice);
    knob("##kgap", SlMinGap, x + cw * 1.5f, y + kKnobY, 34, cw, i18n::N_("Min gap"), cSlice);
    ImGui::EndDisabled();
    if (!detect) veil(x, y + kKnobY, 2 * cw, 64);
    const float bx = x + 2 * cw + 12, bw = (x + pw - bx - 8) * 0.5f, bh = 24;
    gridField("##gridfield2", bx, y + kKnobY, bw, bh, false);
    char b[64];
    std::snprintf(b, sizeof b, "%.1f BPM", tempoEst);
    field(cv, nullptr, bx + bw + 8, y + kKnobY, bw, bh, detectedGrid ? i18n::tr("Detected") : i18n::tr("Tempo"), smp ? b : "--", cv.c.textDim);
    const kerfgrid::Settings gs = kerfgrid::settingsOf(st);
    if (duskfree::toggle(cv, "##ghits", bx, y + kKnobY + 30, bw, bh, i18n::tr("Cuts onto hits"), gs.hits, classic, i18n::N_("Beat grid: move the cuts onto the nearest hits")))
      a.doc.setParam(t.pid(SlGridHits), gs.hits ? 0 : 1, false);
    ctl("##ghits", bx, y + kKnobY + 30, bw, bh);
    if (duskfree::toggle(cv, "##gzero", bx + bw + 8, y + kKnobY + 30, bw, bh, i18n::tr("Then zero crossing"), gs.zero, classic,
                         i18n::N_("Beat grid: then the nearest zero crossing")))
      a.doc.setParam(t.pid(SlGridZero), gs.zero ? 0 : 1, false);
    ctl("##gzero", bx + bw + 8, y + kKnobY + 30, bw, bh);
    if (textBtn(cv, "##detedit", bx, y + kKnobY + 60, bw, bh, i18n::tr("Edit by hand"), manual, classic && smp, i18n::N_("Edit the cuts by hand on the wave view"), false,
                10.0f, ui::Icon::ToolDraw))
      makeManual(a, t, st, starts, smp.get());
    ctl("##detedit", bx, y + kKnobY + 60, bw, bh);
    if (textBtn(cv, "##detclear", bx + bw + 8, y + kKnobY + 60, bw, bh, i18n::tr("Clear markers"), false, manual, i18n::N_("Clear the markers"), false, 10.0f,
                ui::Icon::Trash))
      clearMarkers();
    ctl("##detclear", bx + bw + 8, y + kKnobY + 60, bw, bh);
  };
  auto pageMod = [&](float x, float y, float pw) {  // the X / Y pad and its knobs; X, Y and velocity: target and amount; the responses
    constexpr float pad = 120;
    const auto pw0 = dusk::well(cv, x, y, pad, pad);
    const ImVec2 p0 = pw0.first, p1 = pw0.second;
    for (int i = 1; i < 4; ++i) {
      const float gx = std::round(p0.x + (p1.x - p0.x) * static_cast<float>(i) / 4) + 0.5f, gy = std::round(p0.y + (p1.y - p0.y) * static_cast<float>(i) / 4) + 0.5f;
      dl->AddLine(ImVec2(gx, p0.y), ImVec2(gx, p1.y), cv.c.gridSub);
      dl->AddLine(ImVec2(p0.x, gy), ImVec2(p1.x, gy), cv.c.gridSub);
    }
    const float mx = ed::val(st, SlModX, 0.5f), my = ed::val(st, SlModY, 0.5f);
    const ImVec2 c(p0.x + (p1.x - p0.x) * mx, p1.y - (p1.y - p0.y) * my);
    dl->AddLine(ImVec2(c.x, p0.y), ImVec2(c.x, p1.y), theme::withAlpha(cMod, 0.35f));
    dl->AddLine(ImVec2(p0.x, c.y), ImVec2(p1.x, c.y), theme::withAlpha(cMod, 0.35f));
    dusk::glowDot(dl, c, cv.d(4.5f), cMod, dark);
    dusk::graphDrag(a, t, "##xy", p0, p1, SlModX, SlModY, i18n::tr("Modulation X and Y: drag"));
    {  // K-538 (--dev-input "ptat kerf.modxy 0")
      pui::DevPoints dp;
      dp.x0 = p0.x, dp.y0 = p0.y, dp.x1 = p1.x, dp.y1 = p1.y;
      dp.pts.assign(1, {static_cast<double>(mx), static_cast<double>(my), 0.0});
      dp.at.assign(1, c);
      dp.drag = ImGui::IsItemActive() ? 0 : -1;
      pui::devPointsSet("kerf.modxy", dp);
    }
    kctl("##xy", x, y, pad, pad);  // (a pad, not a control row)
    knob("##modx", SlModX, x + pad * 0.25f, y + 128, 30, pad * 0.5f, i18n::N_("Mod X"), cMod);
    knob("##mody", SlModY, x + pad * 0.75f, y + 128, 30, pad * 0.5f, i18n::N_("Mod Y"), cMod);
    const float rx = x + pad + 12, rw = x + pw - rx, rh = 24, aw = 84;
    struct Route {
      const char* name;
      int dest, amt;
    };
    const Route rows[3] = {{"X", SlModXDest, SlModXAmt}, {"Y", SlModYDest, SlModYAmt}, {i18n::N_("Vel"), SlVelDest, SlVelocity}};
    const ImU32 rcol[3] = {cMod, cGraph, cv.c.hot};
    for (int r = 0; r < 3; ++r) {
      const float ry = y + static_cast<float>(r) * 32;
      text(rx, ry, 30, rh, i18n::tr(rows[r].name), rcol[r], 10.5f, 0, app().fontBold);
      ImGui::PushID(r);
      dusk::comboField(a, t, cv, rows[r].dest, rx + 32, ry, rw - 32 - aw - 6, rh, i18n::N_("To"), rcol[r]);
      ctl("##moddest", rx + 32, ry, rw - 32 - aw - 6, rh);
      if (r == 0) traceBox("mod_dest", rx + 32, ry, rw - 32 - aw - 6, rh);
      kd::valueBar(a, t, cv, rows[r].amt, rx + rw - aw, ry, aw, rh, i18n::N_("Amt"), rcol[r]);
      ctl("##modamt", rx + rw - aw, ry, aw, rh);
      ImGui::PopID();
    }
    // The responses: the source across, the target's change up (centre line: no change).
    const auto rwl = dusk::well(cv, rx, y + 96, rw, 92);
    const ImVec2 g0(rwl.first.x + cv.d(6), rwl.first.y + cv.d(6)), g1(rwl.second.x - cv.d(6), rwl.second.y - cv.d(6));
    const float cyM = (g0.y + g1.y) * 0.5f;
    dl->AddLine(ImVec2(g0.x, cyM), ImVec2(g1.x, cyM), cv.c.gridLine);
    for (int r = 0; r < 3; ++r) {
      const int dest = std::clamp(ed::ival(st, rows[r].dest), 0, SlDestCount - 1);
      const double amt = ed::val(st, rows[r].amt, 1);
      std::vector<ImVec2> pts;
      for (int i = 0; i <= 60; ++i) {
        const double u = i / 60.0;
        double yv = r == 2 ? (dest == SlDestLevel ? (1.0 - amt + amt * u) - 0.5 : (u - 1.0) * 0.5 * amt) : (u - 0.5) * amt;
        if (dest == SlDestStart) yv = std::max(0.0, yv);
        if (dest == SlDestOff) yv = 0;
        pts.push_back(ImVec2(g0.x + static_cast<float>(u) * (g1.x - g0.x), cyM - static_cast<float>(std::clamp(yv, -0.5, 0.5)) * (g1.y - g0.y)));
      }
      dusk::glowPoly(dl, pts.data(), static_cast<int>(pts.size()), dest == SlDestOff ? cv.c.textFaint : rcol[r], 1.5f, dark);
    }
  };
  auto pageEnv = [&](float x, float y, float pw) {  // K-217: envelope sets: set, envelope, its shape and knobs
    static const char* const sets[kEnvSets] = {i18n::N_("Main"), i18n::N_("Set 2"), i18n::N_("Set 3"), i18n::N_("Set 4")};
    static const char* const kinds[4] = {i18n::N_("Volume"), i18n::N_("Pan"), i18n::N_("Pitch"), i18n::N_("Filter")};
    static const char* const setHints[kEnvSets] = {i18n::N_("The envelopes every region plays with unless it picks another set (a region's Env field)"),
                                                   i18n::N_("Envelope set 2"), i18n::N_("Envelope set 3"), i18n::N_("Envelope set 4")};
    static const char* const kindHints[4] = {i18n::N_("The level of each note"), i18n::N_("Moves the pan by the amount"),
                                             i18n::N_("Bends the pitch by the amount (semitones)"),
                                             i18n::N_("Moves the filter cutoff by the amount (octaves; with the filter on)")};
    const char* sl[kEnvSets];
    const char* kl[4];
    for (int i = 0; i < kEnvSets; ++i) sl[i] = i18n::tr(sets[i]);
    for (int i = 0; i < 4; ++i) kl[i] = i18n::tr(kinds[i]);
    const float hw = (pw - 8) * 0.5f;
    const int sc = seg(cv, "##envset", x, y, hw, 24, sl, kEnvSets, std::clamp(ui.envSet, 0, kEnvSets - 1), true, setHints);
    if (sc >= 0) ui.envSet = sc;
    ctl("##envsetsel", x, y, hw, 24);
    const int kc = seg(cv, "##envkind", x + hw + 8, y, hw, 24, kl, 4, std::clamp(ui.envKind, 0, 3), true, kindHints);
    if (kc >= 0) ui.envKind = kc;
    ctl("##envkind", x + hw + 8, y, hw, 24);
    traceBox("env_kind", x + hw + 8, y, hw, 24);
    const int set = std::clamp(ui.envSet, 0, kEnvSets - 1), kind = std::clamp(ui.envKind, 0, 3);
    auto pidE = [&](int f) { return kind == 0 ? slVolEnv(set, f) : slModEnv(set, kind - 1, f); };
    const double at = ed::val(st, pidE(SlEnvA)), de = ed::val(st, pidE(SlEnvD)), su = ed::val(st, pidE(SlEnvS)), re = ed::val(st, pidE(SlEnvR));
    const bool on = kind == 0 || ed::val(st, pidE(SlEnvAmt)) != 0;
    // The shape: attack, decay to the sustain level, a held stretch, release (widths grow with the times).
    const auto gw = dusk::well(cv, x, y + 32, pw, kGraphH - 32);
    const ImVec2 g0(gw.first.x + cv.d(6), gw.first.y + cv.d(6)), g1(gw.second.x - cv.d(6), gw.second.y - cv.d(4));
    const double wa = 0.04 + 0.2 * std::sqrt(std::clamp(at / 5.0, 0.0, 1.0)), wd = 0.04 + 0.2 * std::sqrt(std::clamp(de / 10.0, 0.0, 1.0));
    const double wr = 0.04 + 0.2 * std::sqrt(std::clamp(re / 10.0, 0.0, 1.0)), wsus = std::max(0.1, 1.0 - wa - wd - wr);
    const double tot = wa + wd + wsus + wr;
    std::vector<ImVec2> pts;
    auto P = [&](double u, double v) {
      pts.push_back(ImVec2(g0.x + static_cast<float>(u / tot) * (g1.x - g0.x), g1.y - static_cast<float>(std::clamp(v, 0.0, 1.0) * 0.92) * (g1.y - g0.y)));
    };
    P(0, 0), P(wa, 1);
    for (int i = 1; i <= 20; ++i) P(wa + wd * i / 20.0, su + (1 - su) * std::exp(-4.0 * i / 20.0));
    P(wa + wd + wsus, su);
    for (int i = 1; i <= 20; ++i) P(wa + wd + wsus + wr * i / 20.0, su * std::exp(-4.0 * i / 20.0));
    graphPoly(pts, g1, on ? cEnv : cv.c.textFaint, true);
    if (!on) text(x + 6, y + 34, pw - 12, 14, i18n::tr("Off (amount 0)"), cv.c.textFaint, 9.6f, 0, app().fontMonoBold);
    const float cw = pw / 5;
    static const char* const ids[5] = {"##enva", "##envd", "##envs", "##envr", "##envamt"};
    static const char* const ls[5] = {i18n::N_("Attack"), i18n::N_("Decay"), i18n::N_("Sustain"), i18n::N_("Release"), i18n::N_("Amount")};
    for (int f = 0; f < 5; ++f) {
      ImGui::BeginDisabled(f == 4 && kind == 0);
      knob(ids[f], pidE(f), x + cw * (static_cast<float>(f) + 0.5f), y + kKnobY, 34, cw, ls[f], cEnv);
      ImGui::EndDisabled();
      if (f == 4 && kind == 0) veil(x + cw * 4, y + kKnobY, cw, 64);
    }
  };
  auto pageLfo = [&](float x, float y, float pw) {  // K-217: the LFO: shape, sync, per note; two cycles; rate, delay, depths
    static const char* const shapes[SlLfoShapeCount] = {i18n::N_("Sine"), i18n::N_("Tri"), i18n::N_("Saw up"), i18n::N_("Saw dn"), i18n::N_("Square"),
                                                        i18n::N_("Random")};
    kd::segSwitch(a, t, cv, SlLfoShape, x, y, pw, 24, shapes, SlLfoShapeCount);
    ctl("##lfoshape", x, y, pw, 24);
    const float hw = (pw - 6) * 0.5f;
    kd::valueBar(a, t, cv, SlLfoSync, x, y + 32, hw, 24, i18n::N_("Sync"), cLfo, [](double v) {
      static const char* const n[9] = {i18n::N_("Free (rate)"), i18n::N_("4 bars"), i18n::N_("2 bars"), i18n::N_("1 bar"), "1/2", "1/4", "1/8", "1/16", "1/32"};
      return std::string(i18n::tr(n[std::clamp(static_cast<int>(std::lround(v)), 0, 8)]));
    });
    ctl("##lfosync", x, y + 32, hw, 24);
    pill("##lforetrig", SlLfoRetrig, x + hw + 6, y + 32, hw, 24, i18n::N_("Restart with each note"));
    // Two cycles of the wave, faded in over the delay (as a share of the view: 2 s).
    const int shape = std::clamp(ed::ival(st, SlLfoShape), 0, SlLfoShapeCount - 1);
    const auto gw = dusk::well(cv, x, y + 64, pw, kGraphH - 64);
    const ImVec2 g0(gw.first.x + cv.d(6), gw.first.y + cv.d(4)), g1(gw.second.x - cv.d(6), gw.second.y - cv.d(4));
    const double delay = ed::val(st, SlLfoDelay);
    const bool on = ed::val(st, SlLfoVol) > 0 || ed::val(st, SlLfoPan) > 0 || ed::val(st, SlLfoPitch) > 0 || ed::val(st, SlLfoCut) > 0;
    std::vector<ImVec2> pts;
    const float cyM = (g0.y + g1.y) * 0.5f;
    for (int i = 0; i <= 160; ++i) {
      const double u = i / 160.0, ph = u * 2.0, f = ph - std::floor(ph);
      double wv;
      switch (shape) {
        case SlLfoTri: wv = f < 0.25 ? 4 * f : f < 0.75 ? 2 - 4 * f : 4 * f - 4; break;
        case SlLfoSawUp: wv = 2 * f - 1; break;
        case SlLfoSawDown: wv = 1 - 2 * f; break;
        case SlLfoSquare: wv = f < 0.5 ? 1.0 : -1.0; break;
        case SlLfoRandom: wv = std::floor(ph) < 1 ? 0.55 : -0.35; break;
        default: wv = std::sin(2.0 * 3.14159265358979323846 * f);
      }
      if (delay > 0) wv *= std::min(1.0, u * 2.0 / delay);
      pts.push_back(ImVec2(g0.x + static_cast<float>(u) * (g1.x - g0.x), cyM - static_cast<float>(wv * 0.45) * (g1.y - g0.y)));
    }
    dl->AddLine(ImVec2(g0.x, cyM), ImVec2(g1.x, cyM), cv.c.gridLine);
    graphPoly(pts, g1, on ? cLfo : cv.c.textFaint, false);
    if (!on) {  // where the first half cycle leaves the well free: under it, or over it for the one shape that starts low
      const float ty = shape == SlLfoSawUp ? y + 66 : y + kGraphH - 17;
      text(x + 6, ty, pw - 12, 14, i18n::tr("Off (every depth 0)"), cv.c.textFaint, 9.6f, 0, app().fontMonoBold);
    }
    const float cw = pw / 6;
    const int ps[6] = {SlLfoRate, SlLfoDelay, SlLfoVol, SlLfoPan, SlLfoPitch, SlLfoCut};
    static const char* const ids[6] = {"##lforate", "##lfodelay", "##lfovol", "##lfopan", "##lfopitch", "##lfocut"};
    static const char* const ls[6] = {i18n::N_("Rate"), i18n::N_("Delay"), i18n::N_("Volume"), i18n::N_("Pan"), i18n::N_("Pitch"), i18n::N_("Cutoff")};
    for (int i = 0; i < 6; ++i) knob(ids[i], ps[i], x + cw * (static_cast<float>(i) + 0.5f), y + kKnobY, 34, cw, ls[i], cLfo);
  };
  // The page card: six tabs (with a loop's own regions only Sound applies) and the page.
  auto pageCard = [&](float x, float y, float cw, float ch) {
    dusk::card(cv, x, y, cw, ch);
    static const char* const tabs[6] = {i18n::N_("Sound"), i18n::N_("Amp"), i18n::N_("Detect"), i18n::N_("Mod"), i18n::N_("Env"), i18n::N_("LFO")};
    static const char* const tabIds[6] = {"tab_sound", "tab_amp", "tab_detect", "tab_mod", "tab_env", "tab_lfo"};
    static const char* const tabHints[6] = {i18n::N_("Master level, tune and pan; the filter; how regions play"), i18n::N_("Amp envelope, fades and velocity"),
                                            i18n::N_("How the loop is sliced"), i18n::N_("Where Mod X, Mod Y and velocity go"),
                                            i18n::N_("Envelope sets: volume, pan, pitch and filter"), i18n::N_("The LFO: shape, rate and where it goes")};
    const float tx = x + kIn, ty = y + 8, tw = cw - 2 * kIn, tcw = tw / 6;
    dusk::segTrack(cv, cv.p(tx, ty), cv.p(tx + tw, ty + 24));  // K-544: the six page tabs are one track
    for (int i = 0; i < 6; ++i) {
      const bool en = i == 0 || classic;
      const ImVec2 p0 = cv.p(tx + tcw * static_cast<float>(i), ty), p1 = cv.p(tx + tcw * static_cast<float>(i + 1) - (i < 5 ? 1.0f : 0.0f), ty + 24);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(p0);
      const bool tabHit = ImGui::InvisibleButton("##ktab", ImVec2(std::max(1.0f, cv.p(tx + tcw * static_cast<float>(i + 1), 0).x - p0.x), std::max(1.0f, p1.y - p0.y)));
      gsf::live::item(("pages/page[#option:" + std::to_string(i) + "]").c_str());  // K-482 H1
      if (a11ytree::collecting()) {  // K-475 A8g
        a11ytree::node(a11y::Role::Tab, i18n::tr(tabs[i]));
        a11ytree::states(static_cast<uint16_t>((ui.tab == i ? a11y::state::Selected : 0) | (en ? 0 : a11y::state::Disabled)));
        a11ytree::hint(tabHints[i]);
      }
      if (tabHit && en) ui.tab = i;
      const bool hov = ImGui::IsItemHovered() && en;
      if (ImGui::IsItemHovered())
        a.setHint(en ? i18n::tr(tabHints[i]) : i18n::tr("The loop brought its own regions: they play as they are stored"));
      ImGui::PopID();
      const bool on = ui.tab == i;
      const theme::FaceLook look = dusk::segCell(cv, p0, p1, on, hov, 0, "kerf::pageTabs");  // (the label on the row's one baseline, lit or not)
      ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(10.0f));
      theme::centreText(dl, ImGui::GetFont(), cv.font(10.0f), p0, p1, !en ? cv.c.textFaint : look.text, i18n::tr(tabs[i]));
      ImGui::PopFont();
      traceRect(tabIds[i], p0, p1);
    }
    ctl("##tabs", tx, ty, tw, 24);
    const float px = x + kIn, py = y + 44, pw = cw - 2 * kIn;
    switch (ui.tab) {
      case 1: pageAmp(px, py, pw); break;
      case 2: pageDetect(px, py, pw); break;
      case 3: pageMod(px, py, pw); break;
      case 4: pageEnv(px, py, pw); break;
      case 5: pageLfo(px, py, pw); break;
      default: pageSound(px, py, pw); break;
    }
  };

  // ---------------------------------------------------------------- the keyboard
  // Base note | a piano of 35 white keys: the keys with a region lit, the selected one marked,
  // the sounding ones glowing. Held, the key under the pointer sounds (KeyGlide.h).
  auto keyboardCard = [&](float y) {
    dusk::card(cv, L, y, R - L, kKeysH);
    const float iy = y + 6, ih = kKeysH - 12;
    ImGui::BeginDisabled(rv.on);
    kd::valueBar(a, t, cv, SlBaseNote, L + kIn, y + (kKeysH - 24) * 0.5f, 84, 24, i18n::N_("Base"), cSlice,
                   [](double v) { return ed::noteName(static_cast<int>(std::lround(v))); });
    ImGui::EndDisabled();
    ctl("##basenote", L + kIn, y + (kKeysH - 24) * 0.5f, 84, 24);
    bool litKeys[128] = {};
    float glow[128] = {};  // J-186: the keys of the regions sounding now
    for (int s = 0; s < nSl; ++s) {
      const int kk = sliceKey(s);
      if (kk < 0 || kk >= 128) continue;
      litKeys[kk] = true;
      glow[kk] = std::max(glow[kk], play.light(s));
    }
    // The keys start an octave under the selected region's key (or the base note),
    // moved only when that key is out of sight (35 whites = 60 keys).
    const int focus = nSl > 0 && sliceKey(k) >= 0 ? sliceKey(k) : base;
    if (ui.kbLow < 0 || focus < ui.kbLow || focus >= ui.kbLow + 60) ui.kbLow = std::clamp((focus / 12) * 12 - 12, 0, 60);
    constexpr int whites = 35;
    static const int wOff[7] = {0, 2, 4, 5, 7, 9, 11};
    static const int bAfter[7] = {1, 1, 0, 1, 1, 1, 0};
    const float kx = L + kIn + 84 + 8, kw = R - kIn - kx;
    const ImVec2 p = cv.p(kx, iy), q = cv.p(kx + kw, iy + ih);
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton("##kpads", ImVec2(q.x - p.x, q.y - p.y));
    a11ytree::node(a11y::Role::Image, i18n::tr("Keyboard"));  // K-475 A8g: pointer play
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    ctl("##kpads", kx, iy, kw, ih);
    const ImVec2 m = ImGui::GetIO().MousePos;
    const float pitch = (q.x - p.x) / static_cast<float>(whites), blackH = (q.y - p.y) * 0.6f, blackW = pitch * 0.62f;
    auto whiteNote = [&](int i) { return ui.kbLow + (i / 7) * 12 + wOff[i % 7]; };
    auto blackX = [&](int i) { return std::round(p.x + pitch * static_cast<float>(i + 1) - blackW * 0.5f); };
    int hv = -1;
    if (hov) {
      if (m.y < p.y + blackH)
        for (int i = 0; i + 1 < whites && hv < 0; ++i)
          if (bAfter[i % 7] && m.x >= blackX(i) && m.x < blackX(i) + blackW) hv = whiteNote(i) + 1;
      if (hv < 0) hv = whiteNote(gl::clampSafe(static_cast<int>((m.x - p.x) / pitch), 0, whites - 1));
    }
    if (ImGui::IsItemActivated() && hv >= 0)
      for (int s = 0; s < nSl; ++s)
        if (sliceKey(s) == hv) {
          selectRegion(s);
          break;
        }
    static keyglide::Held glide;
    const int playing = keyglide::followItem(a, t.isChannel() ? t.owner : kNoId, hv, glide, 0.85f);
    keyglide::devNote("kerf", p, q, ui.kbLow, whites, playing);
    const theme::Palette& tp = theme::pal();
    const int mark = nSl > 0 ? sliceKey(k) : -1;
    auto keyCol = [&](int note, bool black) {
      ImU32 c = black ? tp.keyBlack : tp.keyWhite;
      if (note >= 0 && note < 128 && litKeys[note]) c = theme::mix(c, cSlice, black ? 0.55f : 0.40f);
      if (note == mark) c = cv.c.hot;
      if (act && note == playing) c = theme::mix(cv.c.hot, cv.c.textHi, 0.45f);
      else if (note == hv) c = theme::mix(c, black ? cv.c.textHi : cv.c.text, 0.18f);
      const float g = note >= 0 && note < 128 ? glow[note] : 0.0f;
      if (g > 0.003f) c = theme::mix(c, cLit, 0.75f * g);
      return c;
    };
    const float r = cv.d(2);
    dl->AddRectFilled(p, q, cv.c.wellBg, r);
    for (int i = 0; i < whites; ++i) {
      const int note = whiteNote(i);
      const ImVec2 a0(std::round(p.x + pitch * static_cast<float>(i)) + 1, p.y + 1), a1(std::round(p.x + pitch * static_cast<float>(i + 1)), q.y - 1);
      dl->AddRectFilled(a0, a1, keyCol(note, false), r, ImDrawFlags_RoundCornersBottom);
      if (note % 12 == 0) {  // the octave's name at the foot of its C
        char nm[16];
        std::snprintf(nm, sizeof nm, "C%d", note / 12 - 1);
        const float fs = std::max(kerf::kMinTextPx, cv.d(8.5f));
        const ImVec2 ts = app().fontMono->CalcTextSizeA(fs, FLT_MAX, 0, nm);
        if (ts.x <= a1.x - a0.x - 2) {
          dl->AddText(app().fontMono, fs, ImVec2(std::round((a0.x + a1.x - ts.x) * 0.5f), std::round(a1.y - ts.y - cv.d(2))),
                      note == mark ? flagInk : theme::withAlpha(tp.keyBlack, 0.75f), nm);
          kerf::auditText(nm, a0, a1, ts.x, fs);
        }
      }
    }
    for (int i = 0; i + 1 < whites; ++i) {
      if (!bAfter[i % 7]) continue;
      const int note = whiteNote(i) + 1;
      const float bx = blackX(i);
      dl->AddRectFilled(ImVec2(bx, p.y + 1), ImVec2(bx + std::round(blackW), p.y + blackH), keyCol(note, true), r, ImDrawFlags_RoundCornersBottom);
    }
    dl->AddRect(p, q, cv.c.fieldBorder, r);
    if (hov && hv >= 0) {
      static const char* nn[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
      a.setHint(std::string(nn[hv % 12]) + std::to_string(hv / 12 - 1) + "   " + i18n::tr("click: play, right-click: assign"));  // count-ok: an octave number (a note name)
    }
    if (hov && hv >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      ui.kbMenuKey = hv;
      ImGui::OpenPopup("##kbmenu");
    }
    if (ImGui::BeginPopup("##kbmenu")) {
      ImGui::TextDisabled("%s", ed::noteName(ui.kbMenuKey).c_str());
      if (ImGui::MenuItem(i18n::tr("Assign the current region to this key"), nullptr, false, classic && nSl > 0 && hasParams)) assignKey(kp, ui.kbMenuKey);
      int owner = -1;
      for (int s = 0; s < nSl && owner < 0; ++s)
        if (sliceKey(s) == ui.kbMenuKey) owner = s;
      if (ImGui::MenuItem(i18n::tr("Select the region on this key"), nullptr, false, owner >= 0)) selectRegion(owner);
      ImGui::EndPopup();
    }
  };

  // ---------------------------------------------------------------- compact: one row
  // Level, pitch, cutoff | the region | the slicing | fit tempo, mono.
  auto compactRow = [&](float y) {
    dusk::card(cv, L, y, R - L, kCompactH);
    constexpr float cell = 56;
    const float ky = y + 8;
    knob("##clv", rv.on ? SlMaster : SlVolume, L + kIn + cell * 0.5f, ky, 32, cell, i18n::N_("Level"), cv.c.hot);
    knob("##cpt", SlPitch, L + kIn + cell * 1.5f, ky, 32, cell, i18n::N_("Pitch"), cv.c.hot);
    ImGui::BeginDisabled(rv.on);
    knob("##ccut", SlCutoff, L + kIn + cell * 2.5f, ky, 32, cell, i18n::N_("Cutoff"), cGraph);
    ImGui::EndDisabled();
    const float rowY = y + (kCompactH - 24) * 0.5f, sx = L + kIn + 3 * cell + 12;
    // K-539: the two pills take what their words need (lit: bold, after the LED: 19 + words + 4); the region
    // field and then the slicing cells give way (cells no narrower than 36), so no label is cut off.
    auto pillW = [&](const char* lbl) {
      ImGui::PushFont(app().fontBold, cv.font(10.0f));
      const float w = ui::TextSizeExact(i18n::tr(lbl)).x / std::max(0.01f, cv.s);
      ImGui::PopFont();
      return std::ceil(w) + 19 + 8;
    };
    const float fitW = pillW(i18n::N_("Fit tempo")), monoW = pillW(i18n::N_("Mono"));
    const float room = R - kIn - sx - 8 - 8 - 6 - fitW - monoW;  // for the region field and the slicing cells
    const float modeW = std::clamp(room - 230, 252.0f, 294.0f), regionW = std::max(150.0f, room - modeW);
    regionSelector(sx, rowY, regionW, 24);
    modeSeg(sx + regionW + 8, rowY, modeW, 24);
    const float px = sx + regionW + 8 + modeW + 8, spare = std::max(0.0f, R - kIn - px - 6 - fitW - monoW);
    ImGui::BeginDisabled(rv.on);
    pill("##cfit", SlFitTempo, px, rowY, fitW + spare * 0.5f, 24, i18n::N_("Fit tempo"));
    pill("##cmono", SlMono, px + fitW + spare * 0.5f + 6, rowY, monoW + spare * 0.5f, 24, i18n::N_("Mono"));
    ImGui::EndDisabled();
  };

  // K-492: the splitter in the gap under the wave card: drag for the wave's height, double-click for the default.
  // The height is a view setting (kept on this computer for every Kerf), not part of the project or its undo.
  auto splitter = [&](float y, float curH) {
    const ImVec2 p0 = cv.p(L + 40, y), p1 = cv.p(R - 40, y + kGap);
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##kwavesplit", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
    a11ytree::node(a11y::Role::Image, i18n::tr("Wave height"));  // K-475 A8g: a splitter
    traceBox("wavesplit", L + 40, y, R - L - 80, kGap);
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActivated()) ui.splitDrag = true, ui.splitFrom = curH, ui.splitLive = curH, ui.splitY0 = io.MousePos.y;
    if (act && ui.splitDrag) ui.splitLive = std::clamp(ui.splitFrom + (io.MousePos.y - ui.splitY0) / std::max(0.1f, cv.s), kWaveLo, kWaveHi);
    if (ImGui::IsItemDeactivated() && ui.splitDrag) {
      ui.splitDrag = false;
      // the height shown is kept (a drag past the window's room shows less than the pointer asked for)
      if (std::fabs(curH - ui.splitFrom) >= 0.5f) a.settings.set("kerf.waveHeight", static_cast<double>(std::round(curH)));
    }
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      ui.splitDrag = false;
      a.settings.set("kerf.waveHeight", 0.0);
    }
    if (hov || act) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      a.setHint(i18n::tr("Drag to change the waveform's height; double-click for the default"));
    }
    // a short grip in the gap's middle (three dots, lines beside them on hover; the lit colour while dragged)
    const float cx = std::round((p0.x + p1.x) * 0.5f), cy = (p0.y + p1.y) * 0.5f;
    const ImU32 gc = act ? cv.c.hotText : hov ? cv.c.text : cv.c.textFaint;
    for (int k = -1; k <= 1; ++k) dl->AddCircleFilled(ImVec2(cx + cv.d(7.0f) * static_cast<float>(k), cy), std::max(1.2f, cv.d(1.4f)), gc, 8);
    if (hov || act) {
      dl->AddLine(ImVec2(cx - cv.d(34), cy), ImVec2(cx - cv.d(14), cy), theme::withAlpha(gc, 0.6f), 1.0f);
      dl->AddLine(ImVec2(cx + cv.d(14), cy), ImVec2(cx + cv.d(34), cy), theme::withAlpha(gc, 0.6f), 1.0f);
    }
  };

  // ======================================================================= the form, top to bottom
  float yy = 10;
  topBar(yy);
  yy += kTopH + kGap;
  if (compactOnly) {
    compactRow(yy);
    yy += kCompactH + kGap;
  } else {
    if (waveOn) {  // the wave card: cutting row, the wave view, the sample row
      dusk::card(cv, L, yy, R - L, waveH);
      const float ix = L + kIn, iw = R - L - 2 * kIn, hy = yy + 8;
      modeSeg(ix, hy, 294, 24);
      gridField("##gridfield", ix + 300, hy, 110, 24, true);
      layerSeg(ix + 416, hy, 56, 24);
      tools(R - kIn - kToolsW, hy, 24);
      waveView(ix, yy + 40, iw, 182 + (waveH - kWaveMinH));
      sampleRow(ix, yy + waveH - 8 - 24, iw - kZoomW - 6, 24);
      zoomBtns(R - kIn - kZoomW, yy + waveH - 8 - 24, 24);
      yy += waveH + kGap;
      splitter(yy - kGap, waveH);
    }
    if (panelOn) {
      regionCard(L, yy, kRegionW, kPanelH);
      pageCard(L + kRegionW + kGap, yy, R - L - kRegionW - kGap, kPanelH);
      yy += kPanelH + kGap;
    }
  }
  if (ui.keys) keyboardCard(yy);

  // ======================================================================= J-182: name and position entry
  if (ui.openRename) ImGui::OpenPopup("##kname"), ui.openRename = false;
  if (ui.openPos) ImGui::OpenPopup("##kpos"), ui.openPos = false;
  if (ImGui::BeginPopup("##kname")) {
    const int s = ui.edit;
    if (!canRename(s)) {
      ImGui::CloseCurrentPopup();
    } else {
      ImGui::TextDisabled("%s %d", i18n::tr("Name of region"), s + 1);
      if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      ImGui::SetNextItemWidth(std::max(220.0f, cv.d(240)));
      const bool enter = ImGui::InputText("##nm", ui.nameBuf, sizeof ui.nameBuf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
      traceRect("nameinput", ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
      if (classic && !manual) ImGui::TextDisabled("%s", i18n::tr("Naming keeps the cuts as hand-set markers"));
      if (enter || ImGui::Button(i18n::tr("Rename"))) {
        renameRegion(s, ui.nameBuf);
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if (ImGui::Button(i18n::tr("Cancel"))) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##kpos")) {
    const int s = ui.edit;
    if (!canMove(s)) {
      ImGui::CloseCurrentPopup();
    } else {
      const int unit = ui.posUnit < 0 ? rulerUnit : ui.posUnit;
      const double cur = static_cast<double>(starts[static_cast<size_t>(s)]);
      ImGui::TextDisabled("%s %d", i18n::tr("Marker of region"), s + 1);
      static const char* const units[kerfmarks::UnitCount] = {i18n::N_("Seconds"), i18n::N_("Samples"), i18n::N_("Bars:beats:ticks")};
      for (int u = 0; u < kerfmarks::UnitCount; ++u) {
        if (u) ImGui::SameLine();
        ImGui::BeginDisabled(u == kerfmarks::UnitBars && !(fpb > 0));
        if (ImGui::RadioButton(i18n::tr(units[u]), unit == u) && unit != u) {
          ui.posUnit = u, ui.posBad = false;
          std::snprintf(ui.posBuf, sizeof ui.posBuf, "%s", kerfmarks::formatPosition(cur, u, rate, tg).c_str());
        }
        ImGui::EndDisabled();
      }
      if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      ImGui::SetNextItemWidth(std::max(220.0f, cv.d(240)));
      const bool enter = ImGui::InputText("##pos", ui.posBuf, sizeof ui.posBuf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
      traceRect("posinput", ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
      if (ImGui::IsItemEdited()) ui.posBad = false;
      if (ui.posBad) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(cv.c.danger), "%s", i18n::tr("Not a position in this unit"));
      else ImGui::TextDisabled("%s", unit == kerfmarks::UnitBars ? i18n::tr("e.g. 2:3:048 (bar, beat, tick of 96)") : unit == kerfmarks::UnitSamples ? i18n::tr("e.g. 22050") : i18n::tr("e.g. 1.250"));
      if (enter || ImGui::Button(i18n::tr("Move"))) {
        double f = 0;
        if (kerfmarks::parsePosition(ui.posBuf, unit, rate, tg, f) && f <= frames) {
          moveMarker(s, std::llround(f));  // exactly there (typed positions are not snapped)
          ImGui::CloseCurrentPopup();
        } else {
          ui.posBad = true;
        }
      }
      ImGui::SameLine();
      if (ImGui::Button(i18n::tr("Cancel"))) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }

  if (trace && !traceLine.empty()) {  // J-181 dev check: control places (printed when they change)
    static std::string last;
    char b[640];
    const std::string selName = nSl > 0 ? regionName(k) : std::string();
    std::string litList;  // J-186: the regions lit now (1-based, as numbered on their flags)
    for (int s = 0; s < nSl; ++s)
      if (play.lit(s)) litList += (litList.empty() ? "" : ",") + std::to_string(s + 1);
    if (litList.empty()) litList = "-";
    long long startSum = 0;  // J-182: the markers as a whole (an undone edit brings the sum back)
    for (int64_t f : starts) startSum += static_cast<long long>(f);
    const ImVec2 fe = cv.p(W, H);
    std::snprintf(b, sizeof b,
                  " waveh=%.0f form=%.0f,%.0f,%.0f,%.0f tab=%d display=%d regions=%d snap=%d snapzero=%d rulerunit=%d grid=%d fpb=%.3f sel=%d selframe=%lld lastadd=%lld "
                  "startsum=%lld name=[%s] lit=%s",
                  static_cast<double>(waveOn && !compactOnly ? waveH : 0.0f), static_cast<double>(cv.o.x), static_cast<double>(cv.o.y), static_cast<double>(fe.x), static_cast<double>(fe.y), ui.tab, ui.display, nSl, snap,
                  snapZero ? 1 : 0, barsRuler ? 1 : 0, gridShown ? 1 : 0, fpb, k, static_cast<long long>(nSl > 0 ? starts[static_cast<size_t>(k)] : -1),
                  static_cast<long long>(ui.lastAdd), startSum, selName.c_str(), litList.c_str());
    // J-190: the beat grid (mode, source 0 detected / 1 loop length, analysing, tempo, meter) and every slice start.
    char g[160];
    std::snprintf(g, sizeof g, " slmode=%d gridsrc=%d analysing=%d gridbpm=%.3f gridbpb=%d gridcell=%d layer=%d starts=", lMode(st),
                  kg ? kg->source : -1, kg && kg->analysing ? 1 : 0, kg ? kg->bpm : 0.0, kg ? kg->beatsPerBar : 0, ed::ival(st, SlGridDiv), g_layer);
    std::string startList;
    for (int64_t f : starts) startList += (startList.empty() ? "" : ",") + std::to_string(static_cast<long long>(f));
    const std::string line = "kerf-ui:" + traceLine + b + g + (startList.empty() ? std::string("-") : startList);
    if (line != last) {
      last = line;
      std::printf("%s\n", line.c_str());
      std::fflush(stdout);
    }
  }
  if (kerf::auditOn()) {  // J-183 dev check: the layout audit (printed when it changes)
    static std::string last;
    char b[96];
    std::snprintf(b, sizeof b, " scale=%.3f display=%d keys=%d tab=%d ", static_cast<double>(cv.s), ui.display, ui.keys ? 1 : 0, ui.tab);
    const std::string line = kerf::auditReport() + b;
    if (line != last) {
      last = line;
      std::printf("%s\n", line.c_str());
      std::fflush(stdout);
    }
  }
  dusk::end(cv);
}

}  // namespace

bool drawSlicerEditorJ2(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st || st->type != "gl.slicer") return false;
  editorSlicex(a, t, width);
  g_layer = 0;
  return true;
}

}  // namespace gl
