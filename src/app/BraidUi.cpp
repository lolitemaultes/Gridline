// Gridline - K-405 Braid: the Device chain's graph view (option B, "Board"). See BraidUi.h.
#include "BraidUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/LayoutPreset.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/Presets.h"
#include "../engine/Effects.h"
#include "../engine/Program.h"
#include "../packs/modulation/braid.h"
#include "../packs/modulation/junction.h"
#include "App.h"
#include "DeviceViews.h"
#include "HostedUi.h"
#include "LayoutPresets.h"
#include "PluginFavsUi.h"
#include "PluginUI.h"
#include "TrackerLook.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::braidui {
namespace {

namespace md = packs::modulation;
namespace br = gl::braid;
using theme::pal;

// Board geometry at 100 % zoom (logical px; a 200 % display scales the framebuffer).
constexpr float kCellW = 176;                  // grid column
constexpr float kCardW = 148;                  // a card's width
constexpr float kCardH0 = 60, kRowGap = 26;    // a card's height at rest, the gap between rows
// A card's height and the grid row (Fit makes cards taller when the board has height to spare, up
// to 1.6x; every card of a board shares them, so rows stay on one grid).
float kCardH = kCardH0, kCellH = kCardH0 + kRowGap;
constexpr float kSmallW = 92;                  // Notes / Out
constexpr float kHead = 22;                    // card header
constexpr float kBarH = 30;                    // toolbar
constexpr float kStatusH = 22;                 // status line
constexpr float kColW = 272;                   // right column
constexpr float kZoneTop = 26;                 // zone captions above the cards
constexpr float kMargin = 22;
constexpr int kFrontPage = br::kFrontShown;    // knobs shown at once

enum class Preview { Decay, Response, Transfer, Drive, Wave, Saw, Steps, Level };
Preview previewKind(const br::Dev& d);
const char* previewName(Preview k);
void drawPreview(ImDrawList* dl, Preview k, ImVec2 w0, ImVec2 w1, ImU32 ink, float hgt);

struct View {
  ObjectId ch = kNoId, tr = kNoId;
  uint64_t rev = ~0ull;
  br::Board b;
  std::vector<int> outs;  // per device: output ports drawn
  int latency = 0;        // the track's latency (frames)
  bool aligned = true;
  std::string sel, open, openSeen;
  bool showMod = false, showSc = false, panel = true;
  float zoom = 1.0f, tall = 1.0f;
  ImVec2 pan{0, 0};
  bool fitAsk = true;
  // Card drag (moves a card to another cell).
  std::string drag;
  ImVec2 dragAt{0, 0};
  bool dragging = false;
  // Wire drag from an output port.
  std::string wireFrom;
  int wirePort = 0;
  bool wireMod = false;
  // Menus and the picker.
  std::string menuKey;
  int menuCable = -1;
  std::string addAfter;
  int addCable = -1;
  bool addLayer = false;
  bool addOpen = false;
  std::string paramFrom, paramTo;
  int paramFromPort = 0;
  bool paramOpen = false;
  int frontPage = 0;
  char presetName[64] = {};
  bool saveOpen = false;
  // Figures for the status line.
  int drawnEditors = 0, resting = 0;
  std::map<std::string, uint64_t> restSeen;  // key -> rest counter seen last frame
  std::map<std::string, bool> restNow;
  std::map<std::string, std::string> previewOf;  // key -> what its card's preview drew (dev "state")
  double restAt = 0;
};
View& view() {
  static View v;
  return v;
}

const char* settingKey() {
  switch (layoutui::active()) {
    case layout::Preset::Live: return "ui.braid.clips";
    case layout::Preset::Logic: return "ui.braid.smooth";
    case layout::Preset::Tracker: return "ui.braid.tracker";
    default: return "ui.braid.studio";
  }
}
bool trackerLook() { return layoutui::active() == layout::Preset::Tracker; }

const PluginInfo* infoOf(const std::string& t) { return t.empty() ? nullptr : findPlugin(t); }

std::string fit(ImFont* f, float fs, const std::string& s, float w) {
  if (f->CalcTextSizeA(fs, 1e9f, 0, s.c_str()).x <= w) return s;
  std::string t = s;
  while (!t.empty() && f->CalcTextSizeA(fs, 1e9f, 0, (t + "\xE2\x80\xA6").c_str()).x > w) t.pop_back();
  return t + "\xE2\x80\xA6";
}

// The plugin a card stands for (nullptr for Notes / Out).
const PluginState* stateOf(const Song& s, const br::Board& b, const br::Dev& d, PluginState* scratch) {
  if (d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out) return nullptr;
  const PluginState* host = nullptr;
  if (d.track) {
    const MixerTrack* t = s.mixerTrack(b.track);
    if (!t || d.slot < 0 || d.slot >= static_cast<int>(t->slots.size())) return nullptr;
    host = &t->slots[static_cast<size_t>(d.slot)].plugin;
  } else {
    const Channel* c = s.channel(b.channel);
    if (!c) return nullptr;
    host = &c->plugin;
  }
  if (!d.island()) return host;
  const md::JGraph g = md::junctionOf(*host);
  const md::JNode* n = g.node(d.node);
  if (!n) return nullptr;
  *scratch = n->plugin;
  return scratch;
}
PluginTarget targetOf(const br::Board& b, const br::Dev& d) {
  PluginTarget t{d.track ? b.track : b.channel, d.track ? d.slot : -1};
  t.node = d.node;
  return t;
}

int nOutputs(const br::Dev& d, const br::Board& b, int idx) {
  int n = 1;
  if (const PluginInfo* p = infoOf(d.type)) {
    if (d.kind == br::DevKind::Modulator) n = std::max(1, static_cast<int>(p->outputs.size()));
    else n = 1 + std::min(static_cast<int>(p->sendParams.size()), kMaxSendOutputs);
  }
  int used = 1;
  for (const br::Cable& c : b.cables)
    if (c.from == idx) used = std::max(used, c.fromPort + 1);
  return std::min(std::max(used, 1), std::max(n, used));
}

void refresh(App& a, View& v, ObjectId ch, ObjectId tr) {
  if (v.ch != ch || v.tr != tr) {
    v.sel.clear(), v.open.clear();
    v.fitAsk = true;
    v.frontPage = 0;
  }
  if (v.ch == ch && v.tr == tr && v.rev == a.doc.revision()) return;
  v.ch = ch, v.tr = tr, v.rev = a.doc.revision();
  const Song& s = a.doc.song();
  v.b = br::derive(s, ch, tr);
  v.outs.assign(v.b.devs.size(), 1);
  for (size_t i = 0; i < v.b.devs.size(); ++i) v.outs[i] = nOutputs(v.b.devs[i], v.b, static_cast<int>(i));
  if (!v.sel.empty() && v.b.find(v.sel) < 0) v.sel.clear();
  if (!v.open.empty() && v.b.find(v.open) < 0) v.open.clear();
  // The track's latency (as the mixer's PDC sees it) and whether every island lines its paths up.
  v.latency = 0;
  v.aligned = true;
  if (const MixerTrack* t = s.mixerTrack(tr)) {
    for (const EffectSlot& es : t->slots) {
      if (es.plugin.empty() || !es.enabled) continue;
      v.latency += effectLatency(es.plugin, 44100.0);
    }
  }
}

// ------------------------------------------------------------------ geometry
struct Geo {
  ImVec2 o;    // board origin (cell 0,0)
  float z = 1;
  int openCol = -1, openRow = -1;
};
float cardW(const br::Dev& d, float z) { return (d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out ? kSmallW : kCardW) * z; }
bool isOpen(const View& v, const br::Dev& d) { return !v.open.empty() && v.open == d.key; }
ImRect cardRect(const View& v, const Geo& g, const br::Dev& d) {
  int col = d.col, row = d.row;
  if (g.openCol >= 0 && !isOpen(v, d)) {  // the board makes room for an open card
    if (col > g.openCol) ++col;
    else if (col == g.openCol && row > g.openRow) ++row;
  }
  const ImVec2 p(g.o.x + static_cast<float>(col) * kCellW * g.z, g.o.y + static_cast<float>(row) * kCellH * g.z);
  if (isOpen(v, d)) return ImRect(p, ImVec2(p.x + (kCellW + kCardW) * g.z, p.y + (kCellH + kCardH) * g.z));
  return ImRect(p, ImVec2(p.x + cardW(d, g.z), p.y + kCardH * g.z));
}
ImVec2 inPort(const ImRect& r, int port, float z) {
  if (port == 1) return ImVec2(r.Min.x, r.Max.y - 9 * z);  // sidechain: low on the left edge
  return ImVec2(r.Min.x, r.Min.y + (kHead + (kCardH - kHead) * 0.5f) * z);
}
ImVec2 outPort(const ImRect& r, int port, int n, float z) {
  if (n <= 1) return ImVec2(r.Max.x, r.Min.y + (kHead + (kCardH - kHead) * 0.5f) * z);
  const float top = r.Min.y + kHead * z, h = r.Max.y - top;
  return ImVec2(r.Max.x, top + h * static_cast<float>(port + 1) / static_cast<float>(n + 1));
}

// Square routing: across, down or up at the gap before the target, across. A cable going back
// (feedback) runs below both cards.
int route(ImVec2 p, ImVec2 q, float gap, float below, ImVec2* pts) {
  if (q.x >= p.x + 4) {
    const float mx = std::round(std::max(p.x + 6, q.x - gap * 0.5f));
    pts[0] = p, pts[1] = ImVec2(mx, p.y), pts[2] = ImVec2(mx, q.y), pts[3] = q;
    return 4;
  }
  const float x1 = p.x + gap * 0.5f, x2 = q.x - gap * 0.5f;
  pts[0] = p, pts[1] = ImVec2(x1, p.y), pts[2] = ImVec2(x1, below), pts[3] = ImVec2(x2, below), pts[4] = ImVec2(x2, q.y), pts[5] = q;
  return 6;
}
void polyline(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col, float th, bool dashed) {
  if (!dashed) {
    dl->AddPolyline(pts, n, col, 0, th);
    return;
  }
  const float on = 5, off = 4;
  float carry = 0;
  for (int k = 0; k + 1 < n; ++k) {
    const ImVec2 a = pts[k], b = pts[k + 1];
    const float len = std::hypot(b.x - a.x, b.y - a.y);
    if (len <= 0) continue;
    for (float t = -carry; t < len; t += on + off) {
      const float t0 = std::max(0.0f, t), t1 = std::min(len, t + on);
      if (t1 > t0)
        dl->AddLine(ImVec2(a.x + (b.x - a.x) * t0 / len, a.y + (b.y - a.y) * t0 / len), ImVec2(a.x + (b.x - a.x) * t1 / len, a.y + (b.y - a.y) * t1 / len), col, th);
      carry = len - t;
    }
    carry = std::fmod(on + off - std::fmod(len + carry, on + off), on + off);
  }
}
float distToPolyline(ImVec2 m, const ImVec2* pts, int n) {
  float best = 1e9f;
  for (int k = 0; k + 1 < n; ++k) {
    const ImVec2 a = pts[k], b = pts[k + 1];
    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((m.x - a.x) * dx + (m.y - a.y) * dy) / l2 : 0;
    t = std::clamp(t, 0.0f, 1.0f);
    best = std::min(best, std::hypot(m.x - (a.x + dx * t), m.y - (a.y + dy * t)));
  }
  return best;
}

// ------------------------------------------------------------------ colours
struct Look {
  ImU32 board, zoneText, seam, card, cardHov, cardLine, cardSel, head, text, dim, faint, well, cable, cableLit, mod, side, led, ledOff;
  float radius;
};
Look look() {
  const auto& P = pal();
  Look k;
  const bool tr = trackerLook();
  k.board = theme::mix(P.surface900, P.surface950, 0.35f);
  k.zoneText = P.textFaint;
  k.seam = theme::withAlpha(P.textFaint, 0.55f);
  k.card = theme::mix(P.surface800, P.surface700, 0.55f);
  k.cardHov = theme::mix(P.surface700, P.surface600, 0.35f);
  k.cardLine = theme::mix(P.line, P.lineStrong, 0.35f);
  k.cardSel = P.hot;
  k.head = theme::mix(P.surface700, P.surface800, 0.2f);
  k.text = P.text, k.dim = P.textDim, k.faint = P.textFaint;
  k.well = P.well;
  k.cable = theme::mix(P.lineStrong, P.textFaint, 0.45f);
  k.cableLit = P.hot;
  k.mod = theme::litRole(theme::role::kGraph);
  k.side = theme::litRole(theme::role::kMute);
  k.led = P.hot;
  k.ledOff = theme::mix(P.surface600, P.textFaint, 0.3f);
  k.radius = tr ? 0.0f : 5.0f;  // the Tracker's square, bevelled boxes
  return k;
}
ImU32 ledFor(const br::Dev& d, const Look& k) {
  if (d.mode != md::JMode::On) return k.ledOff;
  switch (d.kind) {
    case br::DevKind::Instrument: return theme::litRole(theme::role::kPlay);
    case br::DevKind::Modulator: return theme::litRole(theme::role::kGraph);
    case br::DevKind::NoteFx: return theme::litRole(theme::role::kStamp);
    default: return k.led;
  }
}

// ------------------------------------------------------------------ edits (with their messages)
// The model's refusals (packs/modulation/braid_model_dsp.cpp), listed here so the translation
// template picks them up; says() shows them translated.
[[maybe_unused]] constexpr const char* kWhys[] = {
    i18n::N_("A routed device can't go into a branch."),
    i18n::N_("Add knobs to the Front panel first."),
    i18n::N_("An automated device can't go into a branch: remove its automation first."),
    i18n::N_("An automated device would have to move: remove its automation first."),
    i18n::N_("An automated or routed device can't go into a branch: remove its automation first."),
    i18n::N_("Cables cross between the channel and its mixer track only at the track's input."),
    i18n::N_("Cables run from outputs to inputs."),
    i18n::N_("It branches: it stays one Junction."),
    i18n::N_("It is automated or routed: remove it in Row view."),
    i18n::N_("It is on the Front panel already."),
    i18n::N_("Layers belong to a channel."),
    i18n::N_("No channel here."),
    i18n::N_("No channel."),
    i18n::N_("No mix here."),
    i18n::N_("No mixer track."),
    i18n::N_("No such cable."),
    i18n::N_("No such knob."),
    i18n::N_("No such slots."),
    i18n::N_("No such snapshot."),
    i18n::N_("Not a Junction."),
    i18n::N_("Note effects go before the instrument."),
    i18n::N_("Notes stay on the channel side."),
    i18n::N_("Nothing to wrap."),
    i18n::N_("Pick a channel modulator and a track device."),
    i18n::N_("Pick a device first."),
    i18n::N_("Pick an instrument to layer."),
    i18n::N_("Pick two different devices."),
    i18n::N_("Split an effect."),
    i18n::N_("That cable is part of the plain row."),
    i18n::N_("That card can't be removed."),
    i18n::N_("That card has no bypass."),
    i18n::N_("That device has no such parameter."),
    i18n::N_("That device is automated or routed: it can't join a branch."),
    i18n::N_("That device is automated or routed: it stays in the plain row."),
    i18n::N_("That device is gone."),
    i18n::N_("That modulator is gone."),
    i18n::N_("The Band Splitter is missing."),
    i18n::N_("The chain is full."),
    i18n::N_("The channel always feeds its mixer track."),
    i18n::N_("The channel is gone."),
    i18n::N_("The Front panel is full (16 knobs)."),
    i18n::N_("The instrument can't be bypassed: mute the channel instead."),
    i18n::N_("The instrument is automated: remove its automation first."),
    i18n::N_("The mixer track is gone."),
    i18n::N_("There is no room for another device on this track."),
    i18n::N_("This Junction has no free parameter left."),
    i18n::N_("This Junction's knobs are automated: it stays one device."),
    i18n::N_("Too many Front panel knobs and macros in one place."),
    i18n::N_("Unknown plugin."),
};
void says(App& a, const br::Result& r) {
  if (!r.ok && !r.why.empty() && r.why != br::kWhyMoveModulator) a.notify(i18n::tr(r.why.c_str()), true);
}
void afterEdit(View& v, const br::Result& r) {
  if (r.ok && !r.key.empty()) v.sel = r.key;
  v.rev = ~0ull;  // re-derive next frame
}
// A channel modulator onto a track device: no; offer to move the modulator across (user pick).
void offerMove(App& a, const std::string& mod, const std::string& to, int param) {
  const ObjectId ch = view().ch, tr = view().tr;
  a.notifyAction(i18n::tr("A channel's modulator can't move an effect on a mixer track other channels share."),
                 {{i18n::N_("Move the modulator to the track"), [&a, ch, tr, mod, to, param] {
                    const br::Board b = br::derive(a.doc.song(), ch, tr);
                    const br::Result r = br::moveModulatorToTrack(a.doc, b, mod, to, param);
                    says(a, r);
                    afterEdit(view(), r);
                  }}});
}
void doConnect(App& a, View& v, const std::string& from, int fromPort, const std::string& to, int toPort, md::JKind kind) {
  const br::Result r = br::connect(a.doc, v.b, from, fromPort, to, toPort, kind);
  if (!r.ok && r.why == br::kWhyMoveModulator) {
    offerMove(a, from, to, toPort);
    return;
  }
  says(a, r);
  afterEdit(v, r);
}
void doAdd(App& a, View& v, const std::string& type) {
  br::Result r;
  const PluginInfo* p = infoOf(type);
  if (v.addLayer || (p && p->kind == PluginKind::Generator)) r = br::split(a.doc, v.b, "", br::Split::Layers, type);
  else r = br::addDevice(a.doc, v.b, type, v.addAfter, v.addCable);
  says(a, r);
  afterEdit(v, r);
  v.addLayer = false, v.addCable = -1;
}
void doRemove(App& a, View& v, const std::string& key) {
  const br::Result r = br::removeDevice(a.doc, v.b, key);
  says(a, r);
  if (r.ok) {
    if (v.sel == key) v.sel.clear();
    if (v.open == key) v.open.clear();
  }
  v.rev = ~0ull;
}
void doBypass(App& a, View& v, const std::string& key, md::JMode want) {
  const int i = v.b.find(key);
  if (i < 0) return;
  const md::JMode cur = v.b.devs[static_cast<size_t>(i)].mode;
  const br::Result r = br::setMode(a.doc, v.b, key, cur == want ? md::JMode::On : want);
  says(a, r);
  afterEdit(v, r);
}
void doSplit(App& a, View& v, const std::string& key, br::Split how) {
  const br::Result r = br::split(a.doc, v.b, key, how);
  says(a, r);
  afterEdit(v, r);
}

// ------------------------------------------------------------------ presets (.glbraid)
std::string braidDir(App& a) { return presetRoot(a.configDir()) + "/braids"; }
std::vector<std::string> presetNames(App& a) {
  std::vector<std::string> v;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(braidDir(a), ec))
    if (e.path().extension() == ".glbraid") v.push_back(e.path().stem().string());
  std::sort(v.begin(), v.end());
  return v;
}
bool savePreset(App& a, const std::string& name) {
  if (name.empty()) return false;
  std::error_code ec;
  std::filesystem::create_directories(braidDir(a), ec);
  const br::Preset p = br::capture(a.doc.song(), view().ch, view().tr);
  std::ofstream f(braidDir(a) + "/" + name + ".glbraid", std::ios::binary);
  f << br::presetToText(p);
  const bool ok = static_cast<bool>(f);
  a.notify(ok ? std::string(i18n::tr("Braid saved: ")) + name : std::string(i18n::tr("The Braid could not be saved.")), !ok);
  return ok;
}
void loadPreset(App& a, const std::string& name) {
  std::ifstream f(braidDir(a) + "/" + name + ".glbraid", std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  br::Preset p;
  if (!br::presetFromText(ss.str(), p)) {
    a.notify(i18n::tr("That Braid preset could not be read."), true);
    return;
  }
  const ObjectId ch = view().ch, tr = view().tr;
  const std::vector<ObjectId> users = br::trackUsers(a.doc.song(), tr);
  const bool shared = ch != kNoId && users.size() > 1;
  auto apply = [&a, p](ObjectId c, ObjectId t) {
    const br::Result r = br::applyPreset(a.doc, c, t, p);
    says(a, r);
    view().rev = ~0ull;
  };
  if (!shared) {
    apply(ch, tr);
    return;
  }
  // User pick: on a shared track, offer this channel its own track first.
  a.notifyAction(i18n::tr("This mixer track is shared with other channels: loading the Braid changes their sound too."),
                 {{i18n::N_("Give this channel its own track"), [&a, ch, apply] {
                    a.doc.beginGroup("Own track and Braid preset");
                    const ObjectId own = br::ownTrack(a.doc, ch);
                    if (own != kNoId) apply(ch, own);
                    a.doc.endGroup();
                  }},
                  {i18n::N_("Load it on the shared track"), [ch, tr, apply] { apply(ch, tr); }}});
}

// ------------------------------------------------------------------ small widgets
bool barButton(App& a, ImDrawList* dl, const char* id, const char* label, ImVec2 p, float w, float h, bool lit, const char* hint, const char* count = nullptr) {
  const auto& P = pal();
  if (trackerLook()) {  // the Tracker's bevel buttons (a count after the label, in its mono face)
    std::string text = i18n::tr(label);
    if (count) text += std::string("  ") + count;
    const bool hit = trackerview::bevelButton(a, id, text.c_str(), p, ImVec2(p.x + w, p.y + h), lit, hint);
    return hit;
  }
  ImGui::SetCursorScreenPos(p);
  const bool hit = ImGui::InvisibleButton(id, ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const float rad = trackerLook() ? 0.0f : theme::kRadius;
  const ImVec2 q(p.x + w, p.y + h);
  dl->AddRectFilled(p, q, act ? P.surface600 : hov ? theme::mix(P.surface700, P.surface600, 0.5f) : P.surface700, rad);
  dl->AddRect(p, q, lit ? P.hot : hov ? P.lineStrong : P.line, rad, 0, lit ? 1.2f : 1.0f);
  const float fs = theme::kFontLabel + 1;
  const char* tr = i18n::tr(label);
  if (count) {
    dl->AddCircleFilled(ImVec2(p.x + 10, p.y + h * 0.5f), 3, lit ? P.hot : P.textFaint);
    dl->AddText(a.fontRegular, fs, ImVec2(p.x + 18, theme::textTop(a.fontRegular, fs, p.y, h)), lit ? P.text : P.textDim, tr);
    const float cw = a.fontMono->CalcTextSizeA(fs - 1, 1e9f, 0, count).x;
    dl->AddText(a.fontMono, fs - 1, ImVec2(q.x - 8 - cw, theme::textTop(a.fontMono, fs - 1, p.y, h)), P.textFaint, count);
  } else {
    const float tw = std::min(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, tr).x, std::max(1.0f, w - 8));  // (cut with an ellipsis when narrower)
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(std::round(p.x + (w - tw) * 0.5f), theme::textTop(a.fontRegular, fs, p.y, h)), std::max(1.0f, w - 8),
                        lit ? P.text : P.textDim, tr);
  }
  if (lit) dl->AddLine(ImVec2(p.x + 8, q.y - 2), ImVec2(q.x - 8, q.y - 2), P.hot, 2.0f);
  if (hint) ui::Hint(hint);
  return hit;
}
float labelW(App& a, const char* label, float pad) { return a.fontRegular->CalcTextSizeA(theme::kFontLabel + 1, 1e9f, 0, i18n::tr(label)).x + pad; }

