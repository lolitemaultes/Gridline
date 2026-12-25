// Gridline — "tideline" pack: Tideline editor ("Dial and stage", c080). One grid of family cards
// (dusk:: helpers, 720 x 524 design units scaled to the window):
//   top strip: the rate chips, the trigger switch and Loop;
//   Amount card: the big dial with the live gain ring, and two live read-outs (ducking now, output);
//   stage: the shape name, the drag hint, Reset and the live curve (gain over one cycle, playhead,
//     live gain, output trace folded over the cycle, drag to stretch, Shift+drag to move, the
//     one-shot End marker, the custom points);
//   the 17 shapes in one row;
//   three cards on one baseline: Curve (four knobs and the shift nudges), Band & stereo, and the
//     card of the current trigger (Tempo: what it does; Audio: the detector knobs and the source;
//     MIDI: Port / Note / To, the notes read and the note source).
// Everything is drawn here as vectors with Theme roles; the accent is the Dynamics orange.
#include "app/PluginUI.h"
#include "../../app/A11yTree.h"
#include "../../core/I18n.h"
#include "../../core/KeyCaps.h"
#include "../PacksUi.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <unordered_map>
#include "../../core/Params.h"
#include "../../core/PluginBrand.h"
#include "../../engine/Program.h"
#include "../../app/App.h"
#include "../../app/DuskGridUi.h"
#include "../../app/PluginEditorsB2.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/MenuOps.h"
#include "../../core/NoteTools.h"
#include "tideline.h"
#include "tideline_source.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::tideline {

