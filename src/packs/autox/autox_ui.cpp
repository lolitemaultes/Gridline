// Gridline - "autox" pack: the Autox editor (K-400b layout B, "pitch stage and inspector"). Under the
// standard title band (with On and what you hear at its right): the stage on the left, with Key, Scale
// and the heard key on top, the note and its cents bar, the note lanes (click a key: tuned, off, passed
// through) beside the pitch history (2.5, 5 or 10 s) and Hold note; the inspector on the right, three
// knob cards (Correction, Vibrato, Voice), each with its extra settings in a popover from the dots at
// its title, and the engine card (voice range, Live or Studio, latency, Harmony). Drawn at 1000 x 564
// form units, scaled to the window.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include "../../app/A11yTree.h"  // K-475 A8g
#include "../../app/App.h"
#include "../../core/Motion.h"  // K-475 A1
#include "../../app/ButtonFace.h"
#include "../../app/DuskRowsUi.h"
#include "../../app/LayoutAudit.h"
#include "../../app/PluginSkin.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/Harmony.h"
#include "../../core/Params.h"
#include "../../core/SongTools.h"
#include "../../engine/Program.h"
#include "../PacksUi.h"
#include "../piano_keys.h"
#include "../dynamics/hb2_parts.h"
#include "autox.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::autox {

namespace {

using i18n::tr;
constexpr float kW = 1000, kH = 564;
constexpr float kPi = 3.14159265f;
const char* const kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

// ------------------------------------------------------------------ look

struct Look {
  bool dark = true;
  ImU32 win, panel, field, line, btn, text, dim, faint, acc, accInk, knob, knobTrack, pointer, pass, keyW, keyB, keyOff;
};

Look look() {
  Look L;
  const theme::Palette& P = theme::pal();
  L.dark = P.dark;
  if (P.dark) {
    L.win = theme::rgb(0x353D42), L.panel = theme::rgb(0x434C51), L.field = theme::rgb(0x23282B), L.line = theme::rgb(0x293034);
    L.btn = theme::rgb(0x4A5459), L.knob = theme::mix(P.text, P.textDim, 0.08f);
    L.knobTrack = theme::rgb(0x2A3034), L.pointer = theme::rgb(0x262C30);
  } else {
    L.win = P.surface900, L.panel = P.surface800, L.field = P.field, L.line = P.line, L.btn = P.surface700;
    L.knob = theme::mix(P.paper, P.surface700, 0.35f), L.knobTrack = theme::withAlpha(P.text, 0.16f), L.pointer = P.text;  // K-457: a light face in Light
  }
  L.text = P.text, L.dim = P.textDim, L.faint = P.textFaint;
  L.keyW = P.keyWhite, L.keyB = P.keyBlack, L.keyOff = theme::mix(P.keyWhite, P.keyBlack, 0.45f);
  L.acc = P.dark ? theme::rgb(0xFF9E3D) : theme::rgb(0xE07B12), L.accInk = theme::rgb(0x1B1206);
  L.pass = P.dark ? theme::rgb(0x5FB7E8) : theme::rgb(0x2C7FB8);
  return L;
}

// ------------------------------------------------------------------ editor state

struct Ui {
  int pop = 0;           // the popover open (Pop)
  int span = 0;          // the stage's history span: 2.5, 5 or 10 s
  float mid = -1, spanSemis = -1;  // the stage's lanes (eased, so they follow the voice calmly)
  bool frozen = false;   // the stage holds what it showed when clicked
  bool haveSnap = false;
  Live snap;
  // the view swap (Graph / Needle): the view shown, where the cross-fade started and when
  int view = -1;
  float viewFrom = 0;
  double viewStart = 0;
};
std::map<uint64_t, Ui>& uis() {
  static std::map<uint64_t, Ui> m;
  return m;
}

struct Ctx {
  App& a;
  const PluginTarget& t;
  skin::Form F;
  ImDrawList* dl;
  const PluginState& st;
  Ui& u;
  const Look& L;
  Live live;
  bool hasLive = false;
  ImVec2 p(float x, float y) const { return F.p(x, y); }
  float s(float v) const { return F.u(v); }
};

const PluginInfo* info() { return findPlugin(kType); }

double val(const Ctx& c, int k) {
  const PluginInfo* in = info();
  if (!in || k < 0 || k >= AxCount) return 0;
  const double raw = static_cast<size_t>(k) < c.st.params.size() ? c.st.params[static_cast<size_t>(k)] : in->params[static_cast<size_t>(k)].def;
  return in->params[static_cast<size_t>(k)].clamp(raw);
}
int ival(const Ctx& c, int k) { return static_cast<int>(std::lround(val(c, k))); }
void setParam(Ctx& c, int k, double v) { pui::setParamValue(c.a, c.t, k, v, false); }

// ------------------------------------------------------------------ text and shapes

ImFont* fReg() { return app().fontRegular ? app().fontRegular : ImGui::GetFont(); }
ImFont* fBold() { return app().fontBold ? app().fontBold : fReg(); }
ImFont* fMono() { return app().fontMono ? app().fontMono : fReg(); }

// Smallest text size in the editor (form px at 100 %): 12 px, 9 pt.
constexpr float kMinText = 12.0f;
ImVec2 textSize(const Ctx& c, ImFont* f, float size, const char* s) {
  size = std::max(size, kMinText);
  const ImVec2 t = f->CalcTextSizeA(c.s(size), 1e9f, 0, s);
  return ImVec2(t.x / c.F.s, t.y / c.F.s);
}
void text(Ctx& c, ImFont* f, float size, float x, float y, ImU32 col, const char* s) {
  size = std::max(size, kMinText);
  const ImVec2 p = c.p(x, y);
  c.dl->AddText(f, c.s(size), ImVec2(std::round(p.x), std::round(p.y)), col, s);
}
void textC(Ctx& c, ImFont* f, float size, float cx, float y, ImU32 col, const char* s) {
  text(c, f, size, cx - textSize(c, f, size, s).x * 0.5f, y, col, s);
}
void textR(Ctx& c, ImFont* f, float size, float rx, float y, ImU32 col, const char* s) {
  text(c, f, size, rx - textSize(c, f, size, s).x, y, col, s);
}
// Vertically centred in a box of height h at y.
void textV(Ctx& c, ImFont* f, float size, float x, float y, float h, ImU32 col, const char* s) {
  text(c, f, size, x, y + (h - textSize(c, f, size, "Ag").y) * 0.5f, col, s);
}
void rect(Ctx& c, float x, float y, float w, float h, ImU32 col, float r = 0, ImDrawFlags fl = 0) {
  c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), col, c.s(r), fl);
}
void rectLine(Ctx& c, float x, float y, float w, float h, ImU32 col, float r = 0, float th = 1) {
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), col, c.s(r), 0, std::max(1.0f, c.s(th)));
}
float th(const Ctx& c, float v = 1) { return std::max(1.0f, c.s(v)); }

// ------------------------------------------------------------------ controls (form units)

bool hit(Ctx& c, const char* id, float x, float y, float w, float h, bool* hov = nullptr) {
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, c.s(w)), std::max(1.0f, c.s(h))));
  gsf::live::autoItem(id);  // K-482 H1: named from its id (a caller's own name for it replaces this)
  if (hov) *hov = ImGui::IsItemHovered();
  return ImGui::IsItemClicked(ImGuiMouseButton_Left);
}

// The parameter's standard handling on the control just drawn: its right-click menu (automate,
// link, modulate, reset, type a value), the wheel, double-click reset and the value hint.
void paramItem(Ctx& c, int k) {
  const PluginInfo* in = info();
  if (!in) return;
  {  // dev points (scripted runs): "autox.p<param>" is this control
    pui::DevPoints d;
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y;
    d.pts.push_back({0.5, 0.5, val(c, k)});
    pui::devPointsSet("autox.p" + std::to_string(k), d);
  }
  double v = val(c, k);
  ImGui::PushID(1000 + k);  // its own menu: controls drawn in one ID scope would share one popup
  pui::dragParamItem(c.a, c.t.pid(k), in->params[static_cast<size_t>(k)], v, 400.0f, false);
  ImGui::PopID();
}

// K-633: the one button face. The track of a choice row, one of its cells (the face; the caller draws its word or glyph in
// the returned text colour) and a lone button that is lit while `on`.
void track(Ctx& c, float x, float y, float w, float h) { ui::face::track(c.dl, c.p(x, y), c.p(x + w, y + h), c.s(4)); }
theme::FaceLook cell(Ctx& c, float x, float y, float w, float h, int n, int i, bool on, bool hov) {
  ImVec2 a, b;
  ui::face::segmentRect(c.p(x, y), c.p(x + w, y + h), n, i, c.s(2), &a, &b, c.s(2));
  return ui::face::segment(c.dl, a, b, c.s(3), on, hov, false, false, c.L.acc, "autox::cell");
}
theme::FaceLook lone(Ctx& c, float x, float y, float w, float h, bool on, bool hov) {
  return ui::face::toggle(c.dl, c.p(x, y), c.p(x + w, y + h), c.s(4), on, hov, false, false, c.L.acc, "autox::lone");
}

bool button(Ctx& c, const char* id, float x, float y, float w, float h, const char* label, bool on, const char* tip = nullptr) {
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  const theme::FaceLook look = lone(c, x, y, w, h, on, hov);
  ImFont* f = on ? fBold() : fReg();
  textC(c, f, 12, x + w * 0.5f, y + (h - textSize(c, f, 12, "Ag").y) * 0.5f, look.text, label);
  if (hov && tip) c.a.setHint(tip);
  return clicked;
}

// A segmented switch over a choice parameter.
// `order` (optional): the value shown in each cell, left to right (labels follow the cells).
void segParam(Ctx& c, int k, float x, float y, float w, float h, const char* const* labels, int count, const char* tip, const int* order = nullptr) {
  int cur = ival(c, k);
  if (order)
    for (int i = 0; i < count; ++i)
      if (order[i] == cur) {
        cur = i;
        break;
      }
  const float cw = w / static_cast<float>(count);
  track(c, x, y, w, h);
  ImGui::PushID(k);
  for (int i = 0; i < count; ++i) {
    ImGui::PushID(i);
    bool hov = false;
    const float cx = x + cw * static_cast<float>(i);
    if (hit(c, "##seg", cx, y, cw, h, &hov) && i != cur) setParam(c, k, order ? order[i] : i);
    paramItem(c, k);
    pui::nameParamItem(c.t.pid(k), order ? order[i] : i);  // K-482 H1: each segment its option (they shared one path)
    if (hov && tip) c.a.setHint(tip);
    ImGui::PopID();
    const theme::FaceLook look = cell(c, x, y, w, h, count, i, i == cur, hov);
    ImFont* f = i == cur ? fBold() : fReg();
    textC(c, f, 12, cx + cw * 0.5f, y + (h - textSize(c, f, 12, "Ag").y) * 0.5f, look.text, tr(labels[i]));
  }
  ImGui::PopID();
}

