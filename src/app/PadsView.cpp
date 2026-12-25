// Gridline - K-100: the Pads window as a live performance view (design A). See PadsView.h.
#include "../core/ClipLock.h"
#include "PadsView.h"
#include "SessionRecord.h"
#include "ClipLockUi.h"
#include "../packs/edison/edison.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/Arrangements.h"
#include "../core/AudioBuffer.h"
#include "../core/I18n.h"
#include "../core/Macros.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/Perform.h"
#include "../core/TrackModes.h"
#include "../core/WavWriter.h"
#include "../engine/Sample.h"
#include "App.h"
#include "AudioRecordUi.h"
#include "LayoutPresets.h"
#include "ClipGridView.h"
#include "DevSignal.h"
#include "TransportShared.h"
#include "MidiUi.h"
#include "PixelGrid.h"
#include "PluginUI.h"
#include "ButtonFace.h"
#include "Theme.h"
#include "Widgets.h"
#include "Windows.h"
#include "../core/ClampSafe.h"

namespace gl::padsview {

using theme::pal;

namespace {

// K-545b: a crossfader curve's name as shown (perform::xfadeCurveName is the English name, in core/Perform.cpp,
// which the extractor does not read): "Smooth" with its sense.
const char* curveText(int curve) {
  const char* n = perform::xfadeCurveName(curve);
  return i18n::tr(std::strcmp(n, "Smooth") == 0 ? C_("curve shape", "Smooth") : n);
}

// ------------------------------------------------------------------ state (the person's own) ----

struct Ring {
  int t = 0, k = 0;  // first track column and scene row
  int size = 8;      // 8 x 8 (4: 4 x 4)
} gRing;

struct LayerRec {
  bool on = false;
  bool audio = false;
  ObjectId clip = kNoId;
  ObjectId into = kNoId;    // K-581: over a locked clip: the clip its passes go into (made by the first one)
  bool launchInto = false;  // it starts with the loop's next round
  int track = -1;
  Tick len = 0;
  long pass = -1;           // passes heard since the record started (counts the loop wrapping round)
  double lastContent = 0;   // where in the clip the last look was, and the audio played by then (countPasses)
  double lastSample = 0;
  bool started = false;     // the clip played under the record at least once
  std::map<ObjectId, std::vector<Note>> notes;               // this pass's notes (clip ticks)
  std::map<std::pair<ObjectId, int>, std::pair<double, int>> held;  // (channel, pitch): start, velocity
  bool takePending = false;  // audio: the Session audio record ran for this layer
  double punchFrom = 0;
} gRec;

// The clip the passes land in: the one recorded over, or on a locked track the first pass's clip (kNoId: not made yet).
ObjectId recTarget(const Song& s) {
  if (!cliplock::locked(s, gRec.clip)) return gRec.clip;
  return s.clip(gRec.into) && !cliplock::locked(s, gRec.into) ? gRec.into : kNoId;
}
// Recording over a locked clip, and no pass has made its own clip yet.
bool recElsewhere(const Song& s, ObjectId clip) { return gRec.on && clip == gRec.clip && recTarget(s) == kNoId; }
// Track and scene the pass being recorded goes to (-1: none).
std::pair<int, int> recPlace(const Song& s) {
  const Clip* c = gRec.on ? s.clip(gRec.clip) : nullptr;
  if (!c) return {-1, -1};
  if (const Clip* in = s.clip(recTarget(s))) return {in->track, trackmodes::sceneOf(s, in->start)};
  return {cliplock::freeTrack(s, c->track, c->start, c->start + std::max<Tick>(1, s.clipLength(*c))), trackmodes::sceneOf(s, c->start)};
}
std::pair<int, int> gRecMark = {-1, -1};  // where the grid last drew the record mark
bool recOf(ObjectId clip) { return gRec.on && clip != kNoId && (clip == gRec.clip || clip == gRec.into); }

ObjectId gHeld = kNoId;  // a pressed pad (Gate pads stop on release)
ObjectId gHover = kNoId;
double gHoverSince = 0;
bool gRingShown = false;  // the pointer is over the grid this frame

// Dev targets: the controls drawn last frame.
struct DevTarget {
  ImVec2 a, b;
  int frame = -1;
};
std::map<std::string, DevTarget>& targets() {
  static std::map<std::string, DevTarget> m;
  return m;
}
void target(const std::string& name, ImVec2 a, ImVec2 b) { targets()[name] = {a, b, ImGui::GetFrameCount()}; }
void targetItem(const std::string& name) { target(name, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); }

// ------------------------------------------------------------------ model helpers ----

// The track's place among the grid's columns (the ring counts columns), -1 when it has none.
int colIndexOf(const App& a, int t) {
  const std::vector<int> cols = livelook::surface::columns(a);
  for (size_t i = 0; i < cols.size(); ++i)
    if (cols[i] == t) return static_cast<int>(i);
  return -1;
}

std::string clipName(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Pattern) {
    if (const Pattern* p = s.pattern(c.pattern)) return p->name;
  } else if (c.kind == ClipKind::Audio) {
    if (const Channel* ch = s.channel(c.source)) return ch->name;
  } else if (const AutomationClip* au = s.automation(c.source)) {
    return au->name;
  }
  return {};
}

Rgb clipColor(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Pattern) {
    if (const Pattern* p = s.pattern(c.pattern)) return p->color;
  } else if (c.kind == ClipKind::Audio) {
    if (const Channel* ch = s.channel(c.source)) return ch->color;
  } else if (const AutomationClip* au = s.automation(c.source)) {
    return au->color;
  }
  return 0x50565E;
}

std::string sceneName(const Song& s, int k) {
  if (k >= 0 && static_cast<size_t>(k) < s.live.scenes.size() && !s.live.scenes[static_cast<size_t>(k)].name.empty())
    return s.live.scenes[static_cast<size_t>(k)].name;
  return std::string(i18n::tr("Scene")) + " " + std::to_string(k + 1);
}

void selectClip(App& a, const Clip& c) {
  a.playlist.selected = {c.id};
  a.playlist.trackSel = {c.track};
  if (c.kind == ClipKind::Pattern) {
    a.selectPattern(c.pattern);
    if (const Channel* ch = trackmodes::linkedChannel(a.doc.song(), c.track)) a.selectChannel(ch->id);
  } else if (c.kind == ClipKind::Audio && a.doc.song().channel(c.source)) {
    a.selectChannel(c.source);
  }
}

void launchClip(App& a, ObjectId id) { livelook::surface::launchClip(a, id); }
void launchScene(App& a, int k) { livelook::surface::launchScene(a, k); }
void stopTrack(App& a, int t) { a.engine.stopLiveTrack(t); }
void stopAll(App& a) { a.engine.stopAllLive(); }

// The slot pressed: a clip launches (and is selected), an empty slot with a stop button stops its track.
void pressSlot(App& a, int t, int k, bool select) {
  const ObjectId id = livelook::surface::slotClip(a, t, k);
  if (id == kNoId) {
    if (trackmodes::hasStopButton(a.doc.song(), t, k)) stopTrack(a, t);
    return;
  }
  launchClip(a, id);
  gHeld = id;
  if (select)
    if (const Clip* c = a.doc.song().clip(id)) selectClip(a, *c);
}

void releasePad(App& a) {
  if (gHeld != kNoId && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    a.engine.releaseClip(gHeld);
    gHeld = kNoId;
  }
}

// What plays and what waits (the rail's Next card): first line, second line, and how far the wait has got.
struct NextInfo {
  std::string playing, waits;
  double barsLeft = -1;
  float frac = 0;
};
NextInfo nextInfo(const App& a) {
  const Song& s = a.doc.song();
  NextInfo n;
  const int nT = std::min<int>(static_cast<int>(s.tracks.size()), kMaxPlaylistTracks);
  int playingScene = a.engine.liveScene();
  int waitScene = -1;
  Tick waitGrid = 0;
  int waitTrack = -1;
  for (int t = 0; t < nT; ++t) {
    const ObjectId q = a.engine.liveQueued(t);
    if (q == kNoId) continue;
    if (const Clip* c = s.clip(q)) {
      waitScene = trackmodes::sceneOf(s, c->start);
      waitTrack = t;
      waitGrid = launchGridTicks(s, c->launchSet.quant >= 0 ? static_cast<LaunchGrid>(c->launchSet.quant) : s.tracks[static_cast<size_t>(t)].launch,
                                 s.clipLength(*c));
      break;
    }
  }
  // The scene playing is the one whose pads sound: the engine's last launched scene only when its pads are
  // among those sounding (a scene launched on the grid is the last launched while it still waits for its
  // launch point: the rail said "Scene 3 playing" while scene 1's row played), else the scene most of the
  // sounding pads belong to (the first such on a tie).
  const int launched = playingScene;
  playingScene = -1;
  bool any = false;
  std::vector<std::pair<int, int>> sounding;  // scene, pads
  for (int t = 0; t < nT; ++t) {
    const Clip* c = s.clip(a.engine.liveActive(t));
    if (!c) continue;
    any = true;
    const int k = trackmodes::sceneOf(s, c->start);
    if (k < 0) continue;
    bool seen = false;
    for (auto& [sk, n] : sounding)
      if (sk == k) ++n, seen = true;
    if (!seen) sounding.push_back({k, 1});
  }
  int most = 0;
  for (const auto& [sk, n] : sounding) {
    if (sk == launched) {
      playingScene = launched;
      break;
    }
    if (n > most) most = n, playingScene = sk;
  }
  if (any && playingScene >= 0) n.playing = sceneName(s, playingScene);
  if (waitScene >= 0) n.waits = sceneName(s, waitScene);
  if (waitTrack >= 0 && waitGrid > 0 && a.engine.playing()) {
    const double pos = a.engine.position();
    const double g = static_cast<double>(waitGrid);
    const double into = std::fmod(std::max(0.0, pos), g);
    n.frac = static_cast<float>(into / g);
    n.barsLeft = (g - into) / static_cast<double>(std::max<Tick>(1, s.barTicks()));
  }
  return n;
}

// ------------------------------------------------------------------ drawing helpers ----


// A plain button of the view: a raised face, its label, an optional lamp at the left (lit: `lamp`).
bool button(App& a, const char* id, const char* label, ImVec2 p0, ImVec2 p1, bool on, ImU32 lamp, const char* hint, bool enabled = true) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p0);
  ImGui::BeginDisabled(!enabled);
  const bool click = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  ImGui::EndDisabled();
  const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled), held = ImGui::IsItemActive();
  // K-628: the shared button face
  const theme::FaceLook look = ui::face::button(dl, p0, p1, theme::radius(), on && !lamp, hov, held, !enabled, 0, "pads.button");
  float tx = p0.x + theme::kS2;
  const float fs = ImGui::GetFontSize();
  if (lamp) {
    const float cy = std::round((p0.y + p1.y) * 0.5f);
    dl->AddCircleFilled(ImVec2(p0.x + theme::kS2 + 3, cy), 3.5f, on ? lamp : theme::withAlpha(P.textFaint, 0.6f), 12);
    tx += 12;
  }
  const float tw = a.fontRegular->CalcTextSizeA(fs, FLT_MAX, 0, label).x;
  if (!lamp) tx = std::round(std::max(tx, (p0.x + p1.x - tw) * 0.5f));
  theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(tx, std::round((p0.y + p1.y - fs) * 0.5f)), p1.x - tx - 4, look.text, label);
  if (hint) ui::Hint(hint);
  return click && enabled;
}

float labelW(App& a, const char* s) { return std::ceil(a.fontRegular->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0, s).x); }

// A section heading of the rail; returns the y below it.
float heading(App& a, ImDrawList* dl, ImVec2 p, float w, const char* text, const char* right = nullptr) {
  const auto& P = pal();
  const float fs = ImGui::GetFontSize();
  dl->AddText(a.fontRegular, fs, p, P.textDim, text);
  if (right) {
    const float rw = labelW(a, right);
    dl->AddText(a.fontRegular, fs, ImVec2(p.x + w - rw, p.y), P.textDim, right);
  }
  return p.y + fs + theme::kS2;
}

void rule(ImDrawList* dl, float x0, float x1, float y) { dl->AddLine(ImVec2(x0, y + 0.5f), ImVec2(x1, y + 0.5f), pal().line); }

// The crossfader's face (Widgets' horizontal fader): a thin track, the middle mark and a square cap.
void xfadeFace(ImDrawList* dl, ImVec2 p, ImVec2 size, float norm, float /*defNorm*/, bool hov, bool act) {
  const auto& P = pal();
  const float cy = std::round(p.y + size.y * 0.5f);
  const float x0 = p.x + 6, x1 = p.x + size.x - 6;
  dl->AddRectFilled(ImVec2(x0, cy - 1.5f), ImVec2(x1, cy + 1.5f), P.field, 1.5f);
  const float mid = std::round((x0 + x1) * 0.5f);
  dl->AddLine(ImVec2(mid, cy - 6), ImVec2(mid, cy + 6), P.textFaint);
  const float cx = std::round(x0 + (x1 - x0) * std::clamp(norm, 0.0f, 1.0f));
  const ImU32 cap = act ? P.hot : hov ? P.text : P.textDim;
  dl->AddRectFilled(ImVec2(cx - 7, cy - 8), ImVec2(cx + 7, cy + 8), theme::mix(P.surface600, cap, 0.35f), theme::radiusSm());
  dl->AddRect(ImVec2(cx - 7, cy - 8), ImVec2(cx + 7, cy + 8), cap, theme::radiusSm());
}