namespace {

using dusk::Canvas;

constexpr float kPi = 3.14159265f;

// Translatable copies of the shape / rate names (same order as tideline.h).
const char* const kShapeUi[kShapeCount + 1] = {
    i18n::N_("Pump"),     C_("curve name", "Snap"),      i18n::N_("Tight"),  i18n::N_("Classic"),     i18n::N_("Round"), i18n::N_("Long"),
    i18n::N_("Breath"),   i18n::N_("Glide"),     i18n::N_("Sub Soft"), i18n::N_("Sub Deep"), C_("sample trim", "Trim"), i18n::N_("Trim Fade"),
    i18n::N_("Inhale"),   i18n::N_("Inhale Long"), i18n::N_("Chop"), i18n::N_("Stutter"),     i18n::N_("Custom")};
const char* const kRateUi[kRateCount] = {i18n::N_("1/16"),  i18n::N_("1/8"),   i18n::N_("1/4"),   i18n::N_("1/2"),   i18n::N_("1 bar"),
                                         i18n::N_("2 bars"), i18n::N_("1/8 T"), i18n::N_("1/4 T"), i18n::N_("1/8 D"), i18n::N_("1/4 D")};
// Q-16: "Locked to the song, one cycle every <rate>" as one text with the rate in it (it was a prefix plus the rate).
static std::string cycleLine(int rate) {
  char b[160];
  std::snprintf(b, sizeof b, i18n::tr("Locked to the song, one cycle every %s"), i18n::tr(kRateUi[rate]));
  return b;
}

struct Live {
  float pos = -1, gain = 1, flash = 0, peak = 0, grDb = 0;
  bool ok = false;
};

Live liveOf(App& a, const PluginTarget& t) {
  Live l;
  if (t.isChannel()) return l;
  if (auto rt = a.builder.effectRuntime(t.owner, t.slot)) {
    l.grDb = rt->meter.load();
    l.pos = rt->bands[0].load();
    l.gain = rt->bands[1].load();
    l.flash = rt->bands[2].load();
    l.peak = rt->bands[3].load();
    l.ok = true;
  }
  return l;
}

// Output level folded over the cycle (one trace per editor), for the display.
struct Trace {
  std::array<float, 192> lvl{};
  float lastPos = -1;
};
Trace& traceFor(const PluginTarget& t) {
  static std::unordered_map<uint64_t, Trace> m;
  return m[t.key()];
}

double pv(App& a, const PluginTarget& t, int k) { return pui::paramValue(a, t, k); }
int pvi(App& a, const PluginTarget& t, int k) { return static_cast<int>(std::lround(pv(a, t, k))); }

CustomCurve customOf(App& a, const PluginTarget& t) {
  std::array<float, BwCount> v{};
  for (int i = 0; i < BwCount; ++i) v[static_cast<size_t>(i)] = static_cast<float>(pv(a, t, i));
  CustomCurve c;
  customFrom(v, c);
  return c;
}

// Accent of the Dynamics family (J-94: orange, role::kMenu): curve and lit controls.
ImU32 accent() { return theme::litRole(pui::brandRole(BrandFamily::Dynamics)); }

// Shape polyline (gain 0..1 over one cycle) inside a rect.
void shapePath(ImDrawList* dl, ImVec2 p0, ImVec2 p1, int shape, const CustomCurve& cc, double duration, double shift, ImU32 col, float thick) {
  const int N = std::max(16, static_cast<int>(p1.x - p0.x));
  static std::vector<ImVec2> pts;
  pts.resize(static_cast<size_t>(N + 1));
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  for (int i = 0; i <= N; ++i) {
    double p = static_cast<double>(i) / N;
    double g = curveAt(shape, cc, p + shift, duration);
    pts[static_cast<size_t>(i)] = ImVec2(p0.x + w * static_cast<float>(p), p1.y - h * static_cast<float>(g));
  }
  dl->AddPolyline(pts.data(), N + 1, col, 0, thick);
}

// ---------------------------------------------------------------- J-165 trigger sources

std::string trackName(const Song& s, ObjectId id) {
  const int i = s.mixerIndex(id);
  return i >= 0 ? mixerTrackName(s, static_cast<size_t>(i)) : std::string(i18n::tr("(missing track)"));
}

// Dev / test hook (--dev-input "pts" / "sdlpt"): the source dropdown ("tideline.source": its
// rect; point 0 = (what is picked, 0, id): Audio 0 own / 1 sidechain / 2 input route, MIDI
// 10 ports / 11 channel / 12 input) and its open list ("tideline.sources": one point per
// entry at its centre, k = the entry's code: a mixer track / channel id, -1 / -2 / -3 for
// the fixed entries, -1000 - id for the remove entries).
void devSource(float kind, double id) {
  const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
  pui::DevPoints d;
  d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y;
  d.pts.push_back({static_cast<double>(kind), 0.0, id});
  pui::devPointsSet("tideline.source", d);
}
struct DevList {
  pui::DevPoints d;
  bool any = false;
  void item(double code) {  // after each Selectable
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    if (!any) d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y, any = true;
    d.x0 = std::min(d.x0, r0.x), d.y0 = std::min(d.y0, r0.y), d.x1 = std::max(d.x1, r1.x), d.y1 = std::max(d.y1, r1.y);
    d.pts.push_back({static_cast<double>(r0.x + r1.x) * 0.5, static_cast<double>(r0.y + r1.y) * 0.5, code});
  }
  void publish() {  // points relative to the list rect (sdlpt "pt i")
    if (!any) return;
    const double w = std::max(1.0f, d.x1 - d.x0), h = std::max(1.0f, d.y1 - d.y0);
    for (auto& p : d.pts) p = {(p[0] - d.x0) / w, (d.y1 - p[1]) / h, p[2]};
    pui::devPointsSet("tideline.sources", d);
  }
};

void listHeading(const char* s) {
  ImGui::Separator();
  ImGui::TextDisabled("%s", i18n::tr(s));
}

// Audio trigger source: own input, a mixer track or a channel (a sidechain route
// into this track is made for it), or the sidechain routes already there.
void audioSourcePicker(App& a, const PluginTarget& t, float width) {
  const Song& s = a.doc.song();
  const int scIn = static_cast<int>(std::lround(pv(a, t, BwScIn)));
  const std::vector<ObjectId> keys = sidechainKeys(s, t.owner);
  std::string preview;
  float kind = 0;
  double code = 0;
  if (scIn > 0) {
    const ObjectId src = routeSourceTrack(s, t.owner, scIn);
    preview = src != kNoId ? trackName(s, src) : std::string(i18n::tr("(missing input route)"));
    kind = 2, code = src;
  } else if (scIn < 0 && !keys.empty()) {
    for (size_t k = 0; k < keys.size(); ++k) preview += (k ? " + " : "") + trackName(s, keys[k]);
    kind = 1, code = keys.size() == 1 ? keys[0] : 0;
  } else {
    preview = (scIn < 0 ? i18n::tr("Own input (pick a source)") : i18n::tr("Own input"));
  }
  ImGui::PushID("bwsrc");
  const ImGuiID srcId = ImGui::GetID("##src");
  const bool open = ui::BeginCombo("##src", preview.c_str(), width);
  if (a11ytree::collecting()) a11ytree::nodeFor(srcId, a11y::Role::ComboBox, i18n::tr("Detector source"), preview);  // K-475
  devSource(kind, code);
  if (ImGui::IsItemHovered() && !open)
    ui::Tooltip(i18n::tr("What the detector listens to. Pick a mixer track or a channel: Tideline routes it here as a sidechain (shown in the mixer)."));
  if (open) {
    DevList dev;
    if (ImGui::Selectable(i18n::tr("Own input"), scIn == 0)) pui::setParamValue(a, t, BwScIn, 0, false);
    dev.item(-1);
    listHeading(i18n::N_("Mixer tracks"));
    for (size_t i = 1; i < s.mixer.size(); ++i) {
      const MixerTrack& m = s.mixer[i];
      if (m.id == t.owner || ops::mixerTrackIsFree(s, m.id)) continue;  // (unused inserts: not listed)
      const bool keyed = std::find(keys.begin(), keys.end(), m.id) != keys.end();
      const bool sel = (scIn < 0 && keyed) || (scIn > 0 && routeSourceTrack(s, t.owner, scIn) == m.id);
      const std::string l = mixerTrackName(s, i) + "##mt" + std::to_string(m.id);
      if (ImGui::Selectable(l.c_str(), sel)) linkAudioTrack(a.doc, t.owner, t.slot, m.id);
      dev.item(m.id);
    }
    if (!s.channels.empty()) listHeading(i18n::N_("Channels"));
    for (const Channel& c : s.channels) {
      const bool direct = channelKeysDirectly(s, c.id, t.owner);
      std::string l = c.name + (c.audioClip ? std::string("  ") + i18n::tr("(audio clips)") : std::string()) + "   " +
                      (direct ? trackName(s, channelTrack(s, c.id)) : std::string(i18n::tr("gets its own mixer track")));
      l += "##ch" + std::to_string(c.id);
      if (ImGui::Selectable(l.c_str(), false)) linkAudioChannel(a.doc, t.owner, t.slot, c.id);
      dev.item(c.id);
    }
    if (!keys.empty()) {
      listHeading(i18n::N_("Remove a sidechain route"));
      for (ObjectId k : keys) {
        const std::string l = std::string(i18n::tr("Remove")) + " " + trackName(s, k) + "##rm" + std::to_string(k);
        if (ImGui::Selectable(l.c_str(), false)) unlinkAudioTrack(a.doc, t.owner, k);
        dev.item(-1000.0 - k);
      }
    }
    dev.publish();
    ImGui::EndCombo();
  }
  ImGui::PopID();
}

// Note trigger source: MIDI Out ports, the MIDI input, or a project channel.
void noteSourcePicker(App& a, const PluginTarget& t, const PluginState& st, float width) {
  const Song& s = a.doc.song();
  const int src = std::clamp(static_cast<int>(std::lround(pv(a, t, BwNoteSrc))), 0, 2);
  const int port = static_cast<int>(std::lround(pv(a, t, BwMidiPort)));
  const ObjectId chId = noteSourceChannel(st.data);
  const Channel* ch = s.channel(chId);
  const char* inputName = a.singlePlugin ? i18n::N_("Host MIDI input") : i18n::N_("MIDI input (controllers)");
  std::string preview;
  if (src == SrcChannel) preview = ch ? ch->name : std::string(i18n::tr("(missing channel)"));
  else if (src == SrcInput) preview = i18n::tr(inputName);
  else if (port < 0) preview = i18n::tr("Any MIDI Out port");
  else preview = std::string(i18n::tr("MIDI Out port")) + " " + std::to_string(port);
  ImGui::PushID("bwnsrc");
  const ImGuiID srcId = ImGui::GetID("##nsrc");
  const bool open = ui::BeginCombo("##nsrc", preview.c_str(), width);
  if (a11ytree::collecting()) a11ytree::nodeFor(srcId, a11y::Role::ComboBox, i18n::tr("Note source"), preview);  // K-475
  devSource(10.0f + static_cast<float>(src), src == SrcChannel ? static_cast<double>(chId) : 0.0);
  if (ImGui::IsItemHovered() && !open)
    ui::Tooltip(i18n::tr("Which notes start the curve: a channel's notes and audio clip starts, the MIDI input, or MIDI Out channels' ports."));
  if (open) {
    DevList dev;
    if (ImGui::Selectable(i18n::tr("Any MIDI Out port"), src == SrcPorts && port < 0)) setNoteSource(a.doc, t.owner, t.slot, SrcPorts, -1);
    dev.item(-1);
    if (ImGui::Selectable(i18n::tr("One MIDI Out port"), src == SrcPorts && port >= 0))
      setNoteSource(a.doc, t.owner, t.slot, SrcPorts, std::max(0, port));
    dev.item(-2);
    if (ImGui::Selectable(i18n::tr(inputName), src == SrcInput)) setNoteSource(a.doc, t.owner, t.slot, SrcInput);
    dev.item(-3);
    if (!a.singlePlugin && !s.channels.empty()) {
      listHeading(i18n::N_("Channels: notes and audio clip starts"));
      for (const Channel& c : s.channels) {
        std::string l = c.name + (c.audioClip ? std::string("  ") + i18n::tr("(audio clips)") : std::string());
        l += "##nc" + std::to_string(c.id);
        if (ImGui::Selectable(l.c_str(), src == SrcChannel && c.id == chId)) linkNoteChannel(a.doc, t.owner, t.slot, c.id);
        dev.item(c.id);
      }
    }
    dev.publish();
    ImGui::EndCombo();
  }
  ImGui::PopID();
}

std::string noteLabel(int n) { return tools::pitchName(std::clamp(n, 0, 127)) + " (" + std::to_string(n) + ")"; }

// ---------------------------------------------------------------- family faces and switches

void textCentred(const Canvas& cv, ImFont* f, float pt, float x0, float y0, float x1, float y1, ImU32 col, const char* s) {
  theme::centreText(cv.dl, f, cv.font(pt), cv.p(x0, y0), cv.p(x1, y1), col, s);
}

// Plain face, or the accent's soft tint when on.
void face(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov) {  // K-633: the one button face
  ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hov, false, false, accent(), "tideline::face");
}