// A labelled combo field over a choice parameter: the caption left, the value right, a list on click.
void comboParam(Ctx& c, int k, float x, float y, float w, const char* caption, const char* tip) {
  const Look& L = c.L;
  const PluginInfo* in = info();
  if (!in) return;
  const ParamDesc& d = in->params[static_cast<size_t>(k)];
  const float h = 26;
  char id[24];
  std::snprintf(id, sizeof id, "##combo%d", k);
  bool hov = false;
  if (hit(c, id, x, y, w, h, &hov)) ImGui::OpenPopup(id);
  paramItem(c, k);
  if (hov && tip) c.a.setHint(tip);
  rect(c, x, y, w, h, hov ? theme::mix(L.field, L.text, 0.05f) : L.field, 4);
  rectLine(c, x, y, w, h, L.line, 4);
  textV(c, fReg(), 11.5f, x + 8, y, h, L.dim, caption);
  const int cur = gl::clampSafe(ival(c, k), 0, static_cast<int>(d.choices.size()) - 1);
  const char* v = d.choices.empty() ? "" : tr(d.choices[static_cast<size_t>(cur)].c_str());
  textV(c, fReg(), 12, x + w - 20 - textSize(c, fReg(), 12, v).x, y, h, L.text, v);
  const ImVec2 a0 = c.p(x + w - 10, y + h * 0.5f - 1.5f);
  const float dd = c.s(3.5f);
  c.dl->AddTriangleFilled(ImVec2(a0.x - dd, a0.y), ImVec2(a0.x + dd, a0.y), ImVec2(a0.x, a0.y + dd), L.dim);
  ImGui::SetNextWindowPos(c.p(x, y + h + 2));
  if (ImGui::BeginPopup(id)) {
    for (size_t i = 0; i < d.choices.size(); ++i)
      if (ImGui::Selectable(tr(d.choices[i].c_str()), static_cast<int>(i) == cur)) setParam(c, k, static_cast<double>(i));
    if (k == AxKey) {  // K-477 H5: or take the key from the song
      ImGui::Separator();
      if (ImGui::Selectable(tr("From the song's key"))) setParam(c, AxKeyFrom, KfSongKey);
      if (ImGui::Selectable(tr("From the song's chords"))) setParam(c, AxKeyFrom, KfSongChords);
    }
    ImGui::EndPopup();
  }
}

// K-477 H5: with Key from the song, one greyed field in place of Key and Scale: the key (and chord) it
// follows at the playhead, "from the song"; a click picks Own key, Song key or Song chords.
void songKeyField(Ctx& c, float x, float y, float w) {
  const Look& L = c.L;
  const int from = std::clamp(ival(c, AxKeyFrom), 0, static_cast<int>(KfCount) - 1);
  const Song& song = c.a.doc.song();
  const Tick at = static_cast<Tick>(c.a.engine.position());
  const ops::KeyAt k = ops::keyAt(song, at);
  std::string v = k.found() ? ops::keyName(k.root, k.scale) : std::string(tr("no key in the song"));
  if (from == KfSongChords)
    if (const HarmonyChord* ch = harmony::chordAt(song.harmony, at)) v += ", " + harmony::format(ch->spell);
  const float h = 26;
  bool hov = false;
  if (hit(c, "##keyfrom", x, y, w, h, &hov)) ImGui::OpenPopup("##keyfrom");
  paramItem(c, AxKeyFrom);
  if (hov)
    c.a.setHint(k.found() ? tr("Tuned to the song's key (and chords) where it plays. Click to choose")
                          : tr("The song has no key here: Key and Scale are used. Click to choose"));
  rect(c, x, y, w, h, hov ? theme::mix(L.field, L.text, 0.05f) : theme::mix(L.field, L.panel, 0.5f), 4);
  rectLine(c, x, y, w, h, L.line, 4);
  textV(c, fReg(), 11.5f, x + 8, y, h, L.dim, tr("Key"));
  const char* tail = tr("from the song");
  const float tw = textSize(c, fReg(), 11.5f, tail).x;
  textV(c, fReg(), 11.5f, x + w - 20 - tw, y, h, L.faint, tail);
  const float vx = x + 8 + textSize(c, fReg(), 11.5f, tr("Key")).x + 12;
  textV(c, fBold(), 12, vx, y, h, k.found() ? L.dim : L.faint, v.c_str());
  const ImVec2 a0 = c.p(x + w - 10, y + h * 0.5f - 1.5f);
  const float dd = c.s(3.5f);
  c.dl->AddTriangleFilled(ImVec2(a0.x - dd, a0.y), ImVec2(a0.x + dd, a0.y), ImVec2(a0.x, a0.y + dd), L.dim);
  ImGui::SetNextWindowPos(c.p(x, y + h + 2));
  if (ImGui::BeginPopup("##keyfrom")) {
    static const char* const kFrom[3] = {i18n::N_("Own key (Key and Scale)"), i18n::N_("The song's key"), i18n::N_("The song's chords")};
    for (int i = 0; i < 3; ++i)
      if (ImGui::Selectable(tr(kFrom[i]), i == from)) setParam(c, AxKeyFrom, i);
    ImGui::EndPopup();
  }
}

// K-477 H5: the tones the voice is tuned to now: Key and Scale, or the song's key (and chord) at the playhead
// as the effect reads it (song mode: the engine's harmony is in song time).
uint16_t scaleNow(const Ctx& c) {
  const uint16_t own = scalePitchClasses(ival(c, AxKey), ival(c, AxScale));
  const int from = ival(c, AxKeyFrom);
  if (from == KfOwn) return own;
  const Song& song = c.a.doc.song();
  const Tick at = static_cast<Tick>(c.a.engine.position());
  uint16_t m = own;
  if (const ops::KeyAt k = ops::keyAt(song, at); k.found()) m = ops::keyMask(k.root, k.scale);  // (the song's scale list)
  if (from == KfSongChords)
    if (const HarmonyChord* ch = harmony::chordAt(song.harmony, at)) {
      const auto pc = harmony::pitchClasses(ch->spell);
      for (int i = 0; i < 12; ++i)
        if (pc[static_cast<size_t>(i)]) m = static_cast<uint16_t>(m | (1u << i));
    }
  return m;
}

std::string display(int k, double v) {
  char b[48];
  const PluginInfo* in = info();
  if (!in) return {};
  const ParamDesc& d = in->params[static_cast<size_t>(k)];
  if (d.unit == "%") std::snprintf(b, sizeof b, "%.0f%%", v * 100);
  else if (d.unit == "ms") std::snprintf(b, sizeof b, v < 10 ? "%.1f ms" : "%.0f ms", v);
  else if (d.unit == "ct") std::snprintf(b, sizeof b, k == AxFine ? "%+.0f ct" : "%.0f ct", v);
  else if (d.unit == "st") std::snprintf(b, sizeof b, "%+.1f st", v);
  else if (d.unit == "Hz") std::snprintf(b, sizeof b, k == AxReference ? "%.0f Hz" : "%.1f Hz", v);
  else if (d.unit == "dB") std::snprintf(b, sizeof b, "%+.1f dB", v);
  else if (k == AxMidiPort) return v < 0 ? std::string(tr("any")) : (std::snprintf(b, sizeof b, "%.0f", v), std::string(b));
  else return d.format(v);
  return b;
}

// A parameter knob: the track arc, the value arc, the face and its pointer.
void knob(Ctx& c, int k, float cx, float cy, float r, const char* tip) {
  const PluginInfo* in = info();
  if (!in) return;
  const ParamDesc& d = in->params[static_cast<size_t>(k)];
  double v = val(c, k);
  const ImVec2 C = c.p(cx, cy);
  const float R = c.s(r);
  ImGui::PushID(k);
  ImGui::SetCursorScreenPos(ImVec2(C.x - R - c.s(3), C.y - R - c.s(3)));
  ImGui::InvisibleButton("##k", ImVec2(R * 2 + c.s(6), R * 2 + c.s(6)));
  {
    pui::DevPoints dp;
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    dp.x0 = r0.x, dp.y0 = r0.y, dp.x1 = r1.x, dp.y1 = r1.y;
    dp.pts.push_back({0.5, 0.5, v});
    pui::devPointsSet("autox.p" + std::to_string(k), dp);
  }
  pui::dragParamItem(c.a, c.t.pid(k), d, v, 160.0f, false);
  const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
  if (ImGui::IsItemHovered() && tip) c.a.setHint(tip);
  ImGui::PopID();
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float n = static_cast<float>(d.toNormalized(v));
  const float an = a0 + (a1 - a0) * std::clamp(n, 0.0f, 1.0f);
  const float w = std::max(1.0f, c.s(r > 24 ? 4.0f : 3.0f));
  c.dl->PathArcTo(C, R, a0, a1, 40);
  c.dl->PathStroke(c.L.knobTrack, 0, w);
  if (an - a0 > 0.01f) {
    c.dl->PathArcTo(C, R, a0, an, 32);
    c.dl->PathStroke(c.L.acc, 0, w);
  }
  const float fr = R - c.s(r > 24 ? 6.0f : 4.0f);
  c.dl->AddCircleFilled(C, fr, hot ? theme::mix(c.L.knob, c.L.dark ? theme::pal().paper : theme::pal().ink, 0.08f) : c.L.knob, 40);
  if (!c.L.dark) c.dl->AddCircle(C, fr, c.L.line, 40, 1.0f);  // the light face's edge
  const ImVec2 dir(std::cos(an), std::sin(an));
  c.dl->AddLine(ImVec2(C.x + dir.x * fr * 0.25f, C.y + dir.y * fr * 0.25f), ImVec2(C.x + dir.x * (fr - c.s(3)), C.y + dir.y * (fr - c.s(3))), c.L.pointer,
                std::max(1.0f, c.s(2.2f)));
}

// A compact slider row (the Advanced drawer): label left, value right, the bar under them.
// `offHint` set: the control does nothing with the engine in use; it is drawn dimmed, takes no
// input and its hint says why.
ImU32 dimIf(bool off, ImU32 col) { return off ? theme::withAlpha(col, 0.35f) : col; }