// An open card's button: its name when `named`, else its icon alone with the name (and what it does) as its
// tooltip. (dev "braid cardbuttons": what the last open card drew)
struct CardButtonSeen {
  std::string label;
  bool named;
  float w, need;
};
std::vector<CardButtonSeen>& cardButtonsSeen() {
  static std::vector<CardButtonSeen> v;
  return v;
}
bool cardButton(App& a, ImDrawList* dl, const char* id, const char* label, ui::Icon icon, bool named, ImVec2 p, float w, float h, const char* hint) {
  cardButtonsSeen().push_back({i18n::tr(label), named, w, labelW(a, label, 16)});
  if (named) return barButton(a, dl, id, label, p, w, h, false, hint);
  const bool hit = barButton(a, dl, id, "", p, w, h, false, hint);
  const bool hov = ImGui::IsItemHovered();
  ui::drawIconBox(dl, icon, ImVec2(std::round(p.x + w * 0.5f), std::round(p.y + h * 0.5f)), std::min(h - 6.0f, 16.0f), hov ? pal().text : pal().textDim);
  const std::string tip = std::string(i18n::tr(label)) + ": " + i18n::tr(hint);
  ui::Tooltip(tip.c_str());
  return hit;
}

// A knob over a parameter id (Front panel): the parameter's own drag, menu and automation.
ImDrawList* dl0(App&) { return ImGui::GetWindowDrawList(); }
void pidKnob(App& a, ParamId pid, const std::string& name, ImVec2 c, float r, float cellW, uint64_t id) {
  const Song& s = a.doc.song();
  auto d = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!d || !cur) return;
  double val = *cur;
  const auto& P = pal();
  if (trackerLook()) {  // the Tracker's value bar: the name above, a sunken bar filled to the value, the value in it
    ImFont* mono = trackerview::monoFont(a);
    const float fs = theme::kFontLabel, bw = cellW - 10, bh = 16;
    const ImVec2 b0(std::round(c.x - bw * 0.5f), std::round(c.y - 2)), b1(b0.x + bw, b0.y + bh);
    const std::string label = fit(a.fontRegular, fs, name.empty() ? d->name : name, bw);
    dl0(a)->AddText(a.fontRegular, fs, ImVec2(b0.x, b0.y - fs - 4), P.textDim, label.c_str());
    ImGui::PushID(static_cast<int>(id & 0x7fffffff));
    ImGui::SetCursorScreenPos(b0);
    ImGui::InvisibleButton((name + "##fk").c_str(), ImVec2(bw, bh));
    pui::dragParamItem(a, pid, *d, val, bw, true);
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    trackerview::bevelBox(dl, b0, b1, true);
    const float t = static_cast<float>(d->toNormalized(val));
    const bool bip = d->min < 0 && d->max > 0;
    const float from = bip ? (b0.x + b1.x) * 0.5f : b0.x + 2, to = b0.x + 2 + (bw - 4) * t;
    dl->AddRectFilled(ImVec2(std::min(from, to), b0.y + 3), ImVec2(std::max(from, to), b1.y - 3), trackerview::valueInk());
    const std::string vs = d->format(val);
    const float vw = mono->CalcTextSizeA(fs, 1e9f, 0, vs.c_str()).x;
    dl->AddText(mono, fs, ImVec2(std::round(c.x - vw * 0.5f), theme::textTop(mono, fs, b0.y, bh)), P.text, vs.c_str());
    return;
  }
  ImGui::PushID(static_cast<int>(id & 0x7fffffff));
  ImGui::SetCursorScreenPos(ImVec2(c.x - r, c.y - r));
  ImGui::InvisibleButton((name + "##fk").c_str(), ImVec2(r * 2, r * 2));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  pui::dragParamItem(a, pid, *d, val, 160.0f, false);
  ImGui::PopID();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float a0 = 0.75f * IM_PI, a1 = 2.25f * IM_PI;
  const float t = static_cast<float>(d->toNormalized(val));
  dl->PathArcTo(c, r - 2, a0, a1, 32);
  dl->PathStroke(theme::mix(P.surface600, P.surface950, 0.3f), 0, 3.0f);
  const bool bip = d->min < 0 && d->max > 0;
  const float from = bip ? (a0 + a1) * 0.5f : a0, to = a0 + (a1 - a0) * t;
  dl->PathArcTo(c, r - 2, std::min(from, to), std::max(from, to), 32);
  dl->PathStroke(P.hot, 0, 3.0f);
  dl->AddCircleFilled(c, r - 6, hov || act ? theme::mix(P.surface600, P.text, 0.08f) : P.surface600, 24);
  const float ang = a0 + (a1 - a0) * t;
  dl->AddLine(ImVec2(c.x + std::cos(ang) * (r - 12), c.y + std::sin(ang) * (r - 12)), ImVec2(c.x + std::cos(ang) * (r - 7), c.y + std::sin(ang) * (r - 7)), P.text, 2.0f);
  const float fs = theme::kFontLabel;
  const std::string label = fit(a.fontRegular, fs, name.empty() ? d->name : name, cellW - 4);
  const float lw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, label.c_str()).x;
  dl->AddText(a.fontRegular, fs, ImVec2(std::round(c.x - lw * 0.5f), c.y + r + 3), P.textDim, label.c_str());
  const std::string vs = d->format(val);
  const float vw = a.fontMono->CalcTextSizeA(fs, 1e9f, 0, vs.c_str()).x;
  dl->AddText(a.fontMono, fs, ImVec2(std::round(c.x - vw * 0.5f), c.y + r + 3 + fs + 2), act ? P.text : P.textDim, vs.c_str());
}