// Segmented choice over a choice parameter: one joined control of equal cells (K-633). Automation / link menu on every cell.
void segChoice(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels, int n) {
  const ParamId pid = t.pid(param);
  auto desc = describeParam(a.doc.song(), pid);
  if (!desc) return;
  const int cur = pvi(a, t, param);
  const float sw = w / static_cast<float>(n);
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  dusk::segTrack(cv, ta, tb);
  ImGui::PushID(param + 7000);
  for (int i = 0; i < n; ++i) {
    const float sx = x + static_cast<float>(i) * sw;
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + sw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool segHit = ImGui::InvisibleButton("##seg", ImVec2(p1.x - p0.x, p1.y - p0.y)); pui::nameParamItem(t.pid(param), i); if (segHit && i != cur) pui::setParamValue(a, t, param, i, false);
    const bool held = ImGui::IsItemActive(), hov = ImGui::IsItemHovered();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);
    if (hov && static_cast<size_t>(i) < desc->choices.size()) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + i18n::tr(desc->choices[static_cast<size_t>(i)].c_str()));
    dusk::segInTrack(cv, ta, tb, n, i, i == cur, hov, held, false, accent(), i18n::tr(labels[i]), 10.0f, "tideline::segChoice");
    ImGui::PopID();
  }
  ImGui::PopID();
}

// The cycle rate as a dropdown (K-544, Q-16 pt_BR "1 compasso / 2 compassos"): ten values had 34 px chips, too narrow
// for a translated bar length; the field shows the whole word and the list holds every value, translated.
void rateDrop(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h) {
  const ParamId pid = t.pid(BwRate);
  auto desc = describeParam(a.doc.song(), pid);
  if (!desc) return;
  const int cur = std::clamp(pvi(a, t, BwRate), 0, kRateCount - 1);
  ImGui::PushID("rates");
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  audit::nextField();
  if (ImGui::InvisibleButton("##rate", ImVec2(p1.x - p0.x, p1.y - p0.y))) ImGui::OpenPopup("##ratepop");
  pui::nameParamItem(pid);  // K-482: the field keeps the parameter's path
  const bool hov = ImGui::IsItemHovered();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid, *desc);
  if (hov && ImGui::GetIO().MouseWheel != 0.0f) {
    const int next = std::clamp(cur + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, kRateCount - 1);
    if (next != cur) pui::setParamValue(a, t, BwRate, next, false);
  }
  if (hov) a.setHint(keycaps::fill(i18n::N_("Cycle: %s   (click or scroll to change)"), {std::string(i18n::tr(kRateUi[cur]))}));
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, r);
  cv.dl->AddRect(p0, p1, hov ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  const float chevX = p1.x - cv.d(10.0f);
  dusk::chevronDown(cv.dl, ImVec2(chevX, (p0.y + p1.y) * 0.5f), cv.d(3.2f), cv.c.textDim);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(3.0f), p0.y), ImVec2(chevX - cv.d(5.0f), p1.y), true);
  ImGui::PushFont(nullptr, cv.font(10.2f));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.2f), p0.y, p1.y - p0.y);
  cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ty), cv.c.textDim, i18n::tr("Cycle"));
  const char* val = i18n::tr(kRateUi[cur]);
  const ImVec2 vsz = ui::TextSizeExact(val);
  cv.dl->AddText(ImVec2(chevX - cv.d(10.0f) - vsz.x, ty), accent(), val);
  togglelog::noteFit("tideline::rate", val, ui::TextSizeExact(i18n::tr("Cycle")).x + vsz.x + cv.d(30.0f) <= p1.x - p0.x);
  ImGui::PopFont();
  cv.dl->PopClipRect();
  if (ImGui::BeginPopup("##ratepop")) {
    for (int i = 0; i < kRateCount; ++i) {
      if (i == 6) ImGui::Separator();  // the straight values, then the triplet and dotted ones
      ImGui::PushID(i);
      if (ImGui::Selectable(i18n::tr(kRateUi[i]), i == cur) && i != cur) pui::setParamValue(a, t, BwRate, i, false);
      pui::nameParamItem(pid, i);  // K-482 H1: each value keeps its option path
      ImGui::PopID();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

// Loop: an LED switch in the triggered modes; in Tempo it is drawn idle (it only applies there).
void loopSwitch(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h) {
  if (pvi(a, t, BwTrigger) != TrigTempo) {
    dusk::togglePill(a, t, cv, BwLoop, x, y, w, h, i18n::N_("Loop"), true, cv.c.led);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Loop: repeat the curve until the next trigger (off = one shot with an end marker)"));
    return;
  }
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##loopidle", ImVec2(p1.x - p0.x, p1.y - p0.y));
  a11ytree::node(a11y::Role::Toggle, i18n::tr("Loop"));  // K-475 A8g: no use for the trigger chosen
  a11ytree::states(a11y::state::Disabled);
  if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Loop repeats the curve until the next trigger: used by the Audio and MIDI triggers"));
  face(cv, p0, p1, false, false);
  const ImVec2 lc(p0.x + cv.d(10.0f), (p0.y + p1.y) * 0.5f);
  cv.dl->AddCircle(lc, cv.d(3.0f), cv.c.textFaint, 14, 1.0f);
  ImGui::PushFont(app().fontRegular, cv.font(10.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(18.0f), theme::textTop(ImGui::GetFont(), cv.font(10.0f), p0.y, p1.y - p0.y)), cv.c.textFaint, i18n::tr("Loop"));
  ImGui::PopFont();
}

// Small icon button in the family face. `flip`: the chevron points left.
bool iconButton(App& a, const Canvas& cv, const char* id, float x, float y, float w, float h, ui::Icon icon, bool on, const char* hint, bool flip = false) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) {  // K-475 A8g
    a11ytree::node(a11y::Role::Button, a11y::firstSentence(hint));
    a11ytree::states(on ? a11y::state::Pressed : 0);
  }
  const bool hov = ImGui::IsItemHovered();
  if (hov) a.setHint(hint);
  face(cv, p0, p1, on, hov);
  const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
  const ImU32 col = on ? accent() : hov ? cv.c.textHi : cv.c.text;
  if (icon == ui::Icon::Chevron)
    ui::drawIconFit(cv.dl, flip ? ui::Icon::ChevronLeft : ui::Icon::Chevron, ImVec2(c.x - cv.d(3.4f), c.y - cv.d(4.8f)), ImVec2(c.x + cv.d(3.4f), c.y + cv.d(4.8f)), col);
  else
    ui::drawIcon(cv.dl, icon, c, cv.d(13.0f), col);
  return clicked;
}

// Shift nudges: [<<][<]  +0.0 %  [>][>>] (1/16 and 1/256 of the cycle each way).
void shiftNudges(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h) {
  const double s = pv(a, t, BwShift);
  struct B {
    const char* id;
    ui::Icon icon;
    double step;
    const char* hint;
    bool flip;
  };
  const B bs[4] = {{"##sh0", ui::Icon::Left, -1.0 / 16, i18n::N_("Move the curve earlier by 1/16"), false},
                   {"##sh1", ui::Icon::Chevron, -1.0 / 256, i18n::N_("Nudge the curve earlier (fine)"), true},
                   {"##sh2", ui::Icon::Chevron, 1.0 / 256, i18n::N_("Nudge the curve later (fine)"), false},
                   {"##sh3", ui::Icon::Right, 1.0 / 16, i18n::N_("Move the curve later by 1/16"), false}};
  const float bw = 30.0f, gap = 3.0f;
  for (int k = 0; k < 4; ++k) {
    const float bx = k < 2 ? x + static_cast<float>(k) * (bw + gap) : x + w - static_cast<float>(4 - k) * (bw + gap) + gap;
    if (iconButton(a, cv, bs[k].id, bx, y, bw, h, bs[k].icon, false, i18n::tr(bs[k].hint), bs[k].flip)) {
      double v = s - bs[k].step;  // later = the curve moves right = an earlier phase
      v -= std::floor(v + 0.5);
      pui::setParamValue(a, t, BwShift, std::clamp(v, -0.5, 0.5), false);
    }
  }
  char b[24];
  std::snprintf(b, sizeof b, "%+.1f%%", s * 100.0);
  const float rx0 = x + 2 * (bw + gap), rx1 = x + w - 2 * (bw + gap);
  textCentred(cv, app().fontMono, 9.4f, rx0, y, rx1, y + h, std::fabs(s) > 1e-6 ? cv.c.text : cv.c.textDim, b);
}