void slider(Ctx& c, int k, float x, float y, float w, const char* label, const char* tip, const char* offHint = nullptr) {
  const PluginInfo* in = info();
  if (!in) return;
  const ParamDesc& d = in->params[static_cast<size_t>(k)];
  double v = val(c, k);
  const bool off = offHint != nullptr;
  ImGui::PushID(k);
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::BeginDisabled(off);
  ImGui::InvisibleButton("##s", ImVec2(c.s(w), c.s(32)));
  if (!off) pui::dragParamItem(c.a, c.t.pid(k), d, v, c.s(w), true);
  else if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, label, display(k, v)), a11ytree::states(a11y::state::Disabled);  // K-475: greyed out, still read
  ImGui::EndDisabled();
  const bool hov = !off && (ImGui::IsItemHovered() || ImGui::IsItemActive());
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && (off ? offHint : tip)) c.a.setHint(off ? offHint : tip);
  ImGui::PopID();
  const Look& L = c.L;
  text(c, fReg(), 11.5f, x, y, dimIf(off, hov ? L.text : L.dim), label);
  const std::string vs = display(k, v);
  const bool atDef = std::fabs(v - d.def) < 1e-6;
  textR(c, fMono(), 11, x + w, y + 1, dimIf(off, atDef ? L.faint : L.acc), vs.c_str());
  const float by = y + 22, n = std::clamp(static_cast<float>(d.toNormalized(v)), 0.0f, 1.0f);
  rect(c, x, by, w, 4, dimIf(off, L.knobTrack), 2);
  const bool bip = d.min < 0 && d.max > 0;
  const float z = bip ? static_cast<float>(d.toNormalized(0)) : 0.0f;
  rect(c, x + w * std::min(z, n), by, w * std::fabs(n - z), 4, dimIf(off, L.acc), 2);
  const float tx = x + w * n;
  rect(c, tx - 4, by - 4, 8, 12, dimIf(off, hov ? theme::mix(L.knob, L.text, 0.2f) : L.knob), 2);
}

// A switch with its lamp (toggle parameter).
void lamp(Ctx& c, int k, float x, float y, const char* label, const char* tip, const char* offHint = nullptr) {
  const Look& L = c.L;
  const bool on = ival(c, k) != 0, off = offHint != nullptr;
  const float w = textSize(c, fReg(), 11.5f, label).x + 22;
  char id[16];
  std::snprintf(id, sizeof id, "##lamp%d", k);
  bool hov = false;
  ImGui::BeginDisabled(off);
  if (hit(c, id, x, y, w, 18, &hov) && !off) setParam(c, k, on ? 0 : 1);
  if (!off) paramItem(c, k);
  else if (a11ytree::collecting()) a11ytree::node(a11y::Role::Toggle, label), a11ytree::states(static_cast<uint16_t>(a11y::state::Disabled | (on ? a11y::state::Pressed : 0)));  // K-475
  ImGui::EndDisabled();
  if (off) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) c.a.setHint(offHint);
  } else if (hov && tip) {
    c.a.setHint(tip);
  }
  rect(c, x, y + 2, 14, 14, dimIf(off, on ? L.acc : L.field), 3);
  rectLine(c, x, y + 2, 14, 14, dimIf(off, on ? L.acc : L.line), 3);
  if (on) {
    c.dl->AddLine(c.p(x + 3.5f, y + 9), c.p(x + 6, y + 12), dimIf(off, L.accInk), th(c, 1.6f));
    c.dl->AddLine(c.p(x + 6, y + 12), c.p(x + 11, y + 5.5f), dimIf(off, L.accInk), th(c, 1.6f));
  }
  textV(c, fReg(), 11.5f, x + 22, y, 18, dimIf(off, on || hov ? L.text : L.dim), label);
}

void panel(Ctx& c, float x, float y, float w, float h, const char* title, const char* note = nullptr) {
  const Look& L = c.L;
  audit::group(c.p(x, y), c.p(x + w, y + h), "panel");
  rect(c, x, y, w, h, L.panel, 6);
  rectLine(c, x, y, w, h, L.line, 6);
  if (title) text(c, fBold(), 12.5f, x + 12, y + 10, L.text, title);
  if (note && *note) textR(c, fReg(), 11, x + w - 12, y + 11, L.faint, note);
}
void caption(Ctx& c, float x, float y, const char* s) {
  // small caps captions, letter-spaced
  float cx = x;
  for (const char* q = s; *q; ++q) {
    const char ch[2] = {*q, 0};
    text(c, fMono(), 10, cx, y, c.L.faint, ch);
    cx += textSize(c, fMono(), 10, ch).x + 1.2f;
  }
}

std::string noteName(int midi) {
  char b[8];
  noteLabel(midi, b, static_cast<int>(sizeof b));
  return b;
}

// The effective state of each pitch class.
int noteState(const Ctx& c, int pc) {
  return effectiveNoteState(ival(c, AxNote0 + pc), scaleNow(c), pc);
}

// ------------------------------------------------------------------ the B layout (K-400b)
// One grid: 16 margin, 12 gutter, 14 card padding, 34 card title row, 26 control height; knobs in rows
// of three on equal cells, name at r+8 and value at r+24 under each.

constexpr float M = 16, G = 12, P = 14, TH = 34, CH = 26, kTop = 40;
constexpr float kInspW = 300, kStageW = kW - 2 * M - G - kInspW, kStageH = kH - kTop - M;

// A row of n equal cells across [x, x+w]: the centre of cell i.
float cellX(float x, float w, int n, int i) { return x + w * (static_cast<float>(i) + 0.5f) / static_cast<float>(n); }

// A knob with its name and value under it. `offHint`: the engine in use ignores it (value dimmed, the hint says why).
void knobCell(Ctx& c, int k, float cx, float cy, float r, const char* label, const char* tip, const char* offHint = nullptr) {
  knob(c, k, cx, cy, r, offHint ? offHint : tip);
  textC(c, fReg(), 12, cx, cy + r + 8, c.L.dim, label);
  textC(c, fMono(), 12, cx, cy + r + 24, c.L.acc, display(k, val(c, k)).c_str());  // every value alike; the hint says when the engine ignores it
}

// Equal cells, the current one lit, on the control height. View state, not a parameter.
void tabs(Ctx& c, float x, float y, float w, const char* const* names, int n, int& cur, const char* tip) {
  const float cw = w / static_cast<float>(n);
  track(c, x, y, w, CH);
  for (int i = 0; i < n; ++i) {
    const float tx = x + cw * static_cast<float>(i);
    char id[24];
    std::snprintf(id, sizeof id, "##span%d", i);
    bool hov = false;
    if (hit(c, id, tx, y, cw, CH, &hov)) cur = i;
    a11ytree::node(a11y::Role::Radio, names[i]);
    a11ytree::states(i == cur ? a11y::state::Selected : 0);
    if (tip) a11ytree::hint(tip);
    if (hov && tip) c.a.setHint(tip);
    const theme::FaceLook look = cell(c, x, y, w, CH, n, i, i == cur, hov);
    ImFont* f = i == cur ? fBold() : fReg();
    textC(c, f, 12, tx + cw * 0.5f, y + (CH - textSize(c, f, 12, "Ag").y) * 0.5f, look.text, names[i]);
  }
}

// A pill button on the control height (lit: in use).
bool chip(Ctx& c, const char* id, float x, float y, float w, const char* label, bool on, const char* tip) {
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, CH, &hov);
  a11ytree::node(a11y::Role::Button, label);
  a11ytree::states(on ? a11y::state::Pressed : 0);
  if (tip) a11ytree::hint(tip);
  if (hov && tip) c.a.setHint(tip);
  const theme::FaceLook look = lone(c, x, y, w, CH, on, hov);
  ImFont* f = on ? fBold() : fReg();
  textC(c, f, 12, x + w * 0.5f, y + (CH - textSize(c, f, 12, "Ag").y) * 0.5f, look.text, label);
  return clicked;
}

// The "more" button at a card title's right: three dots, lit while its popover is open.
bool moreButton(Ctx& c, const char* id, float x, float y, bool open, const char* tip) {
  const Look& L = c.L;
  const float w = 30, h = 20;
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  a11ytree::node(a11y::Role::Button, tip ? tip : "");
  a11ytree::states(open ? a11y::state::Pressed : 0);
  if (hov && tip) c.a.setHint(tip);
  if (hov || open) rect(c, x, y, w, h, open ? theme::withAlpha(L.acc, 0.18f) : theme::withAlpha(L.text, 0.08f), 4);
  for (int i = -1; i <= 1; ++i) c.dl->AddCircleFilled(c.p(x + w * 0.5f + 6.0f * static_cast<float>(i), y + h * 0.5f), c.s(1.8f), open ? L.acc : hov ? L.text : L.dim, 8);
  return clicked;
}

// ------------------------------------------------------------------ popovers
// A card's extra settings in a popup under its title: drawn with the editor's own controls on the same
// grid (a sub-form rooted in the popup window).

enum Pop : int { PopNone = 0, PopCorrection, PopVibrato, PopVoice, PopHarmony, PopCount };
const char* const kPopId[PopCount] = {"", "##popCorr", "##popVib", "##popVoice", "##popHarm"};

template <class Fn>
void popover(Ctx& c, int which, float ax, float ay, float w, float h, Fn&& body) {
  const Look& L = c.L;
  ImGui::SetNextWindowPos(c.p(ax, ay));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, c.s(6));
  ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
  ImGui::PushStyleColor(ImGuiCol_PopupBg, L.panel);
  ImGui::PushStyleColor(ImGuiCol_Border, theme::mix(L.line, L.text, 0.25f));
  const bool open = ImGui::BeginPopup(kPopId[which], ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
  if (!open) {
    if (c.u.pop == which) c.u.pop = PopNone;
    return;
  }
  Ctx sub = c;
  sub.F.o = ImGui::GetCursorScreenPos();
  sub.dl = ImGui::GetWindowDrawList();
  audit::group(sub.p(0, 0), sub.p(w, h), "popover");
  body(sub);
  ImGui::SetCursorScreenPos(sub.p(0, 0));
  ImGui::Dummy(sub.F.sz(w, h));
  ImGui::EndPopup();
}

void openPop(Ctx& c, int which) {
  ImGui::OpenPopup(kPopId[which]);
  c.u.pop = which;
}

// Slider rows in a popover column: label and value on one line, the bar under them (36 apart).
constexpr float kRow = 36, kPopW = 300, kPopCol = kPopW - 2 * P;

const char* studioOnly(const Ctx& c, const char* what) { return ival(c, AxEngine) == EnLive ? what : nullptr; }