// ------------------------------------------------------------------ the rail ----

void layerSection(App& a, ImDrawList* dl, ImVec2 p, float w, float& y, float bottom);

// Next, Crossfader, Macros, Loop layers; from p (top left), w wide. Returns the bottom.
float drawRail(App& a, ImVec2 p, float w, const char* title, float bottom) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = ImGui::GetFontSize();
  float y = p.y;
  if (title) {
    dl->AddText(a.fontBold ? a.fontBold : a.fontRegular, fs + 1, ImVec2(p.x, y), P.text, title);
    y += fs + theme::kS4;
  }
  // Next: what plays, what waits and how long until it starts.
  {
    y = heading(a, dl, ImVec2(p.x, y), w, i18n::tr("Next"));
    const NextInfo n = nextInfo(a);
    ImFont* bold = a.fontBold ? a.fontBold : a.fontRegular;
    if (!n.playing.empty()) {
      const float nw = std::min(w * 0.7f, std::ceil(bold->CalcTextSizeA(fs, FLT_MAX, 0, n.playing.c_str()).x));
      theme::textEllipsis(dl, bold, fs, ImVec2(p.x, y), w * 0.7f, P.text, n.playing.c_str());
      dl->AddText(a.fontRegular, fs, ImVec2(p.x + nw + 4, y), P.textDim, i18n::tr("playing"));
    } else {
      dl->AddText(a.fontRegular, fs, ImVec2(p.x, y), P.textFaint, i18n::tr("Nothing launched"));
    }
    y += fs + 4;
    if (!n.waits.empty()) {
      const std::string line = n.waits + " " + i18n::tr("waits");
      theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(p.x, y), w * 0.62f, P.text, line.c_str());
      if (n.barsLeft >= 0) {
        char b[32];
        std::snprintf(b, sizeof b, "%.1f %s", n.barsLeft, n.barsLeft < 1.05 && n.barsLeft > 0.95 ? i18n::tr("bar") : i18n::tr("bars"));
        const float bw = a.fontMono->CalcTextSizeA(fs, FLT_MAX, 0, b).x;
        dl->AddText(a.fontMono, fs, ImVec2(p.x + w - bw, y), P.hot, b);
      }
    } else {
      dl->AddText(a.fontRegular, fs, ImVec2(p.x, y), P.textFaint, i18n::tr("Nothing waits"));
    }
    y += fs + 6;
    dl->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + w, y + 3), P.field, 1.5f);
    if (!n.waits.empty()) dl->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + std::max(3.0f, w * n.frac), y + 3), P.hot, 1.5f);
    target("pads.next", ImVec2(p.x, y - 2 * fs - 10), ImVec2(p.x + w, y + 3));
    y += 3 + theme::kS4;
  }
  rule(dl, p.x, p.x + w, y);
  y += theme::kS3;
  // Crossfader: the song parameter, its curve and the A / B ends.
  {
    const int curve = std::clamp<int>(s.perform.xfadeCurve, 0, perform::kXfadeCurves - 1);
    const float hy = y;
    y = heading(a, dl, ImVec2(p.x, y), w, i18n::tr("Crossfader"));
    const char* cn = curveText(curve);
    const float cw = labelW(a, cn);
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - cw - 4, hy - 2));
    if (ImGui::InvisibleButton("##xfcurve", ImVec2(cw + 4, fs + 4))) ImGui::OpenPopup("##xfcurvepop");
    const bool ch = ImGui::IsItemHovered();
    dl->AddText(a.fontRegular, fs, ImVec2(p.x + w - cw, hy), ch ? P.text : P.textDim, cn);
    ui::Hint("The crossfader's curve: Smooth keeps the level even across the middle, Sharp cut keeps both sides full until the far end, Linear is straight");
    targetItem("pads.xfcurve");
    if (ImGui::BeginPopup("##xfcurvepop")) {
      for (int c = 0; c < perform::kXfadeCurves; ++c)
        if (ImGui::MenuItem(curveText(c), nullptr, c == curve)) perform::setXfadeCurve(a.doc, c);
      ImGui::EndPopup();
    }
    const float ah = fs + 4;
    ImFont* bold = a.fontBold ? a.fontBold : a.fontRegular;
    dl->AddText(bold, fs, ImVec2(p.x, y + 2), P.text, "A");
    const float bw = bold->CalcTextSizeA(fs, FLT_MAX, 0, "B").x;
    dl->AddText(bold, fs, ImVec2(p.x + w - bw, y + 2), P.text, "B");
    ImGui::SetCursorScreenPos(ImVec2(p.x + 16, y));
    ui::SetNextFaderHorizontal(&xfadeFace);
    ui::ParamFader("##xfade", perform::xfadeParam(), ImVec2(w - 32, ah));
    targetItem("pads.xfade");
    ui::Hint("Crossfader: tracks on side A fade out to the right, tracks on side B fade out to the left (each track's side is under the grid). Right-click: automate, link to a controller");
    y += ah + theme::kS4;
  }
  rule(dl, p.x, p.x + w, y);
  y += theme::kS3;
  // Macros: eight song-wide knobs, each driving the controls linked to it.
  {
    const float hy = y;
    y = heading(a, dl, ImVec2(p.x, y), w, i18n::tr("Macros"));
    const char* ed = i18n::tr("Edit");
    const float ew = labelW(a, ed);
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - ew - 4, hy - 2));
    if (ImGui::InvisibleButton("##macroedit", ImVec2(ew + 4, fs + 4))) ImGui::OpenPopup("##macropop");
    dl->AddText(a.fontRegular, fs, ImVec2(p.x + w - ew, hy), ImGui::IsItemHovered() ? P.text : P.textDim, ed);
    ui::Hint("Name the macros and see (or remove) what each one drives");
    targetItem("pads.macroedit");
    if (ImGui::BeginPopup("##macropop")) {
      static char buf[kPerfMacros][32];
      if (ImGui::IsWindowAppearing())
        for (int k = 0; k < kPerfMacros; ++k) std::snprintf(buf[k], sizeof buf[k], "%s", s.perform.macros[static_cast<size_t>(k)].name.c_str());
      for (int k = 0; k < kPerfMacros; ++k) {
        ImGui::PushID(k);
        ImGui::SetNextItemWidth(160);
        const std::string hint = std::string(i18n::tr("Macro")) + " " + std::to_string(k + 1);
        if (ImGui::InputTextWithHint("##n", hint.c_str(), buf[k], sizeof buf[k], ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit())
          perform::renameMacro(a.doc, k, buf[k]);
        const auto links = perform::macroLinks(s, k);
        for (const ModLink* l : links) {
          const ParamId t{l->owner, l->index};
          ImGui::SameLine();
          ImGui::PushID(static_cast<int>(l->owner * 131 + l->index));
          const std::string nm = paramDisplayName(s, t) + "  \xC3\x97";
          if (ImGui::SmallButton(nm.c_str())) a.later([&a, t] { macro::unlink(a.doc, t); });
          ui::Hint("Removes this link");
          ImGui::PopID();
        }
        if (links.empty()) {
          ImGui::SameLine();
          ImGui::TextDisabled("%s", i18n::tr("drives nothing: right-click any knob, Link to macro"));
        }
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    const int cols = 4;
    const float cellW = std::floor(w / cols);
    const float r = 13.0f;
    const float cellH = r * 2 + fs + theme::kS3;
    for (int k = 0; k < kPerfMacros; ++k) {
      const int row = k / cols, col = k % cols;
      const float cx = p.x + cellW * (static_cast<float>(col) + 0.5f);
      const float cy = y + static_cast<float>(row) * (cellH + theme::kS2);
      ImGui::SetCursorScreenPos(ImVec2(std::round(cx - cellW * 0.5f + 2), cy));
      ImGui::PushID(k);
      const std::string nm = perform::macroName(s, k);
      ImGui::BeginGroup();
      ImGui::SetCursorScreenPos(ImVec2(std::round(cx - r), cy));
      ui::ParamKnob("##pm", perform::macroParam(k), r, nullptr);
      targetItem("pads.macro." + std::to_string(k));
      const size_t nl = perform::macroLinks(s, k).size();
      const std::string hint = nm + ": " + (nl ? i18n::plural(static_cast<long>(nl), "%d control", "%d controls") : std::string(i18n::tr("drives nothing yet"))) +
                               ". " + i18n::tr("Right-click any knob in Gridline, Link to macro, to add one");
      ui::Hint(hint);
      ImGui::EndGroup();
      ImGui::PopID();
      theme::textEllipsis(dl, a.fontRegular, fs - 1, ImVec2(std::round(cx - std::min(cellW - 4, labelW(a, nm.c_str())) * 0.5f), cy + r * 2 + 4), cellW - 4,
                          nl ? P.text : P.textDim, nm.c_str());
    }
    y += 2 * cellH + theme::kS2 + theme::kS3;
  }
  rule(dl, p.x, p.x + w, y);
  y += theme::kS3;
  layerSection(a, dl, p, w, y, bottom);
  return y;
}

// The selected clip's loop layers: Record / Undo layer / Clear / Merge (always in view), then a row per layer (L1 is the clip).
void layerSection(App& a, ImDrawList* dl, ImVec2 p, float w, float& y, float bottom) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const float fs = ImGui::GetFontSize();
  const ObjectId cid = layerClip(a);
  const Clip* c = s.clip(cid);
  std::string right;
  if (c) {
    const int t = c->track;
    right = (t >= 0 ? playlistTrackName(s, static_cast<size_t>(t)) : std::string()) + " \xC2\xB7 " + clipName(s, *c);
    if (recElsewhere(s, cid)) {  // K-581: the track the first pass will go to
      const int to = recPlace(s).first;
      right = to >= 0 ? playlistTrackName(s, static_cast<size_t>(to)) : std::string();
    }
  }
  const float hy = y;
  y = heading(a, dl, ImVec2(p.x, y), w, i18n::tr("Loop layers"));
  if (!right.empty()) {
    const float lw = labelW(a, i18n::tr("Loop layers")) + theme::kS3;
    const float rw = std::min(w - lw, labelW(a, right.c_str()));
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(p.x + w - rw, hy), rw + 1, P.textDim, right.c_str());
  }
  // c080-pads-polish: the section fills the rail down to its foot (a well the layers list in), so the rail has no
  // dead area under it; with no clip chosen the well says what goes there.
  if (!c && bottom <= 0) {
    dl->AddText(a.fontRegular, fs, ImVec2(p.x, y), P.textFaint, i18n::tr("Select a clip of the grid"), nullptr);
    y += fs + theme::kS3;
    return;
  }
  if (!c) {
    const float y1 = std::max(y + 3 * fs + 2 * theme::kS4, bottom);
    dl->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + w, y1), P.dark ? theme::mix(P.surface900, P.ink, 0.15f) : P.surface900, theme::radius());
    const char* l1 = i18n::tr("Select a clip of the grid");
    const char* l2 = i18n::tr("Its loop layers show here: record passes over it while it plays");
    const float tw = std::min(w - 24, labelW(a, l1));
    const ImVec2 bs = a.fontRegular->CalcTextSizeA(fs - 1, FLT_MAX, w - 24, l2);
    const float ty = std::round((y + y1 - fs - 6 - bs.y) * 0.5f);
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(std::round(p.x + (w - tw) * 0.5f), ty), w - 24, P.textDim, l1);
    dl->AddText(a.fontRegular, fs - 1, ImVec2(std::round(p.x + (w - bs.x) * 0.5f), ty + fs + 6), P.textFaint, l2, nullptr, w - 24);
    y = y1;
    return;
  }
  const bool recHere = recOf(cid);
  const float rowH = std::round(fs + 10);
  // Record (or stop) a layer, Undo layer / Clear, Merge: two rows of two equal buttons.
  const bool elsewhere = recElsewhere(s, cid);  // K-581: its own layers are not what is recorded
  const bool full = !elsewhere && perform::layersFull(*c);
  const float gap = theme::kS1, bh = std::round(fs + 12);
  const float bw = std::floor((w - gap) / 2), y2 = y + bh + gap;
  const char* recLabel = recHere ? i18n::tr("Stop") : i18n::tr("Record");
  const bool canRec = recHere || (!full && (c->kind == ClipKind::Pattern || c->kind == ClipKind::Audio));
  const char* recHint = full ? "16 layers: Merge layers first to record more"
                             : recHere ? "Stops recording layers (the pass playing now is left out)"
                                       : "Records a layer on every pass of this clip while it plays (MIDI: the notes you play; audio: the armed input)";
  if (button(a, "##lrec", recLabel, ImVec2(p.x, y), ImVec2(p.x + bw, y + bh), recHere, P.danger, recHint, canRec)) toggleLayerRecord(a, cid);
  if (full && ImGui::IsItemClicked()) a.notify(i18n::tr("This clip has 16 layers: Merge layers to record more"));
  targetItem("pads.rec");
  if (button(a, "##lundo", i18n::tr("Undo layer"), ImVec2(p.x + bw + gap, y), ImVec2(p.x + w, y + bh), false, 0,
             "Removes the newest layer (one undo step)", !elsewhere && !c->layers.empty()))
    perform::undoLayer(a.doc, cid);
  targetItem("pads.undolayer");
  if (button(a, "##lclear", i18n::tr("Clear"), ImVec2(p.x, y2), ImVec2(p.x + bw, y2 + bh), false, 0,
             "Removes every layer of this clip (one undo step)", !elsewhere && !c->layers.empty()))
    perform::clearLayers(a.doc, cid);
  targetItem("pads.clear");
  if (button(a, "##lmerge", i18n::tr("Merge"), ImVec2(p.x + bw + gap, y2), ImVec2(p.x + w, y2 + bh), false, 0,
             c->kind == ClipKind::Audio ? "Merge layers: the audible layers become one recording (one layer), freeing the others"
                                        : "Merge layers: the audible layers' notes join the clip's own (one undo step)",
             !elsewhere && !c->layers.empty()))
    mergeLayers(a, cid);
  targetItem("pads.merge");
  y = y2 + bh + theme::kS3;
  if (full) {
    dl->AddText(a.fontRegular, fs, ImVec2(p.x, y), P.textDim, i18n::tr("16 layers: Merge layers to record more"));
    y += fs + theme::kS2;
  }
  // Rows: the newest first, the recording pass above them, the clip itself (L1) last.
  struct Row {
    int layer;  // -1: the clip, -2: the pass recording now
  };
  std::vector<Row> rows;
  if (recHere) rows.push_back({-2});
  if (!elsewhere) {
    for (int i = static_cast<int>(c->layers.size()) - 1; i >= 0; --i) rows.push_back({i});
    rows.push_back({-1});
  }
  for (const Row& r : rows) {
    const ImVec2 r0(p.x, y), r1(p.x + w, y + rowH);
    dl->AddRectFilled(r0, r1, P.field, theme::radiusSm());
    const float cy = std::round(y + rowH * 0.5f);
    std::string tag, what;
    ImU32 lamp = P.led;
    bool muted = false, solo = false;
    float gain = 1;
    if (r.layer == -2) {
      tag = "L" + std::to_string(elsewhere ? 1 : perform::nextPass(*c) + 1), what = i18n::tr(gRec.started ? "recording" : "waits for the loop");
      lamp = P.danger;
    } else if (r.layer == -1) {
      tag = "L1", what = i18n::tr("base");
    } else {
      const ClipLayer& ly = c->layers[static_cast<size_t>(r.layer)];
      tag = perform::layerLabel(*c, static_cast<size_t>(r.layer));
      what = std::string(i18n::tr("pass")) + " " + std::to_string(ly.pass + 1);
      muted = ly.muted, solo = ly.solo, gain = ly.gain;
      if (!perform::layerAudible(*c, static_cast<size_t>(r.layer))) lamp = theme::withAlpha(P.textFaint, 0.6f), what += muted ? std::string(" \xC2\xB7 ") + i18n::tr("muted") : "";
    }
    dl->AddCircleFilled(ImVec2(p.x + 10, cy), 3.5f, lamp, 12);
    dl->AddText(a.fontMono, fs, ImVec2(p.x + 22, cy - fs * 0.5f), P.text, tag.c_str());
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(p.x + 52, cy - fs * 0.5f), r.layer >= 0 ? w * 0.42f - 52 : w - 60, P.textDim, what.c_str());
    if (r.layer >= 0) {
      ImGui::PushID(r.layer);
      const size_t li = static_cast<size_t>(r.layer);
      // Gain: a thin bar (drag; one undo step per drag), M and S.
      const float bx0 = p.x + std::round(w * 0.46f), bx1 = p.x + w - 2 * (rowH + 2) - 6;
      ImGui::SetCursorScreenPos(ImVec2(bx0, y + 2));
      ImGui::InvisibleButton("##gain", ImVec2(std::max(8.0f, bx1 - bx0), rowH - 4));
      if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
        const float g = std::clamp((ImGui::GetIO().MousePos.x - bx0) / std::max(8.0f, bx1 - bx0) * 2.0f, 0.0f, 2.0f);
        perform::setLayerGain(a.doc, cid, li, g);
      }
      if (ImGui::IsItemDeactivated()) a.doc.endGesture();
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) perform::setLayerGain(a.doc, cid, li, 1.0f), a.doc.endGesture();
      ui::Hint("The layer's level (drag; double-click: back to full). Right-click: mute, solo, remove");
      targetItem("pads.layergain." + std::to_string(r.layer));
      if (ImGui::BeginPopupContextItem("##lymenu")) {
        if (ImGui::MenuItem(i18n::tr("Mute"), nullptr, muted)) perform::setLayerMuted(a.doc, cid, li, !muted);
        if (ImGui::MenuItem(i18n::tr("Solo"), nullptr, solo)) perform::setLayerSolo(a.doc, cid, li, !solo);
        if (ImGui::MenuItem(i18n::tr("Level back to full"))) perform::setLayerGain(a.doc, cid, li, 1.0f), a.doc.endGesture();
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Remove this layer")))
          a.doc.editSong("remove layer", [cid, li](Song& x) { perform::removeLayer(x, cid, li); });
        ImGui::EndPopup();
      }
      const float by = cy - 1.5f;
      dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx1, by + 3), theme::withAlpha(P.ink, 0.25f), 1.5f);
      dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx0 + (bx1 - bx0) * std::clamp(gain * 0.5f, 0.0f, 1.0f), by + 3), muted ? P.textFaint : P.text, 1.5f);
      dl->AddLine(ImVec2(std::round((bx0 + bx1) * 0.5f), by - 2), ImVec2(std::round((bx0 + bx1) * 0.5f), by + 5), P.textFaint);
      const float mx = p.x + w - 2 * (rowH + 2);
      if (button(a, "##m", "M", ImVec2(mx, y + 2), ImVec2(mx + rowH, y + rowH - 2), muted, 0, "Mute this layer"))
        perform::setLayerMuted(a.doc, cid, li, !muted);
      targetItem("pads.layermute." + std::to_string(r.layer));
      if (button(a, "##s", "S", ImVec2(mx + rowH + 2, y + 2), ImVec2(mx + 2 * rowH + 2, y + rowH - 2), solo, 0, "Solo this layer (the clip itself always plays)"))
        perform::setLayerSolo(a.doc, cid, li, !solo);
      ImGui::PopID();
    }
    y += rowH + 3;
  }
}

