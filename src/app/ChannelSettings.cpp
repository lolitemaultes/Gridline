// Gridline — channel settings window: strip, routing, instrument parameters,
// sample loading and waveform for the sampler.
#include <algorithm>
#include "core/GsfPath.h"
#include "KnobKinds.h"
#include "LfoUi.h"
#include "GsfLive.h"
#include "PluginIcons.h"
#include "MacroUi.h"
#include "LayoutShellUi.h"
#include "LayoutStyleUi.h"
#include "EditorZoomUi.h"
#include "KeyGlide.h"
#include "KeyLight.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include "../core/ClipWindow.h"
#include "ClipEditor.h"
#include "SampleToMidiUi.h"
#include "../core/Macros.h"
#include "../core/I18n.h"
#include "../core/WindowPlacement.h"
#include "../../third_party/imgui/imgui.h"
#include "../core/PluginParams.h"
#include "../engine/ChannelIns.h"
#include "App.h"
#include "CollabUi.h"
#include "CollabChatUi.h"
#include "GamepadUi.h"
#include "LayoutPresets.h"
#include "../core/MixerOps.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginScan.h"
#include "HostedUi.h"
#include "PluginWindowBar.h"
#include "Theme.h"
#include "Widgets.h"
#include "PluginUI.h"
#include "BrowserUi.h"
#include "UrlImportUi.h"
#include "Windows.h"
#include "DialogLayout.h"
#include "../packs/modulation/modulation_ui.h"
#include "../packs/PacksUi.h"
#include "../core/Platform.h"
#include "ChannelStrip.h"
#include "HostedBodies.h"
#include "ChannelRoute.h"
#include "LayerEditor.h"
#include "../core/LayerRack.h"
#include "../core/Project.h"
#include "../engine/ClipSource.h"
#include "TrackerEditors.h"
#include "Viewports.h"
#include "PluginSafetyUi.h"
#include "SmoothScrollUi.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "LayoutAudit.h"
#include "MiscPageCheck.h"
#include "PageProbe.h"
#include "CardFlow.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "../core/ClampSafe.h"
#include <map>

namespace gl {

using theme::pal;
namespace fs = std::filesystem;

// K-85: the whole file with the channel's start and end handles. Dragging a
// handle trims what the channel plays: its notes and its audio clips in the
// playlist (engine/ClipSource.h), so the page and the playlist agree. The same
// two parameters as the sampler editor's markers; they never cross.
static void drawWaveform(App& a, ObjectId channel, const SamplePtr& smp, ImVec2 size) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##chwave", size);  // (also the drop target for a new sample)
  const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), P.surface950, 6);
  if (!smp || smp->frames() == 0) {
    const char* msg = i18n::tr("Drop an audio file here or click Load");
    ImVec2 ts = ImGui::CalcTextSize(msg);
    dl->AddText(ImVec2(p.x + (size.x - ts.x) * 0.5f, p.y + (size.y - ts.y) * 0.5f), P.textFaint, msg);
    return;
  }
  const Channel* ch = a.doc.song().channel(channel);
  double startFrac = 0, endFrac = 1;
  if (ch) channelTrim(*ch, startFrac, endFrac);
  const PluginTarget target{channel, -1};
  // Drag: the handle nearest the pointer (within 8 px) moves, kept apart from the other one.
  static int dragging = -1;
  const ImGuiIO& io = ImGui::GetIO();
  const float sx = p.x + static_cast<float>(startFrac) * size.x, ex = p.x + static_cast<float>(endFrac) * size.x;
  int near = -1;
  if (hovered || active) {
    const float ds = std::fabs(io.MousePos.x - sx), de = std::fabs(io.MousePos.x - ex);
    if (std::min(ds, de) <= 8.0f) near = ds <= de ? 0 : 1;
  }
  if (ImGui::IsItemActivated()) dragging = near;
  if (active && dragging >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.5f)) {
    const double v = clampTrimHandle(dragging == 1, (io.MousePos.x - p.x) / size.x, dragging == 1 ? startFrac : endFrac, smp->seconds());
    a.doc.setParam(target.pid(dragging == 1 ? pp::SmpEnd : pp::SmpStart), v, true);
  }
  if (ImGui::IsItemDeactivated()) {
    dragging = -1;
    a.doc.endGesture();
  }
  if (near >= 0 || (active && dragging >= 0)) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  if (hovered)
    a.setHint(i18n::tr("Drag the start or end handle: the channel's notes and its audio clips in the playlist play only the part between them"));
  float mid = p.y + size.y * 0.5f;
  size_t n = smp->frames();
  int w = static_cast<int>(size.x);
  for (int x = 0; x < w; ++x) {
    size_t a0 = n * static_cast<size_t>(x) / static_cast<size_t>(w), a1 = std::max(a0 + 1, n * static_cast<size_t>(x + 1) / static_cast<size_t>(w));
    float lo = 0, hi = 0;
    for (size_t i = a0; i < a1 && i < n; i += std::max<size_t>(1, (a1 - a0) / 64)) {
      float v = (smp->left[i] + smp->right[i]) * 0.5f;
      lo = std::min(lo, v);
      hi = std::max(hi, v);
    }
    dl->AddLine(ImVec2(p.x + x, mid - hi * size.y * 0.46f), ImVec2(p.x + x, mid - lo * size.y * 0.46f + 1), P.text);
  }
  // The parts the handles cut away, dimmed; each handle a line with a small tab at the top.
  if (startFrac > 0) dl->AddRectFilled(p, ImVec2(sx, p.y + size.y), theme::withAlpha(P.surface950, 0.6f), 6, ImDrawFlags_RoundCornersLeft);
  if (endFrac < 1) dl->AddRectFilled(ImVec2(ex, p.y), ImVec2(p.x + size.x, p.y + size.y), theme::withAlpha(P.surface950, 0.6f), 6, ImDrawFlags_RoundCornersRight);
  for (int k = 0; k < 2; ++k) {
    const float x = k ? ex : sx;
    const bool lit = near == k || (active && dragging == k);
    const ImU32 col = lit ? P.accent : theme::withAlpha(P.accent, 0.75f);
    dl->AddLine(ImVec2(x, p.y), ImVec2(x, p.y + size.y), col, lit ? 2.0f : 1.5f);
    const float tw = 6.0f, th = 7.0f;
    if (k == 0) dl->AddTriangleFilled(ImVec2(x, p.y), ImVec2(x + tw, p.y), ImVec2(x, p.y + th), col);
    else dl->AddTriangleFilled(ImVec2(x, p.y), ImVec2(x - tw, p.y), ImVec2(x, p.y + th), col);
  }
  char info[128];
  const double secs = smp->seconds();
  if (startFrac > 0 || endFrac < 1)
    std::snprintf(info, sizeof info, "%.2f s  ·  %.0f Hz  ·  %s %.3f - %.3f s", secs, smp->sampleRate, i18n::tr("plays"), startFrac * secs, endFrac * secs);
  else
    std::snprintf(info, sizeof info, "%.2f s  ·  %.0f Hz", secs, smp->sampleRate);
  ImGui::PushFont(a.fontMono, 10.5f);
  dl->AddText(ImVec2(p.x + 10, p.y + 6), P.textDim, info);
  ImGui::PopFont();
}