// ---------------------------------------------------------------- the big Amount dial

void amountDial(App& a, const PluginTarget& t, const Canvas& cv, float cx, float cy, float diam, const Live& live) {
  const auto& P = theme::pal();
  const ParamId pid = t.pid(BwAmount);
  auto d = describeParam(a.doc.song(), pid);
  if (!d) return;
  double val = pv(a, t, BwAmount);
  const ImVec2 c = cv.p(cx, cy);
  const float r = cv.d(diam * 0.5f);
  ImGui::SetCursorScreenPos(ImVec2(c.x - r, c.y - r));
  ImGui::InvisibleButton("##bwamount", ImVec2(r * 2, r * 2));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  audit::nextKind(align::kKnob);
  pui::dragParamItem(a, pid, *d, val, 220.0f, false);
  const float n = static_cast<float>(std::clamp(val, 0.0, 1.0));
  constexpr float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float th = cv.d(6.0f), rr = r - th * 0.5f;
  // rail and value arc
  cv.dl->PathArcTo(ImVec2(c.x, c.y + cv.d(0.8f)), rr, a0, a1, 64);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(c, rr, a0, a1, 64);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (n > 0.001f) {
    if (cv.c.dark) {
      cv.dl->PathArcTo(c, rr, a0, a0 + (a1 - a0) * n, 64);
      cv.dl->PathStroke(theme::withAlpha(accent(), 0.16f), 0, th + cv.d(4.0f));
    }
    cv.dl->PathArcTo(c, rr, a0, a0 + (a1 - a0) * n, 64);
    cv.dl->PathStroke(act ? theme::mix(accent(), cv.c.textHi, 0.25f) : accent(), 0, th);
  }
  // live gain ring: how far the curve pulls down right now
  const float lr = r - th - cv.d(6.0f);
  cv.dl->PathArcTo(c, lr, a0, a1, 56);
  cv.dl->PathStroke(theme::withAlpha(cv.c.text, cv.c.dark ? 0.08f : 0.10f), 0, cv.d(2.5f));
  const float g = std::clamp(live.gain, 0.0f, 1.0f);
  if (live.ok && live.pos >= 0 && g < 0.999f) {
    cv.dl->PathArcTo(c, lr, a0, a0 + (a1 - a0) * (1.0f - g), 48);
    cv.dl->PathStroke(theme::withAlpha(cv.c.textHi, 0.8f), 0, cv.d(2.5f));
  }
  // machined cap
  const float cr = lr - cv.d(9.0f);
  cv.dl->AddCircleFilled(ImVec2(c.x, c.y + cv.d(2.0f)), cr + cv.d(0.5f), cv.c.knobShadow, 48);
  cv.dl->AddCircleFilled(c, cr, cv.c.knobCapBot, 48);
  cv.dl->AddCircleFilled(ImVec2(c.x, c.y - cr * 0.06f), cr * 0.94f, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.65f), 48);
  cv.dl->PathArcTo(c, cr - cv.d(1.0f), kPi * 1.12f, kPi * 1.88f, 24);
  cv.dl->PathStroke(theme::withAlpha(P.paper, cv.c.dark ? 0.16f : 0.45f), 0, 1.0f);
  cv.dl->AddCircle(c, cr, hov || act ? accent() : cv.c.fieldBorder, 48, 1.0f);
  const float ang = a0 + (a1 - a0) * n;
  const ImVec2 dir(std::cos(ang), std::sin(ang));
  cv.dl->PathLineTo(ImVec2(c.x + dir.x * cr * 0.70f, c.y + dir.y * cr * 0.70f));  // a path: AddLine is half a pixel off centre
  cv.dl->PathLineTo(ImVec2(c.x + dir.x * cr * 0.92f, c.y + dir.y * cr * 0.92f));
  cv.dl->PathStroke(accent(), 0, cv.d(3.2f));
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(val * 100)));
  const float vp = std::max(14.0f, diam * 0.15f);
  theme::centreText(cv.dl, app().fontBold, cv.font(vp), ImVec2(c.x - cr, c.y - cv.d(vp * 0.9f)), ImVec2(c.x + cr, c.y + cv.d(vp * 0.25f)), cv.c.textHi, b);
  theme::centreText(cv.dl, app().fontMono, cv.font(9.0f), ImVec2(c.x - cr, c.y + cv.d(vp * 0.35f)), ImVec2(c.x + cr, c.y + cv.d(vp * 0.35f + 12.0f)),
                    cv.c.textFaint, i18n::tr("AMOUNT"));
  if (pui::paramLinked(a, pid)) cv.dl->AddCircleFilled(ImVec2(c.x + r * 0.8f, c.y - r * 0.8f), cv.d(3.0f), cv.c.hot);
  if (hov) a.setHint(std::string(i18n::tr("Amount")) + ": " + b + "   (" + i18n::tr("drag · right-click for automation, links") + ")");
}

// Live read-outs under the dial: the reduction now and the output level.
void liveReadouts(const Canvas& cv, float x, float y, float w, float h, float gap, const Live& live) {
  char b[32];
  const float db = live.ok && live.pos >= 0 ? live.grDb : 0.0f;
  std::snprintf(b, sizeof b, "%.1f dB", db < -0.05f ? db : 0.0f);
  dusk::readout(cv, x, y, w, h, i18n::tr("Ducking now"), b, std::clamp(-db / 40.0f, 0.0f, 1.0f), accent());
  const float pk = live.ok ? std::clamp(live.peak, 0.0f, 1.0f) : 0.0f;
  const float pdb = pk > 1e-5f ? 20.0f * std::log10(pk) : -120.0f;
  if (pdb > -119.0f) std::snprintf(b, sizeof b, "%.1f dB", pdb);
  else std::snprintf(b, sizeof b, "-inf");
  dusk::readout(cv, x, y + h + gap, w, h, i18n::tr("Output"), b, std::clamp((pdb + 60.0f) / 60.0f, 0.0f, 1.0f), cv.c.meterLow);
}

// ---------------------------------------------------------------- the curve stage (interactive)