void popCorrection(Ctx& c) {
  const float x = P, w = kPopCol;
  float y = P;
  text(c, fBold(), 12.5f, x, y - 2, c.L.text, tr("Correction"));
  y += 24;
  static const char* const shp[2] = {i18n::N_("Dead zone"), C_("curve shape", "Smooth")};
  segParam(c, AxFlexShape, x, y, w, CH, shp, 2,
           tr("Dead zone: pitch inside Flex is left alone, beyond it corrected. Smooth: corrected more the further it is off"));
  y += CH + G;
  slider(c, AxTracking, x, y, w, tr("Tracking"), tr("Higher: breathy and rough sounds still count as notes. Lower: only clear notes")), y += kRow;
  slider(c, AxReference, x, y, w, tr("Reference A4"), tr("The tuning of A above middle C")), y += kRow + 4;
  caption(c, x, y, tr("MIDI"));
  y += 20;
  lamp(c, AxMidiTargets, x, y, tr("MIDI targets"), tr("Held MIDI notes are the notes to tune to; nothing held lets the voice through"));
  lamp(c, AxMidiOctave, x + w * 0.5f, y, tr("Keep octave"), tr("Tune to the held note in its own octave, not the nearest one of that name"));
  y += 26;
  slider(c, AxMidiPort, x, y, w, tr("MIDI port"), tr("The MIDI port the notes come from (any: every port)")), y += kRow + 4;
  caption(c, x, y, tr("DETUNE PER NOTE"));
  y += 20;
  // twelve cells, one per note name: drag up or down (cents)
  const PluginInfo* in = info();
  const float cw = w / 12;
  for (int pc = 0; pc < 12 && in; ++pc) {
    const int k = AxDetune0 + pc;
    const float cx = x + cw * static_cast<float>(pc);
    double v = val(c, k);
    ImGui::PushID(k);
    ImGui::SetCursorScreenPos(c.p(cx, y));
    ImGui::InvisibleButton("##dt", c.F.sz(cw - 2, 44));
    pui::dragParamItem(c.a, c.t.pid(k), in->params[static_cast<size_t>(k)], v, 120.0f, false);
    const bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (ImGui::IsItemHovered()) {
      char hb[64];
      std::snprintf(hb, sizeof hb, tr("%s tuned %+.0f ct (drag up or down)"), kNoteNames[pc], v);
      c.a.setHint(hb);
    }
    ImGui::PopID();
    rect(c, cx, y, cw - 2, 44, hov ? theme::mix(c.L.field, c.L.text, 0.06f) : c.L.field, 3);
    const float mid = y + 30, n = static_cast<float>(v / 50.0) * 10.0f;
    c.dl->AddLine(c.p(cx + 3, mid), c.p(cx + cw - 5, mid), theme::withAlpha(c.L.text, 0.15f), th(c));
    if (std::fabs(v) > 0.5) rect(c, cx + 5, std::min(mid, mid - n), cw - 12, std::fabs(n), c.L.acc, 1);
    textC(c, fMono(), 12, cx + (cw - 2) * 0.5f, y + 3, std::fabs(v) > 0.5 ? c.L.acc : c.L.dim, kNoteNames[pc]);
  }
}
constexpr float kPopCorrH = P + 24 + CH + G + 2 * kRow + 4 + 20 + 26 + kRow + 4 + 20 + 44 + P;

void popVibrato(Ctx& c) {
  const float x = P, w = kPopCol;
  float y = P;
  text(c, fBold(), 12.5f, x, y - 2, c.L.text, tr("Added vibrato"));
  y += 24;
  static const char* const shp[3] = {i18n::N_("Sine"), i18n::N_("Triangle"), i18n::N_("Soft square")};
  segParam(c, AxVibShape, x, y, w, CH, shp, 3, tr("The shape of the added vibrato"));
  y += CH + G;
  slider(c, AxVibDelay, x, y, w, tr("Delay"), tr("How long into a note the added vibrato starts")), y += kRow;
  slider(c, AxVibOnset, x, y, w, tr("Onset"), tr("How long the added vibrato takes to reach its depth once it starts")), y += kRow;
  slider(c, AxVibVariation, x, y, w, tr("Variation"), tr("Lets the rate and depth drift a little, as a singer's do")), y += kRow;
  slider(c, AxVibLevel, x, y, w, tr("Level"), tr("The added vibrato also moves the loudness (a tremolo with it)")), y += kRow;
  slider(c, AxVibFormant, x, y, w, tr("Formant"), tr("The added vibrato also moves the formants (Studio engine)"),
         studioOnly(c, tr("Formant works with the Live HQ and Studio engines. Choose one below to use it.")));
}
constexpr float kPopVibH = P + 24 + CH + G + 5 * kRow - 4 + P;

void popVoice(Ctx& c) {
  const float x = P, w = kPopCol;
  float y = P;
  text(c, fBold(), 12.5f, x, y - 2, c.L.text, tr("Voice"));
  y += 24;
  slider(c, AxFine, x, y, w, tr("Fine"), tr("Shifts the tuned voice by cents")), y += kRow;
  slider(c, AxOutput, x, y, w, tr("Output"), tr("Output level")), y += kRow;
  lamp(c, AxKeepFormants, x, y, tr("Keep formants"), tr("Studio: the voice keeps its character when the pitch moves"),
       studioOnly(c, tr("Keep formants works with the Live HQ and Studio engines. Choose one below to use it.")));
}
constexpr float kPopVoiceH = P + 24 + 2 * kRow + 18 + P;

void popHarmony(Ctx& c) {
  const float x = P, w = kPopCol;
  float y = P;
  text(c, fBold(), 12.5f, x, y - 2, c.L.text, tr("Harmony"));
  y += 24;
  static const char* const md[4] = {i18n::N_("Off"), i18n::N_("Scale"), i18n::N_("MIDI"), i18n::N_("Double")};
  segParam(c, AxHarmMode, x, y, w, CH, md, 4,
           tr("Scale: voices a third, fifth... above or below in the key. MIDI: voices on the notes you hold. Double: a second take of the same line"));
  y += CH + G;
  const int mode = ival(c, AxHarmMode);
  if (mode == HmScale) {
    comboParam(c, AxHarm1, x, y, w, tr("Voice 1"), tr("The first harmony voice, in steps of the scale"));
    y += CH + 6;
    comboParam(c, AxHarm2, x, y, w, tr("Voice 2"), tr("A second harmony voice (None: one voice)"));
  } else {
    const char* note = mode == HmMidi     ? tr("Hold up to two MIDI notes: each becomes a voice.")
                       : mode == HmDouble ? tr("Voice 2 not None: a second double. Spread sets the width.")
                                          : tr("Choose Scale, MIDI or Double to add voices.");
    const ImVec2 hp = c.p(x, y + 4);
    c.dl->AddText(fReg(), c.s(kMinText), hp, c.L.dim, note, nullptr, c.s(w));
    if (mode == HmDouble) comboParam(c, AxHarm2, x, y + CH + 6, w, tr("Voice 2"), tr("Any choice but None adds a second double"));
  }
  y += CH + G;
  slider(c, AxHarmLevel, x, y, w, tr("Level"), tr("The harmony voices' level against the lead")), y += kRow;
  slider(c, AxHarmSpread, x, y, w, tr("Spread"), tr("Pans the voices apart (0: centre)")), y += kRow;
  slider(c, AxHarmHumanize, x, y, w, tr("Humanize"), tr("Small timing and pitch differences, as real singers have")), y += kRow;
  if (ival(c, AxEngine) == EnLive) {
    const ImVec2 hp = c.p(x, y - 2);
    c.dl->AddText(fReg(), c.s(kMinText), hp, c.L.acc, tr("Harmony is made by the Live HQ and Studio engines. Choose one to hear it."), nullptr, c.s(w));
  }
}
constexpr float kPopHarmH = P + 24 + CH + G + CH + 6 + CH + G + 3 * kRow + 34 + P;

// ------------------------------------------------------------------ the stage

// The key heard in the voice so far, with Apply (sets Key and Scale in one step). Click the field to
// start listening again.
void heardKey(Ctx& c, float x, float y, float w) {
  const Look& L = c.L;
  int key = 0, sc = 0;
  float share = 0;
  const bool have = c.hasLive && guessKey(c.live.pcSeconds, key, sc, share);
  bool hov = false;
  const float bw = 64;
  if (hit(c, "##heard", x, y, w - bw - 4, CH, &hov) && c.hasLive)
    if (auto rt = c.a.builder.effectRuntime(c.t.owner, c.t.slot); rt && rt->fx) resetHeardKey(rt->fx.get());
  if (a11ytree::collecting())
    a11ytree::node(a11y::Role::Button, tr("Heard key"), have ? std::string(kNoteNames[key]) + " " + (sc == 1 ? tr("major") : tr("minor")) : std::string(tr("listening...")));
  if (hov) c.a.setHint(tr("The key of what was sung (the last two minutes). Click to start listening again"));
  rect(c, x, y, w, CH, hov ? theme::mix(L.field, L.text, 0.05f) : L.field, 4);
  rectLine(c, x, y, w, CH, L.line, 4);
  audit::track(c.p(x, y), c.p(x + w, y + CH));  // K-544: the field and its Apply are one box (crowd::joined)
  c.dl->AddCircleFilled(c.p(x + 12, y + CH * 0.5f), c.s(3.5f), have ? theme::rgb(0x6BCB77) : L.faint, 12);
  textV(c, fReg(), 12, x + 22, y, CH, L.dim, tr("Heard:"));
  const float hx = x + 22 + textSize(c, fReg(), 12, tr("Heard:")).x + 6;
  const bool same = have && ival(c, AxKey) == key && ival(c, AxScale) == sc;
  if (!have) {
    textV(c, fReg(), 12, hx, y, CH, L.faint, tr("listening..."));
  } else {
    char nb[32];
    std::snprintf(nb, sizeof nb, "%s %s", kNoteNames[key], sc == 1 ? tr("major") : tr("minor"));
    textV(c, fBold(), 12, hx, y, CH, L.text, nb);
    char pb[16];
    std::snprintf(pb, sizeof pb, "%.0f%%", static_cast<double>(share) * 100.0);
    textV(c, fMono(), 12, hx + textSize(c, fBold(), 12, nb).x + 8, y, CH, L.faint, pb);
  }
  const float ax = x + w - bw - 3;
  bool bh = false;
  const bool can = have && !same;
  if (hit(c, "##apply", ax, y + 3, bw, CH - 6, &bh) && can) {
    PluginState ns = c.st;
    normalizePluginState(ns);
    ns.params[AxKey] = static_cast<float>(key);
    ns.params[AxScale] = static_cast<float>(sc);
    setPluginState(c.a, c.t, ns, tr("Apply heard key"));
  }
  a11ytree::node(a11y::Role::Button, same ? tr("The heard key is the one in use") : tr("Set Key and Scale to the heard key"));
  a11ytree::states(can ? 0 : a11y::state::Disabled);
  if (bh) c.a.setHint(can ? tr("Set Key and Scale to the heard key") : same ? tr("The heard key is the one in use") : tr("Sing a few seconds first"));
  rect(c, ax, y + 3, bw, CH - 6, can ? theme::withAlpha(L.acc, bh ? 0.3f : 0.2f) : theme::withAlpha(L.text, 0.05f), 3);
  const char* lbl = same ? tr("In use") : tr("Apply");
  textC(c, fBold(), 12, ax + bw * 0.5f, y + (CH - textSize(c, fBold(), 12, "Ag").y) * 0.5f, can ? L.acc : L.faint, lbl);
}