// A knob over a parameter of a device inside a Junction (no parameter id of its own): drag, wheel,
// double click resets; right click: Add to Front panel, Reset. One undo step per drag.
void nodeKnob(App& a, View& v, const br::Dev& dv, const PluginState& st, int k, ImVec2 c, float r, float cellW) {
  const PluginInfo* info = infoOf(st.type);
  if (!info || k < 0 || static_cast<size_t>(k) >= info->params.size() || static_cast<size_t>(k) >= st.params.size()) return;
  const ParamDesc& d = info->params[static_cast<size_t>(k)];
  const auto& P = pal();
  ImGuiIO& io = ImGui::GetIO();
  ImGui::PushID(dv.key.c_str());
  ImGui::PushID(k);
  // cleanup-079: in the Tracker the knob is the Tracker's value bar (as pidKnob draws it): the name above, a
  // sunken bar filled to the value, the value in it; the other layouts keep the round knob.
  const bool tr = trackerLook();
  const float bw = cellW - 10, bh = 16;
  const ImVec2 b0(std::round(c.x - bw * 0.5f), std::round(c.y - 2)), b1(b0.x + bw, b0.y + bh);
  ImGui::SetCursorScreenPos(tr ? b0 : ImVec2(c.x - r, c.y - r));
  ImGui::InvisibleButton((d.name + "##nk").c_str(), tr ? ImVec2(bw, bh) : ImVec2(r * 2, r * 2));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  static double dragNorm = 0;
  double val = d.clamp(st.params[static_cast<size_t>(k)]);
  if (ImGui::IsItemActivated()) dragNorm = d.toNormalized(val);
  double nv = val;
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) nv = d.def;
  else if (act && io.MouseDelta.y != 0) {
    dragNorm = std::clamp(dragNorm - static_cast<double>(io.MouseDelta.y) / 160.0 * (io.KeyShift ? 0.1 : 1.0), 0.0, 1.0);
    nv = d.fromNormalized(dragNorm);
  } else if (hov && io.MouseWheel != 0) {
    nv = d.fromNormalized(std::clamp(d.toNormalized(val) + (io.MouseWheel > 0 ? 0.01 : -0.01), 0.0, 1.0));
  }
  const PluginTarget t = targetOf(v.b, dv);
  if (nv != val) {
    PluginState next = st;
    next.params[static_cast<size_t>(k)] = static_cast<float>(d.clamp(nv));
    setPluginState(a, t, next, "Edit device", 0x42524149ull ^ (t.key() << 8) ^ static_cast<uint64_t>(k));
    val = nv;
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (ImGui::BeginPopupContextItem("##nkm")) {
    ImGui::TextDisabled("%s", d.name.c_str());
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Add to Front panel"))) {
      const br::Result rr = br::addFrontKnob(a.doc, v.b, dv.key, k, d.name);
      says(a, rr);
      v.rev = ~0ull;
    }
    if (ImGui::MenuItem(i18n::tr("Reset"), nullptr, false, val != d.def)) {
      PluginState next = st;
      next.params[static_cast<size_t>(k)] = static_cast<float>(d.def);
      setPluginState(a, t, next, "Reset parameter");
    }
    ImGui::EndPopup();
  }
  if (hov) a.setHint(d.name + ": " + d.format(val) + i18n::tr("   (drag, Shift for fine, double click to reset, right click: Add to Front panel)"));
  ImGui::PopID();
  ImGui::PopID();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float tt = static_cast<float>(d.toNormalized(val));
  if (tr) {
    ImFont* mono = trackerview::monoFont(a);
    const float fs = theme::kFontLabel;
    const std::string label = fit(a.fontRegular, fs, d.name, bw);
    dl->AddText(a.fontRegular, fs, ImVec2(b0.x, b0.y - fs - 4), P.textDim, label.c_str());
    trackerview::bevelBox(dl, b0, b1, true);
    const bool bip = d.min < 0 && d.max > 0;
    const float from = bip ? (b0.x + b1.x) * 0.5f : b0.x + 2, to = b0.x + 2 + (bw - 4) * tt;
    dl->AddRectFilled(ImVec2(std::min(from, to), b0.y + 3), ImVec2(std::max(from, to), b1.y - 3), trackerview::valueInk());
    const std::string vs = d.format(val);
    const float vw = mono->CalcTextSizeA(fs, 1e9f, 0, vs.c_str()).x;
    dl->AddText(mono, fs, ImVec2(std::round(c.x - vw * 0.5f), theme::textTop(mono, fs, b0.y, bh)), P.text, vs.c_str());
    return;
  }
  const float a0 = 0.75f * IM_PI, a1 = 2.25f * IM_PI;
  dl->PathArcTo(c, r - 2, a0, a1, 28);
  dl->PathStroke(theme::mix(P.surface600, P.surface950, 0.3f), 0, 2.5f);
  dl->PathArcTo(c, r - 2, a0, a0 + (a1 - a0) * tt, 28);
  dl->PathStroke(P.hot, 0, 2.5f);
  dl->AddCircleFilled(c, r - 5, hov || act ? theme::mix(P.surface600, P.text, 0.08f) : P.surface600, 20);
  const float ang = a0 + (a1 - a0) * tt;
  dl->AddLine(ImVec2(c.x + std::cos(ang) * (r - 10), c.y + std::sin(ang) * (r - 10)), ImVec2(c.x + std::cos(ang) * (r - 6), c.y + std::sin(ang) * (r - 6)), P.text, 1.6f);
  const float fs = theme::kFontLabel;
  const std::string label = fit(a.fontRegular, fs, d.name, cellW - 4);
  const float lw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, label.c_str()).x;
  dl->AddText(a.fontRegular, fs, ImVec2(std::round(c.x - lw * 0.5f), c.y + r + 2), P.textDim, label.c_str());
  const std::string vs = d.format(val);
  const float vw = a.fontMono->CalcTextSizeA(fs, 1e9f, 0, vs.c_str()).x;
  dl->AddText(a.fontMono, fs, ImVec2(std::round(c.x - vw * 0.5f), c.y + r + 2 + fs + 1), act ? P.text : P.textFaint, vs.c_str());
}

// The device's main parameters (as Row view's device row picks them).
std::vector<int> mainParams(App& a, const br::Board& b, const br::Dev& d, const PluginState& st) {
  std::vector<int> out;
  if (!d.island()) {
    for (const devview::Main& m : devview::mainParams(a, targetOf(b, d))) out.push_back(m.param);
  }
  const PluginInfo* info = infoOf(st.type);
  if (!info) return out;
  for (size_t k = 0; k < info->params.size() && out.size() < 4; ++k) {
    const std::string& n = info->params[k].name;
    if (n.empty() || n.find("(ref.)") != std::string::npos || n.find("Version") != std::string::npos || n.find("Reserved") != std::string::npos) continue;
    if (std::find(out.begin(), out.end(), static_cast<int>(k)) == out.end()) out.push_back(static_cast<int>(k));
  }
  if (out.size() > 4) out.resize(4);
  return out;
}

// ------------------------------------------------------------------ resting (what the engine says)
bool restingNow(const View& v, const br::Dev& d) {
  auto it = v.restNow.find(d.key);
  return it != v.restNow.end() && it->second;
}
void readRest(App& a, View& v) {
  const double now = ImGui::GetTime();
  if (now - v.restAt < 1.0 / 30.0) return;  // previews at most 30 Hz
  v.restAt = now;
  v.restNow.clear();
  v.resting = 0;
  for (const br::Dev& d : v.b.devs) {
    bool rest = false;
    if (d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out) continue;
    if (d.island()) {
      md::JRuntime* rt = nullptr;
      if (d.track) {
        if (auto e = a.builder.effectRuntime(v.b.track, d.slot); e && e->fx) rt = md::junctionRuntime(e->fx.get());
      } else if (auto c = a.builder.channelRuntime(v.b.channel); c && c->gen) {
        rt = md::junctionRuntime(c->gen.get());
      }
      if (rt) {
        md::JStats& s = rt->stats();
        for (int k = 0; k < md::JStats::kMax; ++k)
          if (s.id[static_cast<size_t>(k)].load(std::memory_order_relaxed) == d.node) rest = s.rest[static_cast<size_t>(k)].load(std::memory_order_relaxed) != 0;
      }
    } else if (d.track) {
      if (auto e = a.builder.effectRuntime(v.b.track, d.slot)) {
        const uint64_t n = e->restBlocks.load(std::memory_order_relaxed);
        rest = v.restSeen.count(d.key) && n > v.restSeen[d.key];
        v.restSeen[d.key] = n;
      }
    } else if (auto c = a.builder.channelRuntime(v.b.channel)) {
      rest = c->restingUi.load(std::memory_order_relaxed);
    }
    v.restNow[d.key] = rest;
    v.resting += rest ? 1 : 0;
  }
}

// ------------------------------------------------------------------ the toolbar
void toolbar(App& a, View& v, ImDrawList* dl, ImVec2 p0, float w) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  if (trackerLook()) {
    trackerview::bevelBox(dl, p0, ImVec2(p0.x + w, p0.y + kBarH));
  } else {
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + kBarH), theme::mix(P.surface800, P.surface900, 0.45f));
    dl->AddLine(ImVec2(p0.x, p0.y + kBarH - 1), ImVec2(p0.x + w, p0.y + kBarH - 1), P.line);
  }
  const float bh = 22, by = std::round(p0.y + (kBarH - bh) * 0.5f);
  float x = p0.x + 8;
  x += drawSwitch(a, dl, ImVec2(x, by), bh) + 12;
  // Channel -> track.
  const Channel* c = s.channel(v.ch);
  const int ti = s.mixerIndex(v.tr);
  const std::string chName = c ? (c->name.empty() ? std::string(i18n::tr("Channel")) : c->name) : std::string();
  const std::string trName = ti == 0 ? std::string(i18n::tr("Master")) : ti > 0 ? mixerTrackName(s, static_cast<size_t>(ti)) : std::string();
  // Right side, right to left.
  float rx = p0.x + w - 8;
  auto right = [&](const char* id, const char* label, float bw, bool lit, const char* hint) {
    rx -= bw;
    const bool hit = barButton(a, dl, id, label, ImVec2(rx, by), bw, bh, lit, hint);
    rx -= 6;
    return hit;
  };
  if (right("##brd_menu", "\xE2\x89\xA1", 30, false, i18n::N_("Braid presets and more"))) ImGui::OpenPopup("##brdmenu");
  if (right("Fit##brd", i18n::N_("Fit"), labelW(a, i18n::N_("Fit"), 24), false, i18n::N_("Zoom to show the whole board (F)"))) v.fitAsk = true;
  if (right("Tidy##brd", i18n::N_("Tidy"), labelW(a, i18n::N_("Tidy"), 24), false, i18n::N_("Lay the board out left to right by signal order"))) {
    br::tidy(a.doc, v.b);
    v.rev = ~0ull;
    v.fitAsk = true;
  }
  if (right("+ Add##brd", i18n::N_("+ Add"), labelW(a, i18n::N_("+ Add"), 26), true, i18n::N_("Add a device (or double-click the board)"))) {
    v.addAfter = v.sel;
    v.addCable = -1;
    v.addLayer = false;
    v.addOpen = true;
  }
  if (w >= 820 && right("Panel##brd", i18n::N_("Panel"), labelW(a, i18n::N_("Panel"), 24), v.panel, i18n::N_("Show or hide the right column (Front panel, this braid, connections)"))) v.panel = !v.panel;
  // Show filters.
  int nAudio = 0, nMod = 0, nSide = 0;
  for (const br::Cable& cb : v.b.cables) {
    if (cb.kind == md::JKind::Param) ++nMod;
    else if (cb.toPort == 1) ++nSide;
    else if (cb.kind == md::JKind::Audio) ++nAudio;
  }
  nSide += static_cast<int>(v.b.sidechainFrom.size());
  const float fw = 116;
  const float showX = rx - 3 * (fw + 6) - 44;
  if (showX > x + 140) {
    float sx = showX;
    dl->AddText(a.fontMono, theme::kFontLabel - 1, ImVec2(sx, theme::textTop(a.fontMono, theme::kFontLabel - 1, by, bh)), P.textFaint, i18n::tr("SHOW"));
    sx += 40;
    char n1[16], n2[16], n3[16];
    std::snprintf(n1, sizeof n1, "%d", nAudio), std::snprintf(n2, sizeof n2, "%d", nMod), std::snprintf(n3, sizeof n3, "%d", nSide);
    barButton(a, dl, "Audio##brdshow", i18n::N_("Audio"), ImVec2(sx, by), fw, bh, true, i18n::N_("Audio cables are always shown"), n1);
    sx += fw + 6;
    if (barButton(a, dl, "Modulation##brdshow", i18n::N_("Modulation"), ImVec2(sx, by), fw, bh, v.showMod, i18n::N_("Show every modulation cable (else only the picked device's)"), n2)) v.showMod = !v.showMod;
    sx += fw + 6;
    if (barButton(a, dl, "Sidechain##brdshow", i18n::N_("Sidechain"), ImVec2(sx, by), fw, bh, v.showSc, i18n::N_("Show every sidechain cable (else only the picked device's)"), n3)) v.showSc = !v.showSc;
    rx = showX - 8;
  }
  // The names, in what room is left.
  const float room = rx - x;
  if (room > 40) {
    float nx = x;
    if (!chName.empty()) {
      dl->AddCircleFilled(ImVec2(nx + 4, by + bh * 0.5f), 4, theme::litRole(theme::role::kGraph));
      nx += 13;
      const std::string n = fit(a.fontBold, theme::kFontCaption + 1, chName, room * 0.55f);
      dl->AddText(a.fontBold, theme::kFontCaption + 1, ImVec2(nx, theme::textTop(a.fontBold, theme::kFontCaption + 1, by, bh)), P.text, n.c_str());
      nx += a.fontBold->CalcTextSizeA(theme::kFontCaption + 1, 1e9f, 0, n.c_str()).x + 8;
    }
    if (!trName.empty() && rx - nx > 50) {
      const std::string t = fit(a.fontRegular, theme::kFontLabel + 1, std::string(chName.empty() ? "" : "\xE2\x86\x92  ") + trName, rx - nx - 4);
      dl->AddText(a.fontRegular, theme::kFontLabel + 1, ImVec2(nx, theme::textTop(a.fontRegular, theme::kFontLabel + 1, by, bh)), P.textDim, t.c_str());
    }
  }
  // The menu.
  if (ImGui::BeginPopup("##brdmenu")) {
    if (ImGui::MenuItem(i18n::tr("Save as Braid preset..."))) {
      std::snprintf(v.presetName, sizeof v.presetName, "%s", chName.empty() ? "Braid" : chName.c_str());
      v.saveOpen = true;
    }
    if (ImGui::BeginMenu(i18n::tr("Load Braid preset"))) {
      const std::vector<std::string> names = presetNames(a);
      if (names.empty()) ImGui::TextDisabled("%s", i18n::tr("No Braid presets yet"));
      for (const std::string& n : names)
        if (ImGui::MenuItem(n.c_str())) loadPreset(a, n);
      ImGui::EndMenu();
    }
    ImGui::Separator();
    if (!v.b.alsoFedBy.empty() && v.ch != kNoId && ImGui::MenuItem(i18n::tr("Give this channel its own mixer track"))) {
      const ObjectId own = br::ownTrack(a.doc, v.ch);
      if (own == kNoId) a.notify(i18n::tr("There is no room for another mixer track."), true);
      v.rev = ~0ull;
    }
    if (ImGui::MenuItem(i18n::tr("Tidy the board"))) {
      br::tidy(a.doc, v.b);
      v.rev = ~0ull;
    }
    ImGui::EndPopup();
  }
}