// ---- Channel strip state (ChannelStrip.h): per application, whether the open
// window shows it, its slide and the content height measured when it was last
// drawn; dev checks read StripDev.
namespace {

// K-544: the Poly | Mono bar's width: both words whole, never narrower than the 80 px toggles beside it, on the card grid.
float voiceModeW() {
  const float pad = ImGui::GetStyle().FramePadding.x;
  const float word = std::max(ImGui::CalcTextSize(i18n::tr("Poly")).x, ImGui::CalcTextSize(i18n::tr("Mono")).x);
  const float need = std::max(80.0f, std::ceil(2.0f * (word + 2.0f * pad) + 4.0f));
  return std::ceil((need + cards::kGap) / cards::kCell) * cards::kCell - cards::kGap;  // (on the card grid, as the toggles are)
}

// The Misc page's Voices card: the bar and Porta side by side in one row (user 2026-12-22: the window must not grow for
// the bar), each as wide as its words need on the 8 px grid.
struct VoiceRow {
  float bar = 0, porta = 0;
  float width() const { return bar + cards::kGap + porta; }
};
VoiceRow voiceRow(bool tight) {
  auto up8 = [](float w) { return std::ceil(w / 8.0f - 0.01f) * 8.0f; };
  const float word = std::max(ImGui::CalcTextSize(i18n::tr("Poly")).x, ImGui::CalcTextSize(i18n::tr("Mono")).x);
  const float pad = tight ? 5.0f : 6.0f, padB = tight ? 5.0f : ImGui::GetStyle().FramePadding.x;
  return {up8(2.0f * (word + 2.0f * pad) + 4.0f), up8(ImGui::CalcTextSize(i18n::tr("Porta")).x + 2.0f * padB + 4.0f)};
}

ImVec2 devPlace;        // (dev) plugwin at: where the channel window goes
int devPlaceFrames = 0;  // and for how many more frames

ObjectId& pendingFreeRoute(const App& a) {  // J-195: per application, the channel to route to a free mixer track next frame
  static std::map<const App*, ObjectId> m;
  return m.emplace(&a, kNoId).first->second;
}
struct StripDev {
  float frac = 0, shownH = 0, fullH = 0, keyW = 0, belowY = 0;
  bool moving = false, drawn = false, open = false, shown = false;
  int dumpLeft = 0, dumpFrame = 0;
  ImVec2 eyeMin, eyeMax, clipMin, clipMax, keysMin, keysMax, volMin, volMax, winPos, winSize;
};
StripDev& stripDev() {
  static StripDev d;
  return d;
}
struct StripState {
  chstrip::Reveal reveal;
  float contentH = 0;
  bool shown = false;        // the eye's choice for the open window (never saved)
  bool open = false;         // the window was open the last time drawChannelSettings ran
  ObjectId channel = kNoId;  // the channel it was open for
  int devSet = -1;           // dev "strip on|off": applied when the window is next drawn
};
StripState& stripState(App& a) {
  static std::map<const App*, StripState> m;
  StripState& st = m[&a];
  if (!st.reveal.ready) st.reveal.reset(false);
  return st;
}
// Every frame the window is open: opened (or now showing another channel), the
// strip starts hidden, without a slide.
void stripOpened(App& a, ObjectId channel) {
  StripState& st = stripState(a);
  if (!st.open || st.channel != channel) {
    st.shown = false;
    st.reveal.reset(false);
  }
  st.open = true;
  st.channel = channel;
  if (st.devSet >= 0) {
    st.shown = st.devSet == 1;
    st.reveal.reset(st.shown);
    st.devSet = -1;
  }
}
// Dev check ("strip [frames]"): the strip's state as drawn this frame.
void stripDevPrint(int frame) {
  const StripDev& d = stripDev();
  if (!d.open) {
    std::printf("strip frame %d: window closed\n", frame);
  } else {
    std::printf("strip frame %d: on %d frac %.4f moving %d shown %.1f full %.1f drawn %d eye %.1f %.1f %.1f %.1f window %.1f %.1f %.1f %.1f below %.1f\n",
                frame, d.shown ? 1 : 0, static_cast<double>(d.frac), d.moving ? 1 : 0, static_cast<double>(d.shownH), static_cast<double>(d.fullH),
                d.drawn ? 1 : 0, static_cast<double>(d.eyeMin.x), static_cast<double>(d.eyeMin.y), static_cast<double>(d.eyeMax.x),
                static_cast<double>(d.eyeMax.y), static_cast<double>(d.winPos.x), static_cast<double>(d.winPos.y), static_cast<double>(d.winSize.x),
                static_cast<double>(d.winSize.y), static_cast<double>(d.belowY));
    if (d.drawn)
      std::printf("  clip %.1f %.1f %.1f %.1f keys %.1f %.1f %.1f %.1f keyw %.1f vol %.1f %.1f %.1f %.1f\n", static_cast<double>(d.clipMin.x),
                  static_cast<double>(d.clipMin.y), static_cast<double>(d.clipMax.x), static_cast<double>(d.clipMax.y), static_cast<double>(d.keysMin.x),
                  static_cast<double>(d.keysMin.y), static_cast<double>(d.keysMax.x), static_cast<double>(d.keysMax.y), static_cast<double>(d.keyW),
                  static_cast<double>(d.volMin.x), static_cast<double>(d.volMin.y), static_cast<double>(d.volMax.x), static_cast<double>(d.volMax.y));
  }
  std::fflush(stdout);
}
void stripDevFrame() {
  StripDev& d = stripDev();
  if (d.dumpLeft <= 0) return;
  --d.dumpLeft;
  stripDevPrint(d.dumpFrame++);
}
chstrip::Reveal& stripReveal(App& a) { return stripState(a).reveal; }
float& stripContentH(App& a) {
  float& h = stripState(a).contentH;
  // Before the strip was first drawn: a label row (ui::Label) over the 48 px
  // keyboard (the knobs are as tall). Exact at any scale; should a knob style
  // ever make it taller, the first drawn frame measures it.
  if (h <= 0) {
    ImGui::PushFont(a.fontMono, theme::kFontLabel);
    const float label = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    h = label + ImGui::GetStyle().ItemSpacing.y + 48.0f;
  }
  return h;
}

// ---- K-522: the Misc page's geometry probe (dev "plugwin miscgeo"): the next frame that draws the page
// records every interactive item, every text run and every section header of it, checks them
// (MiscPageCheck.h) and prints them, relative to the page's origin, as "miscgeo ..." lines.
struct MiscProbe {
  bool pending = false, on = false;
  ImGuiWindow* root = nullptr;
  ImVec2 origin;
  float noteEnd = 1e9f;
  std::vector<miscpage::Item> items;
  std::vector<ImGuiID> ids;
  std::vector<align::Box> heads, cards;
  std::vector<std::string> headText;  // (a header's title when its page named it: the order holds while it is scrolled out)
};
MiscProbe& miscProbe() {
  static MiscProbe p;
  return p;
}
void miscProbeItem(ImGuiID id, ImVec2 a, ImVec2 b) {
  MiscProbe& p = miscProbe();
  ImGuiContext* g = ImGui::GetCurrentContext();
  ImGuiWindow* w = g ? g->CurrentWindow : nullptr;
  if (!p.on || !id || !w || w->RootWindow != p.root || id == w->ID || id == w->MoveId) return;
  if (b.x - a.x < 2 || b.y - a.y < 2 || b.y < p.origin.y) return;
  miscpage::Item it;
  it.r = align::Box{a.x, a.y, b.x, b.y};
  const float wd = b.x - a.x, ht = b.y - a.y;
  it.kind = std::fabs(wd - ht) <= 1.0f && wd <= 64 ? miscpage::kKnob : miscpage::kButton;
  p.items.push_back(it);
  p.ids.push_back(id);
}
void miscProbeInfo(ImGuiID id, const char* label, int) {
  MiscProbe& p = miscProbe();
  if (!p.on || p.ids.empty() || p.ids.back() != id || !label) return;
  miscpage::Item& it = p.items.back();
  it.label = label;
  if (it.kind != miscpage::kKnob && label[0] == '#' && label[1] == '#') it.kind = miscpage::kList;
}
// The last item (a ui::Label) is a section header; or one drawn at `at` (a caption drawn straight to the list).
void miscProbeHead(const char* title = nullptr) {
  if (!miscProbe().on) return;
  miscProbe().heads.push_back(align::Box{ImGui::GetItemRectMin().x, ImGui::GetItemRectMin().y, ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y});
  miscProbe().headText.push_back(title ? title : "");
}
void miscProbeHeadAt(ImVec2 at, float w, float h) {
  if (!miscProbe().on) return;
  miscProbe().heads.push_back(align::Box{at.x, at.y, at.x + w, at.y + h});
  miscProbe().headText.push_back("");
}
void miscProbeCard(ImVec2 p0, ImVec2 p1) {
  if (miscProbe().on) miscProbe().cards.push_back(align::Box{p0.x, p0.y, p1.x, p1.y});
}
void miscProbeNoteEnd() {
  if (miscProbe().on) miscProbe().noteEnd = ImGui::GetCursorScreenPos().y;
}
bool miscProbeBegin() {
  MiscProbe& p = miscProbe();
  if (!p.pending) return false;
  p.pending = false, p.on = true;
  p.root = ImGui::GetCurrentWindow()->RootWindow;
  p.origin = ImGui::GetCursorScreenPos();
  p.noteEnd = 1e9f;
  p.items.clear(), p.ids.clear(), p.heads.clear(), p.cards.clear(), p.headText.clear();
  imhook::setProbeHooks(&miscProbeItem, &miscProbeInfo);
  return true;
}
void miscProbeGraph(ImVec2 p0, ImVec2 p1) {
  MiscProbe& p = miscProbe();
  if (!p.on) return;
  miscpage::Item it;
  it.r = align::Box{p0.x, p0.y, p1.x, p1.y};
  it.kind = miscpage::kGraph;
  it.label = "graph";
  p.items.push_back(it);
  p.ids.push_back(0);
}
void miscProbeEnd(const std::string& type, float width, const char* page) {
  MiscProbe& p = miscProbe();
  imhook::setProbeHooks(nullptr, nullptr);
  p.on = false;
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  miscpage::Page pg;
  pg.x0 = p.origin.x, pg.y0 = p.origin.y, pg.noteEnd = p.noteEnd;
  pg.clip = align::Box{w->InnerClipRect.Min.x, w->InnerClipRect.Min.y, w->InnerClipRect.Max.x, w->InnerClipRect.Max.y};
  pg.items = p.items;
  pg.heads = p.heads;
  pg.cards = p.cards;
  for (const align::Text& t : audit::textRuns(p.root)) {
    if (t.r.y0 < p.origin.y - 1 || t.alpha < 0.05f) continue;
    miscpage::Run r;
    r.r = t.r, r.baseline = t.baseline, r.size = t.size, r.clipped = t.clipped, r.str = t.str;
    pg.texts.push_back(r);
  }
  const auto findings = miscpage::check(pg);
  const float ox = p.origin.x, oy = p.origin.y;
  auto box = [&](const align::Box& b) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.1f %.1f %.1f %.1f", static_cast<double>(b.x0 - ox), static_cast<double>(b.y0 - oy), static_cast<double>(b.x1 - ox),
                  static_cast<double>(b.y1 - oy));
    return std::string(buf);
  };
  std::printf("miscgeo begin %s page %s width %.0f clip %s noteend %.1f win %.1f %.1f %.1f %.1f\n", type.c_str(), page, static_cast<double>(width), box(pg.clip).c_str(),
              static_cast<double>(p.noteEnd < 1e8f ? p.noteEnd - oy : -1), static_cast<double>(p.root->Pos.x), static_cast<double>(p.root->Pos.y),
              static_cast<double>(p.root->Size.x), static_cast<double>(p.root->Size.y));
  // (how the page fits its window: the page's height, the window's view of it, its scroll range and bar)
  std::printf("miscgeo fit page %.1f view %.1f scrollmax %.1f scrollbar %d origin %.1f %.1f\n", static_cast<double>(ImGui::GetCursorScreenPos().y - oy),
              static_cast<double>(w->InnerClipRect.Max.y - w->InnerClipRect.Min.y), static_cast<double>(w->ScrollMax.y), w->ScrollbarY ? 1 : 0,
              static_cast<double>(ox), static_cast<double>(oy));
  for (const align::Box& cd : pg.cards) std::printf("miscgeo card %s\n", box(cd).c_str());
  std::string order;
  for (size_t hi = 0; hi < pg.heads.size(); ++hi) {
    const align::Box& h = pg.heads[hi];
    std::string txt = hi < p.headText.size() ? p.headText[hi] : std::string();
    for (const miscpage::Run& r : pg.texts)
      if (txt.empty() && std::fabs(r.r.x0 - h.x0) < 1.0f && std::fabs(r.r.y0 - h.y0) < 3.0f) txt = r.str;
    std::printf("miscgeo head %s base %.1f \"%s\"\n", box(h).c_str(), static_cast<double>(miscpage::detail::baselineOf(pg, h) - oy), txt.c_str());
    order += (order.empty() ? "" : "|") + txt;
  }
  std::printf("miscgeo order %s\n", order.c_str());
  static const char* const kinds[] = {"knob", "button", "list", "graph"};
  for (const miscpage::Item& it : pg.items)
    std::printf("miscgeo item %s %s \"%s\"\n", kinds[std::clamp(it.kind, 0, 3)], box(it.r).c_str(), it.label.c_str());
  for (const miscpage::Run& r : pg.texts)
    std::printf("miscgeo text %s base %.1f size %.1f%s \"%s\"\n", box(r.r).c_str(), static_cast<double>(r.baseline - oy), static_cast<double>(r.size),
                r.clipped ? " clipped" : "", r.str.c_str());
  for (const align::Finding& f : findings)
    std::printf("miscgeo finding %s %.1f at %s: %s\n", f.rule.c_str(), static_cast<double>(f.off), box(f.a).c_str(), f.detail.c_str());
  std::printf("miscgeo end %s findings %zu\n", type.c_str(), findings.size());
  std::fflush(stdout);
}
}  // namespace

namespace pageprobe {
void head(const char* title) { miscProbeHead(title); }
void headAt(ImVec2 at, float w, float h) { miscProbeHeadAt(at, w, h); }
void card(ImVec2 p0, ImVec2 p1) { miscProbeCard(p0, p1); }
void graph(ImVec2 p0, ImVec2 p1) { miscProbeGraph(p0, p1); }
void strictEnd() { miscProbeNoteEnd(); }
}  // namespace pageprobe

// ---- Note settings: tuning, time, polyphony / porta, cut groups, echo,
// layer children and display group of a channel. `part` -1: all of them (Windows.h).
void drawNoteSettingsPart(App& a, ObjectId id, int part) { drawNoteSettingsPart(a, id, part, nullptr); }