// The cents strip: the note (left), a bar from flat to sharp (-50..+50 ct, ticks every 25, the centre
// taller) with its ends named, and the reading (right): cents off, "passed", or "no voice" while silent.
void meterBar(Ctx& c, float x, float y, float w) {
  const Look& L = c.L;
  const MeterReading r = meterReading(c.hasLive && c.live.voiced, c.live.target, c.live.sung);
  const bool voiced = r.kind != MkSilent;
  if (voiced) textV(c, fBold(), 20, x, y, CH, L.text, noteName(r.note).c_str());
  const char* flat = tr("flat");
  const char* sharp = tr("sharp");
  const float nw = 56, vw = 92, lg = 8;
  const float fw = textSize(c, fReg(), 12, flat).x, sw = textSize(c, fReg(), 12, sharp).x;
  const float bx = x + nw + fw + lg, bw = w - nw - vw - fw - sw - 2 * lg, cy = y + CH * 0.5f;
  textV(c, fReg(), 12, x + nw, y, CH, L.faint, flat);
  textV(c, fReg(), 12, bx + bw + lg, y, CH, L.faint, sharp);
  rect(c, bx, cy - 3, bw, 6, L.knobTrack, 3);
  const float zx = bx + bw * 0.5f, ox = bx + bw * (r.cents + 50.0f) / 100.0f;
  if (voiced) rect(c, std::min(zx, ox), cy - 3, std::fabs(ox - zx), 6, L.acc, 3);
  for (int t = -50; t <= 50; t += 25) {
    const float tx = bx + bw * (static_cast<float>(t) + 50.0f) / 100.0f;
    c.dl->AddLine(c.p(tx, cy - (t == 0 ? 9.0f : 6.0f)), c.p(tx, cy - 4), t == 0 ? L.text : L.faint, th(c, t == 0 ? 1.6f : 1.0f));
  }
  char b[64];
  if (!voiced) std::snprintf(b, sizeof b, "%s", tr("no voice"));
  else if (r.kind == MkPassed) std::snprintf(b, sizeof b, "%s", tr("passed"));
  else std::snprintf(b, sizeof b, "%+.0f ct", static_cast<double>(r.cents));
  ImFont* vf = voiced ? fMono() : fReg();
  textR(c, vf, 12, x + w, y + (CH - textSize(c, vf, 12, "0").y) * 0.5f, voiced ? L.acc : L.faint, b);
  bool hov = false;
  hit(c, "##meter", x, y, w, CH, &hov);
  a11ytree::node(a11y::Role::Image, tr("Pitch correction"), b);
  if (hov) c.a.setHint(voiced ? tr("The note the voice was tuned to and how far off it was sung") : tr("Waiting for a voice"));
}

// The history shown: the last 2.5, 5 or 10 s (points 10 ms apart).
int spanPoints(const Ui& u) { return u.span == 0 ? 250 : u.span == 1 ? 500 : kHistory - 1; }

// The lanes shown (m0..m1, half-note edges): they follow the voice, 12 to 24 notes.
void stageRange(Ctx& c, float& m0, float& m1) {
  static const float voiceMid[VcCount] = {72, 62, 55, 50, 64};
  const int n = spanPoints(c.u);
  float lo = 1e9f, hi = -1e9f;
  if (c.hasLive)
    for (int i = 0; i < n; ++i) {
      const float v = c.live.histSung[(c.live.histHead - i + kHistory * 2) % kHistory];
      if (v > 0) lo = std::min(lo, v), hi = std::max(hi, v);
    }
  const float want = lo <= hi ? (lo + hi) * 0.5f : voiceMid[std::clamp(ival(c, AxVoice), 0, VcCount - 1)];
  const float span = lo <= hi ? std::clamp(std::ceil(hi - lo) + 4.0f, 12.0f, 24.0f) : 12.0f;
  if (c.u.mid < 0 || std::fabs(c.u.mid - want) > 6) c.u.mid = want;
  else c.u.mid += (want - c.u.mid) * 0.08f;  // eases so the lanes do not jump with every note
  if (c.u.spanSemis < 0) c.u.spanSemis = span;
  c.u.spanSemis = span > c.u.spanSemis ? span : c.u.spanSemis + (span - c.u.spanSemis) * 0.05f;
  const float s = std::round(c.u.spanSemis);
  m0 = std::round(c.u.mid - s * 0.5f) - 0.5f;
  m1 = m0 + s;
}

// A click on a note's key (the lanes, the Needle view's piano): tuned, off, passed through, round again. The
// state the scale would give is stored as "scale decides", so a later key or scale change still moves it.
void cycleNote(Ctx& c, int pc) {
  const int st = noteState(c, pc);
  const int next = st == NsTune ? NsOff : st == NsOff ? NsPass : NsTune;
  const int scaleState = effectiveNoteState(NsScale, scaleNow(c), pc);
  setParam(c, AxNote0 + pc, next == scaleState ? NsScale : next);
}
void noteHint(Ctx& c, int pc, int st) {
  static const char* const sn[3] = {i18n::N_("tuned"), i18n::N_("off: the voice goes to a neighbour"), i18n::N_("passed through untouched")};
  char hb[128];
  std::snprintf(hb, sizeof hb, "%s: %s. %s", kNoteNames[pc], tr(sn[st == NsTune ? 0 : st == NsOff ? 1 : 2]), tr("Click: tuned, off, passed through"));
  c.a.setHint(hb);
}
// The note being sung (lit on the keys), or -1.
int litNote(const Ctx& c) { return c.hasLive && c.live.voiced ? (c.live.target >= 0 ? c.live.target : static_cast<int>(std::lround(c.live.sung))) : -1; }
// A key's face: dimmed while its note is off, lit while sung, tinted under the pointer.
ImU32 keyFace(const Ctx& c, int m, int lit, int hovered) {
  const Look& L = c.L;
  const bool black = vkeys::isBlack(vkeys::pcOf(m));
  ImU32 f = black ? L.keyB : L.keyW;
  if (noteState(c, vkeys::pcOf(m)) == NsOff) f = black ? theme::mix(L.keyB, L.keyOff, 0.3f) : theme::mix(L.keyW, L.keyOff, 0.45f);
  if (m == lit) f = black ? theme::mix(L.keyB, L.acc, 0.6f) : theme::mix(L.keyW, L.acc, 0.4f);
  if (m == hovered) f = theme::mix(f, L.acc, 0.18f);
  return f;
}

// The note lanes along the stage's left edge: a narrow piano (packs/piano_keys.h, shared with Scribe), one
// semitone row per lane: the white keys the full width, the shorter black keys over them, the C keys named.
// A gutter at its left holds each note's state: a dot for tuned, a ring for passed through, nothing for
// off (that key also dims). Click a row to cycle its note between tuned, off and passed through.
constexpr float kLaneGutter = 12;
void laneKeys(Ctx& c, float x, float y, float w, float h, float m0, float m1) {
  const Look& L = c.L;
  const float lh = h / (m1 - m0);
  const int lit = litNote(c);
  const int lo = static_cast<int>(m0 + 0.5f), hi = static_cast<int>(m1 + 0.5f) - 1;
  int hovered = -1;
  for (int m = lo; m <= hi; ++m) {  // the rows' hits, menus and hints (the faces below show the hover)
    const int pc = vkeys::pcOf(m);
    const float yy = y + h - (static_cast<float>(m) + 0.5f - m0) * lh;
    const int st = noteState(c, pc);
    char id[24];
    std::snprintf(id, sizeof id, "##lane%d", m);
    bool hov = false;
    audit::nextGridCell();  // a lane is a key of the piano: the same note an octave up is the same switch
    const bool clicked = hit(c, id, x, yy, w, lh, &hov);
    ImGui::PushID(m);
    paramItem(c, AxNote0 + pc);
    ImGui::PopID();
    if (clicked) cycleNote(c, pc);
    if (hov) {
      hovered = m;
      noteHint(c, pc, st);
    }
  }
  auto yOf = [&](double v) { return c.p(0, y + h - (static_cast<float>(v) - m0) * lh).y; };
  auto face = [&](int m) { return keyFace(c, m, lit, hovered); };
  c.dl->PushClipRect(c.p(x, y), c.p(x + w, y + h), true);
  vkeys::draw(c.dl, c.p(x + kLaneGutter, 0).x, c.p(x + w, 0).x, lo - 1, hi + 1, lh >= 6, yOf, face, vkeys::seamColour(L.keyW, L.keyB), c.s(1.5f), c.s(1));
  const ImU32 nameInk = theme::contrastText(L.keyW);
  for (int m = lo; m <= hi; ++m) {  // the gutter's marks; the C names on the C keys, past the black keys' ends
    const int pc = vkeys::pcOf(m), st = noteState(c, pc);
    const float yc = y + h - (static_cast<float>(m) - m0) * lh, r = std::min(3.0f, lh * 0.2f), gx = x + kLaneGutter * 0.5f - 1;
    if (st == NsTune) c.dl->AddCircleFilled(c.p(gx, yc), c.s(r), L.acc, 12);
    if (st == NsPass) c.dl->AddCircle(c.p(gx, yc), c.s(r), L.pass, 12, th(c, 1.4f));
    if (pc == 0 && lh >= 13) {
      const std::string nm = noteName(m);
      textR(c, fMono(), 12, x + w - 4, yc - textSize(c, fMono(), 12, "C").y * 0.5f, m == lit ? L.accInk : nameInk, nm.c_str());
    }
  }
  c.dl->PopClipRect();
  rectLine(c, x + kLaneGutter, y, w - kLaneGutter, h, L.line, 0);
}