// ------------------------------------------------------------------ the grid: Clips' clip grid, with the Pads additions ----
// c080-pads-dock (the user: "reuse the stuff from clips layout ... it's same thing"): the slots, scenes, stop row,
// launching, follow actions, selection, slot edits, drags and drops are Clips' own grid (livelook::drawClipGrid).
// The Pads window adds the crossfader side row under the stop row, the controller ring box on hover, the hover
// card, the loop layer items and controller links in the menus, and a double-click that opens the piano roll.

// The hover card: shown after the pointer rests on a clip (calm at rest, detail on point).
void hoverCard(App& a, ImVec2 q0, ImVec2 q1, float maxX) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const Clip* c = s.clip(gHover);
  if (!c || a.now - gHoverSince < 0.45 || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
  const float fs = ImGui::GetFontSize();
  const float w = std::round(fs * 15), lh = fs + 8;
  const int rows = 4;
  const float h = std::round(fs + 14 + lh * rows + 8);
  float x = q1.x + 4;
  if (x + w > maxX) x = q0.x - 4 - w;
  const ImVec2 p0(std::round(x), std::round(q0.y)), p1(p0.x + w, p0.y + h);
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  dl->AddRectFilled(ImVec2(p0.x + 2, p0.y + 3), ImVec2(p1.x + 2, p1.y + 3), theme::withAlpha(0xFF000000, 0.25f), theme::radiusLg());
  dl->AddRectFilled(p0, p1, theme::popupBg(P), theme::radiusLg());
  dl->AddRect(p0, p1, P.lineStrong, theme::radiusLg());
  const int t = c->track;
  const std::string title = (t >= 0 ? playlistTrackName(s, static_cast<size_t>(t)) : std::string()) + " \xC2\xB7 " + clipName(s, *c);
  dl->AddRectFilled(ImVec2(p0.x + 12, p0.y + 12 + fs * 0.5f - 4), ImVec2(p0.x + 20, p0.y + 12 + fs * 0.5f + 4), theme::rgb(clipColor(s, *c)), 1);
  theme::textEllipsis(dl, a.fontBold ? a.fontBold : a.fontRegular, fs, ImVec2(p0.x + 28, p0.y + 10), w - 40, P.text, title.c_str());
  const Tick len = s.clipLength(*c);
  const double bars = static_cast<double>(len) / static_cast<double>(std::max<Tick>(1, s.barTicks()));
  char lb[32];
  std::snprintf(lb, sizeof lb, bars == std::floor(bars) ? "%.0f %s" : "%.2f %s", bars, bars == 1.0 ? i18n::tr("bar") : i18n::tr("bars"));
  std::string layers = std::to_string(c->layers.size());
  int mutedN = 0;
  for (size_t i = 0; i < c->layers.size(); ++i) mutedN += perform::layerAudible(*c, i) ? 0 : 1;
  if (mutedN) layers += " (" + i18n::plural(mutedN, "%d muted", "%d muted") + ")";
  const std::string rowsText[rows][2] = {{i18n::tr("Length"), lb},
                                         {i18n::tr("Launch"), livelook::clipLaunchSummary(a, c->id, false)},
                                         {i18n::tr("Follow"), livelook::clipLaunchSummary(a, c->id, true)},
                                         {i18n::tr("Layers"), layers}};
  for (int i = 0; i < rows; ++i) {
    const float yy = p0.y + fs + 18 + lh * static_cast<float>(i);
    dl->AddText(a.fontRegular, fs - 1, ImVec2(p0.x + 12, yy), P.textDim, rowsText[i][0].c_str());
    theme::textEllipsis(dl, a.fontRegular, fs - 1, ImVec2(p0.x + 12 + fs * 4.6f, yy), w - 24 - fs * 4.6f, P.text, rowsText[i][1].c_str());
  }
}


// The A/B side toggles of a track: two small cells.
void sideCells(App& a, int t, ImVec2 p0, ImVec2 p1) {
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int side = t < static_cast<int>(s.tracks.size()) ? s.tracks[static_cast<size_t>(t)].xfade : 0;
  const float gap = 4, w = std::floor((p1.x - p0.x - gap) * 0.5f);
  for (int k = 1; k <= 2; ++k) {
    const ImVec2 b0(k == 1 ? p0.x : p0.x + w + gap, p0.y), b1(k == 1 ? p0.x + w : p1.x, p1.y);
    ImGui::SetCursorScreenPos(b0);
    ImGui::PushID(t * 4 + k);
    const bool click = ImGui::InvisibleButton("##side", ImVec2(b1.x - b0.x, b1.y - b0.y));
    const bool hov = ImGui::IsItemHovered();
    target("pads.side." + std::to_string(t) + "." + (k == 1 ? "A" : "B"), b0, b1);
    ImGui::PopID();
    const bool on = side == k;
    const theme::FaceLook look = ui::face::button(dl, b0, b1, theme::radiusSm(), on, hov, ImGui::IsItemActive(), false, 0, "pads.side");  // K-628
    const char* l = k == 1 ? "A" : "B";
    const float fs = ImGui::GetFontSize() - 2;
    const float lw = a.fontRegular->CalcTextSizeA(fs, FLT_MAX, 0, l).x;
    dl->AddText(a.fontRegular, fs, ImVec2(std::round((b0.x + b1.x - lw) * 0.5f), std::round((b0.y + b1.y - fs) * 0.5f)), look.text, l);
    if (hov) ui::Hint(k == 1 ? "Crossfader side A: this track fades out as the crossfader moves to B (click again: no side)"
                             : "Crossfader side B: this track fades out as the crossfader moves to A (click again: no side)");
    if (click) perform::setTrackSide(a.doc, t, on ? 0 : k);
  }
}


// The controller ring box over the slots, drawn while the pointer is over the grid.
void ringBox(ImDrawList* dl, ImVec2 a0, ImVec2 a1) {
  const auto& P = pal();
  const ImU32 c = theme::withAlpha(P.hot, 0.85f);
  const float dash = 5, gapL = 4;
  auto line = [&](ImVec2 p, ImVec2 q) {
    const float len = std::hypot(q.x - p.x, q.y - p.y);
    if (len <= 0) return;
    const ImVec2 d((q.x - p.x) / len, (q.y - p.y) / len);
    for (float t = 0; t < len; t += dash + gapL) {
      const float e = std::min(len, t + dash);
      dl->AddLine(ImVec2(p.x + d.x * t, p.y + d.y * t), ImVec2(p.x + d.x * e, p.y + d.y * e), c, 1.0f);
    }
  };
  line(a0, ImVec2(a1.x, a0.y));
  line(ImVec2(a1.x, a0.y), a1);
  line(a1, ImVec2(a0.x, a1.y));
  line(ImVec2(a0.x, a1.y), a0);
}

// A pad's own menu items (after Clips' slot menu): its loop layers, and its controller pad link.
void padItems(App& a, int t, int k) {
  const ObjectId id = livelook::surface::slotClip(a, t, k);
  if (const Clip* c = a.doc.song().clip(id)) {
    const bool rec = recOf(id);
    if (ImGui::MenuItem(rec ? i18n::tr("Stop recording layers") : i18n::tr("Record loop layers"), nullptr, rec, rec || !perform::layersFull(*c))) toggleLayerRecord(a, id);
    if (ImGui::MenuItem(i18n::tr("Undo layer"), nullptr, false, !c->layers.empty())) perform::undoLayer(a.doc, id);
    if (ImGui::MenuItem(i18n::tr("Merge layers"), nullptr, false, !c->layers.empty())) mergeLayers(a, id);
    ImGui::Separator();
  }
  const int rt = colIndexOf(a, t) - gRing.t, rk = k - gRing.k;
  if (rt >= 0 && rt < gRing.size && rk >= 0 && rk < gRing.size)
    actionLinkMenuItems(a, RemoteAction::LaunchRingSlot, static_cast<uint32_t>(rt + 8 * rk));
  else
    ImGui::TextDisabled("%s", i18n::tr("Outside the controller ring (move it to link this pad)"));
}