// ------------------------------------------------------------------ the picker
void picker(App& a, View& v) {
  if (v.addOpen) {
    ImGui::OpenPopup("##braidadd");
    v.addOpen = false;
  }
  ImGui::SetNextWindowSizeConstraints(ImVec2(240, 120), ImVec2(300, 420));
  if (!ImGui::BeginPopup("##braidadd")) return;
  auto pick = [&](const std::string& type) {
    doAdd(a, v, type);
    ImGui::CloseCurrentPopup();
  };
  ImGui::BeginChild("##braidaddlist", ImVec2(260, 380));
  const bool layer = v.addLayer;
  const PluginKind kind = layer ? PluginKind::Generator : PluginKind::Effect;
  if (!favui::searchField(kind, pick, "")) {
    const auto favs = favui::favouritesOfKind(kind);
    if (!favs.empty()) {
      ui::Label(i18n::tr("Favourites"));
      ImGui::PushID("favs");
      for (const PluginInfo* p : favs)
        if (favui::pickerRow(*p, false)) pick(p->type);
      ImGui::PopID();
      ImGui::Spacing();
    }
    for (const CatalogGroup& g : catalogGroups(kind)) {
      ui::Label(g.category.c_str());
      ImGui::PushID(g.category.c_str());
      for (const PluginInfo* p : g.items)
        if (favui::pickerRow(*p, false)) pick(p->type);
      ImGui::PopID();
      ImGui::Spacing();
    }
    const auto inst = favui::installedOfKind(kind);
    if (!inst.empty()) {
      ui::Label(i18n::tr("Installed"));
      ImGui::PushID("inst");
      for (const PluginInfo* p : inst)
        if (favui::pickerRow(*p, false)) pick(p->type);
      ImGui::PopID();
    }
    if (!layer && v.ch != kNoId) {
      ImGui::Spacing();
      if (ui::TextButton(i18n::tr("Add an instrument as a layer..."), false, 240, "Layers: the same notes play another instrument too")) v.addLayer = true;
    }
  }
  ImGui::EndChild();
  ImGui::EndPopup();
}

// The parameter list for a modulation cable's target.
void paramPicker(App& a, View& v) {
  if (v.paramOpen) {
    ImGui::OpenPopup("##braidparam");
    v.paramOpen = false;
  }
  if (!ImGui::BeginPopup("##braidparam")) return;
  const int ti = v.b.find(v.paramTo);
  PluginState scratch;
  const PluginState* st = ti >= 0 ? stateOf(a.doc.song(), v.b, v.b.devs[static_cast<size_t>(ti)], &scratch) : nullptr;
  const PluginInfo* info = st ? infoOf(st->type) : nullptr;
  if (!info) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  ImGui::TextDisabled("%s", i18n::tr("Modulate which parameter?"));
  ImGui::Separator();
  ImGui::BeginChild("##brdparamlist", ImVec2(240, std::min(320.0f, 22.0f * static_cast<float>(info->params.size()) + 8)));
  for (size_t k = 0; k < info->params.size(); ++k) {
    const std::string& n = info->params[k].name;
    if (n.empty() || n.find("(ref.)") != std::string::npos) continue;
    ImGui::PushID(static_cast<int>(k));
    if (ImGui::Selectable(n.c_str())) {
      doConnect(a, v, v.paramFrom, v.paramFromPort, v.paramTo, static_cast<int>(k), md::JKind::Param);
      ImGui::CloseCurrentPopup();
    }
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::EndPopup();
}

// ------------------------------------------------------------------ a card
void cardMenu(App& a, View& v) {
  if (!ImGui::BeginPopup("##brdcard")) return;
  const int i = v.b.find(v.menuKey);
  if (i < 0) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  const br::Dev d = v.b.devs[static_cast<size_t>(i)];
  ImGui::TextDisabled("%s", d.name.c_str());
  ImGui::Separator();
  const bool device = d.kind != br::DevKind::Notes && d.kind != br::DevKind::Out;
  if (device && ImGui::MenuItem(isOpen(v, d) ? i18n::tr("Close on the board") : i18n::tr("Open on the board"), "Space")) v.open = isOpen(v, d) ? "" : d.key;
  if (device && isHostedType(d.type) && ImGui::MenuItem(i18n::tr("Show its window"))) openHostedEditor(a, targetOf(v.b, d));
  if (device && (d.track || d.island()) && d.kind != br::DevKind::Instrument && ImGui::MenuItem(i18n::tr("Bypass"), "B", d.mode == md::JMode::Bypass))
    doBypass(a, v, d.key, md::JMode::Bypass);
  if (device && d.island() && ImGui::MenuItem(i18n::tr("Mute"), "M", d.mode == md::JMode::Mute)) doBypass(a, v, d.key, md::JMode::Mute);
  if (device && d.kind == br::DevKind::Effect) {
    if (ImGui::BeginMenu(i18n::tr("Split"))) {
      if (ImGui::MenuItem(i18n::tr("Copy (a parallel path with a dry lane)"))) doSplit(a, v, d.key, br::Split::Copy);
      if (ImGui::MenuItem(i18n::tr("Bands: 2"))) doSplit(a, v, d.key, br::Split::Bands2);
      if (ImGui::MenuItem(i18n::tr("Bands: 3"))) doSplit(a, v, d.key, br::Split::Bands3);
      ImGui::EndMenu();
    }
    float mix = d.mix;
    ImGui::SetNextItemWidth(160);
    if (ImGui::SliderFloat(i18n::tr("Mix"), &mix, 0.0f, 1.0f, "%.2f")) {
      const br::Result r = br::setMix(a.doc, v.b, d.key, mix, 0x4D495842ull ^ std::hash<std::string>{}(d.key));
      says(a, r);
      v.rev = ~0ull;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) a.doc.endGesture();
  }
  if (v.ch != kNoId && (d.kind == br::DevKind::Instrument || d.kind == br::DevKind::Notes) && ImGui::MenuItem(i18n::tr("Add a layer..."))) {
    v.addLayer = true;
    v.addOpen = true;
  }
  if (device && ImGui::MenuItem(i18n::tr("Add a device after it..."))) {
    v.addAfter = d.key, v.addCable = -1, v.addLayer = false, v.addOpen = true;
  }
  if (device && d.island() && ImGui::MenuItem(i18n::tr("Open its Junction"))) {
    if (d.track) a.fxEditor = {v.b.track, d.slot}, a.focusWindow = "###fxeditor";
    else a.settingsChannel = v.b.channel, a.focusWindow = "###channelsettings";
  }
  if (device && (d.island() || d.track) && ImGui::MenuItem(i18n::tr("Remove"), "Del")) doRemove(a, v, d.key);
  ImGui::EndPopup();
}

void cableMenu(App& a, View& v) {
  if (!ImGui::BeginPopup("##brdcable")) return;
  if (v.menuCable < 0 || v.menuCable >= static_cast<int>(v.b.cables.size())) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  const br::Cable c = v.b.cables[static_cast<size_t>(v.menuCable)];
  if (c.kind != md::JKind::Param && ImGui::MenuItem(i18n::tr("Insert a device here..."))) {
    v.addAfter.clear(), v.addCable = v.menuCable, v.addLayer = false, v.addOpen = true;
  }
  if (ImGui::MenuItem(i18n::tr("Remove this cable"))) {
    const br::Result r = br::disconnect(a.doc, v.b, v.menuCable);
    says(a, r);
    v.rev = ~0ull;
  }
  ImGui::EndPopup();
}

// The body of an open card: its picture, main knobs, and its buttons.
void openBody(App& a, View& v, const br::Dev& d, const ImRect& r, float z) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  PluginState scratch;
  const PluginState* st = stateOf(a.doc.song(), v.b, d, &scratch);
  if (!st) return;
  ++v.drawnEditors;
  const float pad = 10 * z;
  const ImVec2 b0(r.Min.x + pad, r.Min.y + kHead * z + 6 * z), b1(r.Max.x - pad, r.Max.y - pad);
  const PluginTarget t = targetOf(v.b, d);
  const bool hosted = isHostedType(d.type);
  // The picture (plain built-ins with a compact view).
  float px = b0.x;
  const float pic = !d.island() && !hosted ? devview::width(a, t) : 0;
  // (c080-hype-bugs: zoomed far out the picture stays, smaller, while there is room for one: the card kept
  // only its two buttons, an empty box)
  const float bh = std::max(22 * z, 18.0f);  // (the buttons' text keeps its size too)
  // (the picture ends above the button row, which spans the card's whole width under it)
  if (const float side = std::min(b1.y - b0.y - bh - 8 * z, std::max(80.0f * z, (b1.x - b0.x) * 0.42f)); pic > 0 && side >= 24.0f) {
    devview::draw(a, t, b0, ImVec2(b0.x + side, b0.y + side));
    px = b0.x + side + 10 * z;
  }
  // Knobs.
  const std::vector<int> ks = hosted ? std::vector<int>{} : mainParams(a, v.b, d, *st);
  // c080-hype-bugs: the knobs' names and values are drawn at the interface's text size whatever the board's
  // zoom (and the built-ins' knob too), so the cells never shrink below what those need: before, at zoom
  // 0.8 (or a Fit that made the cards tall, the knobs in one column) a knob's name ran into the knob below.
  // Knobs with no room left (zoomed far out) are left out: the card keeps its picture and its buttons.
  const float rad = 14 * z;
  const float cell = std::max(84 * z, 64.0f);  // room for a two-word name under each knob
  const float knobH = d.island() ? 2 * rad + 4 * z + 2 * theme::kFontLabel + 6 : pui::knobCellHeight(pui::KnobSmall);
  // The knobs on a grid of whole cells beside the picture: a second row when one does not hold them.
  const int perRow = static_cast<int>((b1.x - px) / cell);
  const float rowH = std::max(2 * rad + 40 * z, knobH + 8), bottom = b1.y - bh - 6 * z;
  for (size_t i = 0; i < ks.size() && perRow > 0; ++i) {
    const int col = static_cast<int>(i) % perRow, row = static_cast<int>(i) / perRow;
    const float kx = px + static_cast<float>(col) * cell, ky = b0.y + static_cast<float>(row) * rowH;
    if (ky + knobH > bottom) break;
    const int k = ks[i];
    const ImVec2 c(kx + cell * 0.5f, ky + rad + 4 * z);
    // cleanup-079: the Tracker's value bars in the Tracker (a built-in's too), the round knobs elsewhere
    if (d.island()) nodeKnob(a, v, d, *st, k, c, rad, cell);
    else if (trackerLook()) pidKnob(a, t.pid(k), "", c, rad, cell, t.key() * 131 + static_cast<uint64_t>(k));
    else pui::knobAt(a, t, k, ImVec2(kx, ky), nullptr, pui::KnobSmall, cell);
  }
  if (hosted) {
    const char* msg = i18n::tr("Its own interface opens in its window.");
    dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(b0.x, b0.y + 4), P.textDim, msg);
  }
  // Buttons on one row along the bottom, across the card's whole width (under the picture): their names
  // when both fit at the interface's text size, else their icons, the name in the tooltip (zoomed out).
  const float gap = 8 * z, bw = std::floor((b1.x - b0.x - gap) * 0.5f);
  const ImVec2 row(b0.x, b1.y - bh);
  const char* more = hosted ? i18n::N_("Show its window") : d.island() ? i18n::N_("Open its Junction") : i18n::N_("All settings");
  const bool named = std::max(labelW(a, "Collapse", 16), labelW(a, more, 16)) <= bw;
  if (cardButton(a, dl, "Collapse##brdopen", i18n::N_("Collapse"), ui::Icon::ChevronUp, named, row, bw, bh, i18n::N_("Close the device on the board (Space)")))
    v.open.clear();
  if (cardButton(a, dl, "More##brdopen", more, ui::Icon::WindowPopout, named, ImVec2(b1.x - bw, row.y), bw, bh,
                 i18n::N_("Every control of the device, in its window"))) {
    if (hosted) openHostedEditor(a, t);
    else if (d.track) a.fxEditor = {v.b.track, d.slot}, a.focusWindow = "###fxeditor";
    else a.settingsChannel = v.b.channel, a.focusWindow = "###channelsettings";
  }
}