// The pitch history: note lanes (tuned notes brighter), sung (thin) and tuned (bold).
void stageGraph(Ctx& c, float gx, float gy, float gw, float gh, float m0, float m1) {
  const Look& L = c.L;
  rect(c, gx, gy, gw, gh, L.field, 4);
  auto yOf = [&](float m) { return gy + gh - (m - m0) / (m1 - m0) * gh; };
  c.dl->PushClipRect(c.p(gx, gy), c.p(gx + gw, gy + gh), true);
  for (int m = static_cast<int>(std::ceil(m0)); m <= static_cast<int>(std::floor(m1)); ++m) {
    const int st = noteState(c, ((m % 12) + 12) % 12);
    const float yy = yOf(static_cast<float>(m));
    if (st == NsTune) rect(c, gx, yy - 0.5f * gh / (m1 - m0), gw, gh / (m1 - m0), theme::withAlpha(L.text, 0.035f));
    c.dl->AddLine(c.p(gx, yy), c.p(gx + gw, yy), st == NsTune ? theme::withAlpha(L.text, 0.12f) : theme::withAlpha(L.text, 0.04f), th(c));
  }
  if (c.hasLive) {
    const int n = spanPoints(c.u);
    for (int pass = 0; pass < 2; ++pass) {
      const float* h0 = pass == 0 ? c.live.histSung : c.live.histOut;
      const ImU32 col = pass == 0 ? theme::withAlpha(L.text, 0.45f) : L.acc;
      ImVec2 prev;
      bool have = false;
      for (int i = 0; i < n; ++i) {
        const float v = h0[(c.live.histHead - (n - 1 - i) + kHistory * 2) % kHistory];
        if (v <= 0) {
          have = false;
          continue;
        }
        const ImVec2 q = c.p(gx + gw * static_cast<float>(i) / static_cast<float>(n - 1), yOf(v));
        if (have) c.dl->AddLine(prev, q, col, th(c, pass == 0 ? 1.4f : 2.2f));
        prev = q, have = true;
      }
    }
  }
  c.dl->PopClipRect();
  rectLine(c, gx, gy, gw, gh, L.line, 4);
  bool hov = false;
  if (hit(c, "##stage", gx, gy, gw, gh, &hov)) c.u.frozen = !c.u.frozen;
  a11ytree::node(a11y::Role::Toggle, tr("Freeze the pitch history"));
  a11ytree::states(c.u.frozen ? a11y::state::Pressed : 0);
  if (hov) c.a.setHint(c.u.frozen ? tr("Frozen: click to follow the voice again") : tr("Click to freeze the pitch history and look at it"));
  if (c.u.frozen) {
    const char* fz = tr("frozen");
    const float tw = textSize(c, fReg(), 12, fz).x + 16;
    rect(c, gx + gw - tw - 8, gy + 8, tw, 20, theme::withAlpha(L.acc, 0.2f), 10);
    textC(c, fReg(), 12, gx + gw - 8 - tw * 0.5f, gy + 8 + (20 - textSize(c, fReg(), 12, "Ag").y) * 0.5f, L.acc, fz);
  }
}

// The legend, centred on a control row at y.
void legend(Ctx& c, float x, float y) {
  const Look& L = c.L;
  const float my = y + CH * 0.5f;
  c.dl->AddLine(c.p(x, my), c.p(x + 18, my), theme::withAlpha(L.text, 0.45f), th(c, 1.4f));
  textV(c, fReg(), 12, x + 24, y, CH, L.dim, tr("sung"));
  const float lx = x + 24 + textSize(c, fReg(), 12, tr("sung")).x + 16;
  c.dl->AddLine(c.p(lx, my), c.p(lx + 18, my), L.acc, th(c, 2.2f));
  textV(c, fReg(), 12, lx + 24, y, CH, L.dim, tr("tuned"));
}

// ------------------------------------------------------------------ the view swap (Graph / Needle)
// The header switch sets AxView; only the stage's main area (under the Key row) changes, cross-faded in
// 140 ms with an ease out. The Key row, Hold note and the cards on the right never move.
constexpr double kSwapSeconds = 0.14;

// Dev (screenshots): GRIDLINE_AUTOX_VIEW=graph|needle shows that view, GRIDLINE_AUTOX_T=0..1 holds the
// cross-fade there (0 Graph, 1 Needle); neither changes the saved view.
float devViewShare() {
  static const float t = [] {
    if (const char* v = std::getenv("GRIDLINE_AUTOX_T")) return std::clamp(static_cast<float>(std::atof(v)), 0.0f, 1.0f);
    if (const char* v = std::getenv("GRIDLINE_AUTOX_VIEW")) return std::strcmp(v, "needle") ? 0.0f : 1.0f;
    return -1.0f;
  }();
  return t;
}

float easeOut(double p) {
  const float q = 1.0f - static_cast<float>(std::clamp(p, 0.0, 1.0));
  return 1.0f - q * q * q;  // cubic
}

// How far the stage is towards Needle (0 Graph .. 1 Needle), eased.
float viewShare(Ctx& c) {
  if (devViewShare() >= 0) return devViewShare();
  const int want = ival(c, AxView) == AvNeedle ? 1 : 0;
  const double now = ImGui::GetTime();
  Ui& u = c.u;
  // The editor opens on the saved view without a fade; the layout audit (which draws the editor unseen with
  // every value of the view switch first) measures the view it shows, never a cross-fade of both.
  if (u.view < 0 || audit::on() || !motion::animationsOn()) {  // K-475 A1: no cross-fade under reduced motion
    u.view = want, u.viewFrom = static_cast<float>(want), u.viewStart = now - kSwapSeconds;
  } else if (u.view != want) {  // a new swap starts where the last one is (a click mid-fade turns it round)
    u.viewFrom = u.viewFrom + (static_cast<float>(u.view) - u.viewFrom) * easeOut((now - u.viewStart) / kSwapSeconds);
    u.view = want, u.viewStart = now;
  }
  return u.viewFrom + (static_cast<float>(u.view) - u.viewFrom) * easeOut((now - u.viewStart) / kSwapSeconds);
}

// Multiplies the alpha of every vertex drawn since `v0` (the layer fading in or out).
void fadeSince(ImDrawList* dl, int v0, float a) {
  for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
    ImU32& col = dl->VtxBuffer[i].col;
    const ImU32 al = static_cast<ImU32>(static_cast<float>((col >> IM_COL32_A_SHIFT) & 0xFF) * a + 0.5f);
    col = (col & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
  }
}

// The switch in the title band: two cells (Graph, Needle) drawn as segParam's, an icon in each; the lit
// cell's underline slides with the swap.
constexpr float kViewSwitchW = 68;
void viewSwitch(Ctx& c, float x, float y, float share) {
  const float w = kViewSwitchW, cw = w / 2;
  const int saved = ival(c, AxView) == AvNeedle ? 1 : 0;
  const int cur = share >= 0.5f ? 1 : 0;  // the lit cell: the view shown (it changes halfway through the swap)
  track(c, x, y, w, CH);
  static const char* const tips[2] = {i18n::N_("Graph view"), i18n::N_("Needle view")};
  static const char* const hints[2] = {i18n::N_("Graph view: the pitch sung and tuned over the last seconds, the notes as lanes"),
                                       i18n::N_("Needle view: how far off the note is on a dial, the notes on a piano")};
  for (int i = 0; i < 2; ++i) {
    const float cx = x + cw * static_cast<float>(i);
    bool hov = false;
    if (hit(c, i ? "##viewNeedle" : "##viewGraph", cx, y, cw, CH, &hov) && i != saved) setParam(c, AxView, i);
    ui::Tooltip(tips[i]);
    if (hov) c.a.setHint(tr(hints[i]));
    const ImU32 ink = cell(c, x, y, w, CH, 2, i, i == cur, hov).text;
    ui::drawIconFitC(c.dl, i ? ui::Icon::ViewTunerNeedle : ui::Icon::ViewPitchGraph, c.p(cx + cw * 0.5f, y + CH * 0.5f), ImVec2(c.s(16), c.s(14)), ink);
  }
}

// ------------------------------------------------------------------ the Needle view
// The dial: the cents off on an arc from flat to sharp, ticks every 10 (the centre and the ends longer), the
// in-tune zone shaded, the needle from the hub; the note in large type under the hub and the reading under
// it ("sung +23 ct, tuned to A3"); "no voice" while nobody sings.
// needleText's words (autox.h), marked here for the translators.
[[maybe_unused]] const char* const kNeedleWords[2] = {i18n::N_("no voice"), i18n::N_("passed through")};
void needleDial(Ctx& c, float x, float y, float w, float h) {
  const Look& L = c.L;
  const MeterReading r = meterReading(c.hasLive && c.live.voiced, c.live.target, c.live.sung);
  const NeedleText nt = needleText(r);
  const bool voiced = r.kind != MkSilent;
  const float R = std::min(170.0f, h - 138.0f), cx = x + w * 0.5f, py = y + 24 + R;
  const ImVec2 o = c.p(cx, py);
  auto at = [&](float a, float rr) { return ImVec2(o.x + std::cos(a) * c.s(rr), o.y + std::sin(a) * c.s(rr)); };
  const float bw = 6;
  c.dl->PathArcTo(o, c.s(R), kNeedleA0, kNeedleA1, 72);
  c.dl->PathStroke(L.knobTrack, 0, c.s(bw));
  c.dl->PathArcTo(o, c.s(R), needleAngle(-kInTuneCents), needleAngle(kInTuneCents), 12);  // the in-tune zone
  c.dl->PathStroke(theme::withAlpha(L.acc, 0.45f), 0, c.s(bw));
  const ImU32 readInk = r.kind == MkPassed ? L.pass : L.acc;
  if (voiced && std::fabs(r.cents) > kInTuneCents) {  // how far off, from the centre
    const float a0 = needleAngle(0), a1 = needleAngle(r.cents);
    c.dl->PathArcTo(o, c.s(R), std::min(a0, a1), std::max(a0, a1), 24);
    c.dl->PathStroke(readInk, 0, c.s(bw));
  }
  for (int t = -50; t <= 50; t += 10) {
    const bool mid = t == 0, end = t == -50 || t == 50;
    const float a = needleAngle(static_cast<float>(t));
    c.dl->AddLine(at(a, R + 9), at(a, R + (mid ? 20.0f : end ? 16.0f : 13.0f)), mid ? L.text : L.faint, th(c, mid ? 1.6f : 1.0f));
  }
  // the ends named, under them
  textC(c, fReg(), 12, cx + std::cos(kNeedleA0) * R, py + std::sin(kNeedleA0) * R + 14, L.faint, tr("flat"));
  textC(c, fReg(), 12, cx + std::cos(kNeedleA1) * R, py + std::sin(kNeedleA1) * R + 14, L.faint, tr("sharp"));
  const float na = needleAngle(voiced ? r.cents : 0.0f);
  const ImU32 nc = voiced ? readInk : theme::withAlpha(L.text, 0.22f);
  c.dl->AddLine(at(na, 10), at(na, R - 4), nc, th(c, 2.4f));
  c.dl->AddCircleFilled(o, c.s(6), L.panel, 24);
  c.dl->AddCircle(o, c.s(6), voiced ? nc : L.line, 24, th(c, 2.0f));
  // the note and the reading
  if (!voiced) {
    textC(c, fReg(), 20, cx, py + 30, L.faint, tr(nt.status));
  } else {
    textC(c, fBold(), 52, cx, py + 16, L.text, nt.note);
    const char* s1 = tr("sung ");
    const char* s2 = r.kind == MkPassed ? ", " : tr(", tuned to ");
    const char* s3 = r.kind == MkPassed ? tr(nt.status) : nt.note;
    const float w1 = textSize(c, fMono(), 12, s1).x, w2 = textSize(c, fMono(), 12, nt.cents).x, w3 = textSize(c, fMono(), 12, s2).x,
                w4 = textSize(c, fMono(), 12, s3).x;
    float tx = cx - (w1 + w2 + w3 + w4) * 0.5f;
    const float ty = py + 86;
    text(c, fMono(), 12, tx, ty, L.dim, s1), tx += w1;
    text(c, fMono(), 12, tx, ty, readInk, nt.cents), tx += w2;
    text(c, fMono(), 12, tx, ty, L.dim, s2), tx += w3;
    text(c, fMono(), 12, tx, ty, readInk, s3);
  }
  bool hov = false;
  hit(c, "##dial", x, y, w, h, &hov);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, tr("Tuning needle"));  // K-475
  if (hov) c.a.setHint(voiced ? tr("The note the voice was tuned to and how far off it was sung") : tr("Waiting for a voice"));
}