void drawNoteSettingsPart(App& a, ObjectId id, int part, const NoteGrid* grid) {
  const Song& s = a.doc.song();
  const Channel* c = s.channel(id);
  if (!c) return;
  const auto& P = pal();

  const float cell = 66;
  auto desc = [](const char* name, const char* unit, double mn, double mx, double def) {
    ParamDesc d;
    d.name = name;
    d.unit = unit;
    d.min = mn;
    d.max = mx;
    d.def = def;
    return d;
  };
  // One knob cell (knob, value, name). `set` writes the value into the channel. A name wider than
  // its cell shows `shortName` instead (the full name in its tooltip and the hint bar).
  int gridKnob = 0, gridToggle = 0, gridList = 0;  // (on the grid: the part's knobs, toggles and lists so far)
  auto knob = [&](const char* key, double v, const ParamDesc& d, bool bipolar, const std::function<void(Channel&, double)>& set,
                  const char* valueText = nullptr, const char* shortName = nullptr) {
    // (the name under the cell, the full one in a tooltip when it is the short one)
    const char* full = i18n::tr(d.name == "Time" ? C_("duration", "Time") : d.name.c_str());  // K-545: the name in the interface language (they stayed English)
    auto nameFor = [&](ImFont* f, float fs, float room) -> const char* {
      if (!shortName || f->CalcTextSizeA(fs, 1e9f, 0, full).x <= room) return full;
      return i18n::tr(shortName);
    };
    auto fullNameTip = [&](const char* shown, ImVec2 p, ImVec2 sz) {
      if (shown == full) return;
      ImGui::SetCursorScreenPos(p);
      ImGui::InvisibleButton("##name", ImVec2(std::max(1.0f, sz.x), std::max(1.0f, sz.y)));
      gsf::live::item((gsf::camel(key) + "Name").c_str());  // K-482 H1: the cell's name (its full text in a tooltip)
      ui::Tooltip(full);
    };
    if (grid) {  // the module grid: the name above, the knob, its value below, centred in the cell
      float gw = 64;
      const ImVec2 at = grid->place(0, gridKnob++, gw);
      const float r = grid->knobRadius, cx = std::round(at.x + gw * 0.5f);
      ImGui::PushID(key);
      ImDrawList* gdl = ImGui::GetWindowDrawList();
      ImFont* uf = ImGui::GetFont();
      auto centred = [&](ImFont* f, const std::string& t, float y, ImU32 col) {
        // (K-545: a longer name a little smaller, never under 10 px, as the Sample editor's other knobs)
        const float fw = f->CalcTextSizeA(11.0f, 1e9f, 0, t.c_str()).x, fs = fw > gw ? std::max(10.0f, 11.0f * gw / fw) : 11.0f;
        const float tw = f->CalcTextSizeA(fs, 1e9f, 0, t.c_str()).x;
        if (tw > gw) theme::textEllipsis(gdl, f, fs, ImVec2(at.x, y), gw, col, t.c_str());
        else gdl->AddText(f, fs, ImVec2(std::round(cx - tw * 0.5f), y), col, t.c_str());
      };
      const char* shown = nameFor(uf, 11.0f, gw);
      centred(uf, shown, at.y, grid->dimNames ? P.textDim : P.text);  // K-518 (user approved 2026-12-10): a control's name at full ink
      {
        const float nw = std::min(gw, uf->CalcTextSizeA(11.0f, 1e9f, 0, shown).x);
        fullNameTip(shown, ImVec2(std::round(cx - nw * 0.5f), at.y), ImVec2(nw, 12.0f));
      }
      ImGui::SetCursorScreenPos(ImVec2(cx - r, at.y + grid->knobOff));
      bool rel = false;
      double nv = v;
      ui::SetNextKnobKind(grid->dark ? ui::KnobKind::FlatWell : ui::KnobKind::Flat);  // K-634
      if (ui::Knob("k", &nv, d, r, nullptr, bipolar, &rel)) {
        std::string label = std::string("change channel ") + d.name;
        for (auto& ch : label) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        a.doc.editChannel(id, label, [&](Channel& ch) { set(ch, d.clamp(nv)); }, 0x4E53000000000000ull ^ (static_cast<uint64_t>(id) << 8) ^ std::hash<std::string>{}(key));
      }
      gsf::live::item(gsf::camel(d.name).c_str());  // GSF: the knob by its name, not "k"
      if (shortName && ImGui::IsItemHovered() && !ImGui::IsItemActive()) ui::Tooltip(full);
      if (rel) a.doc.endGesture();
      centred(a.fontMono ? a.fontMono : uf, valueText ? std::string(valueText) : d.format(v), at.y + grid->valueOff, P.text);
      ImGui::PopID();
      return;
    }
    ImGui::PushID(key);
    ImGui::BeginGroup();
    float x = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(x + (cell - 28) * 0.5f);
    bool rel = false;
    double nv = v;
    ui::SetNextKnobKind(ui::KnobKind::Flat);  // K-634
    if (ui::Knob("k", &nv, d, 14, nullptr, bipolar, &rel)) {
      std::string label = std::string("change channel ") + d.name;
      for (auto& ch : label) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      a.doc.editChannel(id, label, [&](Channel& ch) { set(ch, d.clamp(nv)); }, 0x4E53000000000000ull ^ (static_cast<uint64_t>(id) << 8) ^ std::hash<std::string>{}(key));
    }
    gsf::live::item(gsf::camel(d.name).c_str());  // GSF: the knob by its name (transpose, glide, echoes, modXPerEcho…), not "k"
    if (rel) a.doc.endGesture();
    std::string val = valueText ? valueText : d.format(v);
    ImGui::PushFont(a.fontMono, 10.0f);
    ImVec2 ts = ImGui::CalcTextSize(val.c_str());
    ImGui::SetCursorPosX(x + std::max(0.0f, (cell - ts.x) * 0.5f));
    ImGui::TextColored(theme::vec(P.text), "%s", val.c_str());
    ImGui::PopFont();
    ImGui::PushFont(nullptr, 11.0f);
    // A name wider than its cell ("Mod X per echo") shows its short form, the full one in a tooltip;
    // hunt-1119: one still wider is set a little smaller to fit, on the same line.
    const char* shown = nameFor(ImGui::GetFont(), 11.0f, cell - 4);
    ts = ImGui::CalcTextSize(shown);
    if (ts.x > cell - 4) {
      ImGui::PopFont();
      ImGui::PushFont(nullptr, std::max(8.0f, 11.0f * (cell - 4) / ts.x));
      ts = ImGui::CalcTextSize(shown);
    }
    ImGui::SetCursorPosX(x + std::max(0.0f, (cell - ts.x) * 0.5f));
    ImGui::TextColored(theme::vec(P.textDim), "%s", shown);
    if (shown != full) ui::Tooltip(full);
    ImGui::PopFont();
    ImGui::SetCursorPosX(x);
    ImGui::Dummy(ImVec2(cell, 0));
    ImGui::EndGroup();
    ImGui::PopID();
  };
  auto toggle = [&](const char* label, bool on, const char* hint, const std::function<void(Channel&)>& flip) {
    float tw = 80;
    if (grid) ImGui::SetCursorScreenPos(grid->place(1, gridToggle++, tw));
    if (ui::TextButton(label, on, tw, hint)) a.doc.editChannel(id, std::string("toggle ") + label, flip);
  };
  // A list: on the grid at its place, its name in its preview ("Pressure: Level"); else at the cursor.
  auto listAt = [&](const char* name, const char* value, float& w) -> std::string {
    if (!grid) return value;
    ImGui::SetCursorScreenPos(grid->place(2, gridList++, w));
    return name && *name ? std::string(name) + ": " + value : std::string(value);
  };
  char buf[48];
  // The Audio clip window draws each part in a card of its own (its caption the part's heading).
  const bool all = part < 0;
  auto on = [&](int k) { return all || part == k; };
  auto heading = [&](const char* t) {
    if (!all) return;
    ui::Label(t);
    miscProbeHead();
  };

  // Tuning & time.
  if (on(0)) {
  ImGui::BeginGroup();
  heading("TUNE & TIME");
  {
    const ParamId trPid = channelParam(id, ChannelParam::Transpose);
    double trShown = static_cast<double>(c->transpose);
    ui::shownParamValue(trPid, trShown);
    const int trVal = std::clamp(static_cast<int>(std::lround(trShown)), -kChannelTransposeMax, kChannelTransposeMax);
    std::snprintf(buf, sizeof buf, "%+d st", trVal);
    ui::SetNextKnobParam(trPid);
    ui::SetNextKnobStep(1);
    knob("transpose", trVal, desc(i18n::N_("Transpose"), "st", -kChannelTransposeMax, kChannelTransposeMax, 0), true,
         [](Channel& ch, double v) { ch.transpose = std::clamp(static_cast<int>(std::lround(v)), -kChannelTransposeMax, kChannelTransposeMax); }, buf);
    ui::Hint("Channel transpose in semitones (-48..+48 st). Works on every native and installed instrument (MIDI note transpose for installed plugins)");
  }
  ImGui::SameLine(0, 0);
  ui::SetNextKnobStep(1);
  knob("fine", c->fine, desc(i18n::N_("Fine"), "ct", -200, 200, 0), true, [](Channel& ch, double v) { ch.fine = static_cast<int>(std::lround(v)); });
  ui::Hint("Channel fine tune in cents (-200..+200 ct, added to Transpose and Pitch)");
  ImGui::SameLine(0, 0);
  std::snprintf(buf, sizeof buf, "%d st", c->bendRange);
  ui::SetNextKnobStep(1);
  knob("bendrange", c->bendRange, desc(i18n::N_("Bend range"), "st", 1, kChannelBendRangeMax, 2), false,
       [](Channel& ch, double v) { ch.bendRange = std::clamp(static_cast<int>(std::lround(v)), 1, kChannelBendRangeMax); }, buf);
  ui::Hint("Semitones a full pitch bend means to this instrument (the usual synth default is 2). Plugins without their "
           "own note tuning get the channel pitch and bend lines as pitch bend over this range: set the plugin to the same");
  ImGui::SameLine(0, 0);
  std::snprintf(buf, sizeof buf, "%d%%", static_cast<int>(std::lround(c->swingMix * 100)));
  knob("swing", c->swingMix, desc(i18n::N_("Swing"), "", 0, 1, 1), false, [](Channel& ch, double v) { ch.swingMix = static_cast<float>(v); }, buf);
  ImGui::SameLine(0, 0);
  std::snprintf(buf, sizeof buf, i18n::tr("%.3f beat"), c->timeShift);
  knob("shift", c->timeShift, desc(i18n::N_("Shift"), "", 0, 1, 0), false, [](Channel& ch, double v) { ch.timeShift = static_cast<float>(v); }, buf);
  ImGui::EndGroup();
  }
  if (all) ImGui::SameLine(0, theme::kS4);
  // Polyphony.
  if (on(1)) {
  ImGui::BeginGroup();
  heading("POLYPHONY");
  std::snprintf(buf, sizeof buf, "%s", c->polyphony == 0 ? i18n::tr(C_("voices", "all")) : std::to_string(c->polyphony).c_str());
  ui::SetNextKnobStep(1);
  knob("voices", c->polyphony, desc(i18n::N_("Voices"), "", 0, 64, 0), false, [](Channel& ch, double v) { ch.polyphony = static_cast<int>(std::lround(v)); }, buf);
  ImGui::SameLine(0, 0);
  std::snprintf(buf, sizeof buf, "%.0f ms", c->portaTime * 1000.0);
  knob("porta", c->portaTime, desc(i18n::N_("Glide"), "s", 0, 2, 0.1), false, [](Channel& ch, double v) { ch.portaTime = static_cast<float>(v); }, buf);
  ImGui::SameLine(0, 4);
  ImGui::BeginGroup();
  {  // K-544 (user 12-18: "everywhere there's a mono, poly... control should be that joined bar"): Poly | Mono, one joined bar
    // in the Mono toggle's place, as wide as the toggles of its row (voiceModeW: both words whole)
    float tw = voiceModeW();  // (off the page's cards; there the place gives its width)
    if (grid) ImGui::SetCursorScreenPos(grid->place(1, gridToggle++, tw));
    static const char* const vm[2] = {i18n::N_("Poly"), i18n::N_("Mono")};
    static const char* const vmHints[2] = {i18n::N_("Every note its own voice"),
                                           i18n::N_("One note at a time: a new note replaces the sounding one (legato glide with Porta)")};
    int v = c->mono ? 1 : 0;
    ui::SetNextSegmentedNames("voiceMode");
    if (ui::Segmented("##voicemode", vm, 2, &v, std::floor((tw - 4) * 0.5f), 0, vmHints) && (v == 1) != c->mono)
      a.doc.editChannel(id, "voice mode", [](Channel& ch) { ch.mono = !ch.mono; });
  }
  toggle("Porta", c->porta, "Every note glides from the previous note's pitch over the glide time",
         [](Channel& ch) { ch.porta = !ch.porta; });
  ImGui::EndGroup();
  ImGui::EndGroup();
  }
  if (all) ImGui::SameLine(0, theme::kS4);
  // Cut groups. fix-1119: on the next line when the row has no room for them (pitch-1118's Bend range
  // knob widened the row past the window's 600 px: Cut by was drawn under its right edge, out of reach).
  if (all && ImGui::GetContentRegionAvail().x < 2 * cell) {
    ImGui::NewLine();
  }
  if (on(2)) {
  ImGui::BeginGroup();
  heading("CUT GROUP");
  std::snprintf(buf, sizeof buf, "%s", c->cutGroup ? std::to_string(c->cutGroup).c_str() : i18n::tr("off"));
  ui::SetNextKnobStep(1);
  knob("cut", c->cutGroup, desc(i18n::N_("Cuts"), "", 0, kMaxCutGroups, 0), false, [](Channel& ch, double v) { ch.cutGroup = static_cast<int>(std::lround(v)); }, buf);
  ui::Hint("Notes of this channel cut channels that are cut by this group");
  ImGui::SameLine(0, 0);
  std::snprintf(buf, sizeof buf, "%s", c->cutBy ? std::to_string(c->cutBy).c_str() : i18n::tr("off"));
  ui::SetNextKnobStep(1);
  knob("cutby", c->cutBy, desc(i18n::N_("Cut by"), "", 0, kMaxCutGroups, 0), false, [](Channel& ch, double v) { ch.cutBy = static_cast<int>(std::lround(v)); }, buf);
  ui::Hint("This channel is cut by notes of channels in this group (same number in both = cuts itself)");
  ImGui::EndGroup();

  }
  if (all) ImGui::Dummy(ImVec2(0, theme::kS1));
  // K-144: per-note expression (MPE controllers, note pressure and timbre lanes).
  if (on(3)) {
  ImGui::BeginGroup();
  heading(i18n::tr("EXPRESSION"));
  {
    static const char* uses[] = {i18n::N_("Instrument's choice"), i18n::N_("Off"), i18n::N_("Level"), i18n::N_("Brightness")};
    auto useCombo = [&](const char* key, const char* name, ExprUse cur, const char* hint, ExprUse ExprSettings::*field) {
      float lw = 150;
      if (!grid) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme::vec(P.textDim), "%s", name);
        ImGui::SameLine(0, theme::kS1);
      }
      const std::string pv = listAt(name, i18n::tr(uses[static_cast<int>(cur)]), lw);
      if (grid) ui::SetNextComboButtonBaseline();  // K-544: level with the buttons of the card beside it (Porta)
      if (ui::BeginCombo(key, pv.c_str(), lw)) {
        for (int k = 0; k < 4; ++k)
          if (ImGui::Selectable(i18n::tr(uses[k]), k == static_cast<int>(cur)) && k != static_cast<int>(cur))
            a.doc.editChannel(id, "change channel expression", [k, field](Channel& ch) { ch.expr.*field = static_cast<ExprUse>(k); });
        ImGui::EndCombo();
      }
      ui::Hint(hint);
    };
    toggle(i18n::tr("Note bend"), c->expr.pitch, i18n::tr("Per-note pitch from an MPE controller bends each note on its own"),
           [](Channel& ch) { ch.expr.pitch = !ch.expr.pitch; });
    if (all) ImGui::SameLine(0, theme::kS2);
    useCombo("##xpress", i18n::tr("Pressure"), c->expr.pressure, i18n::tr("What pressing harder on a held note does"), &ExprSettings::pressure);
    if (all) ImGui::SameLine(0, theme::kS2);
    useCombo("##xtimbre", i18n::tr("Timbre"), c->expr.timbre, i18n::tr("What sliding on a held note (CC 74) does"), &ExprSettings::timbre);
    if (c->plugin.type == "gl.midiout") {  // K-99: MPE out
      const bool on = static_cast<int>(c->plugin.params.size()) > pp::MoMpe && c->plugin.params[pp::MoMpe] > 0.5f;
      if (all) ImGui::SameLine(0, theme::kS2);
      float mw = 80;
      if (grid) ImGui::SetCursorScreenPos(grid->place(1, gridToggle++, mw));
      if (ui::TextButton(i18n::tr("MPE out"), on, mw,
                         i18n::tr("Every note on its own MIDI channel (2 to 16) with its own pitch bend, pressure and CC 74; channel 1 is the master")))
        a.doc.setParam(ParamId{id, kChannelPluginBase + static_cast<uint32_t>(pp::MoMpe)}, on ? 0.0 : 1.0, false);
    }
  }
  ImGui::EndGroup();
  ImGui::SameLine(0, theme::kS2);
  std::snprintf(buf, sizeof buf, "%d%%", static_cast<int>(std::lround(c->expr.amount * 100)));
  knob("xamount", c->expr.amount, desc(i18n::N_("Amount"), "", 0, 1, 1), false, [](Channel& ch, double v) { ch.expr.amount = static_cast<float>(v); }, buf);
  }
  if (all) ImGui::Dummy(ImVec2(0, theme::kS1));
  // Echo.
  if (on(4)) {
  ImGui::BeginGroup();
  heading("ECHO");
  std::snprintf(buf, sizeof buf, "%s", c->echo.count ? std::to_string(c->echo.count).c_str() : i18n::tr("off"));
  ui::SetNextKnobStep(1);
  knob("ecount", c->echo.count, desc(i18n::N_("Echoes"), "", 0, 10, 0), false, [](Channel& ch, double v) { ch.echo.count = static_cast<int>(std::lround(v)); }, buf);
  ImGui::SameLine(0, 0);
  std::snprintf(buf, sizeof buf, "%d%%", static_cast<int>(std::lround(c->echo.feedback * 100)));
  knob("efb", c->echo.feedback, desc(i18n::N_("Feedback"), "", 0, 1, 0.5), false, [](Channel& ch, double v) { ch.echo.feedback = static_cast<float>(v); }, buf);
  ImGui::SameLine(0, 0);
  std::snprintf(buf, sizeof buf, i18n::tr("%.3f beat"), c->echo.time);
  knob("etime", c->echo.time, desc("Time", "", 0.0625, 4, 0.375), false, [](Channel& ch, double v) { ch.echo.time = static_cast<float>(v); }, buf);
  ImGui::SameLine(0, 0);
  knob("epan", c->echo.pan, desc(i18n::N_("Pan"), "pan", -1, 1, 0), true, [](Channel& ch, double v) { ch.echo.pan = static_cast<float>(v); });
  ImGui::SameLine(0, 0);
  ui::SetNextKnobStep(1);
  knob("epitch", c->echo.pitch, desc(i18n::N_("Pitch"), "ct", -1200, 1200, 0), true, [](Channel& ch, double v) { ch.echo.pitch = static_cast<int>(std::lround(v)); });
  ImGui::SameLine(0, 8);  // (the two long names, "Mod X per echo" and "Mod Y per echo": their short forms where they do not fit)
  knob("emodx", c->echo.modX, desc(i18n::N_("Mod X per echo"), "%", -1, 1, 0), true, [](Channel& ch, double v) { ch.echo.modX = static_cast<float>(v); }, nullptr,
       i18n::N_("Mod X/echo"));
  ImGui::SameLine(0, 8);
  knob("emody", c->echo.modY, desc(i18n::N_("Mod Y per echo"), "%", -1, 1, 0), true, [](Channel& ch, double v) { ch.echo.modY = static_cast<float>(v); }, nullptr,
       i18n::N_("Mod Y/echo"));
  ImGui::SameLine(0, 4);
  toggle("Ping-pong", c->echo.pingPong, "Echoes alternate between the pan position and its mirror",
         [](Channel& ch) { ch.echo.pingPong = !ch.echo.pingPong; });
  ImGui::EndGroup();
  }
  if (all) ImGui::SameLine(0, theme::kS4);
  // hunt-1119: on the next line when the row has no room for its 150 px lists (the echo row filled the
  // window's width: Layer and Display group were cut off at its right edge, out of reach).
  if (all && ImGui::GetContentRegionAvail().x < 150) {
    ImGui::NewLine();
  }
  // Layer + display group.
  if (on(5)) {
  ImGui::BeginGroup();
  if (!grid) {
    ui::Label("LAYER");
    miscProbeHead();
  }
  float lw = 150;
  const std::string preview = listAt(i18n::tr("Layer"), c->layer.empty() ? i18n::tr("No children") : i18n::plural(static_cast<long>(c->layer.size()), "%d child", "%d children").c_str(), lw);
  if (ui::BeginCombo("##layer", preview.c_str(), lw)) {
    for (const auto& o : s.channels) {
      if (o.id == id) continue;
      bool on = std::find(c->layer.begin(), c->layer.end(), o.id) != c->layer.end();
      if (ImGui::MenuItem((o.name + "##l" + std::to_string(o.id)).c_str(), nullptr, on))
        a.doc.editChannel(id, on ? "remove layer child" : "add layer child", [&](Channel& ch) {
          if (on)
            ch.layer.erase(std::remove(ch.layer.begin(), ch.layer.end(), o.id), ch.layer.end());
          else if (ch.layer.size() < static_cast<size_t>(kMaxLayerChildren))
            ch.layer.push_back(o.id);
        });
    }
    ImGui::EndCombo();
  }
  ui::Hint("Layer: this channel's notes also play on the checked channels");
  {
    const char* modes[] = {"All", "Random", "Cycle", "No repeat"};  // K-169: the layer editor has the zones
    int m = c->layerMode;
    const char* hints[] = {"Every child plays each note", "One child, picked at random, plays each note", "The children take turns, one note each",
                           "A random child each note, never the same one twice in a row"};
    float mw = 150;
    const std::string mpv = listAt(i18n::tr("Mode"), i18n::tr(modes[std::clamp(m, 0, 3)]), mw);
    if (ui::BeginCombo("##lmode", mpv.c_str(), mw)) {
      for (int k = 0; k < 4; ++k) {
        if (ImGui::Selectable(i18n::tr(modes[k]), k == m) && k != m) a.doc.editChannel(id, "layer mode", [k](Channel& ch) { ch.layerMode = k; });
        ui::Hint(hints[k]);
      }
      ImGui::EndCombo();
    }
    ui::Hint("How the children share the notes");
  }
  if (!grid) {
    ImGui::Dummy(ImVec2(0, 2));
    ui::Label("DISPLAY GROUP");
    miscProbeHead();
  }
  const char* gname = c->group >= 0 && static_cast<size_t>(c->group) < s.channelGroups.size() ? s.channelGroups[static_cast<size_t>(c->group)].c_str() : i18n::tr("None");
  float gw = 150;
  const std::string gpv = listAt(i18n::tr("Group"), gname, gw);
  if (ui::BeginCombo("##dgroup", gpv.c_str(), gw)) {
    if (ImGui::Selectable(i18n::tr("None"), c->group < 0)) a.doc.editChannel(id, "ungroup channel", [](Channel& ch) { ch.group = -1; });
    for (size_t g = 0; g < s.channelGroups.size(); ++g)
      if (ImGui::Selectable((s.channelGroups[g] + "##dg" + std::to_string(g)).c_str(), c->group == static_cast<int>(g)))
        a.doc.editChannel(id, "group channel", [&](Channel& ch) { ch.group = static_cast<int>(g); });
    ImGui::EndCombo();
  }
  ui::Hint("Display group shown by the channel rack's group filter");
  ImGui::EndGroup();
  }
  if (all) ImGui::Dummy(ImVec2(0, theme::kS1));
  // MIDI input port: the channel plays what MIDI Out channels and plugins send on that port.
  if (on(5)) {
  ImGui::BeginGroup();
  const PluginInfo* outInfo = findPlugin(c->plugin.type);
  const bool sendsMidi = (!grid || grid->midiOut) && outInfo && outInfo->midiOutput;  // K-438: and its MIDI output port
  if (!grid) {
    ui::Label(sendsMidi ? i18n::tr("MIDI") : i18n::tr("MIDI INPUT"));
    miscProbeHead();
  }
  {
    auto portName = [](int p) { return p < 0 ? std::string(i18n::tr("None")) : i18n::tr("Port") + std::string(" ") + std::to_string(p); };
    float pw = 150;
    const std::string ppv = sendsMidi && !grid ? i18n::tr("In") + std::string(": ") + portName(c->midiInPort)
                                               : listAt(i18n::tr("MIDI in"), portName(c->midiInPort).c_str(), pw);
    if (ui::BeginCombo("##midiin", ppv.c_str(), pw)) {
      for (int p = -1; p < 64; ++p)
        if (ImGui::Selectable(portName(p).c_str(), p == c->midiInPort) && p != c->midiInPort)
          a.doc.editChannel(id, "MIDI input port", [p](Channel& ch) { ch.midiInPort = p; });
      ImGui::EndCombo();
    }
    ui::Hint(i18n::tr("This channel plays what MIDI Out channels and plugins send on this port: notes, controllers, pitch bend and program changes"));
    if (c->midiInPort >= 0) {
      std::vector<std::pair<ObjectId, ObjectId>> loops;
      const auto listeners = midiPortListeners(s, &loops);
      const int me = s.channelIndex(id);
      std::string from;
      for (size_t i = 0; i < listeners.size(); ++i)
        if (std::find(listeners[i].begin(), listeners[i].end(), me) != listeners[i].end())
          from += (from.empty() ? "" : ", ") + s.channels[i].name;
      bool loop = false;
      for (const auto& l : loops) loop = loop || l.second == id;
      if (grid) {  // (in the note text's place)
        float tw = 200;
        const ImVec2 at = grid->place(3, 0, tw);
        ImGui::SetCursorScreenPos(at);
        ImGui::PushTextWrapPos(at.x + tw);
      } else {
        ImGui::SameLine(0, theme::kS2);
        ImGui::AlignTextToFramePadding();
        ImGui::PushTextWrapPos(0);
      }
      if (loop)
        ImGui::TextColored(theme::vec(P.danger), "%s", i18n::tr("A sender on this port also listens to this channel: that link is left out"));
      else if (from.empty())
        ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Nothing sends on this port yet"));
      else
        ImGui::TextColored(theme::vec(P.textDim), i18n::tr("From: %s"), from.c_str());
      ImGui::PopTextWrapPos();
    }
    // K-438: a built-in instrument that sends MIDI (its own sequencer): the port it sends on.
    if (sendsMidi) {
      float ow = 150;
      const std::string opv = grid ? (gridList = 4, listAt(i18n::tr("MIDI out"), portName(c->midiOutPort).c_str(), ow))
                                   : i18n::tr("Out") + std::string(": ") + portName(c->midiOutPort);
      if (ui::BeginCombo("##midiout", opv.c_str(), ow)) {
        for (int p = -1; p < 64; ++p)
          if (ImGui::Selectable(portName(p).c_str(), p == c->midiOutPort) && p != c->midiOutPort)
            a.doc.editChannel(id, "MIDI output port", [p](Channel& ch) { ch.midiOutPort = p; });
        ImGui::EndCombo();
      }
      ui::Hint(i18n::tr("MIDI out: the notes this instrument's own sequencer plays go to every channel listening on this port"));
      if (grid) {  // (in the second note text's place)
        float tw = 200;
        ImGui::SetCursorScreenPos(grid->place(3, 1, tw));
      } else {
        ImGui::SameLine(0, theme::kS2);
      }
      ImGui::AlignTextToFramePadding();
      if (c->midiOutPort < 0) {
        ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Its sequence plays here only"));
      } else {
        int listeners = 0;
        for (const auto& o : s.channels) listeners += o.id != c->id && o.midiInPort == c->midiOutPort;
        if (listeners == 0) ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("No channel listens on this port yet"));
        else if (listeners == 1) ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("To 1 listening channel"));
        else ImGui::TextColored(theme::vec(P.textDim), i18n::tr("To %d listening channels"), listeners);  // count-ok: 2 or more (1 has its own line)
      }
    }
  }
  ImGui::EndGroup();
  }
}