void curveStage(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w0, float h0, const Live& live) {
  const auto& P = theme::pal();
  ImDrawList* dl = cv.dl;
  const int shape = pvi(a, t, BwShape);
  const int trig = pvi(a, t, BwTrigger);
  const bool loop = pv(a, t, BwLoop) >= 0.5;
  const double duration = pv(a, t, BwDuration), shift = pv(a, t, BwShift), amount = pv(a, t, BwAmount);
  const double endAt = pv(a, t, BwEnd);
  const CustomCurve cc = customOf(a, t);
  const auto wl = dusk::well(cv, x, y, w0, h0);
  const ImVec2 p0 = wl.first, p1 = wl.second;
  const ImVec2 g0(p0.x + cv.d(8.0f), p0.y + cv.d(8.0f)), g1(p1.x - cv.d(8.0f), p1.y - cv.d(8.0f));
  const float w = g1.x - g0.x, h = g1.y - g0.y;
  // J-98: the display's x is time within the cycle; the curve drawn at x is the curve at phase
  // x + Shift. The engine reports the phase, so the playhead, the trace, the End marker and the
  // custom points are placed at phase - Shift (wrapped while looping, clamped in one-shot mode).
  const bool wraps = trig == TrigTempo || loop;
  auto phaseToX = [&](double ph) {
    double xx = ph - shift;
    if (wraps) xx -= std::floor(xx);
    return std::clamp(xx, 0.0, 1.0);
  };
  const float livePos = live.ok && live.pos >= 0 ? static_cast<float>(phaseToX(live.pos)) : -1.0f;
  // grid: sixteenths of the cycle, quarters stronger, gain lines at 25 %
  for (int i = 0; i <= 16; ++i) {
    const float gx = std::round(g0.x + w * static_cast<float>(i) / 16.0f) + 0.5f;
    dl->AddLine(ImVec2(gx, g0.y), ImVec2(gx, g1.y), i % 4 == 0 ? cv.c.gridLine : cv.c.gridSub, 1);
  }
  for (int i = 0; i <= 4; ++i) {
    const float gy = std::round(g0.y + h * static_cast<float>(i) / 4.0f) + 0.5f;
    dl->AddLine(ImVec2(g0.x, gy), ImVec2(g1.x, gy), i == 0 || i == 4 ? cv.c.gridLine : cv.c.gridSub, 1);
  }
  // output trace folded over the cycle
  Trace& tr = traceFor(t);
  const int TB = static_cast<int>(tr.lvl.size());
  for (auto& v : tr.lvl) v *= 0.985f;
  if (livePos >= 0) {
    const int bi = gl::clampSafe(static_cast<int>(livePos * static_cast<float>(TB)), 0, TB - 1);
    int from = tr.lastPos >= 0 ? gl::clampSafe(static_cast<int>(tr.lastPos * static_cast<float>(TB)), 0, TB - 1) : bi;
    if (from > bi || bi - from > TB / 2) from = bi;
    for (int k = from; k <= bi; ++k) tr.lvl[static_cast<size_t>(k)] = std::max(tr.lvl[static_cast<size_t>(k)], live.peak);
    tr.lastPos = livePos;
  } else {
    tr.lastPos = -1;
  }
  const float midY = g0.y + h * 0.5f;
  for (int k = 0; k < TB; ++k) {
    const float v = std::clamp(tr.lvl[static_cast<size_t>(k)], 0.0f, 1.0f) * h * 0.48f;
    if (v < 0.5f) continue;
    dl->AddRectFilled(ImVec2(g0.x + w * static_cast<float>(k) / static_cast<float>(TB), midY - v),
                      ImVec2(g0.x + w * static_cast<float>(k + 1) / static_cast<float>(TB) - 1, midY + v), theme::withAlpha(cv.c.text, 0.10f));
  }
  // the full shape (ghost, when Amount is below 100 %) and the curve with Amount applied
  static std::vector<ImVec2> pts;  // (K-538: the live dot rides this line)
  {
    const int N = std::max(16, static_cast<int>(w));
    pts.resize(static_cast<size_t>(N + 1));
    for (int i = 0; i <= N; ++i) {
      const double p = static_cast<double>(i) / N;
      const double gg = applyAmount(curveAt(shape, cc, p + shift, duration), amount);
      pts[static_cast<size_t>(i)] = ImVec2(g0.x + w * static_cast<float>(p), g1.y - h * static_cast<float>(gg));
    }
    dusk::fillUnder(dl, pts.data(), N + 1, g1.y, accent(), cv.c.dark ? 0.26f : 0.20f, 0.02f, g0.y);
    if (amount < 0.999) shapePath(dl, g0, g1, shape, cc, duration, shift, theme::withAlpha(accent(), 0.40f), cv.d(1.2f));
    dusk::glowPoly(dl, pts.data(), N + 1, accent(), cv.d(2.2f), cv.c.dark);
  }
  // one-shot end marker (triggered modes without Loop); its grab strip stays inside the curve's box, and the
  // stretch pad below leaves that strip to it (K-539: the two were stacked)
  float endL = g1.x + 1, endR = g1.x + 1;
  if (trig != TrigTempo && !loop) {
    const float ex = g0.x + w * static_cast<float>(std::clamp(endAt - shift, 0.0, 1.0));
    dl->AddRectFilled(ImVec2(ex, g0.y), g1, theme::withAlpha(cv.c.stageBg, 0.55f));
    dl->AddLine(ImVec2(ex, g0.y), ImVec2(ex, g1.y), cv.c.textHi, cv.d(1.4f));
    const ImVec2 hp(ex - cv.d(6.0f), g0.y), hq(ex + cv.d(6.0f), g0.y + cv.d(14.0f));
    dl->AddRectFilled(hp, hq, cv.c.raisedTop, cv.d(3.0f));
    dl->AddRect(hp, hq, cv.c.raisedBorder, cv.d(3.0f));
    for (int k = -1; k <= 1; ++k)
      dl->AddLine(ImVec2(ex + static_cast<float>(k) * cv.d(2.6f), hp.y + cv.d(4.0f)), ImVec2(ex + static_cast<float>(k) * cv.d(2.6f), hq.y - cv.d(4.0f)), cv.c.text, 1);
    endL = std::max(g0.x, std::min(ex - cv.d(8.0f), g1.x - cv.d(16.0f))), endR = endL + cv.d(16.0f);
    ImGui::SetCursorScreenPos(ImVec2(endL, g0.y));
    // the grip at the top is the handle (a full-height strip covered the curve's points beside the end: K-539 crawl)
    ImGui::InvisibleButton("##bwend", ImVec2(cv.d(16.0f), std::min(h, cv.d(18.0f))));
    pui::describeParamItem(t.pid(BwEnd));  // K-475
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    static float grabEnd = 0;  // pointer - marker at the click: no jump when grabbed off centre
    if (ImGui::IsItemActivated()) grabEnd = ImGui::GetIO().MousePos.x - ex, a.doc.endGesture();
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemActive() && !ImGui::IsItemActivated())
      pui::setParamValue(a, t, BwEnd, std::clamp((ImGui::GetIO().MousePos.x - grabEnd - g0.x) / w + shift, 0.0, 1.0), true);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("One-shot end: the curve holds here until the next trigger (drag)"));
  }
  if (shape == kShapeCustom) {
    // A point at time x sounds at phase x0 + (x - x0) * f (Duration stretches around the first
    // point x0, see customGain), shown at that phase - Shift.
    const double f = durationFactor(duration);
    int first = 0;
    for (int i = 1; i < kNodes; ++i)
      if (pv(a, t, BwNodeX0 + i) < pv(a, t, BwNodeX0 + first)) first = i;
    const double x0 = pv(a, t, BwNodeX0 + first);
    static ImVec2 grab(0, 0);  // pointer - point centre at the click
    for (int i = 0; i < kNodes; ++i) {
      const double nx = pv(a, t, BwNodeX0 + i), ny = pv(a, t, BwNodeY0 + i);
      double ph = std::min(1.0, x0 + (nx - x0) * f) - shift;
      if (ph < 0 || ph > 1) ph -= std::floor(ph);
      const ImVec2 c(g0.x + w * static_cast<float>(ph), g1.y - h * static_cast<float>(ny));
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(ImVec2(c.x - cv.d(7.0f), c.y - cv.d(7.0f)));
      ImGui::InvisibleButton("##node", cv.sz(14.0f, 14.0f));
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, std::string(i18n::tr("Point")) + " " + std::to_string(i + 1), std::to_string(static_cast<int>(std::lround(nx * 100))) + "%, " + std::to_string(static_cast<int>(std::lround(ny * 100))) + "%");  // K-475
      const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
      if (ImGui::IsItemActivated()) grab = ImVec2(ImGui::GetIO().MousePos.x - c.x, ImGui::GetIO().MousePos.y - c.y), a.doc.endGesture();
      if (ImGui::IsItemDeactivated()) a.doc.endGesture();
      if (ac && !ImGui::IsItemActivated()) {
        const ImVec2 m(ImGui::GetIO().MousePos.x - grab.x, ImGui::GetIO().MousePos.y - grab.y);
        double p = std::clamp(static_cast<double>((m.x - g0.x) / w), 0.0, 1.0) + shift;
        if (p < 0 || p > 1) p -= std::floor(p);
        const double nnx = i == first || p < x0 ? p : x0 + (p - x0) / f;
        pui::setParamValue(a, t, BwNodeX0 + i, std::clamp(nnx, 0.0, 1.0), true);
        pui::setParamValue(a, t, BwNodeY0 + i, std::clamp((g1.y - m.y) / h, 0.0f, 1.0f), true);
      }
      if (hv) {
        char tip[64];
        std::snprintf(tip, sizeof tip, "%s %d: %.0f%% / %.0f%%   (%s)", i18n::tr("Point"), i + 1, nx * 100, ny * 100, i18n::tr("drag"));
        a.setHint(tip);
      }
      const float rr = cv.d(hv || ac ? 5.5f : 4.2f);
      dusk::glowDot(dl, c, rr, ac ? cv.c.textHi : accent(), cv.c.dark);
      dl->AddCircle(c, rr, cv.c.stageBg, 20, cv.d(1.4f));
      ImGui::PopID();
    }
  } else {
    // drag on the curve: left / right stretches the duck (Duration), Shift+drag moves it (Shift); the pad on each
    // side of the one-shot end's strip
    static double startVal = 0;
    static bool moving = false;
    auto stretchPad = [&](const char* id, float x0, float x1) {
      if (x1 - x0 < 2.0f) return;
      ImGui::SetCursorScreenPos(ImVec2(x0, g0.y));
      ImGui::InvisibleButton(id, ImVec2(x1 - x0, h));
      if (ImGui::IsItemActivated()) {
        moving = ImGui::GetIO().KeyShift;
        startVal = pv(a, t, moving ? BwShift : BwDuration);
        a.doc.endGesture();
      }
      if (ImGui::IsItemDeactivated()) a.doc.endGesture();
      if (ImGui::IsItemActive()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        const float dx = ImGui::GetMouseDragDelta(0, 0).x / w;
        if (moving) {  // the curve follows the pointer; Shift is cyclic, so it wraps instead of stopping at +-50 %
          double v = startVal - dx;
          v -= std::floor(v + 0.5);
          pui::setParamValue(a, t, BwShift, std::clamp(v, -0.5, 0.5), true);
        } else {
          pui::setParamValue(a, t, BwDuration, std::clamp(startVal + dx * 2.0, -1.0, 1.0), true);
        }
      }
      if (ImGui::IsItemHovered() && !ImGui::IsItemActive())
        a.setHint(i18n::tr("Drag left / right to shorten or stretch the duck. Shift+drag moves it against the beat."));
    };
    stretchPad("##bwstretch", g0.x, std::min(g1.x, endL));
    stretchPad("##bwstretch2", std::min(g1.x, endR), g1.x);
  }
  // playhead and live gain
  if (livePos >= 0) {
    const float lx = g0.x + w * livePos;
    dl->AddLine(ImVec2(lx, g0.y), ImVec2(lx, g1.y), theme::withAlpha(P.playhead, 0.9f), cv.d(1.4f));
    // K-538: on the drawn curve at the engine's position (the curve at that x is the curve at phase x + Shift, with
    // Amount): the engine's gain is smoothed and held past a one-shot's end, and put the dot off the line.
    const float ly = g1.y - h * static_cast<float>(applyAmount(curveAt(shape, cc, static_cast<double>(livePos) + shift, duration), amount));
    pui::devDotSet("tideline.curve", ImVec2(lx, ly), pts.data(), static_cast<int>(pts.size()), true);
    dusk::glowDot(dl, ImVec2(lx, ly), cv.d(4.5f), cv.c.textHi, cv.c.dark);
    dl->AddCircle(ImVec2(lx, ly), cv.d(4.5f), accent(), 20, cv.d(1.8f));
  }
  if (live.flash > 0.02f) dl->AddCircleFilled(ImVec2(p0.x + cv.d(10.0f), p0.y + cv.d(10.0f)), cv.d(3.5f), theme::withAlpha(cv.c.led, live.flash), 12);
}