// Drawn last inside Clips' grid: the dev targets of its cells, the loop layer record mark, the controller
// ring box while the pointer is over the slots, and the hover card.
void gridOverlay(App& a, const livelook::GridView& v) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const int shownRows = std::max(1, std::min(v.rows, std::max(v.nScenes, 8)));
  for (int t : v.cols) {
    for (int k = 0; k < shownRows; ++k) {
      const livelook::GridRect q = v.slot(t, k);
      const std::string id = std::to_string(t) + "." + std::to_string(k);
      target("pads.slot." + id, q.a, q.b);
      target("pads.key." + id, q.a, ImVec2(q.a.x + v.launchW, q.b.y));  // the launch key (a press on the tile's body selects it)
    }
    const livelook::GridRect st = v.stop(t);
    target("pads.stop." + std::to_string(t), st.a, st.b);
  }
  for (int k = 0; k < shownRows; ++k) {
    const livelook::GridRect q = v.scene(k);
    target("pads.scene." + std::to_string(k), q.a, q.b);
  }
  ImGui::PushClipRect(ImVec2(v.clip0.x - 3, v.clip0.y - 3), ImVec2(v.clip1.x + 3, v.clip1.y + 3), true);
  gRecMark = recPlace(s);  // the clip loop layers record into (K-581: over a locked clip, before its first pass: the free slot)
  if (const auto [t, k] = gRecMark; t >= 0) {
    if (std::find(v.cols.begin(), v.cols.end(), t) != v.cols.end() && k >= 0 && k < v.rows) {
      const livelook::GridRect q = v.slot(t, k);
      v.dl->AddCircleFilled(ImVec2(q.b.x - 8, q.a.y + 8), 3.5f, P.danger, 12);
    }
  }
  const ImVec2 m = ImGui::GetIO().MousePos;
  gRingShown = v.hovered && m.x >= v.clip0.x && m.x < v.clip1.x && m.y >= v.clip0.y && m.y < v.clip1.y;
  ObjectId hovered = kNoId;
  ImVec2 hq0, hq1;
  if (gRingShown) {
    for (int t : v.cols)
      for (int k = 0; k < v.nScenes && hovered == kNoId; ++k) {
        const livelook::GridRect q = v.slot(t, k);
        if (m.x >= q.a.x && m.x < q.b.x && m.y >= q.a.y && m.y < q.b.y) hovered = livelook::surface::slotClip(a, t, k), hq0 = q.a, hq1 = q.b;
      }
    const int i0 = gRing.t, i1 = std::min(gRing.t + gRing.size, static_cast<int>(v.cols.size())) - 1;
    const int k0 = std::min(gRing.k, v.rows - 1), k1 = std::min(gRing.k + gRing.size, v.rows) - 1;
    if (i0 <= i1 && k0 <= k1) {
      const livelook::GridRect a0 = v.slot(v.cols[static_cast<size_t>(i0)], k0), a1 = v.slot(v.cols[static_cast<size_t>(i1)], k1);
      ringBox(v.dl, ImVec2(a0.a.x - 2.5f, a0.a.y - 2.5f), ImVec2(a1.b.x + 2.5f, a1.b.y + 2.5f));
      target("pads.ringbox", a0.a, a1.b);
    }
  }
  ImGui::PopClipRect();
  if (hovered == kNoId) {
    gHover = kNoId;
  } else {
    if (gHover != hovered) gHover = hovered, gHoverSince = a.now;
    hoverCard(a, hq0, hq1, ImGui::GetWindowPos().x + ImGui::GetWindowSize().x);
  }
}

// The Pads window's additions to Clips' grid.
livelook::GridExtras gridExtras(App& a) {
  livelook::GridExtras x;
  x.footH = 22;
  x.wholeColumns = true;  // (no half-cut column beside the scenes: its side cells and keys stay whole)
  x.footCell = [&a](int t, ImVec2 q0, ImVec2 q1) { sideCells(a, t, q0, q1); };
  x.footMain = [&a](ImVec2 q0, ImVec2 q1) {
    const auto& P = pal();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(q0, q1, P.surface800, 0.0f);
    const float fs = theme::kFontCaption;
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(q0.x + 8, theme::textTop(a.fontRegular, fs, (q0.y + q1.y) * 0.5f, 0)), q1.x - q0.x - 12, P.textDim,
                        i18n::tr("Fader side"));
    ImGui::SetCursorScreenPos(q0);
    ImGui::InvisibleButton("##sidehint", ImVec2(std::max(1.0f, q1.x - q0.x), std::max(1.0f, q1.y - q0.y)));
    ui::Hint("Each track's crossfader side: A tracks fade out as the crossfader moves to B, B tracks as it moves to A");
  };
  x.slotMenu = [&a](int t, int k) { padItems(a, t, k); };
  x.sceneMenu = [&a](int k) {
    const int rk = k - gRing.k;
    if (rk >= 0 && rk < gRing.size) actionLinkMenuItems(a, RemoteAction::LaunchRingScene, static_cast<uint32_t>(rk));
    else ImGui::TextDisabled("%s", i18n::tr("Outside the controller ring"));
    actionLinkMenuItems(a, RemoteAction::NextScene);
    actionLinkMenuItems(a, RemoteAction::PrevScene);
  };
  x.titleMenu = [&a](int t) {
    const int rt = colIndexOf(a, t) - gRing.t;
    if (rt >= 0 && rt < gRing.size) actionLinkMenuItems(a, RemoteAction::StopRingTrack, static_cast<uint32_t>(rt));
    else ImGui::TextDisabled("%s", i18n::tr("Outside the controller ring"));
  };
  x.clipOpened = [&a](ObjectId id) {  // the clip's notes in the piano roll (a tab beside the Pads in Studio)
    if (const Clip* c = a.doc.song().clip(id)) {
      selectClip(a, *c);
      if (c->kind == ClipKind::Pattern) a.showPiano = true, a.focusWindow = "Piano roll";
    }
  };
  x.overlay = [&a](const livelook::GridView& v) { gridOverlay(a, v); };
  return x;
}

// Clips' grid with the Pads additions, in [p0, p1).
void drawGrid(App& a, ImVec2 p0, ImVec2 p1) {
  ImGui::SetCursorScreenPos(p0);
  ImGui::BeginChild("##padsgrid", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  const livelook::GridExtras x = gridExtras(a);
  livelook::drawClipGrid(a, &x);
  ImGui::EndChild();
}

// The rail in [p0, p1): a panel, scrolled when it is taller than its room. `edge`: its border line's x.
void railPanel(App& a, ImVec2 p0, ImVec2 p1, const char* title, float edge) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p0, p1, P.surface800);
  if (edge > 0) dl->AddLine(ImVec2(edge, p0.y), ImVec2(edge, p1.y), P.line);
  ImGui::SetCursorScreenPos(p0);
  ImGui::BeginChild("##padsrail", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  const float pad = title ? theme::kS4 : theme::kS3;
  const ImVec2 c0 = ImGui::GetCursorScreenPos();
  const float sb = ImGui::GetScrollMaxY() > 0 ? ImGui::GetStyle().ScrollbarSize : 0.0f;
  const float bottom = drawRail(a, ImVec2(c0.x + pad, c0.y + pad), p1.x - p0.x - 2 * pad - sb, title, p1.y - pad);
  ImGui::SetCursorScreenPos(ImVec2(c0.x, bottom));
  ImGui::Dummy(ImVec2(1, pad));
  ImGui::EndChild();
}

// ------------------------------------------------------------------ toolbar ----

void ringMenu(App& a) {
  ImGui::TextDisabled("%s", i18n::tr("Controller ring: the pads a controller reaches"));
  if (ImGui::MenuItem(i18n::tr("8 x 8"), nullptr, gRing.size == 8)) gRing.size = 8;
  if (ImGui::MenuItem(i18n::tr("4 x 4"), nullptr, gRing.size == 4)) gRing.size = 4;
  ImGui::Separator();
  for (RemoteAction act : {RemoteAction::RingUp, RemoteAction::RingDown, RemoteAction::RingLeft, RemoteAction::RingRight, RemoteAction::StopAllClips,
                           RemoteAction::LayerRecord, RemoteAction::LayerUndo, RemoteAction::BackToArrangement})
    actionLinkMenuItems(a, act);
}

// c080-pads-polish: a compact two-segment control drawn as the main-area switch is (one capsule, the chosen segment
// filled), `segW` per segment; returns the index clicked, or -1.
int segPair(App& a, const char* id, ImVec2 p, float segW, float h, int chosen, const char* l0, const char* l1, const char* h0, const char* h1,
            const char* t0, const char* t1) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = ImGui::GetFontSize();
  const float r = std::min(theme::radius() + 1, h * 0.5f), rr = std::max(1.0f, r - 1);
  dl->AddRectFilled(p, ImVec2(p.x + 2 * segW + 4, p.y + h), theme::mix(P.surface900, P.ink, 0.25f), r);
  int clicked = -1;
  ImGui::PushID(id);
  for (int i = 0; i < 2; ++i) {
    const ImVec2 q0(p.x + 2 + segW * static_cast<float>(i), p.y + 2), q1(q0.x + segW, p.y + h - 2);
    ImGui::SetCursorScreenPos(q0);
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("##seg", ImVec2(segW, q1.y - q0.y)) && i != chosen) clicked = i;
    const bool hov = ImGui::IsItemHovered();
    const bool focus = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
    targetItem(i == 0 ? t0 : t1);
    ImGui::PopID();
    if (hov) ui::Hint(i == 0 ? h0 : h1);
    const bool on = i == chosen;
    const ImU32 sel = theme::rgb(0x2F7EDB);
    ImU32 ink = hov ? P.text : P.textDim;
    if (on) dl->AddRectFilled(q0, q1, sel, rr), ink = theme::contrastText(sel);
    else if (hov) dl->AddRectFilled(q0, q1, theme::withAlpha(P.surface600, 0.6f), rr);
    if (focus) dl->AddRect(ImVec2(q0.x - 1, q0.y - 1), ImVec2(q1.x + 1, q1.y + 1), P.accent, rr + 1, 0, 1.5f);
    const char* l = i == 0 ? l0 : l1;
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(std::round(std::max(q0.x + 4, (q0.x + q1.x - labelW(a, l)) * 0.5f)), std::round((q0.y + q1.y - fs) * 0.5f)),
                        segW - 8, ink, l);
  }
  ImGui::PopID();
  return clicked;
}