// K-522: the channel window's Misc page. Its sections in the order a producer works through them (pitch,
// time, voices, cut groups, expression, echo, routing), each a card on one grid: 64 px knob cells (the
// name over the knob, its value under it), toggles in a row under the knobs, lists on rows of their own
// (their name in their preview), 8 px between cards and rows, every header on one baseline per row and
// the last card of each row reaching the page's right edge. The controls are the note settings' own
// (drawNoteSettingsPart on a NoteGrid), so each edits the same channel field, with its undo and menus.
namespace {
bool& miscOldStyle() {  // (dev "plugwin miscstyle old|new": the page as it was, for before / after shots)
  static bool v = false;
  return v;
}
}  // namespace

static float drawMiscSettings(App& a, ObjectId id, float width) {
  const Channel* c = a.doc.song().channel(id);
  if (!c) return 0;
  const PluginInfo* info = findPlugin(c->plugin.type);
  const bool midiOut = info && info->midiOutput;
  const bool mpeOut = c->plugin.type == "gl.midiout";
  using cards::kCell, cards::kGap, cards::kKnobBlock, cards::kListW;
  const cards::Metrics M = cards::metrics(a);
  const float fh = M.fh;
  const float W = cards::pageWidth(width, 7 * kCell);  // (at least the echo's seven cells)
  const ImVec2 o(std::round(ImGui::GetCursorScreenPos().x), std::round(ImGui::GetCursorScreenPos().y));

  // The sections: knob cells, then their toggles and lists (`ctl`, toggles first) flowing left to right
  // in rows under the knobs, wrapping at the card's edge, the lists from a row of their own; the routing
  // card has rows of its own.
  struct Sec {
    int knobs = 0;
    std::vector<float> ctl;     // widths
    int fixedRows = 0;          // (routing) list rows
    std::vector<ImVec2> ctlAt;  // from the content's top-left
  };
  std::vector<Sec> secs(7);
  std::vector<cards::Card> cs(7);
  auto mk = [&](size_t k, const char* title, int knobs, std::vector<float> ctl, int fixedRows = 0, float minW = 0) {
    secs[k].knobs = knobs, secs[k].ctl = std::move(ctl), secs[k].fixedRows = fixedRows;
    cs[k].title = title, cs[k].minW = minW, cs[k].ownRow = fixedRows > 0;  // (routing, lists only, starts a row of its own)
  };
  mk(0, i18n::N_("PITCH"), 3, {});
  mk(1, i18n::N_("TIME"), 2, {});
  // K-544: the Poly | Mono bar and Porta in one row. The card stays beside Pitch and Time: where the roomy row is too wide
  // for that (a 600 px window), the tight one. (Where neither goes there, the card starts the next row, with room.)
  const float besidePitchTime = W - 5 * kCell - 6 * cards::kPadX - 2 * kGap;
  VoiceRow vr = voiceRow(false);
  if (const VoiceRow t = voiceRow(true); vr.width() > besidePitchTime && t.width() <= besidePitchTime)
    vr = {std::min(vr.bar, besidePitchTime - cards::kGap - t.porta), t.porta};  // (the bar takes what is left, up to its roomy width)
  mk(2, i18n::N_("VOICES"), 2, {vr.bar, vr.porta});
  mk(3, i18n::N_("CUT GROUPS"), 2, {});
  const float exprW = mpeOut ? cards::toggleRowWidth({"Note bend", "MPE out"}) : cards::toggleWidth("Note bend");
  mk(4, i18n::N_("EXPRESSION"), 1, {exprW});
  if (mpeOut) secs[4].ctl.push_back(exprW);
  const int exprToggles = static_cast<int>(secs[4].ctl.size());
  secs[4].ctl.push_back(kListW);  // pressure
  secs[4].ctl.push_back(kListW);  // timbre
  mk(5, i18n::N_("ECHO"), 7, {cards::toggleWidth("Ping-pong")});
  mk(6, i18n::N_("ROUTING"), 0, {}, midiOut ? 4 : 3, 2 * kListW + kGap);
  for (size_t k = 0; k < secs.size(); ++k) {
    Sec& sc = secs[k];
    float& minW = cs[k].minW;
    minW = std::max(minW, kCell * static_cast<float>(sc.knobs));
    float tw = 0;  // (the toggles side by side: no section is narrower than its toggles)
    for (size_t i = 0; i < sc.ctl.size() && sc.ctl[i] < kListW; ++i) tw += sc.ctl[i] + (tw > 0 ? kGap : 0);
    for (float w : sc.ctl) minW = std::max(minW, w);
    minW = std::max(minW, tw);
    // Its content at a width: the knobs, then the toggles and lists flowed (the lists from a row of their own).
    cs[k].contentH = [&sc, fh](float iw) {
      if (sc.fixedRows) return sc.fixedRows * fh + (sc.fixedRows - 1) * kGap;
      const float top = sc.knobs ? kKnobBlock + kGap : 0;
      float cx = 0, cy = top;
      bool lists = false;
      sc.ctlAt.clear();
      for (float w : sc.ctl) {
        const bool isList = w >= kListW;
        if (cx > 0 && (cx + w > iw + 0.5f || (isList && !lists))) cx = 0, cy += fh + kGap;
        lists = lists || isList;
        sc.ctlAt.push_back(ImVec2(cx, cy));
        cx += w + kGap;
      }
      return sc.ctl.empty() ? (sc.knobs ? kKnobBlock : 0.0f) : cy + fh;
    };
  }
  const float yEnd = cards::layout(cs, o, W, M);
  for (size_t k = 0; k < cs.size(); ++k) cs[k].contentH(cs[k].w - 2 * cards::kPadX);  // (each section's own flow at its card's width)
  cards::draw(cs);

  // Each part of the note settings on its cards: knob cells from the content's left, then the flowed
  // toggles and lists.
  auto knobAt = [&](size_t k, int i) { return ImVec2(cs[k].c0.x + kCell * static_cast<float>(i), cs[k].c0.y); };
  auto ctlAt = [&](size_t k, int i, float& w) {
    const Sec& sc = secs[k];
    const size_t j = static_cast<size_t>(gl::clampSafe(i, 0, static_cast<int>(sc.ctl.size()) - 1));
    w = sc.ctl[j];
    // K-544: on whole pixels (a row of controls lies at a fraction where the frame height has one, and the
    // buttons' and the lists' text round apart there: Porta was 1 px off the lists beside it)
    return ImVec2(std::round(cs[k].c0.x + sc.ctlAt[j].x), std::round(cs[k].c0.y + sc.ctlAt[j].y));
  };
  auto toggleAt = ctlAt;
  auto listRowY = [&](size_t k, int r) { return cs[k].c0.y + static_cast<float>(r) * (fh + kGap); };
  auto gridFor = [&](std::function<ImVec2(int, int, float&)> fn) {
    NoteGrid g;
    g.place = std::move(fn);
    g.knobRadius = cards::kKnobR;
    g.knobOff = cards::kKnobOff;
    g.valueOff = cards::kValueOff;
    g.midiOut = true;
    return g;
  };
  constexpr size_t pitch = 0, time = 1, voices = 2, cut = 3, expr = 4, echo = 5, route = 6;
  {
    const NoteGrid g = gridFor([&](int, int i, float& w) {
      w = kCell;
      return i < 3 ? knobAt(pitch, i) : knobAt(time, i - 3);
    });
    drawNoteSettingsPart(a, id, 0, &g);
  }
  {
    const NoteGrid g = gridFor([&](int kind, int i, float& w) {
      if (kind == 1) return toggleAt(voices, i, w);
      w = kCell;
      return knobAt(voices, i);
    });
    drawNoteSettingsPart(a, id, 1, &g);
  }
  {
    const NoteGrid g = gridFor([&](int, int i, float& w) {
      w = kCell;
      return knobAt(cut, i);
    });
    drawNoteSettingsPart(a, id, 2, &g);
  }
  {
    const NoteGrid g = gridFor([&](int kind, int i, float& w) {
      if (kind == 1) return toggleAt(expr, i, w);
      if (kind == 2) return ctlAt(expr, exprToggles + i, w);
      w = kCell;
      return knobAt(expr, i);
    });
    drawNoteSettingsPart(a, id, 3, &g);
  }
  {
    const NoteGrid g = gridFor([&](int kind, int i, float& w) {
      if (kind == 1) return toggleAt(echo, i, w);
      w = kCell;
      return knobAt(echo, i);
    });
    drawNoteSettingsPart(a, id, 4, &g);
  }
  {
    // Rows: layer and its mode; the MIDI input port (what sends on it beside it); the MIDI output port of
    // an instrument that sends MIDI; the display group.
    const float x0 = cs[route].c0.x, x1 = x0 + kListW + kGap, right = cs[route].at.x + cs[route].w - cards::kPadX;
    const int midiRow = 1, outRow = 2, groupRow = midiOut ? 3 : 2;
    const NoteGrid g = gridFor([&](int kind, int i, float& w) {
      if (kind == 3) {  // the ports' notes, on their lists' rows (the input's text is set without frame padding)
        w = std::max(40.0f, right - x1);
        return ImVec2(x1, listRowY(route, i == 0 ? midiRow : outRow) + (i == 0 ? ImGui::GetStyle().FramePadding.y : 0.0f));
      }
      w = kListW;
      switch (i) {
        case 0: return ImVec2(x0, listRowY(route, 0));         // layer children
        case 1: return ImVec2(x1, listRowY(route, 0));         // layer mode
        case 2: return ImVec2(x0, listRowY(route, groupRow));  // display group
        case 3: return ImVec2(x0, listRowY(route, midiRow));   // MIDI in
        default: return ImVec2(x0, listRowY(route, outRow));   // MIDI out
      }
    });
    drawNoteSettingsPart(a, id, 5, &g);
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, yEnd));
  ImGui::Dummy(ImVec2(W, 0));
  return W;
}