// Reset of duration and shift (and the custom points with Tension, on Custom).
void resetButton(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h) {
  if (!iconButton(a, cv, "##bwreset", x, y, w, h, ui::Icon::Undo, false, i18n::tr("Reset the curve's duration, shift and points"))) return;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  PluginState st = *sp;
  st.params[BwDuration] = 0;
  st.params[BwShift] = 0;
  if (pvi(a, t, BwShape) == kShapeCustom) {
    st.params[BwTension] = 0.3f;
    for (int i = 0; i < kNodes; ++i) {
      st.params[static_cast<size_t>(BwNodeX0 + i)] = kDefNodeX[i];
      st.params[static_cast<size_t>(BwNodeY0 + i)] = kDefNodeY[i];
    }
  }
  setPluginState(a, t, st, i18n::tr("Reset curve"));
}

// The 17 shapes in one row of equal tiles.
void shapeRow(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h) {
  const CustomCurve cc = customOf(a, t);
  const int cur = pvi(a, t, BwShape);
  const float gap = 4.0f, cw = (w - gap * kShapeCustom) / (kShapeCustom + 1);
  ImGui::PushID("shapes");
  for (int i = 0; i <= kShapeCustom; ++i) {
    const float sx = x + static_cast<float>(i) * (cw + gap);
    const ImVec2 q0 = cv.p(sx, y), q1 = cv.p(sx + cw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(q0);
    const bool shapeHit = ImGui::InvisibleButton("##shape", ImVec2(q1.x - q0.x, q1.y - q0.y));
    pui::nameParamItem(t.pid(BwShape), i);  // K-482 H1
    if (shapeHit && i != cur) pui::setParamValue(a, t, BwShape, i, false);
    const bool hv = ImGui::IsItemHovered(), on = i == cur;
    if (i == 0) pui::devItemHere(t.pid(BwShape));
    pui::paramMenuItem(a, t.pid(BwShape));
    if (hv) a.setHint(std::string(i18n::tr("Shape")) + ": " + i18n::tr(kShapeUi[i]));
    face(cv, q0, q1, on, hv);
    shapePath(cv.dl, cv.p(sx + 5, y + 5), cv.p(sx + cw - 5, y + h - 6), i, cc, 0, 0, on ? accent() : hv ? cv.c.textHi : cv.c.textDim, cv.d(on ? 1.8f : 1.3f));
    if (i == kShapeCustom) cv.dl->AddCircleFilled(cv.p(sx + cw - 6, y + 6), cv.d(2.2f), accent());
    ImGui::PopID();
  }
  ImGui::PopID();
}

// A knob of the family, tinted in the accent (faint when idle).
void knob(App& a, const PluginTarget& t, const Canvas& cv, int param, float cx, float y, const char* label, float cellW, bool idle = false) {
  // MIDI port -1 reads "Any" (any port), as the source picker says it
  std::function<std::string(double)> fmt;
  if (param == BwMidiPort) fmt = [](double v) { return v < 0 ? std::string(i18n::tr("Any")) : std::to_string(static_cast<int>(std::lround(v))); };
  dusk::tintKnob(a, t, cv, param, cx, y, 30.0f, i18n::tr(label), cellW, idle ? cv.c.textFaint : accent(), false, fmt);
}

void stageTitle(const Canvas& cv, float x, float y, const char* title) {
  ImGui::PushFont(app().fontBold, cv.font(11.5f));
  cv.dl->AddText(cv.p(x, y), cv.c.textHi, i18n::tr(title));
  ImGui::PopFont();
}

// Two lines in a quiet panel: Tempo explains itself; MIDI shows the notes read and how.
void triggerNote(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h) {
  const int trig = pvi(a, t, BwTrigger);
  dusk::subCard(cv, x, y, w, h);
  std::string l1, l2;
  if (trig == TrigTempo) {
    const int rate = std::clamp(pvi(a, t, BwRate), 0, kRateCount - 1);
    l1 = cycleLine(rate);
    l2 = i18n::tr("Audio or MIDI follows a kick instead.");
  } else {
    const int src = std::clamp(pvi(a, t, BwNoteSrc), 0, 2);
    const int lo = pvi(a, t, BwMidiNote), hi = pvi(a, t, BwMidiNoteHi);
    l1 = lo < 0 ? std::string(i18n::tr("Any note")) : hi > lo ? noteLabel(lo) + " - " + noteLabel(hi) : noteLabel(lo);
    l2 = i18n::tr(src == SrcChannel ? i18n::N_("Notes and clip starts, exact") : src == SrcInput ? i18n::N_("Every note played in") : i18n::N_("Notes from MIDI Out channels"));
  }
  // the second line wraps in a narrow panel (MIDI: next to the knobs) instead of being cut
  ImGui::PushFont(app().fontRegular, cv.font(10.0f));
  const float wrap = cv.d(w - 16);
  const float l2h = ImGui::GetFont()->CalcTextSizeA(cv.font(10.0f), 1e9f, wrap, l2.c_str()).y / cv.s;
  const float lh = 14.0f, ty = y + (h - lh - std::max(l2h, 13.0f)) * 0.5f;
  theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(10.0f), cv.p(x + 8, ty), wrap, cv.c.text, l1.c_str());
  cv.dl->AddText(ImGui::GetFont(), cv.font(10.0f), cv.p(x + 8, ty + lh), cv.c.textFaint, l2.c_str(), nullptr, wrap);
  ImGui::PopFont();
}