void drawCard(App& a, View& v, const Look& k, ImDrawList* dl, const br::Dev& d, const ImRect& r, float z, bool dim, bool hovered) {
  const auto& P = pal();
  const bool selected = v.sel == d.key;
  const bool open = isOpen(v, d);
  const float alpha = dim ? 0.45f : 1.0f;
  const float rad = k.radius * z;
  ImU32 fill = hovered || selected ? k.cardHov : k.card;
  if (d.mode == md::JMode::Bypass || d.mode == md::JMode::Mute) fill = theme::mix(fill, k.board, 0.4f);
  if (trackerLook()) {  // the Tracker's raised bevel box; picked: the hot edge inside it
    trackerview::bevelBox(dl, r.Min, r.Max);
    if (dim || d.mode != md::JMode::On) dl->AddRectFilled(r.Min, r.Max, theme::withAlpha(P.surface950, dim ? 0.45f : 0.3f));
    if (selected || open) dl->AddRect(ImVec2(r.Min.x + 1, r.Min.y + 1), ImVec2(r.Max.x - 1, r.Max.y - 1), k.cardSel, 0, 0, 1.0f);
  } else {
    dl->AddRectFilled(ImVec2(r.Min.x + 1, r.Min.y + 2), ImVec2(r.Max.x + 1, r.Max.y + 2), theme::withAlpha(P.surface950, 0.35f * alpha), rad);
    dl->AddRectFilled(r.Min, r.Max, theme::withAlpha(fill, alpha), rad);
    dl->AddRect(r.Min, r.Max, theme::withAlpha(selected || open ? k.cardSel : k.cardLine, alpha), rad, 0, selected || open ? 1.5f : 1.0f);
  }
  // Header: lamp, name, a quiet note on the right.
  const float fs = (theme::kFontCaption + 1) * std::clamp(z, 0.75f, 1.25f);
  float x = r.Min.x + 10 * z;
  const float hy = r.Min.y, hh = kHead * z;
  if (d.kind != br::DevKind::Notes && d.kind != br::DevKind::Out) {
    dl->AddCircleFilled(ImVec2(x + 3 * z, hy + hh * 0.5f + 1), 3.5f * z, theme::withAlpha(ledFor(d, k), alpha));
    x += 12 * z;
  }
  std::string note;
  if (restingNow(v, d)) note = i18n::tr("rests");
  else if (d.mode == md::JMode::Bypass) note = i18n::tr("bypass");
  else if (d.mode == md::JMode::Mute) note = i18n::tr("muted");
  else if (d.mix < 0.999f && d.kind == br::DevKind::Effect) note = std::to_string(static_cast<int>(std::lround(d.mix * 100))) + "%";
  float nw = 0;
  if (!note.empty() && r.GetWidth() > 110 * z) {
    nw = a.fontMono->CalcTextSizeA(theme::kFontLabel - 1, 1e9f, 0, note.c_str()).x;
    dl->AddText(a.fontMono, theme::kFontLabel - 1, ImVec2(r.Max.x - 8 * z - nw, theme::textTop(a.fontMono, theme::kFontLabel - 1, hy + 1, hh)),
                theme::withAlpha(k.faint, alpha), note.c_str());
  }
  const std::string name = fit(a.fontBold, fs, d.name, r.Max.x - x - nw - 14 * z);
  const bool small = d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out;
  const float nx = small ? std::round(r.Min.x + (r.GetWidth() - a.fontBold->CalcTextSizeA(fs, 1e9f, 0, name.c_str()).x) * 0.5f) : x;
  dl->AddText(a.fontBold, fs, ImVec2(nx, theme::textTop(a.fontBold, fs, hy + 1, hh)), theme::withAlpha(d.mode == md::JMode::On ? k.text : k.dim, alpha),
              name.c_str());
  if (open) return;
  // Preview well.
  const ImVec2 w0(r.Min.x + 8 * z, hy + hh + 2 * z), w1(r.Max.x - 8 * z, r.Max.y - 7 * z);
  if (w1.y - w0.y < 8) return;
  if (trackerLook()) trackerview::bevelBox(dl, w0, w1, true);
  else dl->AddRectFilled(w0, w1, theme::withAlpha(k.well, alpha), 3 * z);
  const trackerview::Aliased hard(trackerLook() ? dl : nullptr);  // the Tracker's hard-edged glyphs
  const ImU32 ink = theme::withAlpha(d.kind == br::DevKind::Instrument ? theme::litRole(theme::role::kPlay)
                                     : d.kind == br::DevKind::Modulator ? theme::litRole(theme::role::kGraph)
                                                                         : theme::mix(k.dim, P.hot, 0.25f),
                                     alpha * (restingNow(v, d) ? 0.4f : 0.9f));
  const float cy = (w0.y + w1.y) * 0.5f, hgt = (w1.y - w0.y) * 0.32f;
  if (d.kind == br::DevKind::Notes) {  // a few keys
    const int keys = 7;
    const float kw = (w1.x - w0.x - 8) / keys;
    for (int q = 0; q < keys; ++q) dl->AddRectFilled(ImVec2(w0.x + 4 + q * kw + 1, w0.y + 3), ImVec2(w0.x + 4 + (q + 1) * kw - 1, w1.y - 3), theme::withAlpha(P.keyWhite, alpha));
    for (int q : {0, 1, 3, 4, 5})
      dl->AddRectFilled(ImVec2(w0.x + 4 + (q + 0.65f) * kw, w0.y + 3), ImVec2(w0.x + 4 + (q + 1.35f) * kw, cy + 1), theme::withAlpha(P.keyBlack, alpha));
    return;
  }
  if (d.kind == br::DevKind::Out) {
    const float bw = 5 * z;
    for (int q = 0; q < 2; ++q) {
      const float bx = (w0.x + w1.x) * 0.5f + (q ? 2 : -2 - bw);
      dl->AddRectFilled(ImVec2(bx, w0.y + 4), ImVec2(bx + bw, w1.y - 4), theme::withAlpha(P.surface600, alpha), 1);
      dl->AddRectFilled(ImVec2(bx, cy - 2), ImVec2(bx + bw, w1.y - 4), theme::withAlpha(P.meterLow, alpha), 1);
    }
    return;
  }
  // A plain built-in with a compact view draws it (no input: the card takes the clicks), at any
  // zoom and whether picked or not: each card always shows its own device.
  const PluginTarget t = targetOf(v.b, d);
  if (!d.island() && !isHostedType(d.type) && devview::width(a, t) > 0 && w1.x - w0.x > 24) {
    ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
    devview::draw(a, t, ImVec2(w0.x + 1, w0.y + 1), ImVec2(w1.x - 1, w1.y - 1));
    ImGui::PopItemFlag();
    if (dim) dl->AddRectFilled(w0, w1, theme::withAlpha(k.board, 0.55f));
    v.previewOf[d.key] = "view";
    return;
  }
  // Otherwise (a device inside a Junction, a hosted plugin) a quiet glyph of its kind: a decay for
  // delays and reverbs, a response for filters and EQs, a transfer curve for dynamics and drive.
  const Preview pk = previewKind(d);
  v.previewOf[d.key] = previewName(pk);
  drawPreview(dl, pk, w0, w1, ink, hgt);
}

// ------------------------------------------------------------------ previews
Preview previewKind(const br::Dev& d) {
  if (d.kind == br::DevKind::Modulator) return Preview::Wave;
  if (d.kind == br::DevKind::Instrument) return Preview::Saw;
  if (d.kind == br::DevKind::NoteFx) return Preview::Steps;
  std::string cat;
  if (const PluginInfo* p = infoOf(d.type)) cat = p->category;
  std::string t = d.type;
  for (char& ch : cat) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  if (cat.find("reverb") != std::string::npos || cat.find("delay") != std::string::npos || t.find("verb") != std::string::npos ||
      t.find("delay") != std::string::npos || t.find("echo") != std::string::npos)
    return Preview::Decay;
  if (cat.find("filter") != std::string::npos || cat.find("eq") != std::string::npos || t.find("eq") != std::string::npos || t.find("filter") != std::string::npos)
    return Preview::Response;
  if (cat.find("dynamic") != std::string::npos || t.find("comp") != std::string::npos || t.find("limit") != std::string::npos || t.find("gate") != std::string::npos)
    return Preview::Transfer;
  if (cat.find("distort") != std::string::npos || t.find("dist") != std::string::npos || t.find("clip") != std::string::npos || t.find("shap") != std::string::npos)
    return Preview::Drive;
  if (cat.find("modulation") != std::string::npos || t.find("chorus") != std::string::npos || t.find("flang") != std::string::npos || t.find("phas") != std::string::npos)
    return Preview::Wave;
  return Preview::Level;
}
const char* previewName(Preview k) {
  switch (k) {
    case Preview::Decay: return "decay";
    case Preview::Response: return "response";
    case Preview::Transfer: return "transfer";
    case Preview::Drive: return "drive";
    case Preview::Wave: return "wave";
    case Preview::Saw: return "saw";
    case Preview::Steps: return "steps";
    default: return "level";
  }
}
void drawPreview(ImDrawList* dl, Preview k, ImVec2 w0, ImVec2 w1, ImU32 ink, float hgt) {
  constexpr int n = 32;
  ImVec2 pts[n];
  const float cy = (w0.y + w1.y) * 0.5f;
  for (int q = 0; q < n; ++q) {
    const float u = static_cast<float>(q) / (n - 1);
    float y = 0;
    switch (k) {
      case Preview::Decay: y = (u < 0.06f ? u / 0.06f : std::exp(-(u - 0.06f) * 5.0f)) * 2.0f - 1.0f; break;
      case Preview::Response: y = 0.55f * std::tanh((u - 0.18f) * 14.0f) - 0.45f * std::tanh((u - 0.82f) * 14.0f) - 0.4f; break;
      case Preview::Transfer: y = u < 0.55f ? 2.0f * u - 1.0f : 0.1f + (u - 0.55f) * 0.5f; break;
      case Preview::Drive: y = std::tanh(4.0f * (u - 0.5f)); break;
      case Preview::Wave: y = std::sin(u * 6.2832f * 1.5f); break;
      case Preview::Saw: y = 1.0f - 2.0f * std::fmod(u * 3.0f, 1.0f); break;
      case Preview::Steps: y = std::floor(u * 6.0f) / 3.0f - 1.0f; break;
      default: y = 0.0f; break;
    }
    pts[q] = ImVec2(w0.x + 6 + u * (w1.x - w0.x - 12), cy - y * hgt);
  }
  dl->AddPolyline(pts, n, ink, 0, 1.4f);
}

// ------------------------------------------------------------------ the right column
void panelTitle(App& a, ImDrawList* dl, ImVec2 p, const char* text) {
  if (trackerLook()) trackerview::boxTitle(a, ImVec2(p.x - 2, p.y - 2), text);
  else dl->AddText(a.fontBold, theme::kFontCaption + 1, p, pal().text, text);
}
void panelBox(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const char* title) {
  const auto& P = pal();
  if (trackerLook()) {
    trackerview::bevelBox(dl, p0, p1);
  } else {
    dl->AddRectFilled(p0, p1, theme::mix(P.surface800, P.surface700, 0.4f), 6);
    dl->AddRect(p0, p1, P.line, 6);
  }
  if (title) panelTitle(a, dl, ImVec2(p0.x + 12, p0.y + 9), title);
}