// The strip's content: volume / pan / pitch knobs and a two-octave preview
// keyboard, as one group (its height is the strip's content height).
static void drawStripContent(App& a, ObjectId id, StripDev& sd) {
  const auto& P = pal();
  ImGui::BeginGroup();
  ImGui::BeginGroup();
  ui::Label("CHANNEL");
  ui::SetNextKnobKind(ui::KnobKind::Flat);  // K-634
  ui::ParamKnob("vol", channelParam(id, ChannelParam::Volume), 16.0f, "Volume");
  sd.volMin = ImGui::GetItemRectMin();
  sd.volMax = ImGui::GetItemRectMax();
  ImGui::SameLine(0, theme::kS4);
  ui::SetNextKnobKind(ui::KnobKind::Flat);  // K-634
  ui::ParamKnob("pan", channelParam(id, ChannelParam::Pan), 16.0f, "Pan", true);
  ImGui::SameLine(0, theme::kS4);
  ui::SetNextKnobStep(1);  // whole cents (Shift: fine drag; double-click: 0, then type a value)
  ui::SetNextKnobKind(ui::KnobKind::Flat);  // K-634
  ui::ParamKnob("pitch", channelParam(id, ChannelParam::Pitch), 16.0f, "Pitch", true);
  ui::Hint("Channel pitch in cents (100 = a semitone). Shift-drag for fine steps, double-click to reset or type a value. "
           "Plugins without their own note tuning follow it through pitch bend: set their bend range to the channel's "
           "Bend range (2 semitones unless changed)");
  ImGui::EndGroup();
  ImGui::SameLine(0, theme::kS6);
  ImGui::BeginGroup();
  ui::Label("PREVIEW");
  {
    // Two octaves (C3..B4) filling the remaining width; click or drag to audition.
    int held = -1;
    constexpr int kWhite = 14, kBase = 48;
    const int whiteSemis[] = {0, 2, 4, 5, 7, 9, 11};
    const float kw = std::floor(std::clamp((ImGui::GetContentRegionAvail().x - 2) / kWhite, 14.0f, 28.0f));
    const float kh = 48.0f, bw = std::round(kw * 0.62f), bh = std::round(kh * 0.6f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##keys", ImVec2(kw * kWhite, kh));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto blackX = [&](int whiteIndex) { return p.x + kw * static_cast<float>(whiteIndex) - bw * 0.5f; };
    // Black keys sit after these white keys within an octave (C#, D#, F#, G#, A#).
    const int blackAfter[] = {1, 2, 4, 5, 6};
    const int blackSemi[] = {1, 3, 6, 8, 10};
    int hit = -1;
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
      ImVec2 m = ImGui::GetIO().MousePos;
      int wi = std::clamp(static_cast<int>((m.x - p.x) / kw), 0, kWhite - 1);
      hit = kBase + (wi / 7) * 12 + whiteSemis[wi % 7];
      if (m.y - p.y < bh)
        for (int o = 0; o < 2; ++o)
          for (int k = 0; k < 5; ++k) {
            float bx = blackX(o * 7 + blackAfter[k]);
            if (m.x >= bx && m.x < bx + bw) hit = kBase + o * 12 + blackSemi[k];
          }
    }
    // While held, the key under the pointer sounds: a drag plays one key at a time (KeyGlide.h).
    static keyglide::Held glide;
    held = keyglide::followItem(a, id, hit, glide, 0.8f);
    keyglide::devNote("chstrip", p, ImVec2(p.x + kw * kWhite, p.y + kh), kBase, kWhite, held);
    const ImU32 white = P.keyWhite, whiteHov = theme::mix(P.keyWhite, P.paper, 0.6f), black = P.keyBlack;
    // J-77: keys sounding on the channel (playback, MIDI, editors) light up and fade out.
    const keylight::ChannelLights* lit = keylight::lights(a, id);
    auto litMix = [&](ImU32 base, int note) {
      const float lv = lit ? lit->key(note) : 0.0f;
      return lv > 0.004f ? theme::mix(base, P.hot, 0.85f * lv) : base;
    };
    for (int i = 0; i < kWhite; ++i) {
      int note = kBase + (i / 7) * 12 + whiteSemis[i % 7];
      ImVec2 k0(p.x + kw * i, p.y), k1(k0.x + kw - 1, p.y + kh);
      ImU32 fill = held == note ? P.hot : litMix(hit == note ? whiteHov : white, note);
      dl->AddRectFilled(k0, k1, fill, 3, ImDrawFlags_RoundCornersBottom);
      if (i % 7 == 0) {
        char lbl[32];
        std::snprintf(lbl, sizeof lbl, "C%d", note / 12 - 1);
        ImVec2 ts = a.fontMono->CalcTextSizeA(theme::kFontLabel - 1, 1e9f, 0, lbl);
        dl->AddText(a.fontMono, theme::kFontLabel - 1, ImVec2(std::round(k0.x + (kw - 1 - ts.x) * 0.5f), k1.y - ts.y - 3),
                    held == note ? P.ink : theme::mix(P.keyWhite, P.keyBlack, 0.45f), lbl);
      }
    }
    for (int o = 0; o < 2; ++o)
      for (int k = 0; k < 5; ++k) {
        int note = kBase + o * 12 + blackSemi[k];
        float bx = blackX(o * 7 + blackAfter[k]);
        ImU32 fill = held == note ? P.hot : litMix(hit == note ? theme::mix(P.keyBlack, P.paper, 0.15f) : black, note);
        dl->AddRectFilled(ImVec2(bx, p.y), ImVec2(bx + bw, p.y + bh), fill, 2, ImDrawFlags_RoundCornersBottom);
      }
    ui::Hint("Click or drag across the keys to audition the instrument (C3..B4)");
    sd.keysMin = p;
    sd.keysMax = ImVec2(p.x + kw * kWhite, p.y + kh);
    sd.keyW = kw;
  }
  ImGui::EndGroup();
  ImGui::EndGroup();
}