// The Needle view's keys: a horizontal piano of three octaves around the voice range (packs/piano_keys.h),
// each note's state under its key (a dot for tuned, a ring for passed through, nothing for off: the key
// dims), the C keys named, the note being sung lit. A click cycles the note as the Graph view's lanes do
// (the same parameters, so the same state and undo).
void needleKeys(Ctx& c, float x, float y, float w, float h, bool input) {
  const Look& L = c.L;
  const int lo = needleLowNote(ival(c, AxVoice)), hi = lo + 12 * kNeedleOctaves - 1;
  const vkeys::HLayout K = vkeys::hLayout(x, y, x + w, y + h, lo, hi);
  const int lit = litNote(c);
  int hovered = -1;
  if (input)
    for (int m = lo; m <= hi; ++m) {  // each key's hit areas (none overlapping), its menu and hint
      const int pc = vkeys::pcOf(m);
      vkeys::HRect hr[2];
      const int n = vkeys::hHitRects(K, m, hr);
      for (int i = 0; i < n; ++i) {
        char id[24];
        std::snprintf(id, sizeof id, "##nk%d_%d", m, i);
        bool hov = false;
        audit::nextGridCell();  // K-544: a key of the piano (cells of a grid, not a button row)
        const bool clicked = hit(c, id, hr[i].x0, hr[i].y0, hr[i].x1 - hr[i].x0, hr[i].y1 - hr[i].y0, &hov);
        ImGui::PushID(m * 2 + i);
        paramItem(c, AxNote0 + pc);
        ImGui::PopID();
        if (clicked) cycleNote(c, pc);
        if (hov) hovered = m, noteHint(c, pc, noteState(c, pc));
      }
    }
  const ImU32 seam = vkeys::seamColour(L.keyW, L.keyB), nameInk = theme::contrastText(L.keyW);
  auto mark = [&](int m, float mx, float my) {
    const int st = noteState(c, vkeys::pcOf(m));
    if (st == NsTune) c.dl->AddCircleFilled(c.p(mx, my), c.s(3), L.acc, 12);
    if (st == NsPass) c.dl->AddCircle(c.p(mx, my), c.s(3), L.pass, 12, th(c, 1.4f));
  };
  for (int m = lo; m <= hi; ++m) {  // white keys, a seam at each one's right
    if (vkeys::isBlack(vkeys::pcOf(m))) continue;
    const vkeys::HRect r = vkeys::hKeyRect(K, m);
    rect(c, r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0, keyFace(c, m, lit, hovered));
    if (m < hi) rect(c, r.x1 - 0.5f, r.y0, 1, r.y1 - r.y0, seam);
    mark(m, (r.x0 + r.x1) * 0.5f, r.y1 - 10);
    if (vkeys::pcOf(m) == 0) {
      const std::string nm = noteName(m);
      text(c, fMono(), 12, r.x0 + 4, r.y1 - 34, m == lit ? L.accInk : nameInk, nm.c_str());
    }
  }
  for (int m = lo; m <= hi; ++m) {  // black keys over them
    if (!vkeys::isBlack(vkeys::pcOf(m))) continue;
    const vkeys::HRect r = vkeys::hKeyRect(K, m);
    rect(c, r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0, keyFace(c, m, lit, hovered), 2, ImDrawFlags_RoundCornersBottom);
    mark(m, (r.x0 + r.x1) * 0.5f, r.y1 - 9);
  }
  rectLine(c, x, y, w, h, L.line, 3);
}

// ------------------------------------------------------------------ the stage

// The main area of each view (under the Key row; Hold note is drawn by stage()). `input` false: drawn
// only (the view fading out takes no clicks).
void stageGraphPart(Ctx& c, float sx, float sy, float sw, float sh, bool input) {
  ImGui::BeginDisabled(!input);
  meterBar(c, sx + P, sy + P + CH + G, sw - 2 * P);
  const float gy = sy + P + 2 * (CH + G), gh = sh - (gy - sy) - P - CH - G, lk = 62;
  float m0 = 0, m1 = 0;
  stageRange(c, m0, m1);
  laneKeys(c, sx + P, gy, lk, gh, m0, m1);
  stageGraph(c, sx + P + lk + 4, gy, sw - 2 * P - lk - 4, gh, m0, m1);
  const float fy = sy + sh - P - CH;
  legend(c, sx + P, fy);
  static const char* const spans[3] = {"2.5 s", "5 s", "10 s"};
  const float tw = 156, hbw = 120;
  tabs(c, sx + sw - P - hbw - G - tw, fy, tw, spans, 3, c.u.span, tr("How much of the pitch history the stage shows"));
  ImGui::EndDisabled();
}
constexpr float kNeedleKeysH = 84;
void stageNeedlePart(Ctx& c, float sx, float sy, float sw, float sh, bool input) {
  ImGui::BeginDisabled(!input);
  const float fy = sy + sh - P - CH, kbY = fy - G - kNeedleKeysH, top = sy + P + CH + G;
  needleDial(c, sx + P, top, sw - 2 * P, kbY - G - top);
  needleKeys(c, sx + P, kbY, sw - 2 * P, kNeedleKeysH, input);
  textV(c, fReg(), 12, sx + P, fy, CH, c.L.faint, tr("Click a key: tuned, off, passed through"));
  ImGui::EndDisabled();
}

void stage(Ctx& c, float share) {
  const float sx = M, sy = kTop, sw = kStageW, sh = kStageH;
  panel(c, sx, sy, sw, sh, nullptr);
  const float hw = (sw - 2 * P - 2 * G) / 4;
  if (ival(c, AxKeyFrom) != KfOwn) {
    songKeyField(c, sx + P, sy + P, 2 * hw + G);
  } else {
    comboParam(c, AxKey, sx + P, sy + P, hw, tr("Key"), tr("The key the scale starts on (or the song's key, at the end of the list)"));
    comboParam(c, AxScale, sx + P + hw + G, sy + P, hw, tr("Scale"), tr("The notes the voice is tuned to (Chromatic: every note)"));
  }
  heardKey(c, sx + P + 2 * (hw + G), sy + P, sw - 2 * P - 2 * (hw + G));
  // the swap: the main area cross-fades; only the view it goes to takes clicks
  const bool toNeedle = ival(c, AxView) == AvNeedle;
  if (share < 1) {
    const int v0 = c.dl->VtxBuffer.Size;
    stageGraphPart(c, sx, sy, sw, sh, !toNeedle);
    if (share > 0) fadeSince(c.dl, v0, 1 - share);
  }
  if (share > 0) {
    const int v0 = c.dl->VtxBuffer.Size;
    stageNeedlePart(c, sx, sy, sw, sh, toNeedle);
    if (share < 1) fadeSince(c.dl, v0, share);
  }
  const float fy = sy + sh - P - CH, hbw = 120;
  if (button(c, "##hold", sx + sw - P - hbw, fy, hbw, CH, tr("Hold note"), ival(c, AxHold) != 0,
             tr("Keep the note the voice is tuned to, whatever it sings next")))
    setParam(c, AxHold, ival(c, AxHold) ? 0 : 1);
  paramItem(c, AxHold);
}

// ------------------------------------------------------------------ the inspector