void frontPanel(App& a, View& v, ImDrawList* dl, ImVec2 p0, float w, float& y) {
  const auto& P = pal();
  const std::vector<br::ShownKnob> ks = br::frontKnobs(a.doc.song(), v.ch, v.tr);
  const float h = 214;
  const ImVec2 q(p0.x + w, y + h);
  panelBox(a, dl, ImVec2(p0.x, y), q, i18n::tr("Front panel"));
  char cnt[32];
  std::snprintf(cnt, sizeof cnt, "%zu of %d", ks.size(), br::kFrontMax);
  const float cw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, cnt).x;
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x - 12 - cw, y + 11), P.textFaint, cnt);
  const int pages = std::max(1, (static_cast<int>(ks.size()) + kFrontPage - 1) / kFrontPage);
  v.frontPage = std::clamp(v.frontPage, 0, pages - 1);
  if (pages > 1) {
    if (barButton(a, dl, "<##brdfp", "<", ImVec2(q.x - cw - 72, y + 6), 22, 20, false, i18n::N_("Earlier knobs"))) v.frontPage = std::max(0, v.frontPage - 1);
    if (barButton(a, dl, ">##brdfp", ">", ImVec2(q.x - cw - 46, y + 6), 22, 20, false, i18n::N_("More knobs"))) v.frontPage = std::min(pages - 1, v.frontPage + 1);
  }
  const float cell = (w - 24) / 3.0f, r = 17;
  if (ks.empty()) {
    const char* m1 = i18n::tr("Right-click a knob: Add to Front panel");
    dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(p0.x + 12, y + 80), P.textFaint, m1);
  }
  for (int i = 0; i < kFrontPage; ++i) {
    const int idx = v.frontPage * kFrontPage + i;
    const ImVec2 c(p0.x + 12 + cell * (static_cast<float>(i % 3) + 0.5f), y + 52 + static_cast<float>(i / 3) * 74);
    if (idx >= static_cast<int>(ks.size())) {  // a free place: a faint ring, calm (filled from any knob's menu)
      if (!ks.empty() && trackerLook())
        dl->AddRect(ImVec2(std::round(c.x - (cell - 10) * 0.5f), std::round(c.y - 2)), ImVec2(std::round(c.x + (cell - 10) * 0.5f), std::round(c.y + 14)),
                    theme::withAlpha(P.textFaint, 0.3f));
      else if (!ks.empty()) dl->AddCircle(c, r - 2, theme::withAlpha(P.textFaint, 0.35f), 28, 1.0f);
      continue;
    }
    pidKnob(a, ks[static_cast<size_t>(idx)].pid, ks[static_cast<size_t>(idx)].name, c, r, cell, 0x464B0000ull + static_cast<uint64_t>(idx));
  }
  // Snapshots.
  const std::vector<std::string> snaps = br::snapshotNames(a.doc.song(), v.ch, v.tr);
  const float sy = y + h - 34, sw = (w - 24 - 2 * 6) / 3.0f;
  float sx = p0.x + 12;
  for (size_t i = 0; i < snaps.size() && i < 2; ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (barButton(a, dl, (snaps[i] + "##brdsnap").c_str(), snaps[i].c_str(), ImVec2(sx, sy), sw, 24, false, i18n::N_("Recall these Front panel values"))) {
      const br::Result rr = br::recallSnapshot(a.doc, v.ch, v.tr, static_cast<int>(i));
      says(a, rr);
    }
    ImGui::PopID();
    sx += sw + 6;
  }
  if (!ks.empty() && barButton(a, dl, "+ Store##brdsnap", i18n::N_("+ Store"), ImVec2(sx, sy), sw, 24, false, i18n::N_("Store the Front panel's values as a snapshot"))) {
    char nm[24];
    std::snprintf(nm, sizeof nm, "%s %zu", i18n::tr("Snap"), snaps.size() + 1);
    const br::Result rr = br::storeSnapshot(a.doc, v.ch, v.tr, snaps.empty() ? i18n::tr("Dry") : snaps.size() == 1 ? i18n::tr("Wide") : nm);
    says(a, rr);
  }
  y += h + 10;
}

void figures(App& a, View& v, ImDrawList* dl, ImVec2 p0, float w, float& y, float bottom) {
  const auto& P = pal();
  const float h = std::min(150.0f, bottom - y);
  if (h < 60) return;
  const ImVec2 q(p0.x + w, y + h);
  panelBox(a, dl, ImVec2(p0.x, y), q, nullptr);
  const int si = v.b.find(v.sel);
  if (si >= 0 && v.b.devs[static_cast<size_t>(si)].kind != br::DevKind::Notes && v.b.devs[static_cast<size_t>(si)].kind != br::DevKind::Out) {
    // The picked device's connections.
    const br::Dev& d = v.b.devs[static_cast<size_t>(si)];
    panelTitle(a, dl, ImVec2(p0.x + 12, y + 9), fit(a.fontBold, theme::kFontCaption + 1, d.name, w - 24).c_str());
    float ry = y + 32;
    int shown = 0;
    for (size_t ci = 0; ci < v.b.cables.size() && ry + 20 < q.y; ++ci) {
      const br::Cable& c = v.b.cables[ci];
      if (c.from != si && c.to != si) continue;
      const br::Dev& o = v.b.devs[static_cast<size_t>(c.from == si ? c.to : c.from)];
      std::string line = std::string(c.from == si ? "\xE2\x86\x92 " : "\xE2\x86\x90 ") + o.name;
      if (c.kind == md::JKind::Param) line += std::string("  \xC2\xB7  ") + i18n::tr("modulation");
      else if (c.toPort == 1) line += std::string("  \xC2\xB7  ") + i18n::tr("sidechain");
      dl->AddText(a.fontRegular, theme::kFontLabel + 1, ImVec2(p0.x + 12, ry + 2), P.textDim, fit(a.fontRegular, theme::kFontLabel + 1, line, w - 56).c_str());
      ImGui::PushID(static_cast<int>(ci));
      if (barButton(a, dl, "x##brdcon", "\xC3\x97", ImVec2(q.x - 34, ry), 22, 20, false, i18n::N_("Remove this cable"))) {
        const br::Result r = br::disconnect(a.doc, v.b, static_cast<int>(ci));
        says(a, r);
        v.rev = ~0ull;
      }
      ImGui::PopID();
      ry += 24;
      ++shown;
    }
    if (!shown) dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(p0.x + 12, ry), P.textFaint, i18n::tr("No cables"));
  } else {
    panelTitle(a, dl, ImVec2(p0.x + 12, y + 9), i18n::tr("This braid"));
    int devices = 0;
    for (const br::Dev& d : v.b.devs) devices += d.kind != br::DevKind::Notes && d.kind != br::DevKind::Out ? 1 : 0;
    char l1[48], l2[48], l3[48];
    std::snprintf(l1, sizeof l1, "%d, %d %s", devices, v.resting, i18n::tr("resting"));
    std::snprintf(l2, sizeof l2, "%.1f ms, %s", static_cast<double>(v.latency) * 1000.0 / 44100.0, i18n::tr("aligned"));
    std::snprintf(l3, sizeof l3, "%d %s, %d %s", v.b.plain, i18n::tr("plain"), v.b.islands, v.b.islands == 1 ? i18n::tr("Junction") : i18n::tr("Junctions"));
    const char* names[3] = {i18n::tr("Devices"), i18n::tr("Latency"), i18n::tr("In Row view")};
    const char* vals[3] = {l1, l2, l3};
    for (int r = 0; r < 3; ++r) {
      const float ry = y + 34 + static_cast<float>(r) * 24;
      if (ry + 18 > q.y) break;
      dl->AddText(a.fontRegular, theme::kFontLabel + 1, ImVec2(p0.x + 12, ry), P.textDim, names[r]);
      const float vw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, vals[r]).x;
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x - 12 - vw, ry + 1), P.text, vals[r]);
    }
    if (!v.b.alsoFedBy.empty() && y + 34 + 3 * 24 + 18 < q.y) {
      std::string fed = i18n::tr("Also fed by:");
      for (ObjectId id : v.b.alsoFedBy)
        if (const Channel* c = a.doc.song().channel(id)) fed += " " + c->name;
      dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(p0.x + 12, y + 34 + 3 * 24), P.textFaint, fit(a.fontRegular, theme::kFontLabel, fed, w - 24).c_str());
    }
  }
  y += h + 10;
}

// ------------------------------------------------------------------ keys
void keys(App& a, View& v, bool boardHovered) {
  if (ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive()) return;
  if (!boardHovered && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
  const int i = v.b.find(v.sel);
  const bool device = i >= 0 && v.b.devs[static_cast<size_t>(i)].kind != br::DevKind::Notes && v.b.devs[static_cast<size_t>(i)].kind != br::DevKind::Out;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    if (!v.open.empty()) v.open.clear();
    else v.sel.clear();
  }
  if (ImGui::IsKeyPressed(ImGuiKey_F, false)) v.fitAsk = true;
  if (!device) return;
  const std::string key = v.sel;
  if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) v.open = v.open == key ? "" : key;
  if (ImGui::IsKeyPressed(ImGuiKey_B, false)) doBypass(a, v, key, md::JMode::Bypass);
  if (ImGui::IsKeyPressed(ImGuiKey_M, false)) doBypass(a, v, key, md::JMode::Mute);
  if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) doRemove(a, v, key);
}