// The view's bar: one row (c080-pads-polish: never a second one), the Pads view's first; Smooth's main-view button
// is on its control bar, as Clips'. Folded (no room for the rail): Grid | Performance. Then the launch grid, Follow,
// Back to arrangement, Record set and Stop all, the Controller ring at the right end. What does not fit goes,
// from the least used, into a More menu at the right end.
float toolbar(App& a, ImVec2 o, float w, bool folded, bool& perfShown) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = ImGui::GetFontSize();
  const float h = theme::kToolbarH, fh = ImGui::GetFrameHeight();
  const float bh = std::min(h - 8, std::round(fh));
  const float y0 = o.y + std::floor((h - bh) * 0.5f);
  dl->AddRectFilled(o, ImVec2(o.x + w, o.y + h), P.surface900);
  dl->AddLine(ImVec2(o.x, o.y + h - 0.5f), ImVec2(o.x + w, o.y + h - 0.5f), P.line);
  float x = o.x + theme::kS3;
  auto divider = [&]() {
    x += theme::kS2;
    dl->AddLine(ImVec2(x + 0.5f, y0 + 4), ImVec2(x + 0.5f, y0 + bh - 4), P.line);
    x += 1 + theme::kS2;
  };
  if (folded) {
    const float segW = std::max(labelW(a, i18n::tr("Grid")), labelW(a, i18n::tr("Performance"))) + 20;
    const int c = segPair(a, "##gridperf", ImVec2(x, y0), segW, bh, perfShown ? 1 : 0, i18n::tr("Grid"), i18n::tr("Performance"), "The clip grid",
                          "The crossfader, the performance macros and the loop layers", "pads.smgrid", "pads.smperf");
    if (c >= 0) perfShown = c == 1;
    x += 2 * segW + 4;
    divider();
  }
  // What the row holds, in order; what does not fit folds into More (the ring first, Stop all last).
  auto bw = [&](const char* l, bool lamp) { return labelW(a, l) + 2 * theme::kS2 + (lamp ? 12.0f : 0.0f); };
  const char* lLaunch = i18n::tr("Launch");
  const float fw = 72, launchW = labelW(a, lLaunch) + theme::kS2 + fw;
  enum Item { Follow, Back, RecSet, StopAll, Ring, kItems };
  const char* labels[kItems] = {i18n::tr("Follow"), i18n::tr("Back to arrangement"), i18n::tr("Record set"), i18n::tr("Stop all"), i18n::tr("Controller ring")};
  const bool lamps[kItems] = {true, false, true, false, false};
  float iw[kItems];
  for (int i = 0; i < kItems; ++i) iw[i] = bw(labels[i], lamps[i]);
  bool shown[kItems] = {true, true, true, true, true};
  const float moreW = bh + 4, right = o.x + w - theme::kS3;
  auto need = [&](bool more) {
    float n = launchW + theme::kS2;
    for (int i = 0; i < kItems; ++i)
      if (shown[i]) n += iw[i] + (i == Ring ? theme::kS3 : theme::kS1);
    return n + (more ? moreW + theme::kS1 : 0.0f);
  };
  bool more = true;  // K-489: always there: it also holds Remove the clip grid
  for (int drop : {Ring, Back, RecSet, Follow, StopAll}) {
    if (x + need(more) <= right) break;
    shown[drop] = false;
    more = true;
  }
  const bool launchShown = x + need(more) <= right;
  if (!launchShown) more = true;
  // Launch quantisation (every track, as the control bar's): a dark field.
  const LaunchGrid g0 = s.tracks.empty() ? LaunchGrid::FourBeats : s.tracks[0].launch;
  bool same = true;
  for (const PlaylistTrack& t : s.tracks) same = same && t.launch == g0;
  if (launchShown) {
    dl->AddText(a.fontRegular, fs, ImVec2(x, std::round(y0 + (bh - fs) * 0.5f)), P.textDim, lLaunch);
    x += labelW(a, lLaunch) + theme::kS2;
    const char* gl = same ? livelook::gridName(g0) : i18n::tr("Mixed");
    ImGui::SetCursorScreenPos(ImVec2(x, y0));
    if (ImGui::InvisibleButton("##quant", ImVec2(fw, bh))) ImGui::OpenPopup("##quantpop");
    const bool hov = ImGui::IsItemHovered();
    targetItem("pads.quant");
    dl->AddRectFilled(ImVec2(x, y0), ImVec2(x + fw, y0 + bh), P.field, theme::radiusSm());
    dl->AddRect(ImVec2(x, y0), ImVec2(x + fw, y0 + bh), hov ? P.lineStrong : P.line, theme::radiusSm());
    dl->AddText(a.fontMono, fs, ImVec2(x + 8, std::round(y0 + (bh - fs) * 0.5f)), P.text, gl);
    ui::Hint("Launch quantisation: where a launched clip starts (every track; a clip can have its own)");
    ImGui::SetNextWindowPos(ImVec2(x, y0 + bh + 2));
    if (ImGui::BeginPopup("##quantpop")) {
      LaunchGrid g = g0;
      if (livelook::gridItems(same ? g0 : LaunchGrid::Count, g, false))
        a.doc.editSong("change launch grid", [g](Song& x2) {
          for (PlaylistTrack& t : x2.tracks) t.launch = g;
        });
      ImGui::EndPopup();
    }
    x += fw + theme::kS2;
  }
  if (shown[Follow]) {
    const bool on = a.engine.followActions();
    if (button(a, "##follow", labels[Follow], ImVec2(x, y0), ImVec2(x + iw[Follow], y0 + bh), on, P.led, "Follow actions on for every clip and scene (off: none of them runs)")) {
      a.engine.setFollowActions(!on);
      a.settings.set("clips.followActions", !on);
    }
    targetItem("pads.follow");
    x += iw[Follow] + theme::kS1;
  }
  if (shown[Back]) {
    const bool any = a.engine.anyArrangementOverridden();
    if (button(a, "##back", labels[Back], ImVec2(x, y0), ImVec2(x + iw[Back], y0 + bh), any, 0, "Stops the launched clips and gives every track back to the song", true))
      livelook::backToArrangement(a);
    targetItem("pads.back");
    if (ImGui::BeginPopupContextItem("##backmenu")) {
      actionLinkMenuItems(a, RemoteAction::BackToArrangement);
      ImGui::EndPopup();
    }
    x += iw[Back] + theme::kS1;
  }
  if (shown[RecSet]) {
    if (button(a, "##recset", labels[RecSet], ImVec2(x, y0), ImVec2(x + iw[RecSet], y0 + bh), a.recordArmed, P.danger,
               "Record set: what you launch is written into the song as you play it (when you stop)"))
      livelook::toggleArrangementRecord(a);
    targetItem("pads.recset");
    if (ImGui::BeginPopupContextItem("##recmenu")) {
      actionLinkMenuItems(a, RemoteAction::Record);
      ImGui::EndPopup();
    }
    x += iw[RecSet] + theme::kS1;
  }
  if (shown[StopAll]) {
    if (button(a, "##stopall", labels[StopAll], ImVec2(x, y0), ImVec2(x + iw[StopAll], y0 + bh), false, 0, "Stops every track at its launch grid (right-click: link a controller)"))
      stopAll(a);
    targetItem("pads.stopall");
    if (ImGui::BeginPopupContextItem("##stopmenu")) {
      actionLinkMenuItems(a, RemoteAction::StopAllClips);
      ImGui::EndPopup();
    }
    x += iw[StopAll] + theme::kS1;
  }
  float rx = right;
  if (more) {  // the folded controls, in a menu at the right end
    rx -= moreW;
    if (button(a, "##padsmore", "", ImVec2(rx, y0), ImVec2(rx + moreW, y0 + bh), ImGui::IsPopupOpen("##padsmorepop"), 0,
               "More: the controls the bar has no room for"))
      ImGui::OpenPopup("##padsmorepop");
    ui::drawIcon(dl, ui::Icon::More, ImVec2(std::round(rx + moreW * 0.5f), std::round(y0 + bh * 0.5f)), 14, P.textDim);
    targetItem("pads.more");
    ImGui::SetNextWindowPos(ImVec2(rx + moreW, y0 + bh + 2), ImGuiCond_Always, ImVec2(1, 0));
    if (ImGui::BeginPopup("##padsmorepop")) {
      if (!launchShown && ImGui::BeginMenu(i18n::tr("Launch"))) {
        LaunchGrid g = g0;
        if (livelook::gridItems(same ? g0 : LaunchGrid::Count, g, false))
          a.doc.editSong("change launch grid", [g](Song& x2) {
            for (PlaylistTrack& t : x2.tracks) t.launch = g;
          });
        ImGui::EndMenu();
      }
      if (!shown[Follow] && ImGui::MenuItem(i18n::tr("Follow actions"), nullptr, a.engine.followActions())) {
        const bool on = a.engine.followActions();
        a.engine.setFollowActions(!on);
        a.settings.set("clips.followActions", !on);
      }
      if (!shown[Back] && ImGui::MenuItem(labels[Back], nullptr, false, a.engine.anyArrangementOverridden())) livelook::backToArrangement(a);
      if (!shown[RecSet] && ImGui::MenuItem(labels[RecSet], nullptr, a.recordArmed)) livelook::toggleArrangementRecord(a);
      if (!shown[StopAll] && ImGui::MenuItem(labels[StopAll])) stopAll(a);
      if (!shown[Ring]) {
        ImGui::Separator();
        if (ImGui::BeginMenu(labels[Ring])) {
          ringMenu(a);
          ImGui::EndMenu();
        }
      }
      bool folded = !launchShown;
      for (int i = 0; i < kItems; ++i) folded = folded || !shown[i];
      if (folded) ImGui::Separator();  // (after the folded controls)
      removeGridMenuItem(a);
      ImGui::EndPopup();
    }
    rx -= theme::kS1;
  }
  if (shown[Ring]) {
    const float x0 = std::max(x + theme::kS2, rx - iw[Ring]);
    if (button(a, "##ring", labels[Ring], ImVec2(x0, y0), ImVec2(x0 + iw[Ring], y0 + bh), false, 0,
               "The controller ring: the 8 x 8 pads a controller's pads reach (shown on the grid while you point at it). Its size, and links to move it"))
      ImGui::OpenPopup("##ringpop");
    targetItem("pads.ring");
    if (ImGui::BeginPopup("##ringpop")) {
      ringMenu(a);
      ImGui::EndPopup();
    }
  }
  return h;
}

// ------------------------------------------------------------------ empty state ----

void emptyState(App& a, ImVec2 p0, ImVec2 p1) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = ImGui::GetFontSize();
  const char* title = i18n::tr("No clip grid yet");
  const char* body = i18n::tr("Make one from the song: each part of the song becomes a scene of pads. The song itself stays as it is.");
  const float w = std::min(460.0f, p1.x - p0.x - 32);
  const float cx = (p0.x + p1.x) * 0.5f, top = std::round(p0.y + std::max(24.0f, (p1.y - p0.y) * 0.3f));
  ImFont* bold = a.fontBold ? a.fontBold : a.fontRegular;
  const float tw = bold->CalcTextSizeA(fs + 2, FLT_MAX, 0, title).x;
  dl->AddText(bold, fs + 2, ImVec2(std::round(cx - tw * 0.5f), top), P.text, title);
  const ImVec2 bs = a.fontRegular->CalcTextSizeA(fs, FLT_MAX, w, body);
  dl->AddText(a.fontRegular, fs, ImVec2(std::round(cx - w * 0.5f), top + fs + 12), P.textDim, body, nullptr, w);
  const char* bl = i18n::tr("Make a clip grid from this song");
  const float bw = labelW(a, bl) + 32;
  const float by = top + fs + 12 + bs.y + 16;
  if (button(a, "##makegrid", bl, ImVec2(std::round(cx - bw * 0.5f), by), ImVec2(std::round(cx + bw * 0.5f), by + 28), true, 0,
             "Copies the song's parts into the grid as scenes (or makes an empty grid of four scenes). The song stays as it is. One undo step")) {
    const int n = perform::makeClipGrid(a.doc);
    if (n > 0) a.notify(i18n::plural(n, "Clip grid made: %d scene", "Clip grid made: %d scenes"));
  }
  targetItem("pads.make");
}

// ------------------------------------------------------------------ the window: toolbar, grid and rail ----
// Studio (a tab beside the Playlist and the Piano roll, or floating): the toolbar and the grid, the rail at the
// right. Where the window is too narrow for both (a small window, a large interface scale) the rail folds into a
// Grid / Performance switch at the top: the two take the room in turn.
constexpr float kRailW = 252.0f, kGridMinW = 420.0f;

void drawView(App& a) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const ImVec2 o = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
  const ImVec2 e(o.x + av.x, o.y + std::max(av.y, 120.0f));
  ImGui::GetWindowDrawList()->AddRectFilled(o, e, P.surface900);
  const float railW = kRailW;
  const bool rail = av.x >= railW + kGridMinW;
  static bool perfShown = false;  // folded: the Performance side is the one shown
  // c080-pads-polish: one bar across the whole view, then the rail and the grid under it, side by side; folded,
  // they take the room in turn.
  const float top = o.y + toolbar(a, o, av.x, !rail, perfShown);
  if (!rail) {
    if (perfShown) {
      railPanel(a, ImVec2(o.x, top), e, nullptr, 0.0f);
    } else if (s.live.areaEnd <= 0) {
      emptyState(a, ImVec2(o.x, top), e);
    } else {
      drawGrid(a, ImVec2(o.x, top), e);
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, e.y));
    ImGui::Dummy(ImVec2(1, 0));
    return;
  }
  const float gx0 = o.x, gx1 = e.x - railW - 1;
  railPanel(a, ImVec2(e.x - railW, top), e, nullptr, e.x - railW - 0.5f);
  if (s.live.areaEnd <= 0) emptyState(a, ImVec2(gx0, top), ImVec2(gx1, e.y));
  else drawGrid(a, ImVec2(gx0, top), ImVec2(gx1, e.y));
  ImGui::SetCursorScreenPos(ImVec2(o.x, e.y));
  ImGui::Dummy(ImVec2(1, 0));
}

// ------------------------------------------------------------------ layer recording ----

void stopRecord(App& a, bool keepPass) {
  (void)keepPass;
  if (gRec.audio && gRec.takePending) {
    // The Session audio record ends with the record; its take is turned into layers when committed.
  }
  gRec.on = false;
  gRec.notes.clear();
  gRec.held.clear();
  (void)a;
}

void commitPass(App& a) {
  if (gRec.audio) return;
  // Notes still held at the wrap end there.
  for (const auto& [key, v] : gRec.held) {
    Note n;
    n.start = static_cast<Tick>(std::floor(v.first));
    n.length = std::max<Tick>(1, gRec.len - n.start);
    n.pitch = key.second;
    n.velocity = v.second;
    gRec.notes[key.first].push_back(n);
  }
  bool any = false;
  for (const auto& [ch, ns] : gRec.notes) any = any || !ns.empty();
  if (any) {
    const Clip* c = a.doc.song().clip(recTarget(a.doc.song()));
    if (c && perform::layersFull(*c)) {
      a.notify(i18n::tr("This clip has 16 layers: Merge layers to record more"));
      stopRecord(a, false);
      return;
    }
    const ObjectId in = perform::recordPass(a.doc, gRec.clip, gRec.into, gRec.notes);
    if (in != kNoId && in != gRec.clip && in != gRec.into) {  // K-581: a locked clip gets no layer: a clip on a free track does
      gRec.into = in, gRec.launchInto = true;
      cliplockui::placedElsewhere(a, {in}, {gRec.track});
    }
  }
  gRec.notes.clear();
  // Held notes go on into the next pass from its start.
  for (auto& [key, v] : gRec.held) v.first = 0;
}

double contentTick(const App& a, double songTick) {
  const double rel = songTick - static_cast<double>(a.engine.liveOrigin(gRec.track));
  const double len = static_cast<double>(std::max<Tick>(1, gRec.len));
  double t = std::fmod(rel, len);
  if (t < 0) t += len;
  return t;
}