// Tempo: one bar of the song with the duck as it lands there (the cycle repeated at the rate, Amount
// applied), the beats marked and numbered, and what the rate means in words above it. A cycle
// longer than the bar shows its first bar.
void tempoStrip(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h) {
  const int rate = std::clamp(pvi(a, t, BwRate), 0, kRateCount - 1);
  const double beats = kRateBeats[rate];
  const int shape = pvi(a, t, BwShape);
  const double duration = pv(a, t, BwDuration), shift = pv(a, t, BwShift), amount = pv(a, t, BwAmount);
  const CustomCurve cc = customOf(a, t);
  dusk::subCard(cv, x, y, w, h);
  // the caption: the cycle in words and how many land in a bar
  const double per = 4.0 / beats;
  const long whole = std::lround(per);
  const bool even = per >= 1.0 - 1e-9 && std::fabs(per - static_cast<double>(whole)) < 1e-6;
  std::string line = cycleLine(rate);
  // Q-16: each count is one text with its number in it, so a language can order and inflect it
  char count[64];
  if (even) std::snprintf(count, sizeof count, i18n::tr("%ld / bar"), whole);
  else if (per > 1.0) std::snprintf(count, sizeof count, i18n::tr("%.1f / bar"), per);
  else std::snprintf(count, sizeof count, "%s", i18n::plural(std::lround(1.0 / per), "1 / %d bar", "1 / %d bars").c_str());
  const float lh = 14.0f;
  ImGui::PushFont(app().fontMono, cv.font(9.4f));
  const float cw = ui::TextSizeExact(count).x / cv.s;
  cv.dl->AddText(ImVec2(cv.p(x + w - 8 - cw, 0).x, theme::textTop(ImGui::GetFont(), cv.font(9.4f), cv.p(0, y + 5).y, cv.d(lh))), accent(), count);
  ImGui::PopFont();
  ImGui::PushFont(app().fontRegular, cv.font(10.0f));
  theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(10.0f), ImVec2(cv.p(x + 8, 0).x, theme::textTop(ImGui::GetFont(), cv.font(10.0f), cv.p(0, y + 5).y, cv.d(lh))),
                      cv.d(w - 16 - cw - 8), cv.c.text, line.c_str());
  ImGui::PopFont();
  // the strip: a well, the beats, the curve over one bar
  const float sx = x + 8, sw = w - 16, sy = y + 5 + lh + 4, sh = h - (5 + lh + 4) - 20;
  dusk::well(cv, sx, sy, sw, sh);
  const ImVec2 g0 = cv.p(sx + 3, sy + 4), g1 = cv.p(sx + sw - 3, sy + sh - 3);
  const float gw = g1.x - g0.x, gh = g1.y - g0.y;
  for (int b = 1; b < 4; ++b) {
    const float bx = g0.x + gw * static_cast<float>(b) / 4.0f;
    cv.dl->AddLine(ImVec2(bx, g0.y), ImVec2(bx, g1.y), cv.c.gridLine, 1.0f);
  }
  const int N = std::max(32, static_cast<int>(gw));
  static std::vector<ImVec2> pts;
  pts.resize(static_cast<size_t>(N + 1));
  for (int i = 0; i <= N; ++i) {
    const double bar = static_cast<double>(i) / N;  // 0..1 of the bar
    double ph = std::fmod(bar * per, 1.0);           // the cycle's phase there
    if (i == N && even) ph = 1.0;
    const double g = applyAmount(curveAt(shape, cc, ph + shift, duration), amount);
    pts[static_cast<size_t>(i)] = ImVec2(g0.x + gw * static_cast<float>(bar), g1.y - gh * static_cast<float>(g));
  }
  dusk::fillUnder(cv.dl, pts.data(), N + 1, g1.y, accent(), cv.c.dark ? 0.22f : 0.18f, 0.02f, g0.y);
  cv.dl->AddPolyline(pts.data(), N + 1, accent(), 0, cv.d(1.6f));
  // the beat numbers under the strip, each under its beat's start
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (int b = 0; b < 4; ++b) {
    char n[4];
    std::snprintf(n, sizeof n, "%d", b + 1);
    const float bx = sx + 3 + (sw - 6) * static_cast<float>(b) / 4.0f;
    cv.dl->AddText(cv.p(bx + 3, sy + sh + 4), cv.c.textFaint, n);
  }
  ImGui::PopFont();
}

// Source row: a caption and the real picker, dressed as a family field (same height as the rows around it).
void sourceRow(App& a, const PluginTarget& t, const PluginState& st, const Canvas& cv, float x, float y, float w, float h) {
  const int trig = pvi(a, t, BwTrigger);
  if (trig == TrigTempo) return;
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  cv.dl->AddText(ImVec2(cv.p(x, y).x, theme::textTop(ImGui::GetFont(), cv.font(9.0f), cv.p(x, y).y, cv.d(h))), cv.c.textFaint, i18n::tr("SOURCE"));
  ImGui::PopFont();
  const float cx = x + 52;
  ImGui::PushFont(app().fontRegular, cv.font(10.2f));
  const float fpad = std::max(0.0f, (cv.d(h) - ImGui::GetFontSize()) * 0.5f);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(cv.d(7.0f), fpad));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, cv.d(3.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::vec(cv.c.fieldBg));
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme::vec(theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f)));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(cv.c.fieldBorder));
  ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(cv.c.fieldBg));
  ImGui::SetCursorScreenPos(cv.p(cx, y));
  if (trig == TrigAudio) audioSourcePicker(a, t, cv.d(x + w - cx));
  else noteSourcePicker(a, t, st, cv.d(x + w - cx));
  ImGui::PopStyleColor(4);
  ImGui::PopStyleVar(3);
  ImGui::PopFont();
}

}  // namespace