// ------------------------------------------------------------------ the board
void board(App& a, View& v, ImVec2 p0, ImVec2 size) {
  const Look k = look();
  ImGui::SetCursorScreenPos(p0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##braidboard", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 c0 = ImGui::GetWindowPos(), c1(c0.x + size.x, c0.y + size.y);
  if (trackerLook()) trackerview::bevelBox(dl, c0, c1, true);  // the Tracker's sunken field
  else dl->AddRectFilled(c0, c1, k.board);
  ImGuiIO& io = ImGui::GetIO();
  const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  // Fit: the whole board in view (zoom 0.6 .. 1.25); a card opening or closing makes room again.
  if (v.open != v.openSeen) v.openSeen = v.open, v.fitAsk = true;
  if (v.fitAsk) {
    const float bw = static_cast<float>(v.b.cols + (v.open.empty() ? 0 : 1)) * kCellW + kMargin * 2;
    const int rows = v.b.rows + (v.open.empty() ? 0 : 1);
    kCardH = kCardH0, kCellH = kCardH0 + kRowGap;
    const float bh = static_cast<float>(rows) * kCellH + kMargin * 2 + kZoneTop;
    v.zoom = std::clamp(std::min(size.x / bw, size.y / (bh - static_cast<float>(rows) * (kCardH - kCardH0))), 0.6f, 1.25f);
    v.zoom = std::floor(v.zoom * 20.0f) / 20.0f;
    // Height to spare (a wide, short chain): taller cards with bigger previews, on the same grid.
    const float roomRow = ((size.y / v.zoom - kMargin * 2 - kZoneTop) / static_cast<float>(rows) - kRowGap);
    v.tall = std::clamp(std::floor(roomRow / kCardH0 * 10.0f) / 10.0f, 1.0f, 1.6f);
    kCardH = std::round(kCardH0 * v.tall), kCellH = kCardH + kRowGap;
    const float usedW = bw * v.zoom, usedH = bh * v.zoom;
    v.pan = ImVec2(std::max(0.0f, std::round((size.x - usedW) * 0.5f)), std::max(0.0f, std::round((size.y - usedH) * 0.5f)));
    v.fitAsk = false;
  }
  kCardH = std::round(kCardH0 * v.tall), kCellH = kCardH + kRowGap;
  const float z = v.zoom;
  Geo g;
  g.z = z;
  g.o = ImVec2(std::round(c0.x + v.pan.x + kMargin * z), std::round(c0.y + v.pan.y + (kZoneTop + kMargin * 0.5f) * z));
  if (const int oi = v.b.find(v.open); oi >= 0) g.openCol = v.b.devs[static_cast<size_t>(oi)].col, g.openRow = v.b.devs[static_cast<size_t>(oi)].row;
  // Pan with the middle button or Space-less drag on empty board; wheel zooms with Ctrl, scrolls otherwise.
  if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) v.pan = ImVec2(v.pan.x + io.MouseDelta.x, v.pan.y + io.MouseDelta.y);
  if (hovered && io.MouseWheel != 0 && !ImGui::IsAnyItemHovered()) {
    if (io.KeyCtrl || io.KeySuper) {
      const float nz = std::clamp(v.zoom * (io.MouseWheel > 0 ? 1.1f : 1.0f / 1.1f), 0.5f, 1.6f);
      const ImVec2 m = io.MousePos;
      v.pan.x = m.x - c0.x - (m.x - c0.x - v.pan.x) * nz / v.zoom;
      v.pan.y = m.y - c0.y - (m.y - c0.y - v.pan.y) * nz / v.zoom;
      v.zoom = nz;
    } else {
      v.pan.y += io.MouseWheel * 40.0f;
    }
  }
  if (hovered && io.MouseWheelH != 0) v.pan.x += io.MouseWheelH * 40.0f;
  // Zones: captions and the seam.
  std::vector<ImRect> rects(v.b.devs.size());
  for (size_t i = 0; i < v.b.devs.size(); ++i) rects[i] = cardRect(v, g, v.b.devs[i]);
  const Song& s = a.doc.song();
  const Channel* ch = s.channel(v.ch);
  const float capY = c0.y + v.pan.y + 8;
  const float capFs = theme::kFontLabel - 1;
  if (ch) {
    const std::string cap = std::string(i18n::tr("CHANNEL")) + "  \xC2\xB7  " + ch->name;
    dl->AddText(a.fontMono, capFs, ImVec2(g.o.x, capY), k.zoneText, cap.c_str());
  }
  if (v.tr != kNoId && v.b.seamCol > 0 && ch) {
    int seamCol = v.b.seamCol;
    if (g.openCol >= 0 && seamCol > g.openCol) ++seamCol;
    const float sx = std::round(g.o.x + (static_cast<float>(seamCol) * kCellW - (kCellW - kCardW) * 0.5f) * z);
    for (float y = capY; y < c1.y - 4; y += 8) dl->AddLine(ImVec2(sx, y), ImVec2(sx, std::min(y + 4, c1.y)), k.seam);
    const int ti = s.mixerIndex(v.tr);
    std::string cap = std::string(i18n::tr("MIXER TRACK")) + "  \xC2\xB7  " + (ti == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, static_cast<size_t>(ti)));
    dl->AddText(a.fontMono, capFs, ImVec2(sx + 12, capY), k.zoneText, cap.c_str());
  }
  if (!v.b.alsoFedBy.empty()) {
    std::string fed = i18n::tr("ALSO FED BY:");
    for (ObjectId id : v.b.alsoFedBy)
      if (const Channel* c = s.channel(id)) fed += " " + c->name;
    const float fw = a.fontMono->CalcTextSizeA(capFs, 1e9f, 0, fed.c_str()).x;
    dl->AddText(a.fontMono, capFs, ImVec2(c1.x - 14 - fw, capY), k.zoneText, fed.c_str());
  }
  // What the pointer is over.
  const ImVec2 m = io.MousePos;
  int hoverCard = -1;
  for (size_t i = 0; i < rects.size(); ++i)
    if (rects[i].Contains(m)) hoverCard = static_cast<int>(i);
  if (!hovered) hoverCard = -1;
  const int si = v.b.find(v.sel);
  // Cables (under the cards). Audio always; modulation and sidechain when shown or picked.
  const float gap = (kCellW - kCardW) * z;
  float boardBottom = c0.y;
  for (const ImRect& r : rects) boardBottom = std::max(boardBottom, r.Max.y);
  int hoverCable = -1;
  float hoverDist = 6.0f;
  std::vector<std::pair<int, std::vector<ImVec2>>> drawn;
  for (size_t ci = 0; ci < v.b.cables.size(); ++ci) {
    const br::Cable& c = v.b.cables[ci];
    if (c.from < 0 || c.to < 0) continue;
    const bool mine = si >= 0 && (c.from == si || c.to == si);
    const bool mod = c.kind == md::JKind::Param, side = c.kind == md::JKind::Audio && c.toPort == 1;
    if (mod && !v.showMod && !mine) continue;
    if (side && !v.showSc && !mine) continue;
    const ImRect& a0 = rects[static_cast<size_t>(c.from)];
    const ImRect& b0 = rects[static_cast<size_t>(c.to)];
    const ImVec2 p = outPort(a0, c.fromPort, v.outs[static_cast<size_t>(c.from)], z);
    const ImVec2 q = mod ? ImVec2(b0.Min.x + 14 * z, b0.Min.y) : inPort(b0, c.toPort, z);
    ImVec2 pts[6];
    int n = 0;
    if (mod) {  // modulation drops onto the card's top
      const float my = std::round(std::min(p.y, q.y - 10 * z));
      pts[0] = p, pts[1] = ImVec2(p.x + gap * 0.35f, p.y), pts[2] = ImVec2(p.x + gap * 0.35f, my), pts[3] = ImVec2(q.x, my), pts[4] = q;
      n = 5;
    } else {
      n = route(p, q, gap, boardBottom + 14 * z, pts);
      // A forward cable that would run through cards (a dry lane or a parallel path skipping
      // devices) goes round under them instead of hiding behind them.
      if (n == 4) {
        float lane = -1;
        for (size_t j = 0; j < rects.size(); ++j) {
          if (static_cast<int>(j) == c.from || static_cast<int>(j) == c.to) continue;
          const ImRect& o = rects[j];
          const bool acrossP = o.Min.y <= p.y && o.Max.y >= p.y && o.Max.x > pts[0].x && o.Min.x < pts[1].x;
          const bool acrossQ = o.Min.y <= q.y && o.Max.y >= q.y && o.Max.x > pts[2].x && o.Min.x < pts[3].x;
          if (acrossP || acrossQ) lane = std::max(lane, o.Max.y);
        }
        if (lane > 0) {
          const float x1 = std::round(p.x + gap * 0.5f), x2 = std::round(q.x - gap * 0.5f), y = std::round(lane + 10 * z);
          pts[0] = p, pts[1] = ImVec2(x1, p.y), pts[2] = ImVec2(x1, y), pts[3] = ImVec2(x2, y), pts[4] = ImVec2(x2, q.y), pts[5] = q;
          n = 6;
        }
      }
    }
    const float dist = hovered && hoverCard < 0 ? distToPolyline(m, pts, n) : 1e9f;
    if (dist < hoverDist) hoverDist = dist, hoverCable = static_cast<int>(ci);
    drawn.push_back({static_cast<int>(ci), std::vector<ImVec2>(pts, pts + n)});
  }
  for (const auto& [ci, pts] : drawn) {
    const br::Cable& c = v.b.cables[static_cast<size_t>(ci)];
    const bool mine = si >= 0 && (c.from == si || c.to == si);
    const bool mod = c.kind == md::JKind::Param, side = c.kind == md::JKind::Audio && c.toPort == 1;
    ImU32 col = mod ? k.mod : side ? k.side : c.kind == md::JKind::Notes ? theme::mix(k.cable, theme::litRole(theme::role::kPlay), 0.35f) : k.cable;
    if (mine && !mod && !side) col = k.cableLit;
    if (si >= 0 && !mine) col = theme::withAlpha(col, 0.35f);
    const bool hot = ci == hoverCable;
    polyline(dl, pts.data(), static_cast<int>(pts.size()), hot ? theme::mix(col, pal().text, 0.4f) : col, (hot ? 2.2f : mine ? 1.8f : 1.3f) * std::max(0.8f, z),
             mod || side || c.feedback);
  }
  // Sidechain sources (other tracks): a quiet pill under the first card that reads it.
  if (!v.b.sidechainFrom.empty()) {
    int at = -1;
    for (const br::Cable& c : v.b.cables)
      if (c.kind == md::JKind::Audio && c.toPort == 1 && at < 0) at = c.to;
    if (at < 0)
      for (size_t i = 0; i < v.b.devs.size() && at < 0; ++i)
        if (v.b.devs[i].track && v.b.devs[i].kind == br::DevKind::Effect) at = static_cast<int>(i);
    if (at >= 0) {
      std::string t = std::string("\xE2\x86\x91 ") + i18n::tr("Sidechain:");
      for (const std::string& n : v.b.sidechainFrom) t += " " + n;
      const ImRect& r = rects[static_cast<size_t>(at)];
      const float fs = theme::kFontLabel - 1, tw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, t.c_str()).x;
      const ImVec2 q0(std::round((r.Min.x + r.Max.x - tw) * 0.5f - 8), r.Max.y + 7 * z), q1(q0.x + tw + 16, q0.y + 18);
      dl->AddRectFilled(q0, q1, theme::withAlpha(k.board, 1.0f), 9);
      dl->AddRect(q0, q1, theme::withAlpha(k.side, 0.6f), 9);
      dl->AddText(a.fontRegular, fs, ImVec2(q0.x + 8, theme::textTop(a.fontRegular, fs, q0.y, 18)), k.dim, t.c_str());
    }
  }
  // Cards: an invisible button each (labelled by the device's name for tests and screen readers).
  v.drawnEditors = 0;
  cardButtonsSeen().clear();
  for (size_t i = 0; i < v.b.devs.size(); ++i) {
    const br::Dev& d = v.b.devs[i];
    const ImRect& r = rects[i];
    if (r.Max.x < c0.x || r.Min.x > c1.x || r.Max.y < c0.y || r.Min.y > c1.y) continue;  // only cards in view are drawn
    const bool dim = si >= 0 && static_cast<int>(i) != si && [&] {
      for (const br::Cable& c : v.b.cables)
        if ((c.from == si && c.to == static_cast<int>(i)) || (c.to == si && c.from == static_cast<int>(i))) return false;
      return true;
    }();
    // Output ports: drag from one to wire (shown on hover or select only: calm at rest). Their
    // buttons go first, so the card under them does not take the pointer.
    const bool showPorts = (hovered && ImRect(r.Min, ImVec2(r.Max.x + 8, r.Max.y)).Contains(m)) || v.sel == d.key || !v.wireFrom.empty();
    if (d.kind != br::DevKind::Out && showPorts) {
      const int n = v.outs[i];
      const float hit = std::max(12.0f, 14.0f * z);
      for (int pIdx = 0; pIdx < n; ++pIdx) {
        const ImVec2 pp = outPort(r, pIdx, n, z);
        ImGui::PushID(d.key.c_str());
        ImGui::PushID(pIdx);
        ImGui::SetCursorScreenPos(ImVec2(pp.x - hit * 0.5f, pp.y - hit * 0.5f));
        ImGui::InvisibleButton("##brdout", ImVec2(hit, hit));
        if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Drag onto another card to wire it (low on its left edge: its sidechain)"));
        if (ImGui::IsItemActivated()) v.wireFrom = d.key, v.wirePort = pIdx, v.wireMod = d.kind == br::DevKind::Modulator;
        ImGui::PopID();
        ImGui::PopID();
      }
    }
    ImGui::PushID(d.key.c_str());
    ImGui::SetCursorScreenPos(r.Min);
    ImGui::InvisibleButton((d.name + "##brdcard").c_str(), ImVec2(r.GetWidth(), isOpen(v, d) ? kHead * z : r.GetHeight()));
    const bool cardHov = ImGui::IsItemHovered();
    if (ImGui::IsItemActivated()) {
      v.sel = d.key;
      v.drag = d.key, v.dragAt = io.MousePos, v.dragging = false;
    }
    if (ImGui::IsItemActive() && v.drag == d.key && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6.0f)) v.dragging = true;
    if (ImGui::IsItemDeactivated() && v.drag == d.key) {
      if (v.dragging) {
        const float dx = io.MousePos.x - v.dragAt.x, dy = io.MousePos.y - v.dragAt.y;
        const int col = std::max(0, d.col + static_cast<int>(std::lround(dx / (kCellW * z))));
        const int row = std::max(0, d.row + static_cast<int>(std::lround(dy / (kCellH * z))));
        if (col != d.col || row != d.row) {
          br::placeCard(a.doc, v.b, d.key, col, row);
          v.rev = ~0ull;
        }
      }
      v.drag.clear(), v.dragging = false;
    }
    if (cardHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && d.kind != br::DevKind::Notes && d.kind != br::DevKind::Out) v.open = isOpen(v, d) ? "" : d.key;
    ImGui::PopID();
    if (cardHov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      v.sel = d.key;
      v.menuKey = d.key;
      ImGui::OpenPopup("##brdcard");
    }
    drawCard(a, v, k, dl, d, r, z, dim, cardHov);
    if (isOpen(v, d)) {
      ImGui::PushID(d.key.c_str());
      openBody(a, v, d, r, z);
      ImGui::PopID();
    }
    // Output ports (drawn over the card; their buttons came first so they take the pointer).
    if (d.kind != br::DevKind::Out && showPorts) {
      const int n = v.outs[i];
      for (int pIdx = 0; pIdx < n; ++pIdx) {
        const ImVec2 pp = outPort(r, pIdx, n, z);
        const bool modPort = d.kind == br::DevKind::Modulator;
        dl->AddCircleFilled(pp, 4.5f * z, modPort ? k.mod : k.cableLit);
        dl->AddCircle(pp, 4.5f * z, k.board, 0, 1.5f);
      }
    }
  }
  // The wire being dragged.
  if (!v.wireFrom.empty()) {
    const int fi = v.b.find(v.wireFrom);
    if (fi >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      const ImVec2 p = outPort(rects[static_cast<size_t>(fi)], v.wirePort, v.outs[static_cast<size_t>(fi)], z);
      ImVec2 pts[6];
      const int n = route(p, m, gap, std::max(p.y, m.y) + 20, pts);
      polyline(dl, pts, n, v.wireMod ? k.mod : k.cableLit, 1.8f, v.wireMod);
      if (hoverCard >= 0) dl->AddRect(rects[static_cast<size_t>(hoverCard)].Min, rects[static_cast<size_t>(hoverCard)].Max, k.cableLit, k.radius * z, 0, 2.0f);
    } else {
      if (fi >= 0 && hoverCard >= 0 && hoverCard != fi) {
        const br::Dev& to = v.b.devs[static_cast<size_t>(hoverCard)];
        if (v.wireMod) {
          v.paramFrom = v.wireFrom, v.paramFromPort = v.wirePort, v.paramTo = to.key, v.paramOpen = true;
        } else {
          const ImRect& r = rects[static_cast<size_t>(hoverCard)];
          const int port = m.y > r.Max.y - (r.GetHeight() * 0.3f) && m.x < r.Min.x + r.GetWidth() * 0.4f ? 1 : 0;  // low left: the sidechain
          doConnect(a, v, v.wireFrom, v.wirePort, to.key, port, md::JKind::Audio);
        }
      }
      v.wireFrom.clear();
    }
  }
  // A card being moved: its outline at the cell it would land in.
  if (v.dragging) {
    const int di = v.b.find(v.drag);
    if (di >= 0) {
      const br::Dev& d = v.b.devs[static_cast<size_t>(di)];
      const int col = std::max(0, d.col + static_cast<int>(std::lround((io.MousePos.x - v.dragAt.x) / (kCellW * z))));
      const int row = std::max(0, d.row + static_cast<int>(std::lround((io.MousePos.y - v.dragAt.y) / (kCellH * z))));
      const ImVec2 p(g.o.x + static_cast<float>(col) * kCellW * z, g.o.y + static_cast<float>(row) * kCellH * z);
      dl->AddRect(p, ImVec2(p.x + cardW(d, z), p.y + kCardH * z), k.cableLit, k.radius * z, 0, 1.5f);
    }
  }
  // Empty board: click clears the pick, double click adds, right click on a cable opens its menu.
  if (hovered && hoverCard < 0 && !ImGui::IsAnyItemHovered()) {
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoverCable < 0) v.sel.clear();
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      v.addAfter = v.sel, v.addCable = hoverCable, v.addLayer = false, v.addOpen = true;
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hoverCable >= 0) {
      v.menuCable = hoverCable;
      ImGui::OpenPopup("##brdcable");
    }
    if (hoverCable >= 0) a.setHint(i18n::tr("A cable: right-click to insert a device on it or remove it; drop a plugin on it to insert it there"));
    else if (v.b.devs.size() <= 3) a.setHint(i18n::tr("Double-click the board to add a device"));
  }
  // A plugin dropped from the browser: onto a cable it goes there, elsewhere after the pick (or at the end).
  ImGui::SetCursorScreenPos(c0);
  ImGui::Dummy(size);
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_PLUGIN")) {
      const std::string type(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
      v.addAfter = hoverCard >= 0 ? v.b.devs[static_cast<size_t>(hoverCard)].key : v.sel;
      v.addCable = hoverCard >= 0 ? -1 : hoverCable;
      v.addLayer = false;
      doAdd(a, v, type);
    }
    ImGui::EndDragDropTarget();
  }
  cardMenu(a, v);
  cableMenu(a, v);
  keys(a, v, hovered);
  ImGui::EndChild();
}

}  // namespace