double heardTick(const App& a, double stamp) {
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 44100.0;
  const double latency = static_cast<double>(std::max(0, a.audioBuffer) + std::max(0, a.engine.outputLatency())) / sr;
  double t = 0;
  return stamp >= 0 && a.engine.heardTick(stamp, latency, &t) ? t : a.engine.position();
}

// The audio sample rendered for what was heard at `stamp` (as heardTick; < 0: the last block's).
double sampleAt(const App& a, double stamp) {
  const double now = static_cast<double>(a.engine.blockSample());
  if (stamp < 0) return now;
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 44100.0;
  const double latency = static_cast<double>(std::max(0, a.audioBuffer) + std::max(0, a.engine.outputLatency())) / sr;
  return std::min(now, now - (a.engine.blockTime() - (stamp - latency)) * sr);
}

// K-581: ends the passes the loop has finished since the last look, up to a sample and the clip's place then. Counted from
// the audio played in between: a frame that takes longer than the loop still gives every pass its layer.
void countPasses(App& a, double sample, double content) {
  if (sample < gRec.lastSample) return;  // (a key heard before the last frame)
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 44100.0;
  const Song& s = a.doc.song();
  const double played = (sample - gRec.lastSample) / sr * (s.tempo > 0 ? s.tempo : 120.0) / 60.0 * static_cast<double>(std::max(1, s.ppq));
  const long n = perform::passesEnded(gRec.lastContent, played, content, static_cast<double>(gRec.len));
  gRec.lastContent = content;
  gRec.lastSample = sample;
  if (n > 0 && !gRec.held.empty()) devsig::reach("pads-held-round");  // dev checks (waitfor)
  for (long k = 0; k < n && gRec.on; ++k) {
    commitPass(a);
    ++gRec.pass;
  }
}

// ------------------------------------------------------------------ ring actions ----

void moveRing(App& a, int dt, int dk) {
  const int nT = std::max(1, static_cast<int>(livelook::surface::columns(a).size()));
  const int nK = std::max(1, livelook::surface::scenes(a));
  gRing.t = gl::clampSafe(gRing.t + dt, 0, std::max(0, nT - 1));
  gRing.k = gl::clampSafe(gRing.k + dk, 0, std::max(0, nK - 1));
}

}  // namespace

// ================================================================== public ====

bool sessionShown(const App& a) { return a.showLivePads; }

int ringTrack() { return gRing.t; }
int ringScene() { return gRing.k; }
int ringSize() { return gRing.size; }

void draw(App& a) {
  drawView(a);
  releasePad(a);
}

ObjectId layerClip(const App& a) {
  const Song& s = a.doc.song();
  if (gRec.on && s.clip(gRec.clip)) return s.clip(recTarget(s)) ? recTarget(s) : gRec.clip;
  for (ObjectId id : a.playlist.selected)
    if (const Clip* c = s.clip(id); c && c->start < s.live.areaEnd && c->kind != ClipKind::Automation) return id;
  for (int t : a.playlist.trackSel)
    if (t >= 0 && t < kMaxPlaylistTracks)
      if (const ObjectId id = a.engine.liveActive(t); s.clip(id)) return id;
  return kNoId;
}

bool layerRecording() { return gRec.on; }
ObjectId layerRecordClip() { return gRec.on ? gRec.clip : kNoId; }

void toggleLayerRecord(App& a, ObjectId clip) {
  const Song& s = a.doc.song();
  if (gRec.on) {
    const bool same = recOf(clip);
    stopRecord(a, false);
    a.notify(i18n::tr("Layer recording off"));
    if (same || clip == kNoId) return;
  }
  const Clip* c = s.clip(clip);
  if (!c || c->start >= s.live.areaEnd) return;
  if (perform::layersFull(*c)) {
    a.notify(i18n::tr("This clip has 16 layers: Merge layers to record more"));
    return;
  }
  livelook::stopSessionRecord(a);  // K-670: one of the two records at a time (never both on one clip)
  gRec = LayerRec{};
  gRec.on = true;
  gRec.clip = clip;
  gRec.track = c->track;
  gRec.audio = c->kind == ClipKind::Audio;
  gRec.len = std::max<Tick>(1, s.clipLength(*c));
  if (gRec.audio) {
    bool armed = false;
    for (ObjectId m : trackmodes::playedMixers(s, c->track))
      if (const MixerTrack* mt = s.mixerTrack(m)) armed = armed || (mt->armed && mt->input >= 0);
    if (!armed) {
      gRec.on = false;
      a.notify(i18n::tr("Arm the track's input (its mixer track) to record audio layers"), true);
      return;
    }
  }
  if (a.engine.liveActive(c->track) != clip) launchClip(a, clip);
  if (!a.engine.playing()) a.engine.play();
  if (!cliplock::locked(s, gRec.track))  // K-581: (locked: each pass goes to another track, and says so)
    a.notify(gRec.audio ? i18n::tr("Recording audio layers: one per pass, from the next pass") : i18n::tr("Recording layers: every pass you play over becomes a layer"));
}

void frame(App& a) {
  if (!gRec.on) return;
  const Song& s = a.doc.song();
  const Clip* c = s.clip(gRec.clip);
  if (!c) {
    stopRecord(a, false);
    return;
  }
  gRec.len = std::max<Tick>(1, s.clipLength(*c));
  if (a.engine.liveActive(gRec.track) != gRec.clip && a.engine.liveActive(c->track) == gRec.clip) gRec.track = c->track;  // K-94: its track moved, the engine has it now
  const bool playing = a.engine.playing() && a.engine.liveActive(gRec.track) == gRec.clip;
  if (!playing) {
    if (gRec.started) {  // the clip stopped: the record ends (the pass it was in is left out)
      gRec.started = false;
      stopRecord(a, false);
      a.notify(i18n::tr("Layer recording ended with the clip"));
    }
    return;
  }
  // The engine moves a clip's origin when it restarts (a follow action, a song loop), so a pass is
  // counted when the place in the clip wraps round, not from the origin.
  const double rel = a.engine.position() - static_cast<double>(a.engine.liveOrigin(gRec.track));
  if (rel < 0) return;  // launched, not started yet
  const double len = static_cast<double>(gRec.len);
  const double content = contentTick(a, a.engine.position());
  if (!gRec.started) {
    gRec.started = true;
    gRec.pass = 0;
    gRec.lastContent = content;
    gRec.lastSample = sampleAt(a, -1);
    if (gRec.audio) gRec.punchFrom = a.engine.position() + (len - content);
    return;
  }
  countPasses(a, sampleAt(a, -1), content);
  if (!gRec.on) return;  // (16 layers)
  // K-581: the clip the first pass made starts with the loop's next round, when nothing else plays on its track: launched
  // once no launch line comes before that round.
  if (gRec.launchInto) {
    const Clip* in = s.clip(gRec.into);
    if (!in || a.engine.liveActive(in->track) != kNoId || a.engine.liveQueued(in->track) != kNoId) {
      gRec.launchInto = false;
    } else {
      const LaunchGrid g = s.tracks[static_cast<size_t>(in->track)].launch;
      const double line = g == LaunchGrid::Now ? static_cast<double>(s.ppq) / 16.0 : static_cast<double>(launchGridTicks(s, g, gRec.len));
      if (len - content <= line) launchClip(a, gRec.into);  // (asked again until the engine has the new clip)
    }
  }
}

bool noteOn(App& a, ObjectId channel, int pitch, int velocity, double stamp) {
  if (!gRec.on || gRec.audio || !gRec.started) return false;
  if (a.engine.liveActive(gRec.track) != gRec.clip) return false;
  const double at = contentTick(a, heardTick(a, stamp));
  countPasses(a, sampleAt(a, stamp), at);
  if (!gRec.on) return false;
  gRec.held[{channel, pitch}] = {at, std::clamp(velocity, 1, 127)};
  return true;
}

bool noteOff(App& a, ObjectId channel, int pitch, double stamp) {
  if (!gRec.on || gRec.audio) return false;
  if (!gRec.held.count({channel, pitch})) return false;
  const double end = contentTick(a, heardTick(a, stamp));
  countPasses(a, sampleAt(a, stamp), end);  // (first: the passes it was held through are layers of their own)
  auto it = gRec.held.find({channel, pitch});
  if (it == gRec.held.end()) return false;
  Note n;
  n.start = static_cast<Tick>(std::floor(it->second.first));
  n.length = std::max<Tick>(1, static_cast<Tick>(std::llround(end >= it->second.first ? end - it->second.first : static_cast<double>(gRec.len) - it->second.first)));
  n.pitch = pitch;
  n.velocity = it->second.second;
  gRec.notes[channel].push_back(n);
  gRec.held.erase(it);
  return true;
}

bool audioLayerRecording(const App& a) {
  if (!gRec.on || !gRec.audio || !gRec.started) return false;
  return a.engine.liveActive(gRec.track) == gRec.clip;
}

bool audioLayerTakePending(const App& a) { return gRec.takePending || audioLayerRecording(a); }

bool audioLayerPunch(const App& a, double& from, double& to) {
  if (!audioLayerRecording(a)) return false;
  gRec.takePending = true;
  from = gRec.punchFrom;
  to = from + 1e9;
  return true;
}

int lockedLayerTrack(const App& a) {
  const Clip* c = gRec.takePending ? a.doc.song().clip(gRec.clip) : nullptr;
  return c && cliplock::locked(a.doc.song(), *c) ? c->track : -1;
}

bool audioTakesCommitted(App& a, const std::vector<ObjectId>& clips) {
  if (!gRec.takePending) return false;
  gRec.takePending = false;
  const ObjectId target = gRec.clip;
  const Song& s0 = a.doc.song();
  const Clip* base = s0.clip(target);
  if (!base || clips.empty()) return false;
  if (cliplock::locked(s0, *base)) return false;  // K-581: a locked clip gets no layer: the takes stay on the playlist
  const Tick len = std::max<Tick>(1, s0.clipLength(*base));
  const double bpm = s0.tempo > 0 ? s0.tempo : 120.0;
  const double secPerTick = 60.0 / (bpm * static_cast<double>(std::max(1, s0.ppq)));
  const double from = gRec.punchFrom;
  int made = 0;
  bool full = false;
  if (!a.doc.editSong("record audio layers", [&](Song& s) {
    for (ObjectId id : clips) {
      const Clip* tc = s.clip(id);
      if (!tc || tc->kind != ClipKind::Audio) continue;
      const Clip take = *tc;
      s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(), [id](const Clip& x) { return x.id == id; }), s.playlist.end());
      // Whole passes inside the take, from the punch on: each one a layer (its tempo locked to the song's now).
      const double t0 = static_cast<double>(take.start), t1 = t0 + static_cast<double>(take.length);
      for (double p = from; p + static_cast<double>(len) <= t1 + 1; p += static_cast<double>(len)) {
        if (p + 1 < t0) continue;
        Clip* c = s.clip(target);
        if (!c || perform::layersFull(*c)) {
          full = true;
          break;
        }
        ClipLayer ly;
        ly.pass = 0;
        ly.source = take.source;
        ly.offset = take.audioStart + std::max(0.0, p - t0) * secPerTick;
        ly.seconds = static_cast<double>(len) * secPerTick;
        ly.bpm = bpm;
        if (perform::appendLayer(s, target, ly)) ++made;
      }
    }
  })) return false;
  if (made == 0) a.notify(i18n::tr("No whole pass was recorded: an audio layer is one full loop of the clip"));
  else a.notify(i18n::plural(made, "%d audio layer recorded", "%d audio layers recorded"));
  if (full) a.notify(i18n::tr("This clip has 16 layers: Merge layers to record more"));
  return true;
}