// ================================================================ the editor
// 720 x 524 design units. Columns: 12 .. 208 (Amount, Curve), 216 .. 708 (stage); the bottom row
// 12 .. 208 | 216 .. 412 | 420 .. 708. 8 px gutters, 8 px card insets, rows of 22 / 24 px, 3 px gaps.
bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != "gl.tideline") return false;
  constexpr float W = 720, H = 524;
  const Live live = liveOf(a, t);
  ImGui::PushID("tideline");
  const Canvas cv = b2ed::begin(t, width, W, H, 44);
  const int trig = pvi(a, t, BwTrigger);
  const int shape = std::clamp(pvi(a, t, BwShape), 0, kShapeCustom);
  // top strip: rate | trigger | loop (B2: on the plugin header row under the header, in the b2ed strip pass; the
  // strip's card is left out)
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 696, 36);
  if (b2ed::items(t)) {
    rateDrop(a, t, cv, 20, 14, 200, 24);  // K-544 (Q-16): a dropdown, whole words in every language
    static const char* const tl[3] = {i18n::N_("Tempo"), i18n::N_("Audio"), i18n::N_("MIDI")};
    segChoice(a, t, cv, BwTrigger, 228, 14, 392, 24, tl, 3);  // (8 px after the rate field, to the loop switch's gap)
    loopSwitch(a, t, cv, 628, 14, 72, 24);
  }
  if (b2ed::inStrip()) {
    ImGui::PopID();
    return true;
  }
  // Amount: the dial and the live read-outs
  dusk::card(cv, 12, 52, 196, 250);
  dusk::cardStripe(cv, 12, 52, 196, accent());
  stageTitle(cv, 22, 62, i18n::N_("Amount"));
  amountDial(a, t, cv, 110, 160, 148, live);
  liveReadouts(cv, 22, 246, 176, 22, 4, live);
  // the stage: shape name, drag hint, Reset, the curve
  dusk::card(cv, 216, 52, 492, 250);
  dusk::cardStripe(cv, 216, 52, 492, accent());
  stageTitle(cv, 226, 62, kShapeUi[shape]);
  {
    const char* right = shape == kShapeCustom ? i18n::tr("drag the points") : i18n::tr("drag: stretch · shift+drag: move");
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float tw = ui::TextSizeExact(right).x / cv.s;
    cv.dl->AddText(cv.p(700 - 30 - tw, 63.5f), cv.c.textFaint, right);
    ImGui::PopFont();
  }
  resetButton(a, t, cv, 676, 58, 24, 20);
  curveStage(a, t, cv, 224, 84, 476, 210, live);
  // shapes
  dusk::card(cv, 12, 310, 696, 60);
  shapeRow(a, t, cv, 20, 318, 680, 44);
  // the bottom cards, on one baseline
  const float by = 378, bh = 138;
  dusk::card(cv, 12, by, 196, bh);
  stageTitle(cv, 22, by + 10, i18n::N_("Curve"));
  {
    const int ks[4] = {BwDuration, BwShift, BwSmooth, BwTension};
    const char* kl[4] = {i18n::N_("Duration"), C_("curve shift", "Shift"), C_("smoothing", "Smooth"), i18n::N_("Tension")};
    for (int k = 0; k < 4; ++k) knob(a, t, cv, ks[k], 16 + 47.0f * static_cast<float>(k) + 23.5f, by + 36, kl[k], 47, k == 3 && shape != kShapeCustom);
  }
  shiftNudges(a, t, cv, 22, by + 106, 176, 22);
  dusk::card(cv, 216, by, 196, bh);
  stageTitle(cv, 226, by + 10, i18n::N_("Band & stereo"));
  {
    static const char* const bl[3] = {i18n::N_("Full"), i18n::N_("Lows"), i18n::N_("Highs")};
    segChoice(a, t, cv, BwBand, 226, by + 34, 176 - 22 - 3, 22, bl, 3);
    // J-98: Listen solos what is ducked (the band, of the mid or side when one is picked). Full
    // band in Stereo ducks everything, so there it changes nothing and says so.
    const bool listen = pv(a, t, BwBandListen) >= 0.5;
    const bool solos = pvi(a, t, BwBand) != BandFull || pvi(a, t, BwStereo) != StStereo;
    const bool bwlistenHit = iconButton(a, cv, "##bwlisten", 226 + 176 - 22, by + 34, 22, 22, ui::Icon::Audio, listen, solos ? i18n::tr("Listen: hear only the part being ducked") : i18n::tr("Listen: Full band in Stereo ducks everything, so there is nothing to solo. Pick Lows / Highs or Mid / Side.")); pui::nameParamItem(t.pid(BwBandListen)); if (bwlistenHit)
      pui::setParamValue(a, t, BwBandListen, listen ? 0.0 : 1.0, false);
    const bool full = pvi(a, t, BwBand) == BandFull;
    dusk::valueBar(a, t, cv, BwBandFreq, 226, by + 62, 176, 22, C_("crossover frequency", "Split"), full ? cv.c.textFaint : accent());
    const int stv = pvi(a, t, BwStereo);
    const char* hint = stv == StMid ? i18n::N_("Ducks the centre only") : stv == StSide ? i18n::N_("Ducks the sides only") : i18n::N_("Ducks both channels");
    ImGui::PushFont(app().fontRegular, cv.font(9.4f));
    cv.dl->AddText(cv.p(226, by + 88), cv.c.textFaint, i18n::tr(hint));
    ImGui::PopFont();
    static const char* const sl[3] = {i18n::N_("Stereo"), i18n::N_("Mid"), i18n::N_("Side")};
    segChoice(a, t, cv, BwStereo, 226, by + 106, 176, 22, sl, 3);
  }
  dusk::card(cv, 420, by, 288, bh);
  stageTitle(cv, 430, by + 10, trig == TrigAudio ? i18n::N_("Audio trigger") : trig == TrigMidi ? i18n::N_("MIDI trigger") : i18n::N_("Tempo sync"));
  if (trig == TrigTempo) {
    tempoStrip(a, t, cv, 430, by + 34, 268, 94);
  } else {
    // the trigger's knobs, 56 wide cells from 424 (five fill the card), the source picker under them
    int ks[5] = {};
    const char* kl[5] = {};
    int n = 0;
    if (trig == TrigAudio) {
      const int a5[5] = {BwThreshold, BwRetrigger, BwDetLow, BwDetHigh, BwLookahead};
      const char* l5[5] = {i18n::N_("Threshold"), i18n::N_("Gap"), i18n::N_("Low cut"), i18n::N_("High cut"), i18n::N_("Look-ahead")};
      for (int k = 0; k < 5; ++k) ks[k] = a5[k], kl[k] = l5[k];
      n = 5;
    } else {
      if (std::clamp(pvi(a, t, BwNoteSrc), 0, 2) == SrcPorts) ks[n] = BwMidiPort, kl[n++] = i18n::N_("Port");
      ks[n] = BwMidiNote, kl[n++] = i18n::N_("Note");
      ks[n] = BwMidiNoteHi, kl[n++] = C_("range", "To");
    }
    for (int k = 0; k < n; ++k) knob(a, t, cv, ks[k], 424 + 56.0f * static_cast<float>(k) + 28.0f, by + 36, kl[k], 56);
    if (trig == TrigMidi) {
      const float nx = 424 + 56.0f * static_cast<float>(n) + 6;
      triggerNote(a, t, cv, nx, by + 36, 698 - nx, 64);
    }
    sourceRow(a, t, *sp, cv, 430, by + 106, 268, 22);
  }
  dusk::end(cv);
  ImGui::PopID();
  return true;
}

namespace {
void stripPass(App& a, const PluginTarget& t, float width) { drawEditor(a, t, width); }
// B2: the top strip on the plugin header row (b2ed strip pass): design x 20..700, centre line 26.
const pui::HeaderPartsReg kHdrTideline("gl.tideline", b2ed::stripParts<stripPass, 20, 700, 26>);
}  // namespace

}  // namespace gl::packs::tideline