// ------------------------------------------------------------------ public
bool enabled(App& a) { return a.settings.getBool(settingKey()); }
void setEnabled(App& a, bool on) {
  a.settings.set(settingKey(), on);
  view().fitAsk = true;
}

float switchWidth() { return 112; }
float drawSwitch(App& a, ImDrawList* dl, ImVec2 p, float h) {
  const bool on = enabled(a);
  const float w = switchWidth() * 0.5f - 2;
  if (barButton(a, dl, "Row##brdsw", i18n::N_("Row"), p, w, h, !on, i18n::N_("Row view: the devices side by side, as the mixer track holds them"))) setEnabled(a, false);
  if (barButton(a, dl, "Braid##brdsw", i18n::N_("Braid"), ImVec2(p.x + w + 4, p.y), w, h, on, i18n::N_("Braid view: the same chain as a board of cards and cables")))
    setEnabled(a, true);
  return switchWidth();
}

void draw(App& a, ObjectId channel, ObjectId track) {
  View& v = view();
  refresh(a, v, channel, track);
  readRest(a, v);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
  const float w = std::max(200.0f, std::floor(av.x)), h = std::max(160.0f, std::floor(av.y));
  toolbar(a, v, dl, p0, w);
  const bool col = v.panel && w >= 820;
  const float boardW = col ? w - kColW - 10 : w;
  const ImVec2 bp(p0.x, p0.y + kBarH);
  const float bodyH = h - kBarH - kStatusH;
  board(a, v, bp, ImVec2(boardW, bodyH));
  if (col) {
    const ImVec2 cp(p0.x + boardW + 10, bp.y + 8);
    float y = cp.y;
    frontPanel(a, v, dl, cp, kColW - 8, y);
    figures(a, v, dl, cp, kColW - 8, y, bp.y + bodyH - 8);
  }
  // Status line.
  const auto& P = pal();
  const float sy = p0.y + h - kStatusH;
  if (trackerLook()) {
    trackerview::bevelBox(dl, ImVec2(p0.x, sy), ImVec2(p0.x + w, sy + kStatusH));
  } else {
    dl->AddRectFilled(ImVec2(p0.x, sy), ImVec2(p0.x + w, sy + kStatusH), theme::mix(P.surface800, P.surface900, 0.45f));
    dl->AddLine(ImVec2(p0.x, sy), ImVec2(p0.x + w, sy), P.line);
  }
  int devices = 0;
  for (const br::Dev& d : v.b.devs) devices += d.kind != br::DevKind::Notes && d.kind != br::DevKind::Out ? 1 : 0;
  char left[200], right[96];
  const Channel* c = a.doc.song().channel(v.ch);
  const int si = v.b.find(v.open);
  if (si >= 0)
    std::snprintf(left, sizeof left, "%s %s  \xC2\xB7  %s", v.b.devs[static_cast<size_t>(si)].name.c_str(), i18n::tr("opened on the board: its own controls"),
                  i18n::tr("Space: close"));
  else
    std::snprintf(left, sizeof left, "%s  \xC2\xB7  %d %s  \xC2\xB7  %s %.1f ms  \xC2\xB7  %s  \xC2\xB7  %s  \xC2\xB7  %s", c ? c->name.c_str() : "", devices,
                  i18n::tr("devices"), i18n::tr("latency"), static_cast<double>(v.latency) * 1000.0 / 44100.0, i18n::tr("double-click: add"), i18n::tr("F: fit"),
                  i18n::tr("Space: open"));
  std::snprintf(right, sizeof right, "%d %s  \xC2\xB7  %d %s", v.resting, i18n::tr("resting"), v.drawnEditors, v.drawnEditors == 1 ? i18n::tr("editor drawn") : i18n::tr("editors drawn"));
  const float fs = theme::kFontLabel;
  const float rw = a.fontMono->CalcTextSizeA(fs, 1e9f, 0, right).x;
  ImFont* sf = trackerLook() ? trackerview::monoFont(a) : a.fontRegular;
  dl->AddText(sf, fs, ImVec2(p0.x + 10, theme::textTop(sf, fs, sy, kStatusH)), P.textDim, fit(sf, fs, left, w - rw - 40).c_str());
  dl->AddText(a.fontMono, fs, ImVec2(p0.x + w - 10 - rw, theme::textTop(a.fontMono, fs, sy, kStatusH)), P.textFaint, right);
  picker(a, v);
  paramPicker(a, v);
  if (v.saveOpen) {
    ImGui::OpenPopup("##brdsave");
    v.saveOpen = false;
  }
  if (ImGui::BeginPopup("##brdsave")) {
    ImGui::TextUnformatted(i18n::tr("Save this chain as a Braid preset"));
    ImGui::SetNextItemWidth(220);
    const bool enter = ImGui::InputText("##brdname", v.presetName, sizeof v.presetName, ImGuiInputTextFlags_EnterReturnsTrue);
    if (enter || ui::PrimaryButton("Save", 80)) {
      savePreset(a, v.presetName);
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::SetCursorScreenPos(p0);  // the view takes exactly the room it was given (no scroll bars)
  ImGui::Dummy(ImVec2(w, h));
}

void editGraph(App& a, ObjectId track, int slot) {
  setEnabled(a, true);
  View& v = view();
  const Song& s = a.doc.song();
  ObjectId ch = kNoId;
  for (ObjectId u : br::trackUsers(s, track)) {
    ch = u;
    if (u == a.selChannel) break;
  }
  v.ch = ch, v.tr = track;
  v.rev = ~0ull;
  refresh(a, v, ch, track);
  for (const br::Dev& d : v.b.devs)
    if (slot >= 0 ? (d.track && d.slot == slot) : (!d.track && d.island())) {  // slot < 0: the channel's Junction
      v.sel = d.key;
      break;
    }
  if (ch != kNoId) a.selChannel = ch;
  a.selMixer = track;
  v.fitAsk = true;
}

bool frontPanelMenuItem(App& a, const ParamId& pid) {
  const Song& s = a.doc.song();
  std::string key;
  int param = -1;
  ObjectId ch = kNoId, tr = kNoId;
  if (const Channel* c = s.channel(pid.owner)) {
    if (pid.index < kChannelPluginBase || pid.index >= kNoteFxBase) return false;
    key = "ch", param = static_cast<int>(pid.index - kChannelPluginBase), ch = c->id;
    tr = c->mixerTrack != kNoId ? c->mixerTrack : s.masterId();
  } else if (s.mixerTrack(pid.owner)) {
    if (pid.index < kSlotBase) return false;
    const uint32_t rel = pid.index - kSlotBase;
    const int slot = static_cast<int>(rel / kSlotStride), k = static_cast<int>(rel % kSlotStride);
    if (k >= static_cast<int>(kSlotEnable) || slot >= kEffectSlots) return false;
    key = "s" + std::to_string(slot), param = k, tr = pid.owner;
    const std::vector<ObjectId> users = br::trackUsers(s, tr);
    ch = std::find(users.begin(), users.end(), a.selChannel) != users.end() ? a.selChannel : users.empty() ? kNoId : users.front();
  } else {
    return false;
  }
  // Already there: offer to take it off.
  const std::vector<br::ShownKnob> ks = br::frontKnobs(s, ch, tr);
  for (size_t i = 0; i < ks.size(); ++i)
    if (ks[i].pid == pid) {
      if (ImGui::MenuItem(i18n::tr("Remove from Front panel"))) {
        const br::Result r = br::removeFrontKnob(a.doc, br::derive(s, ch, tr), static_cast<int>(i));
        says(a, r);
        view().rev = ~0ull;
      }
      return true;
    }
  if (ImGui::MenuItem(i18n::tr("Add to Front panel"), nullptr, false, static_cast<int>(ks.size()) < br::kFrontMax)) {
    const br::Result r = br::addFrontKnob(a.doc, br::derive(s, ch, tr), key, param);
    says(a, r);
    view().rev = ~0ull;
  }
  return true;
}

bool devCommand(App& a, const std::vector<std::string>& args) {
  if (args.empty() || args[0] != "braid") return false;
  View& v = view();
  auto arg = [&](size_t i) { return i < args.size() ? (args[i] == "sel" ? v.sel : args[i]) : std::string(); };  // "sel": the picked card
  const std::string cmd = arg(1);
  auto res = [&](const br::Result& r) {
    std::printf("braid: %s %s%s%s\n", cmd.c_str(), r.ok ? "ok" : "refused", r.why.empty() ? "" : ": ", r.why.c_str());
    afterEdit(v, r);
    std::fflush(stdout);
  };
  const br::Board b = br::derive(a.doc.song(), v.ch, v.tr);
  if (cmd == "mark") {
    std::printf("braid: mark %s\n", arg(2).c_str());
  } else if (cmd == "on" || cmd == "off") {
    setEnabled(a, cmd == "on");
  } else if (cmd == "state") {
    std::printf("braid: state view=%s channel=%u track=%u devices=%zu cables=%zu islands=%d plain=%d sel=%s open=%s zoom=%.2f tall=%.1f front=%zu resting=%d editors=%d hist=%zu last=\"%s\"\n",
                enabled(a) ? "braid" : "row", static_cast<unsigned>(v.ch), static_cast<unsigned>(v.tr), b.devs.size(), b.cables.size(), b.islands, b.plain,
                v.sel.c_str(), v.open.c_str(), static_cast<double>(v.zoom), static_cast<double>(v.tall), br::frontKnobs(a.doc.song(), v.ch, v.tr).size(), v.resting, v.drawnEditors, a.doc.history().position(),
                a.doc.history().position() > 0 ? a.doc.history().labelAt(a.doc.history().position() - 1).c_str() : "");
    for (const br::Dev& d : b.devs) {
      auto pv = v.previewOf.find(d.key);
      std::printf("braid: dev %s %s col=%d row=%d mode=%d preview=%s\n", d.key.c_str(), d.name.c_str(), d.col, d.row, static_cast<int>(d.mode),
                  pv == v.previewOf.end() ? "-" : pv->second.c_str());
    }
  } else if (cmd == "select") {
    v.sel = arg(2);
  } else if (cmd == "open") {
    v.sel = v.open = arg(2);
  } else if (cmd == "add") {
    v.addAfter = arg(3), v.addCable = -1, v.addLayer = false;
    v.b = b;
    const PluginInfo* p = infoOf(arg(2));
    res(p && p->kind == PluginKind::Generator ? br::split(a.doc, b, "", br::Split::Layers, arg(2)) : br::addDevice(a.doc, b, arg(2), arg(3)));
  } else if (cmd == "wire") {
    const br::Result r = br::connect(a.doc, b, arg(2), std::atoi(arg(3).c_str()), arg(4), std::atoi(arg(5).c_str()), arg(6) == "param" ? md::JKind::Param : md::JKind::Audio);
    if (!r.ok && r.why == br::kWhyMoveModulator) offerMove(a, arg(2), arg(4), std::atoi(arg(5).c_str()));  // as the pointer's wire does
    res(r);
  } else if (cmd == "split") {
    const std::string how = arg(3);
    if (how == "layer") res(br::split(a.doc, b, "", br::Split::Layers, arg(4)));
    else res(br::split(a.doc, b, arg(2), how == "bands2" ? br::Split::Bands2 : how == "bands3" ? br::Split::Bands3 : br::Split::Copy));
  } else if (cmd == "tidy") {
    br::tidy(a.doc, b);
    v.rev = ~0ull;
  } else if (cmd == "fit") {
    v.fitAsk = true;
  } else if (cmd == "front") {
    res(br::addFrontKnob(a.doc, b, arg(2), std::atoi(arg(3).c_str())));
  } else if (cmd == "snapshot") {
    res(br::storeSnapshot(a.doc, v.ch, v.tr, arg(2)));
  } else if (cmd == "recall") {
    res(br::recallSnapshot(a.doc, v.ch, v.tr, std::atoi(arg(2).c_str())));
  } else if (cmd == "bypass") {
    const int i = b.find(arg(2));
    res(br::setMode(a.doc, b, arg(2), i >= 0 && b.devs[static_cast<size_t>(i)].mode == md::JMode::On ? md::JMode::Bypass : md::JMode::On));
  } else if (cmd == "remove") {
    res(br::removeDevice(a.doc, b, arg(2)));
  } else if (cmd == "show") {
    if (arg(2) == "mod") v.showMod = arg(3) != "off";
    else v.showSc = arg(3) != "off";
  } else if (cmd == "save") {
    savePreset(a, arg(2));
  } else if (cmd == "load") {
    loadPreset(a, arg(2));
  } else if (cmd == "cardbuttons") {  // the open card's buttons as last drawn: named or icon, their width, the width a name needs
    std::printf("braid: cardbuttons %zu\n", cardButtonsSeen().size());
    for (const CardButtonSeen& c : cardButtonsSeen())
      std::printf("braid: cardbutton \"%s\" %s w=%.1f need=%.1f%s\n", c.label.c_str(), c.named ? "named" : "icon", static_cast<double>(c.w),
                  static_cast<double>(c.need), c.named && c.need > c.w + 0.5f ? " cut" : "");
  } else if (cmd == "zoom") {
    v.zoom = std::clamp(static_cast<float>(std::atof(arg(2).c_str())), 0.5f, 1.6f);  // and the board from its top left
    v.pan = ImVec2(0, 0);
    v.tall = 1.0f;  // the resting card height (tests place the pointer by it)
    v.fitAsk = false;
  } else {
    return false;
  }
  std::fflush(stdout);
  return true;
}

}  // namespace gl::braidui