bool pluginWindowDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args, int frame) {
  if (cmd == "pluginsafety") return pluginsafetyui::devCommand(a, args, frame);  // K-473: the start's plugin notices
  if (cmd == "plugwin") {
    // plugwin chan <index> | fx <mixer index> <slot> | close: opens a channel's
    // window or an insert's editor, or closes every plugin window.
    const Song& s = a.doc.song();
    const std::string what = args.empty() ? "" : args[0];
    if (what == "chan" && args.size() > 1) {
      const size_t ci = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (ci < s.channels.size()) a.settingsChannel = s.channels[ci].id;
    } else if (what == "fx" && args.size() > 2) {
      const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (mi < s.mixer.size()) a.fxEditor = {s.mixer[mi].id, std::atoi(args[2].c_str())};
    } else if (what == "at" && args.size() > 2) {  // at <x> <y>: the channel window's top-left corner (tests)
      devPlace = ImVec2(static_cast<float>(std::atof(args[1].c_str())), static_cast<float>(std::atof(args[2].c_str())));
      devPlaceFrames = 4;
    } else if (what == "pick" && args.size() > 3) {  // 0.7.8: pick <mixer index> <slot> <type>: chosen in the slot's effect list (no engine sync first)
      const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      const int k = std::atoi(args[2].c_str());
      devRecordHostedDraws(true);
      if (mi < s.mixer.size()) {
        const ObjectId id = s.mixer[mi].id;
        if (a.doc.setSlotPlugin(id, k, args[3])) pui::pluginReplaced(PluginTarget{id, k});
        a.fxEditor = {id, k};
        a.selMixer = id;  // its inspector rows show it too
        a.settingsChannel = kNoId;
      }
    } else if (what == "moveto" && args.size() > 2) {  // 0.7.8: moveto <x> <y>: the first plugin window to that place of the main window
      const bool ok = devMoveHostedEditor(std::atoi(args[1].c_str()), std::atoi(args[2].c_str()));
      std::printf("plugwin frame %d: moveto %s\n", frame, ok ? "done" : "no window");
      std::fflush(stdout);
    } else if (what == "types") {  // K-459: every built-in plugin type, one line each ("plugwin type gen|fx|notefx <type>")
      for (const PluginInfo& p : pluginCatalog())
        std::printf("plugwin type %s %s\n", p.kind == PluginKind::Generator ? "gen" : p.kind == PluginKind::Effect ? "fx" : "notefx", p.type.c_str());
      std::fflush(stdout);
    } else if (what == "miscstyle" && args.size() > 1) {  // K-522: miscstyle old|new: the Misc page as it was / as it is (before / after shots)
      miscOldStyle() = args[1] == "old";
    } else if (what == "envstyle" && args.size() > 1) {  // K-522: envstyle old|new: the Envelope page as it was / as proposed
      channelEnvelopeOldStyle() = args[1] == "old";
    } else if (what == "miscgeo") {  // K-522: the next drawn Misc page's geometry and layout findings ("miscgeo ..." lines)
      miscProbe().pending = true;
    } else if (what == "tab" && args.size() > 1) {  // K-459: tab <0 plugin | 1 misc | 2 envelope>: the channel window's page
      a.channelTab = std::clamp(std::atoi(args[1].c_str()), 0, 2);
    } else if (what == "notefx" && args.size() > 2) {  // K-459: notefx <channel index> <type>: only that note processor on the channel
      const size_t ci = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (ci < s.channels.size()) {
        const ObjectId id = s.channels[ci].id;
        while (const Channel* c = a.doc.song().channel(id)) {
          if (c->noteFx.empty()) break;
          if (!a.doc.removeNoteFx(id, 0)) break;
        }
        a.doc.addNoteFx(id, args[2]);
        a.settingsChannel = id;
        a.channelTab = 1;  // (the note processors live on the Misc page)
      }
    } else if (what == "dialog") {  // 0.7.8: a dialog (Save as template, as File > Save as template...)
      a.showSaveTemplate = true;
    } else if (what == "nodialog") {
      a.showSaveTemplate = false;
    } else if (what == "notify" && args.size() > 1) {  // 0.7.8: notify <text>: a notification card
      a.notify(args[1]);
    } else if (what == "step" && args.size() > 3) {  // 0.7.8: step <mixer index> <slot> <steps>: the effect moved down (up: negative), as the wheel does
      const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (mi < s.mixer.size()) {
        const ObjectId id = s.mixer[mi].id;
        const int k = std::atoi(args[2].c_str());
        const int to = mixops::stepSlot(a.doc, id, k, std::atoi(args[3].c_str()));
        if (a.fxEditor == std::make_pair(id, k)) a.fxEditor.second = to;
        std::printf("plugwin frame %d: step %d -> %d\n", frame, k, to);
        std::fflush(stdout);
      }
    } else if (what == "drawn") {  // 0.7.8: what the hosted plugin panels showed since "pick" (or the last "drawn")
      std::string line;
      for (const std::string& d : devTakeHostedDraws()) line += " [" + d + "]";
      std::printf("plugwin frame %d: drawn%s\n", frame, line.c_str());
      std::fflush(stdout);
    } else if (what == "reads") {  // K-688: how often Junctions were compared and read for their devices since the last "reads"
      std::printf("plugwin frame %d: junctions compared %llu read %llu\n", frame, static_cast<unsigned long long>(junctionReads().compared), static_cast<unsigned long long>(junctionReads().parsed));
      std::fflush(stdout);
      junctionReads() = {};
    } else if (what == "scan" && args.size() > 2) {  // 0.7.8: scan <format> <bundle>: one plugin bundle known this run (in every layout)
      std::string bundle = args[2];  // (a path with spaces arrives in pieces)
      for (size_t k = 3; k < args.size(); ++k) bundle += " " + args[k];
      const host::Format* f = host::findFormat(args[1]);
      const host::ScanResult r = f ? f->scanInProcess(bundle) : host::ScanResult{};
      if (r.ok) host::registerScanResult(r);
      std::printf("plugwin frame %d: scan ok %d classes %zu\n", frame, r.ok ? 1 : 0, r.classes.size());
      std::fflush(stdout);
    } else if (what == "inst" && args.size() > 2) {  // 0.7.8: inst <channel index> <type>: the channel's instrument replaced, its window opened
      const size_t ci = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (ci < s.channels.size()) {
        const ObjectId id = s.channels[ci].id;
        devRecordHostedDraws(true);
        miscProbe().pending = false;  // (K-522: a probe the last instrument's page never drew is dropped)
        if (a.doc.setChannelPlugin(id, args[2])) pui::pluginReplaced(PluginTarget{id, -1});
        a.settingsChannel = id;
        a.fxEditor = {kNoId, -1};
        a.selectChannel(id);
      }
    } else if (what == "place" && args.size() > 1) {  // 0.7.8: place inside|own [<mixer index> <slot>]: the plugin put there, as its menu / bar do (else the open effect's, else the channel's)
      PluginTarget t = a.fxEditor.first != kNoId ? PluginTarget{a.fxEditor.first, a.fxEditor.second}
                                                     : PluginTarget{a.settingsChannel != kNoId ? a.settingsChannel : a.selChannel, -1};
      if (const size_t mi = args.size() > 3 ? static_cast<size_t>(std::max(0, std::atoi(args[2].c_str()))) : s.mixer.size(); mi < s.mixer.size())
        t = PluginTarget{s.mixer[mi].id, std::atoi(args[3].c_str())};
      hostedui::putInterfaceInside(a, t, args[1] == "inside");
    } else if (what == "dockkey" && args.size() > 1) {  // 0.7.8: dockkey <kind> [space]: a view of the docked interface takes the keyboard
      const bool ok = hostedui::devDockedKey(std::atoi(args[1].c_str()), args.size() > 2 && args[2] == "space");
      std::printf("plugwin frame %d: dockkey %s %s\n", frame, args[1].c_str(), ok ? "done" : "no interface inside");
      std::fflush(stdout);
    } else if (what == "winshot" && args.size() > 1) {  // 0.7.8: winshot <png>: the main window as on screen (docked interfaces included)
      const bool ok = hostedui::devCaptureMainWindow(args[1]);
      std::printf("plugwin frame %d: winshot %s\n", frame, ok ? "written" : "not possible here");
      std::fflush(stdout);
    } else if (what == "bar" && args.size() > 1) {  // 0.7.8: bar <button>: a button of an installed plugin's own window's bar pressed
      pluginbar::devPress(args[1]);
    } else if (what == "compare" && args.size() > 3) {  // K-506: compare <mixer index> <slot> flip|store: the header's A/B, as its buttons do
      const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (mi < s.mixer.size()) {
        const PluginTarget t{s.mixer[mi].id, std::atoi(args[2].c_str())};
        if (args[3] == "store") pui::compareStore(a, t);
        else pui::compareFlip(a, t);
      }
      std::printf("plugwin frame %d: compare %s\n", frame, mi < s.mixer.size() ? args[3].c_str() : "no such slot");
      std::fflush(stdout);
    } else if (what == "cover" && args.size() > 1) {  // 0.7.8: cover <frames>: a tooltip over the interface inside Gridline
      hostedui::devCoverDocked(std::atoi(args[1].c_str()));
    } else if (what == "playing") {  // 0.7.8: the transport
      std::printf("plugwin frame %d: playing %d\n", frame, a.engine.playing() ? 1 : 0);
      std::fflush(stdout);
    } else if (what == "latency") {  // GitHub #92: the playing program's compensation and each installed plugin's latency
      std::printf("plugwin frame %d: latency out %d", frame, a.engine.outputLatency());
      std::vector<PluginTarget> ts;
      for (const auto& c : s.channels) ts.push_back(PluginTarget{c.id, -1});
      for (const auto& m : s.mixer)
        for (size_t k = 0; k < m.slots.size(); ++k) ts.push_back(PluginTarget{m.id, static_cast<int>(k)});
      for (const PluginTarget& t : ts)
        if (const PluginState* st = t.state(s); st && isHostedType(st->type))
          if (host::HostedInstance* hi = hostedInstanceFor(a, t)) std::printf(" [%s %d]", hi->hostedClass().name.c_str(), hi->totalLatency());
      std::printf("\n");
      std::fflush(stdout);
    } else if (what == "hostset" && args.size() > 4) {  // GitHub #92: hostset <mixer index> <slot> <plugin param id> <value>: as its own interface sets it
      const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      host::HostedInstance* hi = mi < s.mixer.size() ? hostedInstanceFor(a, PluginTarget{s.mixer[mi].id, std::atoi(args[2].c_str())}) : nullptr;
      if (hi) hi->backend()->setParamNormalized(static_cast<uint32_t>(std::strtoul(args[3].c_str(), nullptr, 10)), std::atof(args[4].c_str()));
      std::printf("plugwin frame %d: hostset %s\n", frame, hi ? "done" : "no plugin");
      std::fflush(stdout);
    } else if (what == "ownedit" && args.size() > 4) {  // K-476 M3: ownedit <mixer index> <slot> <param index> <value>: an edit from the
      // plugin's own interface, as the frame's pump takes it into the song (Document::setParam, touched)
      const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (mi < s.mixer.size()) a.doc.setParam(PluginTarget{s.mixer[mi].id, std::atoi(args[2].c_str())}.pid(std::atoi(args[3].c_str())), std::atof(args[4].c_str()), true);
      std::printf("plugwin frame %d: ownedit %s\n", frame, mi < s.mixer.size() ? "done" : "no track");
      std::fflush(stdout);
    } else if (what == "close") {
      a.closePluginWindows();
    } else if (what == "sandbox" && args.size() > 1) {  // K-562: sandbox <type>: that plugin runs in its own process from now on
      setHostedSandbox(a, args[1], true);
    } else if (what == "info") {  // K-9: open plugin windows and their native windows to stdout
      devPrintPluginWindows(frame);
    } else if (what == "panel" && args.size() > 2) {  // panel <mixer index> <slot>: an installed effect's Gridline panel, as its menu's "Parameters and settings..."
      const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (mi < s.mixer.size()) showHostedPanel(a, PluginTarget{s.mixer[mi].id, std::atoi(args[2].c_str())});
    } else if (what == "stalls") {  // the longest plugin window idle / frame gap since the last "stalls", each window's state
      devPrintPluginStalls(a, frame);
    } else if (what == "fxtoggle" && args.size() > 2) {  // 0.7.8: fxtoggle <mixer index> <slot>: the effect's window button (mixer slot, Clips device card)
      const size_t mi = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
      if (mi < s.mixer.size()) togglePluginWindow(a, PluginTarget{s.mixer[mi].id, std::atoi(args[2].c_str())});
    } else if (what == "toggle" && args.size() > 1) {  // toggle <plugin type>: the channel button of the first channel with it clicked
      for (const auto& c : s.channels)
        if (c.plugin.type == args[1]) {
          togglePluginWindow(a, PluginTarget{c.id, -1});
          break;
        }
    } else if (what == "drag" && args.size() > 3) {  // drag <x> <y> <seconds>: the mouse dragged in the first one's interface
      const bool ok = devDragHostedEditor(std::atoi(args[1].c_str()), std::atoi(args[2].c_str()), std::atof(args[3].c_str()));
      std::printf("plugwin frame %d: drag %s\n", frame, ok ? "started" : "not supported here");
      std::fflush(stdout);
    }
    return true;
  }
  if (cmd == "hostedparam" && args.size() >= 2) {
    // K-9: hostedparam chan <index> [<k> <value>] | fx <mixer index> <slot> [<k> <value>]: sets a parameter
    // of a hosted plugin as a knob does, then prints the instance's state and every value the song holds.
    const Song& s = a.doc.song();
    const bool isChan = args[0] == "chan";
    const size_t i = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
    const size_t rest = isChan ? 2 : 3;
    PluginTarget t{};
    const std::vector<float>* vals = nullptr;
    if (isChan && i < s.channels.size()) {
      t = {s.channels[i].id, -1};
      vals = &s.channels[i].plugin.params;
    } else if (!isChan && args.size() >= 3 && i < s.mixer.size()) {
      const int slot = std::atoi(args[2].c_str());
      t = {s.mixer[i].id, slot};
      if (slot >= 0 && slot < static_cast<int>(s.mixer[i].slots.size())) vals = &s.mixer[i].slots[static_cast<size_t>(slot)].plugin.params;
    }
    if (!vals) {
      std::printf("hostedparam frame %d: no such target\n", frame);
      std::fflush(stdout);
      return true;
    }
    if (args.size() >= rest + 2) {
      const int k = std::atoi(args[rest].c_str());
      a.doc.setParam(isChan ? channelPluginParam(t.owner, k) : slotParam(t.owner, t.slot, k), std::strtof(args[rest + 1].c_str(), nullptr), false);
      a.syncEngine();
    }
    host::HostedInstance* hi = hostedInstanceFor(a, t);
    std::printf("hostedparam frame %d: instance %d sandboxed %d crashed %d latency %d open %d params %zu\n", frame, hi ? 1 : 0, hi && hi->sandboxed() ? 1 : 0,
                hi && hi->crashed() ? 1 : 0, hi ? hi->totalLatency() : 0, hostedEditorOpen(t) ? 1 : 0, vals->size());
    for (size_t k = 0; k < vals->size(); ++k) std::printf("  param %zu %.6f\n", k, static_cast<double>((*vals)[k]));
    std::fflush(stdout);
    return true;
  }
  if (cmd == "layered") {  // K-169: the layer editor's last frame (text boxes, overlaps, lanes, macros) to stdout
    // layered load <n> | file <.gllayer>: adds a built-in layer / a preset file at the end of the rack (as a
    // browser drop does) and opens its window; layered view keys|velocity: the zone view.
    if (!args.empty() && (args[0] == "load" || args[0] == "file") && args.size() > 1) {
      Json doc;
      std::string err;
      if (args[0] == "load") {
        const auto f = layer::factoryPresets();
        const size_t n = static_cast<size_t>(std::max(0, std::atoi(args[1].c_str())));
        if (n < f.size()) doc = f[n].second;
      } else {
        layer::readPreset(args[1], doc, &err);
      }
      const ObjectId l = doc.is(Json::Type::Object) ? layer::loadPreset(a.doc, doc, -1, &err) : kNoId;
      if (l != kNoId) {
        a.selectChannel(l);
        a.settingsChannel = l;
      }
      a.syncEngine();
      std::printf("layered frame %d: loaded %d index %d %s\n", frame, l != kNoId ? 1 : 0, a.doc.song().channelIndex(l), err.c_str());
      std::fflush(stdout);
      return true;
    }
    if (!args.empty() && args[0] == "save" && args.size() > 1) {  // layered save <file>: the selected layer as a preset file
      bool ok = false;
      for (const auto& c : a.doc.song().channels)
        if (c.isLayer() && c.id == a.settingsChannel) ok = writeFileAtomic(args[1], jsonStringify(layer::presetToJson(a.doc.song(), c.id)) + "\n");
      std::printf("layered frame %d: saved %d\n", frame, ok ? 1 : 0);
      std::fflush(stdout);
      return true;
    }
    const layerui::DevState& d = layerui::devState();
    std::printf("layered frame %d: drawn %d texts %d overlaps %d box %.0f %.0f %.0f %.0f lanes %zu\n", frame, d.frame, d.texts, d.overlaps, d.minX, d.minY,
                d.maxX, d.maxY, d.lanes.size());
    for (const auto& o : d.overlapping) std::printf("  overlap %s\n", o.c_str());
    for (size_t k = 0; k < d.lanes.size(); ++k)
      std::printf("  lane %zu %.0f %.0f %.0f %.0f zone %.0f %.0f\n", k, d.lanes[k].x0, d.lanes[k].y0, d.lanes[k].x1, d.lanes[k].y1, d.lanes[k].zx0,
                  d.lanes[k].zx1);
    for (size_t k = 0; k < d.lanes.size(); ++k) {
      std::printf("  row %zu mid %.1f centres", k, static_cast<double>(d.lanes[k].mid));
      for (float y : d.lanes[k].centres) std::printf(" %.1f", static_cast<double>(y));
      std::printf("\n");
    }
    for (int k = 0; k < 8; ++k) std::printf("  macro %d %.0f %.0f\n", k, d.macroX[k], d.macroY[k]);
    const Song& s = a.doc.song();
    for (const auto& c : s.channels)
      if (c.isLayer()) {
        std::printf("  layer %s mode %d children %zu zones %zu links", c.name.c_str(), c.layerMode, c.layer.size(), c.layerZones.size());
        int links = 0;
        for (const auto& l : s.modLinks) links += l.sourceOwner == c.id && l.sourceSlot == kLayerMacroSlot;
        std::printf(" %d\n", links);
        for (const auto& z : c.layerZones)
          std::printf("    zone %llu keys %d %d fades %d %d vel %d %d transpose %d solo %d\n", static_cast<unsigned long long>(z.child), z.keyLo, z.keyHi,
                      z.keyFadeLo, z.keyFadeHi, z.velLo, z.velHi, z.transpose, z.solo ? 1 : 0);
      }
    std::fflush(stdout);
    return true;
  }
  if (cmd == "macros") {  // K-245: the macro panel's last frame and every macro link, to stdout
    // macros link c|m <channel or mixer index> <parameter index> <macro>: links a parameter of that
    // channel (plugin parameter k = kChannelPluginBase + k) or mixer track to the owner's macro, as
    // the menu does; macros learn c|m <index> <macro>: starts learning (the next moved control).
    const Song& s = a.doc.song();
    auto ownerOf = [&](const std::string& kind, const std::string& ix) -> ObjectId {
      const size_t i = static_cast<size_t>(std::max(0, std::atoi(ix.c_str())));
      if (kind == "c") return i < s.channels.size() ? s.channels[i].id : kNoId;
      return i < s.mixer.size() ? s.mixer[i].id : kNoId;
    };
    if (args.size() >= 5 && args[0] == "link") {
      const ObjectId o = ownerOf(args[1], args[2]);
      const bool ok = o != kNoId && macro::link(a.doc, ParamId{o, static_cast<uint32_t>(std::atoi(args[3].c_str()))}, o, std::atoi(args[4].c_str()));
      std::printf("macros frame %d: linked %d\n", frame, ok ? 1 : 0);
    } else if (args.size() >= 2 && args[0] == "open") {  // open <channel index>: its window on the Misc page (in the Tracker, as "Open plugin window")
      const ObjectId o = ownerOf("c", args[1]);
      if (o != kNoId) {
        if (layoutui::active() == layout::Preset::Tracker) trackereditors::openPluginWindow(a, o);
        else a.settingsChannel = o;
        a.channelTab = 1;
      }
      std::printf("macros frame %d: opened %d\n", frame, o != kNoId ? 1 : 0);
    } else if (args.size() >= 4 && args[0] == "learn") {
      macroui::devLearn(a, ownerOf(args[1], args[2]), std::atoi(args[3].c_str()));
      std::printf("macros frame %d: learning\n", frame);
    } else {
      const macroui::DevState& d = macroui::devState();
      std::printf("macros frame %d: drawn %d owner %llu selected %d learning %d box %.0f %.0f %.0f %.0f assigned %zu\n", frame, d.frame,
                  static_cast<unsigned long long>(d.owner), d.selected, d.learning, d.x0, d.y0, d.x1, d.y1, macro::assignedMacros(s).size());
      for (int k = 0; k < 8; ++k) std::printf("  knob %d %.0f %.0f\n", k, d.knobX[k], d.knobY[k]);
      for (const auto& l : s.modLinks)
        if (l.sourceSlot == kLayerMacroSlot)
          std::printf("  link %s -> %s range %.3f %.3f\n", controllerOutputName(s, l.sourceOwner, l.sourceSlot, l.sourceOutput).c_str(),
                      paramDisplayName(s, ParamId{l.owner, l.index}).c_str(), static_cast<double>(l.min), static_cast<double>(l.max));
    }
    std::fflush(stdout);
    return true;
  }
  if (cmd != "strip") return false;
  // strip [on|off] [frames]: "on" / "off" show or hide the strip at once (no
  // slide) when the window is next drawn, a test set-up; then the state drawn
  // this frame and the next `frames` frames (the dump comes from the drawing,
  // after this frame's input).
  size_t n = 0;
  if (!args.empty() && (args[0] == "on" || args[0] == "off")) {
    stripState(a).devSet = args[0] == "on" ? 1 : 0;
    n = 1;
  }
  StripDev& d = stripDev();
  d.dumpLeft = 1 + (args.size() <= n ? 0 : std::max(0, std::atoi(args[n].c_str())));
  d.dumpFrame = frame;
  return true;
}