bool mergeLayers(App& a, ObjectId clip) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(clip);
  if (!c || c->layers.empty()) return false;
  if (c->kind != ClipKind::Audio) return perform::mergeMidi(a.doc, clip);
  // Audio: the audible layers summed into one new recording (at the first layer's tempo), one layer.
  double rate = 0, seconds = 0, bpm = 0;
  std::vector<std::pair<SamplePtr, const ClipLayer*>> parts;
  for (size_t i = 0; i < c->layers.size(); ++i) {
    if (!perform::layerAudible(*c, i)) continue;
    const ClipLayer& ly = c->layers[i];
    const Channel* ch = s.channel(ly.source);
    if (!ch) continue;
    SamplePtr sp = sampleCache().get(ch->plugin.data);
    if (!sp || sp->frames() == 0) continue;
    if (rate <= 0) rate = sp->sampleRate, seconds = ly.seconds, bpm = ly.bpm;
    parts.push_back({sp, &ly});
  }
  if (parts.empty() || rate <= 0 || seconds <= 0) {
    a.notify(i18n::tr("Nothing to merge: the audible layers' recordings are not loaded"), true);
    return false;
  }
  const size_t frames = static_cast<size_t>(std::llround(seconds * rate));
  AudioBuffer buf(2, frames);
  std::vector<packs::edison::TrailLayer> trail;  // K-321n: each layer's recording, read from its offset
  const double outSec = static_cast<double>(frames) / rate;
  for (const auto& [sp, ly] : parts) {
    const double ratio = sp->sampleRate / rate * (ly->seconds > 0 ? ly->seconds / seconds : 1.0);
    const double o = ly->offset * sp->sampleRate;
    const double speed = ratio * rate / sp->sampleRate;  // source seconds per output second
    trail.push_back({packs::edison::pieceTrail(packs::edison::provOfFile(sp->path, sp->seconds()), {{ly->offset, ly->offset + outSec * speed, 0.0, outSec}}, outSec),
                     outSec, 0.0});
    for (size_t i = 0; i < frames; ++i) {
      const double at = o + static_cast<double>(i) * ratio;
      const size_t k = static_cast<size_t>(at);
      if (k + 1 >= sp->frames()) break;
      const float f = static_cast<float>(at - static_cast<double>(k));
      const float l = sp->left[k] + (sp->left[k + 1] - sp->left[k]) * f;
      const float r = sp->right[k] + (sp->right[k + 1] - sp->right[k]) * f;
      buf.data[i] += l * ly->gain;
      buf.data[frames + i] += r * ly->gain;
    }
  }
  const std::string dir = recordedDir(a);
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  char name[64];
  std::snprintf(name, sizeof name, "merged-layers-%llu.wav", static_cast<unsigned long long>(clip * 1000 + c->layers.size()));
  const std::string path = (std::filesystem::path(dir) / name).string();
  // origin: map (the layers' parts of their recordings' trails, written just below)
  if (!writeWav(path, buf, static_cast<int>(std::lround(rate)), 32)) {
    a.notify(i18n::tr("Merge layers: the merged recording could not be written"), true);
    return false;
  }
  packs::edison::writeTrail(path, packs::edison::layerTrails(trail, outSec, "Merge layers"));  // K-321n
  const Channel* first = s.channel(parts.front().second->source);
  const ObjectId mixer = first ? first->mixerTrack : s.masterId();
  const std::string chName = (first ? first->name : std::string("Layers")) + " " + i18n::tr("merged");
  const Rgb color = first ? first->color : 0x7A8696;
  if (!a.doc.editSong("merge layers", [&](Song& x) {
    Clip* cc = x.clip(clip);
    if (!cc) return;
    Channel ch;
    ch.id = x.allocateId();
    ch.name = chName;
    ch.color = color;
    ch.plugin = defaultPluginState("gl.sampler");
    ch.plugin.data = path;
    ch.mixerTrack = mixer;
    x.channels.push_back(ch);
    // The audible layers go (their recordings too, when nothing else plays them); the muted ones stay.
    for (int i = static_cast<int>(cc->layers.size()) - 1; i >= 0; --i)
      if (perform::layerAudible(*x.clip(clip), static_cast<size_t>(i))) perform::removeLayer(x, clip, static_cast<size_t>(i));
    ClipLayer ly;
    ly.pass = 0;
    ly.source = ch.id;
    ly.offset = 0;
    ly.seconds = seconds;
    ly.bpm = bpm;
    perform::appendLayer(x, clip, ly);
  })) return false;
  a.notify(i18n::tr("Layers merged into one recording"));
  return true;
}

void runAction(App& a, RemoteAction act, uint32_t arg) {
  const std::vector<int> cols = livelook::surface::columns(a);
  const int nK = livelook::surface::scenes(a);
  auto colTrack = [&](int rt) -> int {
    const int idx = gRing.t + rt;
    return idx >= 0 && static_cast<size_t>(idx) < cols.size() ? cols[static_cast<size_t>(idx)] : -1;
  };
  switch (act) {
    case RemoteAction::LaunchRingSlot: {
      const int t = colTrack(static_cast<int>(arg % 8)), k = gRing.k + static_cast<int>(arg / 8 % 8);
      if (t >= 0 && k < nK) pressSlot(a, t, k, false);
      break;
    }
    case RemoteAction::LaunchRingScene: {
      const int k = gRing.k + static_cast<int>(arg % 8);
      if (k < nK) launchScene(a, k);
      break;
    }
    case RemoteAction::StopRingTrack: {
      if (const int t = colTrack(static_cast<int>(arg % 8)); t >= 0) stopTrack(a, t);
      break;
    }
    case RemoteAction::StopAllClips: stopAll(a); break;
    case RemoteAction::RingUp: moveRing(a, 0, -1); break;
    case RemoteAction::RingDown: moveRing(a, 0, 1); break;
    case RemoteAction::RingLeft: moveRing(a, -1, 0); break;
    case RemoteAction::RingRight: moveRing(a, 1, 0); break;
    case RemoteAction::NextScene:
    case RemoteAction::PrevScene: {
      if (nK <= 0) break;
      const int cur = a.engine.liveScene();
      const int k = act == RemoteAction::NextScene ? std::min(nK - 1, cur + 1) : std::max(0, cur < 0 ? 0 : cur - 1);
      launchScene(a, k);
      break;
    }
    case RemoteAction::LayerRecord: toggleLayerRecord(a, gRec.on ? gRec.clip : layerClip(a)); break;
    case RemoteAction::LayerUndo:
      if (const ObjectId c = layerClip(a); c != kNoId) perform::undoLayer(a.doc, c);
      break;
    case RemoteAction::BackToArrangement: livelook::backToArrangement(a); break;
    default: break;
  }
}

// ------------------------------------------------------------------ the Tracker page's parts ----

void pressSlot(App& a, int t, int k) { pressSlot(a, t, k, true); }
void releaseHeld(App& a) { releasePad(a); }
void launchSceneRow(App& a, int k) { launchScene(a, k); }

void removeGridMenuItem(App& a) {
  const bool clicked = ImGui::MenuItem(i18n::tr("Remove the clip grid"), nullptr, false, a.doc.song().live.areaEnd > 0);
  targetItem("pads.removegrid");
  if (clicked && perform::removeClipGrid(a.doc)) {
    a.syncEngine();
    a.notify(i18n::tr("Clip grid removed: the song is as it was before it"));
  }
  ui::Hint("Deletes the clip grid's clips and moves the song back to the start, as it was before the grid. One undo step");
}
void cycleSide(App& a, int t) {
  const Song& s = a.doc.song();
  if (t < 0 || static_cast<size_t>(t) >= s.tracks.size()) return;
  perform::setTrackSide(a.doc, t, (s.tracks[static_cast<size_t>(t)].xfade + 1) % 3);
}
bool ringOver(int t, int k) { return t >= gRing.t && t < gRing.t + gRing.size && k >= gRing.k && k < gRing.k + gRing.size; }
void setRingShown(bool on) { gRingShown = on; }

void slotMenu(App& a, int t, int k) {
  const ObjectId id = livelook::surface::slotClip(a, t, k);
  const Clip* c = a.doc.song().clip(id);
  if (c) {
    if (ImGui::MenuItem(i18n::tr("Launch"))) launchClip(a, id);
    if (ImGui::MenuItem(i18n::tr("Select"))) selectClip(a, *c);
    if (ImGui::MenuItem(i18n::tr("Stop the track"))) stopTrack(a, t);
    ImGui::Separator();
  } else {
    if (ImGui::MenuItem(i18n::tr("Stop the track"))) stopTrack(a, t);
    ImGui::Separator();
  }
  padItems(a, t, k);  // the loop layers and the controller pad link, as the grid's slot menus end
}

namespace {
// The Tracker's bars: a recessed well, the lit part to the value.
void trackerBarFace(ImDrawList* dl, ImVec2 p, ImVec2 size, float norm, float /*defNorm*/, bool hov, bool act) {
  const auto& P = pal();
  const ImVec2 q1(p.x + size.x, p.y + size.y);
  dl->AddRectFilled(p, q1, P.field);
  dl->AddRect(p, q1, hov || act ? P.lineStrong : P.line);
  dl->AddRectFilled(ImVec2(p.x + 1, p.y + 1), ImVec2(p.x + 1 + (size.x - 2) * std::clamp(norm, 0.0f, 1.0f), q1.y - 1), act ? P.hot : theme::withAlpha(P.hot, 0.9f));
}
void trackerXfadeFace(ImDrawList* dl, ImVec2 p, ImVec2 size, float norm, float /*defNorm*/, bool hov, bool act) {
  const auto& P = pal();
  const ImVec2 q1(p.x + size.x, p.y + size.y);
  dl->AddRectFilled(p, q1, P.field);
  dl->AddRect(p, q1, hov || act ? P.lineStrong : P.line);
  const float x = std::round(p.x + 4 + (size.x - 8) * std::clamp(norm, 0.0f, 1.0f));
  dl->AddRectFilled(ImVec2(x - 4, p.y + 1), ImVec2(x + 4, q1.y - 1), P.hot);
}
}  // namespace

void drawPerformer(App& a, float x0, float y0, float x1, float y1) {
  const ImVec2 p0(x0, y0), p1(x1, y1);
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = ImGui::GetFontSize();
  ImFont* mono = a.fontMono ? a.fontMono : a.fontRegular;
  ImFont* bold = a.fontBold ? a.fontBold : a.fontRegular;
  const float x = p0.x + 8, w = p1.x - p0.x - 16;
  float y = p0.y + 8;
  const float lh = fs + 6;
  // Next
  dl->AddText(bold, fs, ImVec2(x, y), P.text, i18n::tr("Next"));
  y += lh;
  const NextInfo n = nextInfo(a);
  auto sceneNum = [&](const std::string& name) {
    for (int k = 0; k < livelook::surface::scenes(a); ++k)
      if (sceneName(s, k) == name) return k;
    return -1;
  };
  char line[160];
  if (!n.playing.empty()) std::snprintf(line, sizeof line, "%02X %s %s", sceneNum(n.playing) & 0xFF, n.playing.c_str(), i18n::tr("playing"));
  else std::snprintf(line, sizeof line, "-- %s", i18n::tr("nothing launched"));
  theme::textEllipsis(dl, mono, fs, ImVec2(x, y), w, P.text, line);
  target("pads.next", ImVec2(x, y), ImVec2(x + w, y + lh));
  y += lh;
  if (!n.waits.empty()) {
    if (n.barsLeft >= 0) std::snprintf(line, sizeof line, "%02X %s %s %.1f %s", sceneNum(n.waits) & 0xFF, n.waits.c_str(), i18n::tr("in"), n.barsLeft, i18n::tr("bars"));
    else std::snprintf(line, sizeof line, "%02X %s %s", sceneNum(n.waits) & 0xFF, n.waits.c_str(), i18n::tr("waits"));
    theme::textEllipsis(dl, mono, fs, ImVec2(x, y), w, P.hot, line);
  }
  y += lh + 6;
  // Crossfader
  dl->AddText(bold, fs, ImVec2(x, y), P.text, i18n::tr("Crossfader"));
  {
    const int curve = std::clamp<int>(s.perform.xfadeCurve, 0, perform::kXfadeCurves - 1);
    const char* cn = curveText(curve);
    const float cw = labelW(a, cn);
    ImGui::SetCursorScreenPos(ImVec2(x + w - cw - 2, y - 1));
    if (ImGui::InvisibleButton("##xfcurve", ImVec2(cw + 2, fs + 2))) ImGui::OpenPopup("##xfcurvepop");
    dl->AddText(a.fontRegular, fs, ImVec2(x + w - cw, y), ImGui::IsItemHovered() ? P.text : P.textDim, cn);
    ui::Hint("The crossfader's curve (Smooth, Sharp cut, Linear)");
    targetItem("pads.xfcurve");
    if (ImGui::BeginPopup("##xfcurvepop")) {
      for (int c = 0; c < perform::kXfadeCurves; ++c)
        if (ImGui::MenuItem(curveText(c), nullptr, c == curve)) perform::setXfadeCurve(a.doc, c);
      ImGui::EndPopup();
    }
  }
  y += lh;
  dl->AddText(mono, fs, ImVec2(x, y + 1), P.textDim, "A");
  dl->AddText(mono, fs, ImVec2(x + w - mono->CalcTextSizeA(fs, FLT_MAX, 0, "B").x, y + 1), P.textDim, "B");
  ImGui::SetCursorScreenPos(ImVec2(x + 14, y));
  ui::SetNextFaderHorizontal(&trackerXfadeFace);
  ui::ParamFader("##xfade", perform::xfadeParam(), ImVec2(w - 28, fs + 4));
  targetItem("pads.xfade");
  ui::Hint("Crossfader: side A tracks fade out to the right, side B to the left (the X row under the grid). Right-click: automate, link a controller");
  y += lh + 10;
  // Macros: a bar each, its value in hex.
  dl->AddText(bold, fs, ImVec2(x, y), P.text, i18n::tr("Macros"));
  y += lh;
  const float nameW = std::round(fs * 4.2f), valW = mono->CalcTextSizeA(fs, FLT_MAX, 0, "FF").x + 8;
  for (int k = 0; k < kPerfMacros; ++k) {
    const std::string nm = perform::macroName(s, k);
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(x, y + 1), nameW - 4, perform::macroLinks(s, k).empty() ? P.textDim : P.text, nm.c_str());
    ImGui::PushID(k);
    ImGui::SetCursorScreenPos(ImVec2(x + nameW, y + 1));
    ui::SetNextFaderHorizontal(&trackerBarFace);
    ui::ParamFader("##pm", perform::macroParam(k), ImVec2(w - nameW - valW, fs + 2));
    targetItem("pads.macro." + std::to_string(k));
    ui::Hint(nm + ": " + i18n::plural(static_cast<long>(perform::macroLinks(s, k).size()), "%d linked control", "%d linked controls") + ". " +
             i18n::tr("Right-click any knob, Link to macro, to add one"));
    ImGui::PopID();
    char hx[8];
    std::snprintf(hx, sizeof hx, "%02X", static_cast<int>(std::lround(std::clamp(s.perform.macros[static_cast<size_t>(k)].value, 0.0f, 1.0f) * 255.0f)));
    dl->AddText(mono, fs, ImVec2(x + w - valW + 8, y + 1), P.textDim, hx);
    y += lh;
  }
  y += 10;
  // Loop layers: one mono line a layer (click: mute; right-click: its menu), then the four actions.
  dl->AddText(bold, fs, ImVec2(x, y), P.text, i18n::tr("Loop layers"));
  y += lh;
  const ObjectId cid = layerClip(a);
  const Clip* c = s.clip(cid);
  if (!c) {
    dl->AddText(a.fontRegular, fs, ImVec2(x, y), P.textFaint, i18n::tr("Select a pad"));
    return;
  }
  const bool recHere = recOf(cid);
  auto blocks = [&](float level) { return std::string(static_cast<size_t>(std::clamp(static_cast<int>(std::lround(level * 5.0f)), 0, 10)), '|'); };
  if (recHere) {
    std::snprintf(line, sizeof line, "L%d rec %s", recElsewhere(s, cid) ? 1 : perform::nextPass(*c) + 1, blocks(1.0f).c_str());
    dl->AddText(mono, fs, ImVec2(x, y), P.danger, line);
    y += lh - 2;
  }
  for (int i = static_cast<int>(c->layers.size()) - 1; i >= 0; --i) {
    const ClipLayer& ly = c->layers[static_cast<size_t>(i)];
    const bool aud = perform::layerAudible(*c, static_cast<size_t>(i));
    std::snprintf(line, sizeof line, "%s %s %s", perform::layerLabel(*c, static_cast<size_t>(i)).c_str(), ly.muted ? "mute" : ly.solo ? "solo" : "on  ",
                  blocks(ly.gain).c_str());
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(i);
    if (ImGui::InvisibleButton("##ly", ImVec2(w, lh - 2))) perform::setLayerMuted(a.doc, cid, static_cast<size_t>(i), !ly.muted);
    const bool hov = ImGui::IsItemHovered();
    ui::Hint("Click: mute or unmute this layer. Right-click: solo, level, remove");
    targetItem("pads.layermute." + std::to_string(i));
    if (ImGui::BeginPopupContextItem("##lymenu")) {
      if (ImGui::MenuItem(i18n::tr("Solo"), nullptr, ly.solo)) perform::setLayerSolo(a.doc, cid, static_cast<size_t>(i), !ly.solo);
      if (ImGui::MenuItem(i18n::tr("Level back to full"))) perform::setLayerGain(a.doc, cid, static_cast<size_t>(i), 1.0f), a.doc.endGesture();
      if (ImGui::MenuItem(i18n::tr("Level half"))) perform::setLayerGain(a.doc, cid, static_cast<size_t>(i), 0.5f), a.doc.endGesture();
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Remove this layer"))) {
        const size_t li = static_cast<size_t>(i);
        a.doc.editSong("remove layer", [cid, li](Song& sx) { perform::removeLayer(sx, cid, li); });
      }
      ImGui::EndPopup();
    }
    ImGui::PopID();
    dl->AddText(mono, fs, ImVec2(x, y), hov ? P.text : aud ? P.textDim : P.textFaint, line);
    y += lh - 2;
  }
  std::snprintf(line, sizeof line, "L1 base %s", blocks(1.0f).c_str());
  dl->AddText(mono, fs, ImVec2(x, y), P.textDim, line);
  y += lh + 4;
  const float gap = 4, bw = std::floor((w - 3 * gap) / 4), bh = fs + 8;
  const bool full = perform::layersFull(*c);
  if (button(a, "##lrec", recHere ? i18n::tr("Stop") : i18n::tr("Rec"), ImVec2(x, y), ImVec2(x + bw, y + bh), recHere, P.danger,
             full ? "16 layers: Merge layers first" : "Records a layer on every pass of this pad", recHere || !full))
    toggleLayerRecord(a, cid);
  targetItem("pads.rec");
  if (button(a, "##lundo", i18n::tr("Undo"), ImVec2(x + bw + gap, y), ImVec2(x + 2 * bw + gap, y + bh), false, 0, "Undo layer: removes the newest", !c->layers.empty()))
    perform::undoLayer(a.doc, cid);
  targetItem("pads.undolayer");
  if (button(a, "##lclear", i18n::tr("Clear"), ImVec2(x + 2 * (bw + gap), y), ImVec2(x + 3 * bw + 2 * gap, y + bh), false, 0, "Removes every layer", !c->layers.empty()))
    perform::clearLayers(a.doc, cid);
  targetItem("pads.clear");
  if (button(a, "##lmerge", i18n::tr("Merge"), ImVec2(x + 3 * (bw + gap), y), ImVec2(x + w, y + bh), false, 0, "Merge layers into one", !c->layers.empty()))
    mergeLayers(a, cid);
  targetItem("pads.merge");
}