void inspector(Ctx& c) {
  const Look& L = c.L;
  const float ix = M + kStageW + G, iw = kInspW, r = 20, kcH = 124, ecH = kStageH - 3 * (kcH + G);
  const bool live = ival(c, AxEngine) == EnLive;
  float y = kTop;
  int popAt[PopCount] = {};
  float popY[PopCount] = {};
  auto knobCard = [&](float cy, const char* title, int pop, const char* moreTip) {
    panel(c, ix, cy, iw, kcH, title);
    char id[16];
    std::snprintf(id, sizeof id, "##more%d", pop);
    if (moreButton(c, id, ix + iw - P - 30, cy + 7, c.u.pop == pop, moreTip)) openPop(c, pop);
    popAt[pop] = 1, popY[pop] = cy + 32;
    return cy + TH + 4 + r;
  };
  float ky = knobCard(y, tr("Correction"), PopCorrection, tr("More: Flex shape, tracking, A4, MIDI targets, detune per note"));
  const float kx = ix + P, kw = iw - 2 * P;
  knobCell(c, AxSpeed, cellX(kx, kw, 3, 0), ky, r, tr("Speed"),
           tr("How fast the voice is pulled onto the note: 1 ms is a hard, stepped tune, 100 ms and more keeps the glides"));
  knobCell(c, AxHumanize, cellX(kx, kw, 3, 1), ky, r, tr("Humanize"), tr("Slower correction on long notes, so held notes keep some life; quick notes stay tuned"));
  knobCell(c, AxFlex, cellX(kx, kw, 3, 2), ky, r, tr("Flex"), tr("Pitch this close to the note is left alone; only the rest is corrected"));
  y += kcH + G;
  ky = knobCard(y, tr("Vibrato"), PopVibrato, tr("More: shape, delay, onset, variation, level and formant of the added vibrato"));
  knobCell(c, AxNatVib, cellX(kx, kw, 3, 0), ky, r, tr("Natural"), tr("The singer's own vibrato: left of centre flattens it, right deepens it"));
  knobCell(c, AxVibDepth, cellX(kx, kw, 3, 1), ky, r, tr("Added"), tr("A vibrato added to tuned notes"));
  knobCell(c, AxVibRate, cellX(kx, kw, 3, 2), ky, r, tr("Rate"), tr("Speed of the added vibrato"));
  y += kcH + G;
  ky = knobCard(y, tr("Voice"), PopVoice, tr("More: fine tune, output level, keep formants"));
  knobCell(c, AxThroat, cellX(kx, kw, 3, 0), ky, r, tr("Throat"), tr("Moves the formants: a smaller or larger throat (Studio engine)"),
           live ? tr("Throat works with the Live HQ and Studio engines. Choose one below to use it.") : nullptr);
  knobCell(c, AxTranspose, cellX(kx, kw, 3, 1), ky, r, tr("Transpose"),
           live ? tr("Shifts the tuned voice by semitones. In Live the formants move with it; Live HQ and Studio keep the voice natural")
                : tr("Shifts the tuned voice by semitones"));
  knobCell(c, AxMix, cellX(kx, kw, 3, 2), ky, r, tr("Mix"), tr("The tuned voice against the original"));
  y += kcH + G;
  // engine card
  panel(c, ix, y, iw, ecH, nullptr);
  const float half = (kw - G) * 0.5f, vw = 104, ew = kw - vw - G;
  comboParam(c, AxVoice, kx, y + P, vw, "", tr("Voice: the range of the voice. The pitch follower looks only there"));
  static const char* const eng[3] = {i18n::N_("Live"), i18n::N_("Live HQ"), i18n::N_("Studio")};
  static const int engOrder[3] = {EnLive, EnLiveHq, EnStudio};
  segParam(c, AxEngine, kx + vw + G, y + P, ew, CH, eng, 3,
           tr("Live: 2 ms or so, for singing through it. Live HQ: about 9 ms, keeps the voice's character (Throat, Transpose and harmonies "
              "work). Both stay on while recording with low-latency monitoring. Studio: the most natural, for recorded vocals, with more delay"),
           engOrder);
  {
    const double sr = c.a.engine.sampleRate() > 0 ? static_cast<double>(c.a.engine.sampleRate()) : 48000.0;
    const double ms = latencyFor(ival(c, AxEngine), ival(c, AxVoice), sr) * 1000.0 / sr;
    char b[64];
    std::snprintf(b, sizeof b, ival(c, AxEngine) != EnStudio ? tr("latency %.1f ms") : tr("latency %.0f ms"), ms);
    textV(c, fReg(), 12, kx, y + P + CH + G, CH, L.faint, b);
    bool hov = false;
    hit(c, "##lat", kx, y + P + CH + G, half, CH, &hov);
    a11ytree::node(a11y::Role::Label, b);
    if (hov) c.a.setHint(tr("The delay the engine adds; the mixer compensates it so the track stays in time"));
  }
  const int hm = ival(c, AxHarmMode);
  char hl[48];
  std::snprintf(hl, sizeof hl, "%s", hm == HmOff ? tr("Harmony") : hm == HmScale ? tr("Harmony: scale") : hm == HmMidi ? tr("Harmony: MIDI") : tr("Harmony: double"));
  if (chip(c, "##harm", kx + half + G, y + P + CH + G, half, hl, hm != HmOff || c.u.pop == PopHarmony,
           live && hm != HmOff ? tr("Harmony is made by the Live HQ and Studio engines. Choose one to hear it.")
                               : tr("Harmony voices: a third or fifth in the key, the MIDI notes you hold, or a double")))
    openPop(c, PopHarmony);
  // popovers (under their card's title; Harmony opens upward from its chip)
  popover(c, PopCorrection, ix, popY[PopCorrection], kPopW, kPopCorrH, popCorrection);
  popover(c, PopVibrato, ix, popY[PopVibrato], kPopW, kPopVibH, popVibrato);
  popover(c, PopVoice, ix, popY[PopVoice], kPopW, kPopVoiceH, popVoice);
  popover(c, PopHarmony, ix, y - kPopHarmH - 4, kPopW, kPopHarmH, popHarmony);
  (void)popAt;
}

// The title band's right side: the view (Graph / Needle), On (a click-free bypass that keeps the latency)
// and what you hear.
void titleRight(Ctx& c, float share) {
  const float sw = 210, sx = kW - M - sw, y = 7;
  static const char* const ls[2] = {i18n::N_("Tuned voice"), i18n::N_("Correction")};
  segParam(c, AxListen, sx, y, sw, CH, ls, 2, tr("Hear the tuned voice, or only the correction (what Autox changes), to check it"));
  const float onX = sx - G - 44;
  lamp(c, AxOn, onX, y + 4, tr("On"), tr("Off: the voice passes untouched, at the same delay, without a click"));
  // the view (left of On), a hairline between how you look and what you hear
  c.dl->AddLine(c.p(onX - G, y + 5), c.p(onX - G, y + CH - 5), c.L.line, th(c));
  viewSwitch(c, onX - 2 * G - kViewSwitchW, y, share);
}

// Dev (screenshots): GRIDLINE_AUTOX_PREVIEW shows a sung phrase on the stage when nothing is playing;
// GRIDLINE_AUTOX_POP=corr|vib|voice|harm opens that popover.
void devPreview(Ctx& c) {
  static const char* pop = std::getenv("GRIDLINE_AUTOX_POP");
  static bool popped = false;
  if (pop && !popped && ImGui::GetFrameCount() > 90) {
    popped = true;
    const int w = !std::strcmp(pop, "corr") ? PopCorrection : !std::strcmp(pop, "vib") ? PopVibrato : !std::strcmp(pop, "voice") ? PopVoice : PopHarmony;
    openPop(c, w);
  }
  static const bool prev = std::getenv("GRIDLINE_AUTOX_PREVIEW") != nullptr;
  if (!prev || (c.hasLive && c.live.voiced)) return;
  c.hasLive = true;
  Live& v = c.live;
  v.voiced = true, v.sung = 57.23f, v.target = 57, v.output = 57.0f, v.correction = -23, v.liveDelayMs = 4.2f;
  v.histHead = kHistory - 1;
  for (int k = 0; k < kHistory; ++k) {
    const float t = static_cast<float>(k) / kHistory * 10.24f;
    const float ph = std::fmod(t, 2.56f);
    const float note = ph < 0.7f ? 55.0f : ph < 1.5f ? 57.0f : 59.0f;
    const float drift = ph < 0.7f ? 0.3f : ph < 1.5f ? 0.23f : -0.35f;
    const float s = note + drift + 0.18f * std::sin(t * 2 * kPi * 5.2f) * std::min(1.0f, std::fmod(ph, 0.8f) * 3);
    const bool gap = (ph > 0.66f && ph < 0.74f) || (ph > 1.46f && ph < 1.55f) || ph > 2.5f;
    v.histSung[k] = gap ? 0 : s;
    v.histOut[k] = gap ? 0 : note + (s - note - drift) * 0.25f;
  }
  static const float pcs[12] = {2, 0, 6, 0, 9, 3, 0, 4, 0, 14, 0, 1};  // A minor-ish phrase
  for (int k = 0; k < 12; ++k) v.pcSeconds[k] = pcs[k];
}

// B2: the band's right slot (the view switch, On, what you hear) on the plugin header row: the same controls,
// drawn on a form scaled to the row (their 26 px at 22 px).
constexpr float kHdrScale = 22.0f / CH;
constexpr float kRightX0 = kW - M - 210 - G - 44 - 2 * G - kViewSwitchW;  // titleRight's left edge
pui::HeaderParts autoxHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.switchesW = std::ceil((kW - M - kRightX0) * kHdrScale) + 1.0f;  // 1 px clear of the window items (rounding)
  p.switches = [](App& a2, const PluginTarget& t2) {
    const PluginState* sp = t2.state(a2.doc.song());
    if (!sp || sp->type != kType) return;
    const PluginState st = *sp;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    skin::Form F;
    F.s = kHdrScale;
    F.o = ImVec2(at.x - kRightX0 * F.s, at.y - 7.0f * F.s);
    const Look L = look();
    Ctx c{a2, t2, F, ImGui::GetWindowDrawList(), st, uis()[t2.key()], L, {}, false};
    titleRight(c, viewShare(c));
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(std::ceil((kW - M - kRightX0) * kHdrScale), 22.0f));
  };
  return p;
}
const pui::HeaderPartsReg kAutoxHeader(kType, autoxHeader);

}  // namespace

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType) return false;
  const PluginState st = *sp;
  Ui& u = uis()[t.key()];
  const Look L = look();
  skin::Form F = skin::Form::fit(width, kW);
  // B2: under the plugin header the band is the header's (autoxHeader): the form moves up by the band (its 40 px
  // clipped away). Drawn alone (a device chain card) it keeps the band and its controls.
  const bool hdr = pui::headerDrawn(t);
  const float crop = hdr ? kTop : 0.0f;
  F.o.y -= std::round(crop * F.s);
  Ctx c{a, t, F, ImGui::GetWindowDrawList(), st, u, L, {}, false};
  if (!t.isChannel())
    if (auto rt = a.builder.effectRuntime(t.owner, t.slot); rt && rt->fx) c.hasLive = liveView(rt->fx.get(), c.live);
  ImGui::PushID("gl.autox");
  devPreview(c);
  if (u.frozen && u.haveSnap) c.live = u.snap, c.hasLive = true;
  else if (c.hasLive) u.snap = c.live, u.haveSnap = true;
  if (hdr) ImGui::PushClipRect(c.p(0, crop), c.p(kW, kH), true);
  rect(c, 0, crop, kW, kH - crop, L.win, 0);
  const float share = viewShare(c);
  if (!hdr) {
    dusk::Canvas cv;
    cv.dl = c.dl, cv.o = F.o, cv.s = F.s, cv.w = kW, cv.h = kH, cv.c = dusk::colors();
    duskr::titleBand(a, cv, kType, 0, 0, kW, 300);
    titleRight(c, share);
  }
  stage(c, share);
  inspector(c);
  if (hdr) ImGui::PopClipRect();
  hb2::trace(t, kType, c.p(0, crop).y, c.p(0, kH).y);
  static const bool edrect = std::getenv("GL_EDRECT") != nullptr;  // dev: prints the editor's screen rectangle (for screenshots)
  if (edrect) {
    const ImVec2 p0 = c.p(0, 0), p1 = c.p(kW, kH);
    std::fprintf(stderr, "edrect %.0f %.0f %.0f %.0f\n", p0.x, p0.y, p1.x, p1.y);
  }
  F.end(kW, kH);
  ImGui::PopID();
  return true;
}

}  // namespace gl::packs::autox