// ---- the channel's pages (Plugin, Envelope, Misc), in its window and on its Device chain card (K-568)
ChannelPages channelPages(const Channel& c) {
  static const char* const kTabs3[] = {"Plugin", "Envelope", "Misc"};
  static const char* const kHints3[] = {"The instrument's editor, its sample and note processors",
                                        "Envelopes, LFOs and the filter this channel applies to every note",
                                        "Tuning, timing, polyphony, cut groups, echo, layering and display group of this channel"};
  static const char* const kTabs2[] = {kTabs3[0], kTabs3[2]};
  static const char* const kHints2[] = {kHints3[0], kHints3[2]};
  const PluginInfo* info = findPlugin(c.plugin.type);
  if (info && insSupported(info->type)) return {kTabs3, kHints3, 3};
  return {kTabs2, kHints2, 2};
}
int ChannelPages::at(int page) const {
  if (count == 3) return page == 2 ? 1 : page == 1 ? 2 : 0;
  return page == 1 ? 1 : 0;
}
int ChannelPages::page(int at) const {
  if (count == 3) return at == 1 ? 2 : at == 2 ? 1 : 0;
  return at == 1 ? 1 : 0;
}

void drawChannelPage(App& a, ObjectId id, int page, float width) {
  const Channel* c = a.doc.song().channel(id);
  if (!c) return;
  const PluginInfo* info = findPlugin(c->plugin.type);
  const std::string probeType = info ? info->type : c->plugin.type.empty() || c->isLayer() ? std::string("(layer)") : c->plugin.type;
  if (page == 2) {
    const bool probe = miscProbeBegin();
    drawChannelEnvelope(a, id);
    if (probe) miscProbeEnd(probeType, width, "env");
    return;
  }
  if (page == 1) {
    const bool probe = miscProbeBegin();
    float pageW = std::min(width, 600.0f);
    if (miscOldStyle()) {
      drawNoteSettingsPart(a, id, -1);
      ImGui::Dummy(ImVec2(0, theme::kS2));  // K-245: the channel's macro knobs
    } else {
      pageW = drawMiscSettings(a, id, std::min(width, ImGui::GetContentRegionAvail().x - 4));
      ImGui::Dummy(ImVec2(0, theme::kS4 - ImGui::GetStyle().ItemSpacing.y));
    }
    miscProbeNoteEnd();
    if (probe && macro::hasMacros(a.doc.song(), id)) miscProbeHeadAt(ImGui::GetCursorScreenPos(), 40, theme::kFontLabel);
    macroui::drawPanel(a, id, pageW);
    lfoui::homeRow(a, id, pageW);  // K-476 M4: the sources made from this channel
    // K-279: the note processors (arpeggiator, chords, ...) live on the Misc page; J-151: not for
    // instruments that leave them out (while none is set)
    if (const Channel* cc = a.doc.song().channel(id); !info || info->noteFxPanel || (cc && !cc->noteFx.empty())) {
      ImGui::Dummy(ImVec2(0, theme::kS1));
      packs::modulation::drawChannelNoteFx(a, id, miscOldStyle() ? 648.0f : pageW);  // K-630: as wide as the cards above (the editor in it at its design width)
    }
    if (probe) miscProbeEnd(probeType, width, "misc");
    return;
  }
}