void devTarget(const std::string& name, float x0, float y0, float x1, float y1) { target(name, ImVec2(x0, y0), ImVec2(x1, y1)); }

bool devRect(const std::string& name, float& x0, float& y0, float& x1, float& y1) {
  auto it = targets().find(name);
  if (it == targets().end() || it->second.frame < ImGui::GetFrameCount() - 1) return false;
  x0 = it->second.a.x, y0 = it->second.a.y, x1 = it->second.b.x, y1 = it->second.b.y;
  return true;
}

void devCommand(App& a, const std::vector<std::string>& args, int frame) {
  const Song& s = a.doc.song();
  const std::string what = args.empty() ? "state" : args[0];
  if (what == "ring" && args.size() >= 3) {
    gRing.t = std::max(0, std::atoi(args[1].c_str())), gRing.k = std::max(0, std::atoi(args[2].c_str()));
    return;
  }
  if (what == "action" && args.size() >= 2) {
    runAction(a, static_cast<RemoteAction>(std::atoi(args[1].c_str())), args.size() >= 3 ? static_cast<uint32_t>(std::atoi(args[2].c_str())) : 0u);
    return;
  }
  if (what == "rec" && args.size() >= 2) {  // K-581: rec <clip>: the pad's record button; rec <track> <scene>: an empty slot's; rec <track> stop
    if (args.size() >= 3 && args[2] == "stop") livelook::stopSessionRecord(a);
    else if (args.size() >= 3) livelook::startSessionRecord(a, std::atoi(args[1].c_str()), std::atoi(args[2].c_str()));
    else toggleLayerRecord(a, static_cast<ObjectId>(std::strtoul(args[1].c_str(), nullptr, 10)));
    return;
  }
  if (what == "arm" && args.size() >= 2) {  // K-581: arm <track>: a MIDI track of the grid
    livelook::toggleMidiArm(a, std::atoi(args[1].c_str()), true);
    return;
  }
  if (what == "note" && args.size() >= 3) {  // note on|off <pitch> [velocity]: as a played key on the selected channel
    if (args[1] == "on") a.playedNoteOn(a.selChannel, std::atoi(args[2].c_str()), args.size() >= 4 ? std::atoi(args[3].c_str()) : 100);
    else a.playedNoteOff(a.selChannel, std::atoi(args[2].c_str()));
    return;
  }
  if (gRec.on && gRec.track >= 0)
    std::printf("pads rec frame %d: pos %.0f origin %lld len %lld pass %ld held %zu notes %zu playing %d into %u from %lld mark %d.%d\n", frame, a.engine.position(),
                static_cast<long long>(a.engine.liveOrigin(gRec.track)), static_cast<long long>(gRec.len), gRec.pass, gRec.held.size(), gRec.notes.size(),
                a.engine.playing() ? 1 : 0, static_cast<unsigned>(gRec.into),
                s.clip(gRec.into) && a.engine.liveActive(s.clip(gRec.into)->track) == gRec.into ? static_cast<long long>(a.engine.liveOrigin(s.clip(gRec.into)->track)) : -1LL, gRecMark.first, gRecMark.second);
  std::printf("pads frame %d: xfade %.3f curve %d undo %zu ring %d %d %d shown %d rec %d clip %u started %d layout %d area %lld scene %d\n", frame,
              static_cast<double>(s.perform.xfade), static_cast<int>(s.perform.xfadeCurve), a.doc.history().position(), gRing.t, gRing.k, gRing.size,
              gRingShown ? 1 : 0, gRec.on ? 1 : 0, static_cast<unsigned>(gRec.clip), gRec.started ? 1 : 0, static_cast<int>(layoutui::active()),
              static_cast<long long>(s.live.areaEnd), a.engine.liveScene());
  std::printf("  grid only %d hidden %d origin %lld\n", s.live.gridOnly ? 1 : 0, livelook::gridHidden(a) ? 1 : 0,
              static_cast<long long>(livelook::arrangementOrigin(a)));  // K-489
  {  // the rail's Next card: the scene playing and the scene waiting
    const NextInfo n = nextInfo(a);
    std::printf("  next playing \"%s\" waits \"%s\"\n", n.playing.c_str(), n.waits.c_str());
  }
  for (int k = 0; k < kPerfMacros; ++k)
    std::printf("  macro %d value %.3f links %zu name %s\n", k, static_cast<double>(s.perform.macros[static_cast<size_t>(k)].value), perform::macroLinks(s, k).size(),
                perform::macroName(s, k).c_str());
  for (size_t t = 0; t < s.tracks.size() && t < 16; ++t)
    std::printf("  track %zu side %d active %u queued %u\n", t, static_cast<int>(s.tracks[t].xfade), static_cast<unsigned>(a.engine.liveActive(static_cast<int>(t))),
                static_cast<unsigned>(a.engine.liveQueued(static_cast<int>(t))));
  for (const Clip& c : s.playlist)
    if (!c.layers.empty()) {
      std::printf("  layers clip %u count %zu", static_cast<unsigned>(c.id), c.layers.size());
      for (const ClipLayer& l : c.layers) std::printf(" [src %u pass %d gain %.2f m%d s%d]", static_cast<unsigned>(l.source), l.pass, static_cast<double>(l.gain), l.muted ? 1 : 0, l.solo ? 1 : 0);
      std::printf("\n");
    }
  {  // c080-pads-dock: the window's place: docked (a tab with the Playlist?), its tab (docked) or title bar, the Playlist's dock node
    const ImGuiWindow* pw = nullptr;
    const ImGuiWindow* lw = nullptr;
    for (const ImGuiWindow* w : GImGui->Windows) {
      if (w->ParentWindow && !w->DockIsActive) continue;  // (a docked window counts as a child of its dock host)
      const char* n = ui::stableWindowName(w->Name);
      if (std::strcmp(n, "Live pads") == 0) pw = w;
      else if (std::strcmp(n, "Playlist") == 0) lw = w;
    }
    if (pw && pw->WasActive) {
      const ImGuiDockNode* pn = pw->DockIsActive ? pw->DockNode : nullptr;
      ImRect grab = pw->TitleBarRect();
      if (pn && pn->TabBar)
        if (const ImGuiTabItem* ti = ImGui::TabBarFindTabByID(pn->TabBar, pw->TabId))
          grab = ImRect(ImVec2(pn->TabBar->BarRect.Min.x + ti->Offset, pn->TabBar->BarRect.Min.y),
                        ImVec2(pn->TabBar->BarRect.Min.x + ti->Offset + ti->Width, pn->TabBar->BarRect.Max.y));
      const ImGuiDockNode* ln = lw && lw->DockIsActive ? lw->DockNode : nullptr;
      const int tabs = pn && pn->TabBar ? pn->TabBar->Tabs.Size : 0;
      const bool front = pn ? pn->VisibleWindow == pw : true;
      std::printf("  window docked %d withplaylist %d tabs %d front %d pos %.0f %.0f size %.0f %.0f grab %.0f %.0f %.0f %.0f\n", pn ? 1 : 0, pn && pn == ln ? 1 : 0, tabs,
                  front ? 1 : 0, static_cast<double>(pw->Pos.x), static_cast<double>(pw->Pos.y), static_cast<double>(pw->Size.x), static_cast<double>(pw->Size.y),
                  static_cast<double>(grab.Min.x), static_cast<double>(grab.Min.y), static_cast<double>(grab.Max.x), static_cast<double>(grab.Max.y));
    }
    if (const ImGuiDockNode* ln = lw && lw->DockIsActive ? lw->DockNode : nullptr)
      std::printf("  playlistnode %.0f %.0f %.0f %.0f\n", static_cast<double>(ln->Pos.x), static_cast<double>(ln->Pos.y), static_cast<double>(ln->Pos.x + ln->Size.x),
                  static_cast<double>(ln->Pos.y + ln->Size.y));
    float v0 = 0, v1 = 0, v2 = 0, v3 = 0;  // the control bar's main-view button (Clips' and Smooth's), where it was last drawn
    if (topBarButtonRect("clipsviewtoggle", v0, v1, v2, v3))
      std::printf("  mainview %.0f %.0f %.0f %.0f front %d\n", static_cast<double>(v0), static_cast<double>(v1), static_cast<double>(v2), static_cast<double>(v3),
                  layoutui::padsInFront(a) ? 1 : 0);
  }
  for (const auto& [name, t] : targets())
    if (t.frame >= ImGui::GetFrameCount() - 1)
      std::printf("  at %s %.0f %.0f %.0f %.0f\n", name.c_str(), static_cast<double>(t.a.x), static_cast<double>(t.a.y), static_cast<double>(t.b.x), static_cast<double>(t.b.y));
  std::fflush(stdout);
}

}  // namespace gl::padsview