// K-112 (R3): the channel settings' content, drawn by its window or by a layout part's own frame.
void drawChannelSettingsBody(App& a, ObjectId channel, const BodyFrame& f) {
  const layoutui::BaseBorderScope border;  // K-112b: plugin windows keep their outlined controls
  const Song& s = a.doc.song();
  const Channel* c = s.channel(channel);
  if (!c) return;
  hostbody::drawn(hostbody::Body::ChannelSettings, c->id, -1);
  const PluginInfo* info = findPlugin(c->plugin.type);
  const float editorW = std::floor(f.width);
  const ObjectId id = c->id;
  if (f.zoom) edzoomui::markRows("channelsettings");  // K-216: the window's own rows (fit report; not in a layout part)
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || ImGui::IsWindowAppearing()) {
    a.focusPluginOwner = id;  // controller template knobs follow the focused plugin
    a.focusPluginSlot = -1;
  }

  // Header: colour, name, instrument, routing. K-279: the user may hide it (instrument menu, or
  // right-click the header) to give the plugin page the room; the window title keeps the name.
  const auto& P = pal();
  const float fh = ImGui::GetFrameHeight();
  const bool showHeader = !info || a.settings.getBool("ui.channelHeader");
  StripState& strip = stripState(a);
  StripDev& sd = stripDev();
  if (showHeader) {
    uint32_t col = c->color;
    if (ui::ColorSwatch("col", &col, ImVec2(fh, fh))) a.doc.editChannel(id, "change channel colour", [&](Channel& x) { x.color = col; });
    ui::Hint("Channel colour");
    ImGui::SameLine(0, theme::kS2);
    static char nameBuf[128];
    static ObjectId nameFor = kNoId;
    if (nameFor != id || !ImGui::IsAnyItemActive()) {
      std::snprintf(nameBuf, sizeof nameBuf, "%s", c->name.c_str());
      nameFor = id;
    }
    ImGui::SetNextItemWidth(200);
    if (ImGui::InputText("##name", nameBuf, sizeof nameBuf, ImGuiInputTextFlags_EnterReturnsTrue) ||
        (ImGui::IsItemDeactivatedAfterEdit()))
      if (c->name != nameBuf) a.doc.renameChannel(id, nameBuf);
    ui::FocusRing();
    ui::Hint("Channel name");
    ImGui::SameLine(0, theme::kS2);
    if (ui::BeginCombo("##inst", info ? info->name.c_str() : (c->isLayer() ? "Layer" : "None"), 170)) {
      for (const CatalogGroup& g : catalogGroups(PluginKind::Generator)) {  // each category once
        ui::Label(i18n::tr(g.category.c_str()));
        for (const PluginInfo* p : g.items)
          if (ImGui::Selectable(p->name.c_str(), p->type == c->plugin.type) && a.doc.setChannelPlugin(id, p->type))
            pui::pluginReplaced(PluginTarget{id, -1}), a.showNewInstrument(id);  // J-213: the preset selector starts over; K-125
      }
      ImGui::EndCombo();
    }
    ui::Hint("Instrument");
    ImGui::SameLine(0, theme::kS2);
    // J-195: room for the free-track button and the strip eye after the list (K-147: fits a 600 px
    // window). The box is the one the Audio clip window's header has too (ChannelRoute.h).
    if (chanroute::box(a, id, "##route", std::max(100.0f, ImGui::GetContentRegionAvail().x - 2 * (fh + theme::kS2)), "chroute")) pendingFreeRoute(a) = id;
    // J-195: route this channel to the next free mixer track (named after it).
    ImGui::SameLine(0, theme::kS2);
    if (chanroute::button(a, id, fh)) pendingFreeRoute(a) = id;
    devNoteRect("chroutefree");
    // The channel strip's show / hide eye (the mixer's eye icon and button).
    ImGui::SameLine(0, theme::kS2);
    const bool stripOn = strip.shown;
    if (ui::IconButton("##strip", ui::eyeIcon(stripOn), stripOn, fh,
                       stripOn ? "Hide the channel strip (volume, pan, pitch, keyboard)" : "Show the channel strip (volume, pan, pitch, keyboard)"))
      strip.shown = !stripOn;
    sd.eyeMin = ImGui::GetItemRectMin();
    sd.eyeMax = ImGui::GetItemRectMax();
    if (info && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        ImGui::IsMouseHoveringRect(ImVec2(ImGui::GetWindowPos().x, sd.eyeMin.y), ImVec2(sd.eyeMax.x + 4, sd.eyeMax.y)))
      ImGui::OpenPopup("##chheadermenu");
    if (ImGui::BeginPopup("##chheadermenu")) {
      if (ImGui::MenuItem(i18n::tr("Hide this header"))) a.settings.set("ui.channelHeader", false);
      ui::Hint("Colour, name, instrument and mixer track; show it again from the instrument menu");
      ImGui::EndPopup();
    }
    // c080: the rule under the header with kS2 above and below it, and the tab row straight after (a
    // Dummy, a Separator and a Dummy left a band of about 35 px between the header and the tabs, the
    // row spacing counted four times).
    {
      const float ruleY = std::floor(ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y + theme::kS2);  // (the row's bottom + kS2)
      const float x0 = ImGui::GetCursorScreenPos().x, x1 = ImGui::GetCurrentWindow()->WorkRect.Max.x;  // the span a Separator draws
      ImGui::GetWindowDrawList()->AddLine(ImVec2(x0, ruleY + 0.5f), ImVec2(x1, ruleY + 0.5f), ImGui::GetColorU32(ImGuiCol_Separator), 1.0f);
      ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, ruleY + 1.0f + theme::kS2));
    }
  }

  // Strip: volume / pan / pitch + a two-octave preview keyboard, shown with the
  // header's eye (ChannelStrip.h): it slides down from under the header into a
  // clipped area that grows with it, and back up when hidden.
  chstrip::Reveal& rv = stripReveal(a);
  const double now = ImGui::GetTime();
  rv.set(strip.shown, now, scrollui::animations());
  const float frac = static_cast<float>(rv.at(now));
  const float sp = ImGui::GetStyle().ItemSpacing.y;
  // The strip's full height: its content (measured when drawn) and the gaps
  // around it, as the window had it before the strip could hide.
  float& contentH = stripContentH(a);
  const float fullH = contentH + theme::kS1 + 2 * sp;
  const float shownH = std::round(frac * fullH);
  sd.frac = frac;
  sd.moving = rv.moving(now);
  sd.shownH = shownH;
  sd.fullH = fullH;
  sd.drawn = false;
  if (shownH >= 1.0f) {
    ImGui::BeginChild("##chstrip", ImVec2(ImGui::GetContentRegionAvail().x, shownH), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
    sd.drawn = true;
    sd.clipMin = ImGui::GetWindowPos();
    sd.clipMax = ImVec2(sd.clipMin.x + ImGui::GetWindowWidth(), sd.clipMin.y + shownH);
    ImGui::SetCursorPosY(shownH - fullH);  // slid up by the part not shown yet
    drawStripContent(a, id, sd);
    contentH = ImGui::GetItemRectSize().y;
    ImGui::EndChild();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - sp);  // the area is exactly shownH high
  }
  sd.open = true;
  sd.shown = strip.shown;
  sd.winPos = ImGui::GetWindowPos();
  sd.winSize = ImGui::GetWindowSize();
  sd.belowY = ImGui::GetCursorScreenPos().y;  // where the tabs start (moves with the strip)
  stripDevFrame();

  // Studio channel window: the instrument page and the channel's misc functions (tuning, polyphony, cut
  // groups, echo, layering), and the envelope page. B2: the page switch is the plugin header's window item
  // (its right end), one row for the whole window; its menu reaches the pages too.
  int& tab = a.channelTab;
  // J-72: instruments that run the channel envelopes get the envelope page
  // (tab 2, shown between the instrument and the misc page).
  const ChannelPages pages = channelPages(*c);
  if (tab == 2 && pages.count < 3) tab = 0;
  int vis = pages.at(tab);
  const bool missingHosted = !info && (isHostedType(c->plugin.type) || (!c->plugin.type.empty() && !c->isLayer()));
  const PluginTarget target{id, -1};
  if (info || missingHosted) {
    PluginHeaderOptions ho;
    ho.menuHint = "Instrument menu: presets, state, channel";
    ho.menu = [&a, id]() { pluginWindowMenu(a, id, -1); };
    ho.pages = pages.labels;
    ho.pageHints = pages.hints;
    ho.pageCount = pages.count;
    ho.page = &vis;
    ho.stripTabs = tab == 0;  // the editor's page tabs only on its own page
    drawPluginHeader(a, target, ho);
  } else {  // K-169: a layer channel (no plugin of its own): the page tabs alone
    ui::TabStrip("##chtabs", pages.labels, pages.count, &vis, pages.hints);
  }
  tab = pages.page(vis);
  if (tab != 0) {
    drawChannelPage(a, id, tab, editorW);
    return;
  }

  // Sample (sampler only).
  if (info && info->type == "gl.sampler") {  // other sample instruments have their own sample UI
    SamplePtr smp = c->plugin.data.empty() ? nullptr : sampleCache().request(c->plugin.data);  // J-30: non-blocking
    drawWaveform(a, id, smp, ImVec2(600, 64));  // K-85: the whole-file overview with the start / end handles (the editor below zooms into the region and its loop)
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
        std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
        if (isAudioFile(path)) browserui::loadChannelSample(a, id, path, "load sample");  // J-97: same name policy as the rack
      }
      ImGui::EndDragDropTarget();
    }
    if (ui::TextButton("Load sample...", false, 0, "Choose an audio file for this channel"))
      clipeditor::sampleDialog(a, id);  // the Audio clip window's dialog: one step that names the channel, as a drop or Import from URL does
    ImGui::SameLine();
    if (ui::TextButton("Import from URL...", false, 0, "Download and load audio from a web link into this sampler"))
      urlimportui::openForPlugin(a, PluginTarget{id, -1}, 0);
    ImGui::SameLine();
    if (!c->plugin.data.empty() && smp) {
      // Opens the sample in Loupe; its edits come back to this channel (one undo step each).
      if (ui::TextButton("Edit in Loupe", false, 0, "Edit this sample in Loupe: every edit comes back to this channel"))
        packs::openAudioEditor(a, c->plugin.data, id);
      ImGui::SameLine();
      if (ui::TextButton("Convert to MIDI...", false, 0, "Extract melody, chords or rhythm from this sample into Piano Roll MIDI notes"))
        s2mui::openForChannel(a, id);
      ImGui::SameLine();
    }
    if (!c->plugin.data.empty()) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(theme::vec(P.textDim), "%s", fs::path(c->plugin.data).filename().string().c_str());
      if (!smp) {
        ImGui::SameLine();
        ImGui::TextColored(theme::vec(pal().danger), "%s", i18n::tr("missing"));
      }
    }
    urlimportui::clipSourceInfo(a, c->plugin.data);
    ImGui::Dummy(ImVec2(0, theme::kS1));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, theme::kS1));
  }

  // Instrument editor (the header row above names it).
  // (also a built-in type this version does not offer, e.g. a held plugin: its placeholder, never the Layer editor)
  if (info) {
    if (f.zoom) edzoomui::begin(a, "channelsettings");  // K-210b: the editor's region (the only part the editor size zooms)
    drawPluginBody(a, target, editorW);
    if (f.zoom) edzoomui::end(a, "channelsettings");
  } else if (missingHosted) {
    // Q-14: missing or unscanned hosted instrument: show its placeholder card, never the Layer editor.
    drawPluginBody(a, target, editorW);
  }
  if (!info && !missingHosted) {  // K-169: the layer editor (children, zones, macros, layer presets)
    if (f.zoom) edzoomui::begin(a, "channelsettings");
    layerui::drawEditor(a, id, editorW);
    if (f.zoom) edzoomui::end(a, "channelsettings");
  }
  ImGui::Dummy(ImVec2(0, theme::kS1));  // K-279: a margin under the editor (the note processors moved to Misc)
}

// The sampler channel whose settings went to the Audio clip window (kNoId: none).
static ObjectId gClipWindowChannel = kNoId;

void drawChannelSettings(App& a) {
  // K-106 cp22 (dev): the frames a window showed in the Tracker unasked, and the frames the gate below kept one shut
  trackereditors::watchWindows(a, a.settingsChannel != kNoId && trackereditors::ownsChannelWindow(a) &&
                                      !hostbody::claimed(hostbody::Body::ChannelSettings));
  routePluginWindows(a);  // installed plugins open as themselves
  // J-195: the free-track route asked for last frame (run before the window
  // takes its pointers into the song, which the route changes).
  if (const ObjectId r = std::exchange(pendingFreeRoute(a), kNoId); r != kNoId && r == a.settingsChannel) chanroute::routeToFree(a, r);
  stripDev().open = false;
  // 0.7.8: a sampler's settings shown in the Audio clip window close with the channel settings
  // (another channel's settings asked for, or closed by any path): the window closes too.
  if (gClipWindowChannel != kNoId && a.settingsChannel != gClipWindowChannel) {
    clipeditor::closeChannel(a, gClipWindowChannel);
    gClipWindowChannel = kNoId;
  }
  const Song& s = a.doc.song();
  const Channel* c = a.settingsChannel == kNoId ? nullptr : s.channel(a.settingsChannel);
  if (!c) {
    a.settingsChannel = kNoId;
    gClipWindowChannel = kNoId;
    stripState(a).open = false;  // closed: the strip is hidden when it opens again
    stripDevFrame();             // (dev) "window closed"
    return;
  }
  // K-106 cp22: in the Tracker the lower band hosts the settings; the window opens only from "Open plugin
  // window". A click that opened them in the band (the list, Instrument, Sample, a double-click, the keys)
  // drew this window for a frame or more before the band's Device chain claimed them (it draws first next
  // frame, or later in this one).
  if (trackereditors::ownsChannelWindow(a)) return;
  if (hostbody::claimed(hostbody::Body::ChannelSettings)) return;  // K-112: a layout part draws it in its own frame
  // 0.7.8: a sampler channel's settings live in the Audio clip window (its Sample, Playback,
  // Envelope, Sample FX and Channel tabs), with or without a clip of it: the window opens there,
  // and the channel's settings count as open while it shows the channel (closed with it).
  {
    ObjectId& redirected = gClipWindowChannel;
    if (clipeditor::takesChannel(a, c->id)) {
      const ObjectId id = c->id;
      if (redirected != id) {
        redirected = id;
        stripState(a).open = false;
        clipeditor::openChannel(a, id, a.channelTab == 1 ? clipwin::TabChannel : clipwin::TabPlayback);
      } else if (!clipeditor::showsChannel(a, id)) {  // the window closed, or shows another channel now
        redirected = kNoId;
        a.settingsChannel = kNoId;
      }
      return;
    }
    redirected = kNoId;
  }
  const PluginInfo* info = findPlugin(c->plugin.type);
  std::string title = ui::pluginWindowTitle(c->plugin.type, c->name + "###channelsettings");  // K-450: its icon before the name
  bool open = true;
  stripOpened(a, c->id);  // opened (or another channel): the strip starts hidden
  // Wide instrument editors (PluginInfo::editorWidth) widen the window.
  // (also a built-in type this version does not offer, e.g. a held plugin: its placeholder, never the Layer editor)
  const bool missingHosted = !info && (isHostedType(c->plugin.type) || (!c->plugin.type.empty() && !c->isLayer()));
  float editorW = info && info->editorWidth > 0 ? info->editorWidth : 600.0f;
  if (info && isHostedType(info->type)) editorW = hostedui::dockedWidth(a, PluginTarget{c->id, -1}, editorW);  // 0.7.8: its own interface inside
  if (!info && !missingHosted) editorW = layerui::editorWidth();  // K-169: an instrument-less channel is a layer: the layer editor
  float editorMinW = info ? info->editorMinWidth : 0.0f;
  // K-467: in the Tracker layout the Tracker Sampler keeps its classic editor at its classic width.
  if (info && info->type == "gl.tracker" && layoutui::active() == layout::Preset::Tracker) editorW = 860.0f, editorMinW = 660.0f;
  if (editorMinW > 0) {  // J-151: reflowing editors follow a narrower main window (J-158: as far as they fit)
    const ImVec2 area = ui::EditorArea();
    editorW = place::fitEditor(editorW, editorMinW, 24.0f + ImGui::GetStyle().ScrollbarSize, area.x, area.y).content;
  }
  editorW = std::floor(editorW);
  const float winW = std::max(624.0f, editorW + 24.0f);
  // K-147: the channel's own rows and the note processors need kChannelMinW at least (K-210b: at the
  // interface size; the zoomed region holds the editor alone).
  constexpr float kChannelMinW = 600.0f;
  // 0.7.8: the zoomed region is the editor's own width, so an editor narrower than the rows sits in
  // the middle of the window (it sat at the left of a region as wide as the rows, the room all at
  // its right).
  const float regionW = editorW;
  {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 at(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.42f);
    ImGui::SetNextWindowPos(at, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (devPlaceFrames > 0) {  // (dev) plugwin at <x> <y>: the top-left corner held there for a few frames
      ImGui::SetNextWindowPos(devPlace, ImGuiCond_Always);
      --devPlaceFrames;
    }
  }
  // K-19: the window's own size on top of the interface scale (installed plugins keep theirs).
  const bool zoomable = (!info && !missingHosted) || (info && !isHostedType(info->type));
  // K-210b: only the editor itself zooms; the channel's own rows above and below it (kChannelMinW wide) keep the interface size
  edzoomui::prepare(a, "channelsettings", info ? info->type : (missingHosted ? c->plugin.type : std::string("(layer)")), zoomable ? regionW : winW, zoomable, kChannelMinW);
  // K-79: the performance preset docks the channel settings in its bottom panel (they scroll there).
  // K-199: a Game mode session shows one window: built-in editors dock with the main view there.
  const bool gameDock = zoomable && gamepadui::dockPlugins(a);
  if (gameDock) gamepadui::nextPluginWindowDocked(a);
  const int fitFlags =  // J-158: capped to the work area, the rest scrolls
      gameDock ? 0 : zoomable ? edzoomui::nextWindowSize("channelsettings") : ui::NextFloatingWindowSize(winW);
  viewports::openAttached(title.c_str());  // opens inside the main window, never popped out by itself
  // K-112b: the title bar's underline (drawn by Begin from the frame outline) stays as in every layout
  bool vis = false;
  {
    const layoutui::BaseBorderScope border;
    // K-537: never folds to its title bar (a double-click did, and layout.ini kept every channel's settings folded)
    vis = ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse | (gameDock ? ImGuiWindowFlags_HorizontalScrollbar : (ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | fitFlags)));
  }
  ui::KeepWindowInViewport();
  ui::MarkDetachable();  // J-114: pops out / docks back like the panels
  ui::drawPluginWindowTitleIcon(c->plugin.type);  // K-450: also on its tab when docked behind another
  if (!vis) {
    ImGui::End();
    if (!open) a.settingsChannel = kNoId;
    return;
  }
  {
    gsf::live::Scope gsfCs("channelSettings", "#channel:" + std::to_string(c->id));  // K-482 H1: channelSettings[#channel:id]/…
    drawChannelSettingsBody(a, c->id, BodyFrame{editorW, true, ""});
  }
  if (ImU32 fc = 0; const float fl = collabui::flash(a, collabchat::pluginFlashKey(c->id, -1), &fc)) {
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    ImGui::GetForegroundDrawList()->AddRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), theme::withAlpha(fc, 0.90f * fl), theme::radius(), 0, 3.0f);
  }
  ImGui::End();
  if (!open) a.settingsChannel = kNoId;
}

}  // namespace gl
