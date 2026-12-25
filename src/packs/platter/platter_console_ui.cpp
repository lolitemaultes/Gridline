// Gridline — "platter" pack: the console. Every part sits on one 1240-unit design grid
// (dusk::Canvas, scaled to the window's width):
//   - the top strip: one card, three groups split by hairlines: controller (chip, Mapping) |
//     recording (arm, what a pass becomes, the takes) | the hot cue keys and the layout;
//   - the waveforms across the full width: deck A's whole track and scrolling waveform, the
//     phase meter, deck B's waveform and whole track;
//   - deck A, the mixer, deck B under them. A deck card is a fixed stack of rows, the same on
//     both decks (deck B is deck A mirrored): header; body (tempo fader | platter | SYNC and the
//     four modes | the motor and hand dials); CUE, PLAY and the pads; the loop row, whose cells
//     sit on the pads' columns. The mixer's last row (Sync to, fader curve) shares the decks'
//     loop row, its crossfader settings end on the pads' bottom edge;
//   - one deck: a wide deck (larger platter, CUE above PLAY, large pads with the loop row under
//     them) and its channel strip;
//   - the controller picker in place of the decks until the question is answered.
// Grid: 8 outer margin and gaps between cards, 12 card insets, 6 between buttons in a row,
// 10 between deck rows; button rows use one height per row (24, 28 or 36).
// Every control is the one the controller maps (the same Control ids and press / release);
// parameter widgets keep the automation / MIDI-link menu. The platter is drawn from theme
// roles (a dark record in Dark, a pale jog wheel in Light).
#include "app/A11yTree.h"
#include "app/PluginUI.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>
#include "../../app/GsfLive.h"
#include "../../app/DuskGridUi.h"
#include "../../app/Midi.h"
#include "../../app/PluginSkin.h"
#include "../../app/Theme.h"
#include "../../app/UrlImportUi.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/PluginInfo.h"
#include "../../core/Song.h"
#include "platter_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::platter::pv {

namespace {

namespace fs = std::filesystem;
using dusk::Canvas;
constexpr float kPi = 3.14159265358979f;
constexpr float kW = kConsoleW;

const char* tr(const char* s) { return i18n::tr(s); }

// ---------------------------------------------------------------- text (design coordinates)
void txt(const Canvas& cv, ImFont* f, float pt, float x, float y, ImU32 col, const char* s) { cv.dl->AddText(f, cv.font(pt), cv.p(x, y), col, s); }
float txtW(const Canvas& cv, ImFont* f, float pt, const char* s) { return f->CalcTextSizeA(cv.font(pt), 1e9f, 0, s).x / cv.s; }
// text vertically centred on a row [y, y + h]
void rowTxt(const Canvas& cv, ImFont* f, float pt, float x, float y, float h, ImU32 col, const char* s) {
  const float ty = theme::textTop(f, cv.font(pt), cv.p(0, y).y, cv.d(h));
  cv.dl->AddText(f, cv.font(pt), ImVec2(std::round(cv.p(x, 0).x), ty), col, s);
}
void cenTxt(const Canvas& cv, ImFont* f, float pt, float cx, float cy, ImU32 col, const char* s) { textC(cv.dl, f, cv.font(pt), cv.p(cx, cy), col, s); }
void ellip(const Canvas& cv, ImFont* f, float pt, float x, float y, float w, ImU32 col, const char* s) {
  theme::textEllipsis(cv.dl, f, cv.font(pt), cv.p(x, y), cv.d(std::max(0.0f, w)), col, s);
}
// small caps group caption on a row: its baseline sits on the baseline of the row's 10 pt labels
// (centring it by its own metrics would put it a pixel above them)
void cap(const Canvas& cv, float x, float y, float h, const char* s) {
  ImFont* body = ImGui::GetFont();
  ImFont* f = app().fontMonoBold;
  const float base = theme::textTop(body, cv.font(10.0f), cv.p(0, y).y, cv.d(h)) + body->GetFontBaked(cv.font(10.0f))->Ascent;
  cv.dl->AddText(f, cv.font(9.5f), ImVec2(std::round(cv.p(x, 0).x), std::round(base - f->GetFontBaked(cv.font(9.5f))->Ascent)), cv.c.textFaint, s);
}
void divider(const Canvas& cv, float x, float y0, float y1) { cv.dl->AddLine(cv.p(x, y0), cv.p(x, y1), cv.c.gridLine); }

// ---------------------------------------------------------------- faces and buttons
void iconText(const Canvas& cv, ImVec2 p0, ImVec2 p1, int icon, const char* s, ImU32 col, float pt) {
  const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
  if (!s || !*s) {
    ui::drawIcon(cv.dl, static_cast<ui::Icon>(icon), c, std::min(p1.x - p0.x, p1.y - p0.y) * 0.52f, col);
    return;
  }
  ImFont* f = ImGui::GetFont();
  const float isz = cv.d(13.0f), gap = cv.d(5.0f);
  const float tw = f->CalcTextSizeA(cv.font(pt), 1e9f, 0, s).x;
  const float x0 = c.x - (isz + gap + tw) * 0.5f;
  ui::drawIcon(cv.dl, static_cast<ui::Icon>(icon), ImVec2(x0 + isz * 0.5f, c.y), isz, col);
  cv.dl->AddText(f, cv.font(pt), ImVec2(std::round(x0 + isz + gap), theme::textTop(f, cv.font(pt), p0.y, p1.y - p0.y)), col, s);
}

// A segment face with its label centred in both states: lit labels stay on the row's baseline.
void segFaceL(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, const char* lbl, float pt) {
  dusk::segFace(cv, p0, p1, on, hov, "", pt);
  if (!lbl || !*lbl) return;
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(pt));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(pt), p0, p1, on ? cv.c.hot : hov ? cv.c.text : cv.c.textDim, lbl);
  ImGui::PopFont();
}

// K-544 batch 3: one cell of a row drawn inside the row's dusk::segTrack, its label centred (lit labels on the baseline).
void segCellL(const Canvas& cv, ImVec2 p0, ImVec2 p1, bool on, bool hov, const char* lbl, float pt) {
  const theme::FaceLook l = dusk::segCell(cv, p0, p1, on, hov, 0, "platter.seg");
  if (!lbl || !*lbl) return;
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(pt));
  const std::string shown = theme::fitTextAt(ImGui::GetFont(), cv.font(pt), lbl, std::max(4.0f, p1.x - p0.x - cv.d(6.0f)));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(pt), p0, p1, l.text, shown.c_str());
  ImGui::PopFont();
}

// A flat button at screen coordinates (label and / or icon); `on` lights it.
// K-475 A8c: describes the item just drawn for screen readers (shown text, translated), when the tree is collected.
void a11yName(a11y::Role role, const std::string& name, uint16_t states = 0, const std::string& value = {}) {
  if (!a11ytree::collecting()) return;
  a11ytree::node(role, name, value);
  if (states) a11ytree::states(states);
}

bool fbtnS(const Canvas& cv, const char* id, ImVec2 p0, ImVec2 p1, const char* label, bool on, const char* hint, int icon = -1, float pt = 10.0f) {
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
  a11yName(a11y::Role::Button, label && *label ? tr(label) : hint ? tr(hint) : "", on ? a11y::state::Pressed : 0);  // K-475 A8c
  const bool hov = ImGui::IsItemHovered();
  if (hov && hint) ui::Tooltip(tr(hint));
  if (icon < 0) {
    segFaceL(cv, p0, p1, on, hov, label ? tr(label) : "", pt);
  } else {
    dusk::segFace(cv, p0, p1, on, hov, "", pt);
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(pt));
    iconText(cv, p0, p1, icon, label ? tr(label) : "", on ? cv.c.hot : hov ? cv.c.text : cv.c.textDim, pt);
    ImGui::PopFont();
  }
  return clicked;
}
bool fbtn(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on, const char* hint, int icon = -1,
          float pt = 10.0f) {
  return fbtnS(cv, id, cv.p(x, y), cv.p(x + w, y + h), label, on, hint, icon, pt);
}

// A segmented switch on a model field (not a parameter); off (`enabled` false): flat, faint.
bool mseg(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* const* labels, int n, int& cur,
          const char* const* hints = nullptr, bool enabled = true, float pt = 10.0f) {
  bool changed = false;
  ImGui::PushID(id);
  const float cw = w / static_cast<float>(n);
  dusk::segTrack(cv, cv.p(x, y), cv.p(x + w, y + h));  // K-544: one joined control
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool msHit = ImGui::InvisibleButton("##ms", ImVec2(cv.p(sx + cw, 0).x - p0.x, p1.y - p0.y));
    gsf::live::autoItem(id, {}, "#option:" + std::to_string(i));  // K-482 H1; GSF: by the switch's id (reviewed aliases: recordAs, recordInto, deckLayout, setupDeckLayout, setupSide)
    if (msHit && enabled && i != cur) cur = i, changed = true;
    a11yName(a11y::Role::Radio, tr(labels[i]), static_cast<uint16_t>((i == cur ? a11y::state::Selected : 0) | (enabled ? 0 : a11y::state::Disabled)));  // K-475 A8c
    const bool hov = ImGui::IsItemHovered() && enabled;
    if (ImGui::IsItemHovered() && hints && hints[i]) ui::Tooltip(tr(hints[i]));
    if (enabled) {
      segCellL(cv, p0, p1, i == cur, hov, tr(labels[i]), pt);
    } else {  // off: the track alone, faint labels (no face)
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(pt), p0, p1, cv.c.textFaint, tr(labels[i]));
    }
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

bool primaryBtn(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, const char* hint) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  a11yName(a11y::Role::Button, tr(label));  // K-475 A8c
  const bool hv = ImGui::IsItemHovered();
  if (hv && hint) ui::Tooltip(tr(hint));
  const ImU32 bg = theme::mix(cv.c.accent, theme::pal().paper, hv ? 0.08f : 0.0f);
  cv.dl->AddRectFilled(p0, p1, bg, cv.d(4.0f));
  cv.dl->AddRect(p0, p1, theme::mix(cv.c.accent, theme::pal().ink, 0.25f), cv.d(4.0f));
  ImGui::PushFont(app().fontBold, cv.font(10.5f));
  iconText(cv, p0, p1, static_cast<int>(ui::Icon::Check), tr(label), theme::contrastText(bg), 10.5f);
  ImGui::PopFont();
  return clicked;
}

ImU32 deckInk(int d) { return theme::contrastText(deckColor(d)); }

// The deck letter badge.
void badge(const Canvas& cv, int d, float x, float y, float sz) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + sz, y + sz);
  cv.dl->AddRectFilled(p0, p1, deckColor(d), cv.d(4.0f));
  cenTxt(cv, app().fontBold, sz * 0.52f, x + sz * 0.5f, y + sz * 0.5f, deckInk(d), d == 0 ? "A" : "B");
}

// ================================================================ the top strip
void controllerChip(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, float h, const LiveView* lv) {
  const Model& m = e.m;
  const Profile* pf = findProfile(m.map.profile);
  std::string chip;
  if (pf && std::string(pf->id) != "generic") {
    chip = pf->name;
    if (pf->sides && m.map.side != kSideBoth) chip += m.map.side ? std::string(" \xC2\xB7 ") + tr("right") : std::string(" \xC2\xB7 ") + tr("left");
  } else if (!m.map.bindings.empty()) {
    chip = tr("Own mapping");
  } else {
    chip = tr("No controller");
  }
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##pctl", ImVec2(p1.x - p0.x, p1.y - p0.y));
  a11yName(a11y::Role::ComboBox, tr("Controller"), 0, chip);  // K-475 A8c: the chosen controller as the value
  const bool hv = ImGui::IsItemHovered();
  if (hv) ui::Tooltip(tr("Choose the DJ controller that drives the setup"));
  cv.dl->AddRectFilled(p0, p1, hv ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.28f) : cv.c.fieldBg, cv.d(3.0f));
  cv.dl->AddRect(p0, p1, hv ? cv.c.onBorder : cv.c.fieldBorder, cv.d(3.0f));
  // activity lamp: lit briefly when the setup hears its controller
  static std::unordered_map<uint64_t, std::pair<uint32_t, double>> seen;
  auto& s = seen[t.key()];
  const double now = ImGui::GetTime();
  if (lv[0].rawSeq != s.first) s = {lv[0].rawSeq, now};
  const bool activity = lv[0].rawSeq != 0 && now - s.second < 0.15;
  const float cy = y + h * 0.5f;
  if (activity) {
    dusk::glowDot(cv.dl, cv.p(x + 11, cy), cv.d(3.0f), cv.c.led, cv.c.dark);
  } else {
    cv.dl->AddCircleFilled(cv.p(x + 11, cy), cv.d(3.0f), cv.c.fieldBg, 12);
    cv.dl->AddCircle(cv.p(x + 11, cy), cv.d(3.0f), cv.c.textFaint, 12, 1.0f);
  }
  ui::drawIcon(cv.dl, ui::Icon::CatController, cv.p(x + 27, cy), cv.d(14), cv.c.textDim);
  ImGui::PushFont(nullptr, cv.font(10.5f));
  ellip(cv, ImGui::GetFont(), 10.5f, x + 40, (theme::textTop(ImGui::GetFont(), cv.font(10.5f), p0.y, p1.y - p0.y) - cv.o.y) / cv.s, w - 62, cv.c.text,
        chip.c_str());
  ImGui::PopFont();
  dusk::chevronDown(cv.dl, cv.p(x + w - 11, cy), cv.d(3.2f), cv.c.textDim);
  (void)a;
  if (clicked) e.setup = true, e.setupInit = false;
}

void mappingButton(const Canvas& cv, Ed& e, float x, float y, float w, float h) {
  if (fbtn(cv, "##pmap", x, y, w, h, i18n::N_("Mapping"), e.drawer,
           i18n::N_("Show every control and the MIDI it answers to, per deck and for the mixer: learn, clear, presets"),
           static_cast<int>(ui::Icon::Settings)))
    e.drawer = !e.drawer;
}

void armButton(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, float h, const LiveView* lv) {
  const Model& m = e.m;
  const bool capturing = lv[0].capturing || lv[1].capturing;
  traceRect("arm", cv.p(x, y), cv.p(x + w, y + h));
  // K-542: record arming is an [Off | On] pair in the record colour beside its name (it was a face with a red dot and a
  // lit red edge); while a pass is being captured the name says so.
  dusk::OnOffOpts oo;
  oo.accent = cv.c.danger, oo.markDev = false;
  const int pick = dusk::onOffDraw(cv, "##parm", x, y, w, h, capturing ? i18n::N_("Recording") : i18n::N_("Record"), m.armed, oo, [&](int) {
    if (ImGui::IsItemHovered())
      ui::Tooltip(tr("While Gridline records, an armed setup records what you play: both decks, scratches, cuts, cues and the mixer. "
                     "A pattern that already holds a pass of this setup is kept: the new pass goes into a new pattern."));
  });
  if (pick >= 0) {
    Model nm = m;
    nm.armed = pick == 1;
    commit(a, t, e, nm, nm.armed ? i18n::N_("Arm deck recording") : i18n::N_("Disarm deck recording"));
  }
}

// J-159: what a pass becomes.
void recordAsSeg(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, float h) {
  static const char* const kAs[2] = {i18n::N_("Automation"), i18n::N_("Take")};
  static const char* const kAsHints[2] = {
      i18n::N_("A pass becomes pattern data you can see and edit: a start note, a note per button press and a lane per control "
               "that moved (scratches included). Played back unedited it is exactly the pass."),
      i18n::N_("A pass becomes one take: a single note in the pattern that replays it as played, with no controller.")};
  int cur = e.m.recordAs == RecTake ? 1 : 0;
  traceRect("recas", cv.p(x, y), cv.p(x + w, y + h));
  if (mseg(cv, "##precas", x, y, w, h, kAs, 2, cur, kAsHints)) {
    Model nm = e.m;
    nm.recordAs = cur == 1 ? RecTake : RecAutomation;
    commit(a, t, e, nm, cur == 1 ? i18n::N_("Record deck passes as takes") : i18n::N_("Record deck passes as automation"));
  }
}

// J-179: what a song-mode pass becomes on the playlist (a take is one note: shown, switched off).
void songSeg(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, float h) {
  static const char* const kSong[2] = {i18n::N_("Pattern"), i18n::N_("Clips")};
  static const char* const kSongHints[2] = {
      i18n::N_("Song mode: a pass becomes one new pattern holding its automation clips, placed on the playlist where you played it. "
               "The curves show on the pattern's clip; double-click one to edit it."),
      i18n::N_("Song mode: a pass becomes one automation clip per control on the playlist, grouped on tracks next to each other.")};
  int cur = e.m.songClips ? 1 : 0;
  traceRect("songas", cv.p(x, y), cv.p(x + w, y + h));
  if (mseg(cv, "##psongas", x, y, w, h, kSong, 2, cur, kSongHints, e.m.recordAs != RecTake)) {
    Model nm = e.m;
    nm.songClips = cur == 1;
    commit(a, t, e, nm, cur == 1 ? i18n::N_("Record song passes as playlist clips") : i18n::N_("Record song passes as a pattern"));
  }
}

// The takes: a chip per take (hold to hear, right-click to delete), or a line saying what a pass becomes.
void takesRow(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, float h, const LiveView* lv) {
  const Model& m = e.m;
  if (m.takes.empty()) {
    ImGui::PushFont(nullptr, cv.font(10.0f));
    const float ty = (theme::textTop(ImGui::GetFont(), cv.font(10.0f), cv.p(0, y).y, cv.d(h)) - cv.o.y) / cv.s;
    ellip(cv, ImGui::GetFont(), 10.0f, x, ty, w, cv.c.textFaint,
          m.recordAs == RecTake ? tr("No takes yet: record in Gridline and play") : tr("Passes become automation clips you can edit"));
    ImGui::PopFont();
    return;
  }
  static const char* const kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  float cx = x;
  for (size_t i = 0; i < m.takes.size(); ++i) {
    const Take& tk = m.takes[i];
    char b[64];
    std::snprintf(b, sizeof b, "%s%d  %.1fs", kNames[tk.key % 12], tk.key / 12 - 1, tk.seconds());
    const float tw = txtW(cv, app().fontMono, 10.0f, b) + 22;
    if (cx + tw > x + w) {
      char more[16];
      std::snprintf(more, sizeof more, "+%zu", m.takes.size() - i);
      rowTxt(cv, app().fontMono, 10.0f, cx + 2, y, h, cv.c.textDim, more);
      break;
    }
    const ImVec2 q0 = cv.p(cx, y + 2), q1 = cv.p(cx + tw, y + h - 2);
    ImGui::PushID(static_cast<int>(i));
    ImGui::SetCursorScreenPos(q0);
    ImGui::InvisibleButton("##ptake", ImVec2(q1.x - q0.x, q1.y - q0.y));
    const bool hv = ImGui::IsItemHovered(), playing = lv[0].take == tk.key || lv[1].take == tk.key;
    if (ImGui::IsItemActivated() && t.isChannel()) a.engine.noteOn(t.owner, tk.key, 0.9f);
    if (ImGui::IsItemDeactivated() && t.isChannel()) a.engine.noteOff(t.owner, tk.key);
    if (hv) {
      std::string tip = tk.name.empty() ? tr("Take") : tk.name;
      tip += "\n";
      tip += tr("Hold to hear the take. Right-click to delete it.");
      ui::Tooltip(tip.c_str());
    }
    if (hv && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##ptakemenu");
    bool gone = false;
    if (ImGui::BeginPopup("##ptakemenu")) {
      if (ImGui::MenuItem(tr("Delete take"))) {
        Model nm = m;
        nm.takes.erase(nm.takes.begin() + static_cast<std::ptrdiff_t>(i));
        pruneFiles(nm);
        commit(a, t, e, nm, i18n::N_("Delete take"));
        gone = true;
      }
      ImGui::EndPopup();
    }
    ImGui::PopID();
    if (gone) return;
    dusk::segFace(cv, q0, q1, playing, hv, "", 10.0f);
    cv.dl->AddCircleFilled(ImVec2(q0.x + cv.d(9), (q0.y + q1.y) * 0.5f), cv.d(2.5f), playing ? cv.c.hot : cv.c.textFaint, 8);
    rowTxt(cv, app().fontMono, 10.0f, cx + 15, y + 2, h - 4, playing ? cv.c.textHi : cv.c.textDim, b);
    cx += tw + 6;
  }
}

// dusk::segSwitch with segFaceL faces: same parameter edits, automation menu and hints.
void pseg(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* const* labels, int count,
          float pt) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return;
  const int n = std::min(count, static_cast<int>(desc->choices.size()));
  const int cur = gl::clampSafe(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  dusk::segTrack(cv, cv.p(x, y), cv.p(x + w, y + h));  // K-544: one joined control
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool psegHit = ImGui::InvisibleButton("##pseg", ImVec2(cv.p(sx + cw, 0).x - p0.x, p1.y - p0.y)); pui::nameParamItem(pid, i); if (psegHit && i != cur) a.doc.setParam(pid, static_cast<double>(i), false);
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);
    segCellL(cv, p0, p1, i == cur, hov, tr(labels[i]), pt);
    if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + i18n::tr(desc->choices[static_cast<size_t>(i)].c_str()));
    ImGui::PopID();
  }
  ImGui::PopID();
}

void keysSeg(const Canvas& cv, App& a, const PluginTarget& t, float x, float y, float w, float h) {
  static const char* const kModes[2] = {i18n::N_("Gate"), i18n::N_("Trigger")};
  pseg(a, t, cv, PNoteMode, x, y, w, h, kModes, 2, 10.0f);
}

void layoutSeg(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, float h) {
  static const char* const kLayouts[2] = {i18n::N_("2 decks"), i18n::N_("1 deck")};
  static const char* const kLayoutHints[2] = {i18n::N_("Two decks and the mixer (the whole controller)"),
                                              i18n::N_("One deck and its channel strip (deck B is off)")};
  int cur = e.m.twoDecks() ? 0 : 1;
  if (mseg(cv, "##playout", x, y, w, h, kLayouts, 2, cur, kLayoutHints)) {
    Model nm = e.m;
    nm.layout = cur == 0 ? LayoutTwo : LayoutOne;
    commit(a, t, e, nm, i18n::N_("Deck layout"));
  }
}

// One card: controller | recording | keys and layout. Buttons 24 high, 6 apart in a group.
void topStrip(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, const LiveView* lv) {
  dusk::card(cv, 8, 8, kW - 16, 40);
  const float y = 16, h = 24;
  controllerChip(cv, a, t, e, 20, y, 180, h, lv);
  mappingButton(cv, e, 206, y, 92, h);
  divider(cv, 310, 14, 42);
  armButton(cv, a, t, e, 322, y, 114, h, lv);
  recordAsSeg(cv, a, t, e, 442, y, 140, h);
  songSeg(cv, a, t, e, 588, y, 112, h);
  takesRow(cv, a, t, e, 712, y, 196, h, lv);
  divider(cv, 920, 14, 42);
  cap(cv, 932, y, h, tr("KEYS"));
  keysSeg(cv, a, t, 974, y, 120, h);
  layoutSeg(cv, a, t, e, 1100, y, 120, h);
}

// ================================================================ deck parts
// Header: badge, track, facts; load and the tempo octave; time left and the deck's BPM.
// Deck B mirrors it (the readouts sit next to the mixer on both decks).
void deckHead(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, int d, float x, float y, float w, float h, const LiveView& lv, bool mirror) {
  const DeckUi& u = e.d[static_cast<size_t>(d)];
  const DeckModel& m = e.m.deck[static_cast<size_t>(d)];
  const float bs = 30;
  const float bx = mirror ? x + w - bs : x;
  badge(cv, d, bx, y + (h - bs) * 0.5f, bs);
  const bool tempoKeys = !u.path.empty() && deckReady(e, d) && m.analysed;
  const double bpm = bpmOf(m);
  const double shown = lv.loaded && lv.tempo > 0 ? lv.tempo : bpm;
  char b[96];
  const float readW = 164.0f;
  const float btnW = 26, btnG = 6;
  const float btnsW = btnW + (tempoKeys ? 2 * (btnW + btnG) : 0.0f);
  const float rx0 = mirror ? x : x + w - readW;                  // readouts
  const float bxs = mirror ? x + readW + 12 : rx0 - 12 - btnsW;  // buttons
  const float nx0 = mirror ? bxs + btnsW + 12 : x + bs + 10;     // name block
  const float nx1 = mirror ? bx - 10 : bxs - 12;
  const std::string name = u.path.empty() ? tr("No track") : fs::path(u.path).stem().string();
  std::string facts;
  if (u.path.empty()) {
    facts = tr("Drop a track here, or load one");
  } else if (!deckReady(e, d) || !m.analysed) {
    facts = tr("Finding the tempo and the beats...");
  } else {
    std::snprintf(b, sizeof b, "%.2f %s", bpm, tr("BPM"));
    facts = b;
    const std::string k = keyName(m.grid.key, m.grid.minor);
    if (!k.empty()) facts += "  \xC2\xB7  " + k;
    facts += "  \xC2\xB7  " + fmtTime(static_cast<double>(m.srcFrames) / srcRateOf(m));
  }
  const float ty = y + h * 0.5f;
  ImFont* fb = app().fontBold;
  ImFont* fr = app().fontRegular;
  if (mirror) {  // right-aligned on deck B
    const float nw = std::min(nx1 - nx0, txtW(cv, fb, 12.0f, name.c_str()));
    ellip(cv, fb, 12.0f, nx1 - nw, ty - 17, nx1 - nx0, u.path.empty() ? cv.c.textDim : cv.c.textHi, name.c_str());
    const float fw = std::min(nx1 - nx0, txtW(cv, fr, 10.0f, facts.c_str()));
    ellip(cv, fr, 10.0f, nx1 - fw, ty + 2, nx1 - nx0, cv.c.textDim, facts.c_str());
  } else {
    ellip(cv, fb, 12.0f, nx0, ty - 17, nx1 - nx0, u.path.empty() ? cv.c.textDim : cv.c.textHi, name.c_str());
    ellip(cv, fr, 10.0f, nx0, ty + 2, nx1 - nx0, cv.c.textDim, facts.c_str());
  }
  float cx = bxs;
  const float by = y + (h - btnW) * 0.5f;
  if (tempoKeys) {
    if (fbtn(cv, "##phalf", cx, by, btnW, btnW, "/2", false, i18n::N_("Half the tempo: the analysis heard double time"))) {
      Model nm = e.m;
      seltmann::gridHalve(nm.deck[static_cast<size_t>(d)].grid);
      commit(a, t, e, nm, i18n::N_("Half tempo"));
    }
    cx += btnW + btnG;
    if (fbtn(cv, "##pdbl", cx, by, btnW, btnW, "x2", false, i18n::N_("Double the tempo: the analysis heard half time"))) {
      Model nm = e.m;
      seltmann::gridDouble(nm.deck[static_cast<size_t>(d)].grid);
      commit(a, t, e, nm, i18n::N_("Double tempo"));
    }
    cx += btnW + btnG;
  }
  if (fbtn(cv, "##pld", cx, by, btnW, btnW, "", false,
           d == 0 ? i18n::N_("Load a track onto deck A (right-click: Import from URL)") : i18n::N_("Load a track onto deck B (right-click: Import from URL)"),
           static_cast<int>(ui::Icon::Open)))
    openLoadDialog(a, t, d);
  if (ImGui::BeginPopupContextItem("##pld")) {
    if (ImGui::MenuItem(tr("Load a track..."))) openLoadDialog(a, t, d);
    if (ImGui::MenuItem(tr("Import from URL..."))) urlimportui::openForPlugin(a, t, d);
    ImGui::EndPopup();
  }
  // readouts: [time left] [BPM], each a value over a small caption
  auto readout = [&](float rx, const char* val, ImU32 col, const char* capt) {
    const float vw = txtW(cv, app().fontMonoBold, 17.0f, val);
    txt(cv, app().fontMonoBold, 17.0f, rx - vw, ty - 19, col, val);
    const float cw = txtW(cv, app().fontMono, 9.5f, capt);
    txt(cv, app().fontMono, 9.5f, rx - cw, ty + 4, cv.c.textFaint, capt);
  };
  const float r1 = rx0 + readW;
  std::snprintf(b, sizeof b, "%.2f", u.path.empty() ? 0.0 : shown);
  const double pct = bpm > 0 && !u.path.empty() ? (shown / bpm - 1.0) * 100.0 : 0.0;
  char pc[32];
  std::snprintf(pc, sizeof pc, "BPM %s%.1f%%", pct >= 0 ? "+" : "", pct);
  readout(r1, u.path.empty() ? "--.--" : b, u.path.empty() ? cv.c.textFaint : cv.c.textHi, pc);
  const double rate = lv.tempo > 0 && bpm > 0 ? lv.tempo / bpm : 1.0;
  const double left = lv.loaded ? std::max(0.0, static_cast<double>(m.srcFrames) - lv.pos) / srcRateOf(m) / std::max(0.05, rate) : 0.0;
  const std::string tl = lv.loaded ? fmtTime(-left) : std::string("-:--.-");
  readout(r1 - 88, tl.c_str(), lv.loaded && left < 30 && left > 0 ? cv.c.danger : (lv.loaded ? cv.c.textHi : cv.c.textFaint), tr("REMAIN"));
}

// The loaded track's own BPM (0: none yet, or its beats are still being found).
double deckTrackBpm(const Ed& e, int d) {
  const DeckModel& m = e.m.deck[static_cast<size_t>(d)];
  return !e.d[static_cast<size_t>(d)].path.empty() && deckReady(e, d) && m.analysed ? bpmOf(m) : 0.0;
}

// Tempo fader (c080-tempo), as a DDJ-200's TEMPO slider in DJ software: the caption, the tempo
// change in % and the BPM it gives on top, the slot, the range under it (click: next range). Down =
// faster. With sync on the fader is not used (its readout dims).
void tempoFader(const Canvas& cv, App& a, const PluginTarget& t, int d, float x, float y, float w, float h, double trackBpm) {
  const int kp = deckParam(d, DPitch), kr = deckParam(d, DTempoRange), ko = deckParam(d, DPitchRange);
  const double v = param(a, t, kp);
  const int range = static_cast<int>(std::lround(param(a, t, kr))), old = static_cast<int>(std::lround(param(a, t, ko)));
  const double factor = tempoFactorOf(v, tempoRangeOf(range, old));
  const double pct = (factor - 1.0) * 100.0;
  const bool live = !on(a, t, deckParam(d, DSync));
  const float cx = x + w * 0.5f;
  cenTxt(cv, app().fontMono, 9.0f, cx, y + 2, cv.c.textFaint, tr("TEMPO"));
  char b[24];
  if (std::fabs(pct) >= 99.95) std::snprintf(b, sizeof b, "%+.0f%%", pct);
  else std::snprintf(b, sizeof b, "%s%.1f%%", pct >= -0.05 ? "+" : "-", std::fabs(pct));
  cenTxt(cv, app().fontMono, 10.0f, cx, y + 14, !live || std::fabs(pct) < 0.05 ? cv.c.textDim : cv.c.textHi, b);
  if (trackBpm > 0) std::snprintf(b, sizeof b, "%.1f", trackBpm * factor);
  else std::snprintf(b, sizeof b, "---.-");
  cenTxt(cv, app().fontMono, 9.0f, cx, y + 27, live && trackBpm > 0 ? cv.c.textDim : cv.c.textFaint, b);
  const float t0 = y + 46, t1 = y + h - 34, len = t1 - t0;
  for (int k = 0; k <= 8; ++k) {
    const float ty = std::round(t0 + len * static_cast<float>(k) / 8.0f);
    const float half = k == 4 ? 7.0f : (k % 2 ? 3.0f : 5.0f);
    const ImU32 c = k == 4 ? cv.c.textDim : cv.c.gridLine;
    cv.dl->AddLine(cv.p(cx - 11 - half, ty), cv.p(cx - 11, ty), c, 1.0f);
    cv.dl->AddLine(cv.p(cx + 11, ty), cv.p(cx + 11 + half, ty), c, 1.0f);
  }
  cv.dl->AddRectFilled(cv.p(cx - 2.5f, t0 - 3), cv.p(cx + 2.5f, t1 + 3), cv.c.fieldBg, cv.d(2.5f));
  cv.dl->AddRect(cv.p(cx - 2.5f, t0 - 3), cv.p(cx + 2.5f, t1 + 3), cv.c.fieldBorder, cv.d(2.5f));
  const float yv = t0 + static_cast<float>((v + 1) * 0.5) * len, ymid = t0 + len * 0.5f;  // top = -range (slowest), bottom = +range
  if (std::fabs(yv - ymid) > 1) cv.dl->AddRectFilled(cv.p(cx - 1.5f, std::min(ymid, yv)), cv.p(cx + 1.5f, std::max(ymid, yv)), deckColor(d, 0.9f), 1);
  ImGui::SetCursorScreenPos(cv.p(cx - 16, t0 - 10));
  ImGui::InvisibleButton("##ptempo", cv.sz(32, len + 20));
  pui::describeParamItem(t.pid(kp));  // K-475
  const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
  {
    const ParamId pid = t.pid(kp);
    if (auto desc = describeParam(a.doc.song(), pid)) pui::paramMenuItem(a, pid, *desc);
  }
  const ImVec2 q0 = cv.p(cx - 13, yv - 8), q1 = cv.p(cx + 13, yv + 8);
  dusk::vgradRect(cv.dl, q0, q1, ac || hv ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, cv.d(3.0f));
  cv.dl->AddRect(q0, q1, ac ? cv.c.onBorder : cv.c.raisedBorder, cv.d(3.0f));
  cv.dl->AddLine(cv.p(cx - 9, yv), cv.p(cx + 9, yv), std::fabs(v) < 1e-3 ? cv.c.led : cv.c.textHi, cv.d(2.0f));
  if (hv || ac)
    ui::Tooltip(tr("Tempo fader: down plays faster, up slower, as on a DJ controller (double-click: centre). Above it: the tempo change and the BPM it gives. With sync on it is not used."));
  if (ac && ImGui::IsMouseDragging(0, 0)) {
    const double dv = ImGui::GetIO().MouseDelta.y / cv.d(len) * 2.0 * (ImGui::GetIO().KeyShift ? 0.1 : 1.0);
    pui::setParamValue(a, t, kp, std::clamp(v + dv, -1.0, 1.0), true);
  }
  if (hv && ImGui::IsMouseDoubleClicked(0)) pui::setParamValue(a, t, kp, 0.0, false);
  if (hv && ImGui::GetIO().MouseWheel != 0) pui::setParamValue(a, t, kp, std::clamp(v - ImGui::GetIO().MouseWheel * 0.02, -1.0, 1.0), true);
  if (fbtn(cv, "##prng", x, y + h - 24, w, 24, tempoRangeLabel(range, old), false, i18n::N_("Tempo range: click for the next one (6 %, 10 %, 16 %, wide)")))
    pui::setParamValue(a, t, kr, nextTempoRange(range, old), false);
}

// The platter, drawn from theme roles: progress ring, platter with strobe dots, the record, the
// turning label. The hand: the left button anywhere on the platter scratches (with VINYL off it
// nudges, as a CD player's platter does); the right button drags a nudge of the speed for a
// moment, faster clockwise, as does the scroll wheel anywhere on the platter.
void jog(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, int d, float cxD, float cyD, float RD, const LiveView& lv) {
  ImDrawList* dl = cv.dl;
  DeckUi& u = e.d[static_cast<size_t>(d)];
  const DeckModel& m = e.m.deck[static_cast<size_t>(d)];
  const ImVec2 c(std::round(cv.p(cxD, cyD).x), std::round(cv.p(cxD, cyD).y));
  const float R = std::floor(cv.d(RD));
  // (the record as it is heard: the position the audio thread published, carried on at its speed
  // to this frame, so it turns smoothly whatever the audio block length)
  const double since = lv.posNs > 0 ? std::clamp(static_cast<double>(frameNs() - lv.posNs) * 1e-9, 0.0, 0.05) : 0.0;
  const double turns = lv.valid ? (lv.pos + lv.speed * srcRateOf(m) * since) / (srcRateOf(m) * kSecondsPerRev) : 0.0;
  const float ang = static_cast<float>((turns - std::floor(turns)) * 2 * kPi) - kPi * 0.5f;
  {  // the strobe: the rim's dots stand still at exactly 1.0x and drift as the speed leaves it
    const double dt = std::min(0.1, static_cast<double>(ImGui::GetIO().DeltaTime));
    if (lv.playing && std::fabs(lv.speed - 1.0) < 0.12) u.strobe += (lv.speed - 1.0) * dt * 4.0;
    else u.strobe = turns;
  }
  // track progress ring (outside the platter): played part, cue and hot cue ticks
  const float Rr = R + cv.d(7);
  const double total = static_cast<double>(std::max<int64_t>(1, m.srcFrames));
  dl->AddCircle(c, Rr, cv.c.fieldBg, 96, cv.d(3.0f));
  if (lv.loaded) {
    const float frac = static_cast<float>(std::clamp(lv.pos / total, 0.0, 1.0));
    if (frac > 0.001f) {
      dl->PathArcTo(c, Rr, -kPi * 0.5f, -kPi * 0.5f + frac * 2 * kPi, std::max(8, static_cast<int>(96 * frac)));
      dl->PathStroke(deckColor(d), 0, cv.d(3.0f));
    }
    auto tick = [&](double f, ImU32 col) {
      const float th = static_cast<float>(f / total) * 2 * kPi - kPi * 0.5f;
      dl->AddLine(ImVec2(c.x + std::cos(th) * (Rr - cv.d(4)), c.y + std::sin(th) * (Rr - cv.d(4))),
                  ImVec2(c.x + std::cos(th) * (Rr + cv.d(4)), c.y + std::sin(th) * (Rr + cv.d(4))), col, cv.d(2));
    };
    tick(lv.cue, cueColor());
    for (int k = 0; k < kHotCues; ++k)
      if (lv.hot[static_cast<size_t>(k)] >= 0) tick(lv.hot[static_cast<size_t>(k)], hotColor(k));
  }
  // platter body (raised) with strobe dots
  dl->AddCircleFilled(ImVec2(c.x, c.y + cv.d(2)), R + cv.d(1), cv.c.knobShadow, 96);
  skin::gradientCircle(dl, c, R, cv.c.knobCapTop, cv.c.knobCapBot);
  dl->AddCircle(c, R - 0.5f, cv.c.cardBorder, 96, 1.0f);
  const int dots = std::clamp(static_cast<int>(RD * 0.75f), 48, 120);
  const float sAng = static_cast<float>((u.strobe - std::floor(u.strobe)) * 2 * kPi);
  for (int k = 0; k < dots; ++k) {
    const float th = sAng + static_cast<float>(k) * 2 * kPi / static_cast<float>(dots);
    dl->AddCircleFilled(ImVec2(c.x + std::cos(th) * (R - cv.d(4.5f)), c.y + std::sin(th) * (R - cv.d(4.5f))), cv.d(1.2f), cv.c.textFaint, 6);
  }
  // the record: a recessed disc with grooves
  const float rv = R - cv.d(10);
  dl->AddCircleFilled(c, rv, cv.c.wellBg, 96);
  dl->AddCircle(c, rv, cv.c.wellBorder, 96, 1.0f);
  for (float rr = rv - cv.d(4); rr > rv * 0.42f; rr -= cv.d(3.2f)) dl->AddCircle(c, rr, cv.c.gridSub, 96, 1.0f);
  for (float rr : {rv * 0.62f, rv * 0.82f}) dl->AddCircle(c, rr, cv.c.gridLine, 96, cv.d(1.5f));
  dl->PathArcTo(c, rv * 0.70f, -kPi * 0.88f, -kPi * 0.64f, 24);
  dl->PathStroke(cv.c.cardSheen, 0, rv * 0.5f);
  // the label (turns with the record): deck colour, its letter, a marker
  const float rl = rv * 0.36f;
  skin::gradientCircle(dl, c, rl, deckColor(d), theme::mix(deckColor(d), cv.c.knobCapBot, 0.3f));
  const ImVec2 dir(std::cos(ang), std::sin(ang));
  textC(dl, app().fontBold, std::max(cv.font(11.0f), rl * 0.42f), ImVec2(c.x - dir.x * rl * 0.52f, c.y - dir.y * rl * 0.52f), deckInk(d), d == 0 ? "A" : "B");
  dl->AddLine(ImVec2(c.x + dir.x * rl * 0.30f, c.y + dir.y * rl * 0.30f), ImVec2(c.x + dir.x * rl * 0.92f, c.y + dir.y * rl * 0.92f), deckInk(d), cv.d(3));
  dl->AddLine(ImVec2(c.x + dir.x * (rl + cv.d(3)), c.y + dir.y * (rl + cv.d(3))), ImVec2(c.x + dir.x * (rv - cv.d(2)), c.y + dir.y * (rv - cv.d(2))),
              cv.c.textHi, cv.d(2));
  dl->AddCircleFilled(c, cv.d(4.5f), cv.c.knobCapTop, 16);
  dl->AddCircle(c, cv.d(4.5f), cv.c.cardBorder, 16, 1);
  if (lv.touched) dl->AddCircle(c, R + cv.d(1.5f), cv.c.hot, 96, cv.d(2.5f));
  // the hand
  ImGui::SetCursorScreenPos(ImVec2(c.x - R, c.y - R));
  ImGui::InvisibleButton("##pplat", ImVec2(2 * R, 2 * R), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  a11yName(a11y::Role::Image, d == 0 ? tr("Record, deck A") : tr("Record, deck B"));  // K-475
  traceRect(d == 0 ? "platterA" : "platterB", ImVec2(c.x - R, c.y - R), ImVec2(c.x + R, c.y + R));
  const ImVec2 mp = ImGui::GetIO().MousePos;
  const float dx = mp.x - c.x, dy = mp.y - c.y;
  const float r2 = dx * dx + dy * dy;
  const bool vinyl = on(a, t, deckParam(d, DVinyl));
  const bool hv = ImGui::IsItemHovered();
  if (hv) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);  // the wheel nudges: claimed while hovered, so the editor never scrolls first
  // (c080: the left button anywhere on the platter's square holds the record, its edge too, as a
  // turntable's record is grabbed; the right button drags a nudge, as does the left with VINYL off)
  if ((hv && !vinyl && !u.platterDrag) || u.rimDrag) {
    dl->PathArcTo(c, R - cv.d(4.5f), 0, 2 * kPi, 96);
    dl->PathStroke(theme::withAlpha(cv.c.hot, u.rimDrag ? 0.55f : 0.28f), 0, cv.d(9.0f));
  }
  if (hv && !u.platterDrag && !u.rimDrag)
    ui::Tooltip(!vinyl ? tr("Drag the platter to nudge the speed for a moment: clockwise speeds up, back slows down. Scrolling over the "
                            "platter nudges too.")
                       : tr("Drag the record round to scratch: clockwise plays, back plays backwards. Drag with the right button or "
                            "scroll to nudge."));
  const int64_t ns = frameNs();
  if (ImGui::IsItemActivated()) {
    u.lastAngle = std::atan2(dy, dx);
    if (!vinyl || ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
      u.rimDrag = true;
    } else {
      u.platterDrag = true;
      u.grip.down(dx, dy);
      send(a, t, d, CmdHandDown, 0, 0, ImGui::GetIO().DeltaTime > 0 ? framePointer().delay : 0.0, ns);
    }
  }
  const bool ends = (u.platterDrag || u.rimDrag) && ImGui::IsItemDeactivated();
  if (u.platterDrag && (ImGui::IsItemActive() || ends) && !ImGui::IsItemActivated()) {
    // every pointer place of the frame (the release's frame too: the moves before the release count)
    const FramePointer f = framePointer();
    for (int i = 0; i < f.n; ++i) send(a, t, d, CmdHandMove, 0, u.grip.move(f.p[i].x - c.x, f.p[i].y - c.y), f.wait[i], f.now);
    if (ends) send(a, t, d, CmdHandUp, 0, 0, f.delay, ns);
  }
  if (u.platterDrag && ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  if (u.rimDrag && ImGui::IsItemActive()) {
    const double an = std::atan2(dy, dx);
    double dd = an - u.lastAngle;
    if (dd > kPi) dd -= 2 * kPi;
    if (dd < -kPi) dd += 2 * kPi;
    u.lastAngle = an;
    if (r2 > 16 && dd != 0) send(a, t, d, CmdNudge, 0, dd / (2 * kPi), 0, ns);
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  } else if (hv && !vinyl && !u.platterDrag) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  }
  if (ends) u.platterDrag = u.rimDrag = false;
  // the scroll wheel over the platter: a nudge (the editor does not scroll under it)
  const float wheel = ImGui::GetIO().MouseWheel;
  if (hv && wheel != 0) {
    send(a, t, d, CmdNudge, 0, wheel * kScrollNudgeTurns, 0, ns);
  }
  devHand(a, t, e, d, c, R, turns);  // (tests only)
}

// SYNC: the padlock, the word and where the tempo comes from.
void syncButton(const Canvas& cv, App& a, const PluginTarget& t, int d, float x, float y, float w, float h, const LiveView& lv) {
  const int ks = deckParam(d, DSync);
  const bool sync = on(a, t, ks);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton("##psync", ImVec2(p1.x - p0.x, p1.y - p0.y));
  pui::describeParamItem(t.pid(ks));  // K-475
  const bool hv = ImGui::IsItemHovered();
  {
    const ParamId pid = t.pid(ks);
    if (auto desc = describeParam(a.doc.song(), pid)) pui::paramMenuItem(a, pid, *desc);
  }
  if (hv)
    ui::Tooltip(sync ? tr("Locked: tempo and beat follow the project (or the other deck, see Sync to). Click the padlock to let the track run at its own tempo.")
                     : tr("Running at the track's own tempo (tempo fader). Click to lock it again."));
  dusk::segFace(cv, p0, p1, sync, hv, "", 10.0f);
  const ImU32 fg = sync ? cv.c.hot : cv.c.textDim;
  const bool toDeck = static_cast<int>(std::lround(param(a, t, PSyncTo))) == SyncDeck;
  const char* s2 = !sync ? tr("own tempo") : lv.following ? (d == 0 ? tr("to deck B") : tr("to deck A")) : toDeck ? tr("lead") : tr("project");
  padlock(cv.dl, cv.p(x + 16, y + h * 0.5f - 1), cv.d(15), fg, !sync);
  txt(cv, app().fontBold, 10.5f, x + 30, y + h * 0.5f - 15, sync ? cv.c.hot : cv.c.text, tr("SYNC"));
  ellip(cv, app().fontRegular, 9.5f, x + 30, y + h * 0.5f + 1, w - 34, cv.c.textDim, s2);
  if (clicked) pui::setParamValue(a, t, ks, sync ? 0.0 : 1.0, false);
}

// The four mode switches (key lock, vinyl, slip, quantize) with their LEDs.
void modeToggle(const Canvas& cv, App& a, const PluginTarget& t, int d, int which, float x, float y, float w, float h) {
  static const int kParam[4] = {DKeyLock, DVinyl, DSlip, DQuantize};
  static const char* const kLabel[4] = {i18n::N_("KEY LOCK"), i18n::N_("VINYL"), i18n::N_("SLIP"), i18n::N_("QUANT")};
  static const char* const kHint[4] = {
      i18n::N_("Keep the track's pitch when its tempo changes (off while you scratch)"),
      i18n::N_("On: touching the jog wheel's top grabs the record. Off: it nudges the tempo, like a CD player."),
      i18n::N_("The track keeps running underneath while you scratch, loop or reverse; let go and it carries on in time."),
      i18n::N_("Quantize: cues, loops and jumps land on the beat")};
  dusk::togglePill(a, t, cv, deckParam(d, kParam[which]), x, y, w, h, tr(kLabel[which]), true);
  if (ImGui::IsItemHovered()) ui::Tooltip(tr(kHint[which]));
}

void deckKnob(const Canvas& cv, App& a, const PluginTarget& t, int d, int which, float cx, float y, float diam, float cell) {
  static const int kParam[4] = {DStartTime, DStopTime, DFeel, DJog};
  static const char* const kLabel[4] = {C_("start position", "Start"), i18n::N_("Brake"), i18n::N_("Hand"), i18n::N_("Jog")};
  dusk::knob(a, t, cv, deckParam(d, kParam[which]), cx, y, diam, tr(kLabel[which]), cell);
}
// knob cell height for a diameter (cap, label, value)
constexpr float knobH(float diam) { return diam + 29.0f; }

void cueButton(const Canvas& cv, App& a, const PluginTarget& t, int d, float cx, float cy, float r, const LiveView& lv) {
  roundButton(a, t, d, d == 0 ? "##pcue0" : "##pcue1", cv.p(cx, cy), cv.d(r), tr("CUE"), CtlCue, lv.cueLit, cueColor(),
              i18n::N_("Stopped: set the cue here, or hold to preview from it. Playing: back to the cue."));
}
void playButton(const Canvas& cv, App& a, const PluginTarget& t, int d, float cx, float cy, float r, const LiveView& lv) {
  roundButton(a, t, d, d == 0 ? "##pplay0" : "##pplay1", cv.p(cx, cy), cv.d(r), tr("PLAY"), CtlPlay, lv.playing, theme::content(0x7FD45B),
              i18n::N_("Start or stop the motor (the record spins up and brakes like a turntable)"));
}

// ---- the loop row (screen coordinates: its cells are the pads' columns)
// Loop size stepper (halve, size, double) in [p0, p1]; the buttons are as wide as the row is high.
void loopStepper(const Canvas& cv, App& a, const PluginTarget& t, int d, ImVec2 p0, ImVec2 p1, const LiveView& lv) {
  const int kl = deckParam(d, DLoopSize);
  const int size = static_cast<int>(std::lround(param(a, t, kl)));
  const float h = p1.y - p0.y, g = std::round(cv.d(6));
  const float sb = std::round(std::min(h, (p1.x - p0.x - 2 * g) * 0.3f));
  if (fbtnS(cv, "##phalfl", p0, ImVec2(p0.x + sb, p1.y), "", false, i18n::N_("Halve the loop size (and a running loop)"),
            static_cast<int>(ui::Icon::ChevronLeft))) {
    if (lv.loopOn) press(a, t, d, CtlLoopHalve, true);
    pui::setParamValue(a, t, kl, std::max(0, size - 1), false);
  }
  const ImVec2 f0(p0.x + sb + g, p0.y), f1(p1.x - sb - g, p1.y);
  cv.dl->AddRectFilled(f0, f1, cv.c.fieldBg, cv.d(3.0f));
  cv.dl->AddRect(f0, f1, lv.loopOn ? cv.c.onBorder : cv.c.fieldBorder, cv.d(3.0f));
  ImGui::SetCursorScreenPos(f0);
  ImGui::InvisibleButton("##plsz", ImVec2(std::max(1.0f, f1.x - f0.x), f1.y - f0.y));
  pui::describeParamItem(t.pid(kl));  // K-475
  {
    const ParamId pid = t.pid(kl);
    if (auto desc = describeParam(a.doc.song(), pid)) pui::paramMenuItem(a, pid, *desc);
  }
  if (ImGui::IsItemHovered()) ui::Tooltip(tr("Loop size in beats (also the beat jump size)"));
  textC(cv.dl, app().fontMonoBold, cv.font(11.0f), ImVec2((f0.x + f1.x) * 0.5f, (f0.y + f1.y) * 0.5f), lv.loopOn ? cv.c.hot : cv.c.textHi, loopLabel(size));
  if (fbtnS(cv, "##pdoublel", ImVec2(p1.x - sb, p0.y), p1, "", false, i18n::N_("Double the loop size (and a running loop)"),
            static_cast<int>(ui::Icon::Chevron))) {
    if (lv.loopOn) press(a, t, d, CtlLoopDouble, true);
    pui::setParamValue(a, t, kl, std::min(kLoopSizes - 1, size + 1), false);
  }
}

enum LoopCell { CellStep, CellIn, CellOut, CellInOut, CellAuto, CellJumps };

void loopCell(const Canvas& cv, App& a, const PluginTarget& t, int d, LoopCell k, ImVec2 p0, ImVec2 p1, const LiveView& lv) {
  const float g = std::round(cv.d(6));
  float h0 = 0, h1 = 0, h2 = 0, h3 = 0;  // halves
  gridCell(p0.x, p1.x, 2, g, 0, h0, h1);
  gridCell(p0.x, p1.x, 2, g, 1, h2, h3);
  auto in = [&](ImVec2 q0, ImVec2 q1) {
    if (fbtnS(cv, "##pin", q0, q1, i18n::N_("IN"), false, i18n::N_("Loop in: mark the start here"))) press(a, t, d, CtlLoopIn, true);
  };
  auto out = [&](ImVec2 q0, ImVec2 q1) {
    if (fbtnS(cv, "##pout", q0, q1, i18n::N_("OUT"), false, i18n::N_("Loop out: loop from the in point to here (again: exit)")))
      press(a, t, d, CtlLoopOut, true);
  };
  switch (k) {
    case CellStep: loopStepper(cv, a, t, d, p0, p1, lv); break;
    case CellIn: in(p0, p1); break;
    case CellOut: out(p0, p1); break;
    case CellInOut:
      in(p0, ImVec2(h1, p1.y));
      out(ImVec2(h2, p0.y), p1);
      break;
    case CellAuto:
      if (fbtnS(cv, "##pauto", p0, p1, "", lv.loopOn, i18n::N_("Loop the next beats (the size beside it); again to exit"),
                static_cast<int>(ui::Icon::LoopArrows)))
        press(a, t, d, CtlLoopAuto, true);
      break;
    case CellJumps:
      if (fbtnS(cv, "##pjb", p0, ImVec2(h1, p1.y), "", false, i18n::N_("Jump back by the loop size"), static_cast<int>(ui::Icon::Rewind)))
        press(a, t, d, CtlJumpBack, true);
      if (fbtnS(cv, "##pjf", ImVec2(h2, p0.y), p1, "", false, i18n::N_("Jump ahead by the loop size"), static_cast<int>(ui::Icon::FastForward)))
        press(a, t, d, CtlJumpFwd, true);
      break;
  }
}

// The cells of a loop row on four columns over [x0, x1] (design units), the pads' grid.
void loopCells(const Canvas& cv, App& a, const PluginTarget& t, int d, float x0, float x1, float y, float h, const LoopCell (&cells)[4],
               const LiveView& lv) {
  const float X0 = cv.p(x0, 0).x, X1 = cv.p(x1, 0).x, Y0 = std::round(cv.p(0, y).y), Y1 = std::round(cv.p(0, y + h).y);
  for (int k = 0; k < 4; ++k) {
    float c0 = 0, c1 = 0;
    gridCell(X0, X1, 4, std::round(cv.d(6)), k, c0, c1);
    loopCell(cv, a, t, d, cells[k], ImVec2(c0, Y0), ImVec2(c1, Y1), lv);
  }
}

void padsAt(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, int d, float x0, float y0, float x1, float y1, const LiveView& lv) {
  const ImVec2 p0 = cv.p(x0, y0), p1 = cv.p(x1, y1);
  drawPads(a, t, e, d, ImVec2(p0.x, std::round(p0.y)), ImVec2(p1.x, std::round(p1.y)), lv, std::round(cv.d(6)));
}

// ================================================================ the mixer
float dbOfLevel(float level) { return level > 1e-6f ? 20.0f * std::log10(level) : -90.0f; }

const ParamDesc* pdesc(int k) {
  const PluginInfo* info = findPlugin(kType);
  return info && k < static_cast<int>(info->params.size()) ? &info->params[static_cast<size_t>(k)] : nullptr;
}

// A bare dial (no label or value under it), centred on (cx, cy).
void dialC(const Canvas& cv, App& a, const PluginTarget& t, int k, float cx, float cy, float diam, ImU32 col = 0) {
  dusk::knob(a, t, cv, k, cx, cy - diam * 0.5f, diam, "", diam, col, false, [](double) { return std::string(); });
}

// EQ kill: drops the band out, a second click brings it back.
void killBtn(const Canvas& cv, App& a, const PluginTarget& t, int k, float x, float y, float w, float h) {
  const bool killed = param(a, t, k) <= kEqKillDb + 0.01;
  char id[16];
  std::snprintf(id, sizeof id, "##pk%d", k);
  if (fbtn(cv, id, x, y, w, h, i18n::N_("KILL"), killed, i18n::N_("Kill the band (click again to bring it back)"), -1, 9.0f))
    pui::setParamValue(a, t, k, killed ? 0.0 : kEqKillDb, false);
}

// A channel fader: slot, ruler, cap (drag, wheel, double-click resets like any slider).
void vFader(const Canvas& cv, App& a, const PluginTarget& t, int k, float cx, float y0, float y1, ImU32 tint) {
  const ParamDesc* d = pdesc(k);
  if (!d) return;
  const float t0 = y0 + 9, t1 = y1 - 9, len = t1 - t0;
  for (int i = 0; i <= 10; ++i) {
    const float y = std::round(t0 + len * static_cast<float>(i) / 10.0f);
    const float wv = i % 5 == 0 ? 6.0f : 3.0f;
    cv.dl->AddLine(cv.p(cx - 10 - wv, y), cv.p(cx - 10, y), i % 5 == 0 ? cv.c.textDim : cv.c.gridLine, 1);
  }
  cv.dl->AddRectFilled(cv.p(cx - 2.5f, t0 - 3), cv.p(cx + 2.5f, t1 + 3), cv.c.fieldBg, cv.d(2.5f));
  cv.dl->AddRect(cv.p(cx - 2.5f, t0 - 3), cv.p(cx + 2.5f, t1 + 3), cv.c.fieldBorder, cv.d(2.5f));
  double v = param(a, t, k);
  ImGui::SetCursorScreenPos(cv.p(cx - 15, t0 - 9));
  char id[16];
  std::snprintf(id, sizeof id, "##pfd%d", k);
  ImGui::InvisibleButton(id, cv.sz(30, len + 18));
  const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
  pui::paramMenuItem(a, t.pid(k), *d);
  pui::dragParamTrack(a, t.pid(k), *d, v, cv.p(0, t0).y, cv.d(len), false);
  const float yv = t1 - static_cast<float>(d->toNormalized(v)) * len;
  if (t1 - yv > 1) cv.dl->AddRectFilled(cv.p(cx - 1.5f, yv), cv.p(cx + 1.5f, t1), theme::withAlpha(tint, 0.85f), 1);
  const ImVec2 q0 = cv.p(cx - 13, yv - 8), q1 = cv.p(cx + 13, yv + 8);
  dusk::vgradRect(cv.dl, q0, q1, ac || hv ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, cv.d(3.0f));
  cv.dl->AddRect(q0, q1, ac ? cv.c.onBorder : cv.c.raisedBorder, cv.d(3.0f));
  cv.dl->AddLine(cv.p(cx - 9, yv), cv.p(cx + 9, yv), cv.c.textHi, cv.d(2.0f));
}

// The crossfader: A left, B right.
void xFader(const Canvas& cv, App& a, const PluginTarget& t, float x0, float x1, float cy) {
  const ParamDesc* d = pdesc(PXfader);
  if (!d) return;
  const float tx0 = x0 + 20, tx1 = x1 - 20;
  cenTxt(cv, app().fontBold, 10.5f, x0 + 6, cy, deckColor(0), "A");
  cenTxt(cv, app().fontBold, 10.5f, x1 - 6, cy, deckColor(1), "B");
  for (int i = 0; i <= 8; ++i) {
    const float x = std::round(tx0 + (tx1 - tx0) * static_cast<float>(i) / 8.0f);
    cv.dl->AddLine(cv.p(x, cy - 12), cv.p(x, cy - (i % 4 == 0 ? 7.0f : 9.0f)), i == 4 ? cv.c.textDim : cv.c.gridLine, 1);
  }
  cv.dl->AddRectFilled(cv.p(tx0 - 3, cy - 2.5f), cv.p(tx1 + 3, cy + 2.5f), cv.c.fieldBg, cv.d(2.5f));
  cv.dl->AddRect(cv.p(tx0 - 3, cy - 2.5f), cv.p(tx1 + 3, cy + 2.5f), cv.c.fieldBorder, cv.d(2.5f));
  double v = param(a, t, PXfader);
  ImGui::SetCursorScreenPos(cv.p(tx0 - 11, cy - 12));
  traceRect("xfader", cv.p(tx0, cy - 13), cv.p(tx1, cy + 13));
  ImGui::InvisibleButton("##pxf", cv.sz(tx1 - tx0 + 22, 24));
  const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
  pui::paramMenuItem(a, t.pid(PXfader), *d);
  pui::dragParamTrack(a, t.pid(PXfader), *d, v, cv.p(tx0, 0).x, cv.d(tx1 - tx0), true);
  const float xv = tx0 + static_cast<float>(d->toNormalized(v)) * (tx1 - tx0);
  const ImVec2 q0 = cv.p(xv - 8, cy - 11), q1 = cv.p(xv + 8, cy + 11);
  dusk::vgradRect(cv.dl, q0, q1, ac || hv ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, cv.d(3.0f));
  cv.dl->AddRect(q0, q1, ac ? cv.c.onBorder : cv.c.raisedBorder, cv.d(3.0f));
  cv.dl->AddLine(cv.p(xv, cy - 7), cv.p(xv, cy + 7), cv.c.textHi, cv.d(2.0f));
}

void assignSeg(const Canvas& cv, App& a, const PluginTarget& t, int d, float x, float y, float w, float h) {
  static const char* const kAssign[3] = {i18n::N_("THRU"), "A", "B"};
  pseg(a, t, cv, deckParam(d, DXfSide), x, y, w, h, kAssign, 3, 9.5f);
}

// Knob columns of the EQ grid: [kill A][knob A]  LABEL  [knob B][kill B] (one channel: LABEL [knob] [kill]).
constexpr float kKillW = 36, kKillH = 18;
float eqColA(float x0, float diam, bool two) { return two ? x0 + kKillW + 8 + diam * 0.5f + 4 : x0 + 52 + diam * 0.5f; }
float eqColB(float x1, float diam) { return x1 - kKillW - 8 - diam * 0.5f - 4; }

// TRIM, HI / MID / LOW with KILL, FILTER, RES. Returns the bottom.
float eqGrid(const Canvas& cv, App& a, const PluginTarget& t, float x0, float x1, float y, float rowH, float diam, bool two) {
  struct Row {
    const char* label;
    int param;
    bool kill;
  };
  static const Row kRows[6] = {{i18n::N_("TRIM"), DTrim, false},   {i18n::N_("HI"), DEqHigh, true},       {i18n::N_("MID"), DEqMid, true},
                               {i18n::N_("LOW"), DEqLow, true},    {i18n::N_("FILTER"), DFilter, false}, {i18n::N_("RES"), DFilterRes, false}};
  const float cx = std::round((x0 + x1) * 0.5f);
  const float ax = eqColA(x0, diam, two), bx = eqColB(x1, diam);
  for (int i = 0; i < 6; ++i) {
    const Row& rw = kRows[i];
    const float ry = y + static_cast<float>(i) * rowH, cy = ry + rowH * 0.5f;
    if (i == 1 || i == 4) cv.dl->AddLine(cv.p(x0, ry), cv.p(x1, ry), cv.c.gridSub);
    if (two) cenTxt(cv, app().fontMono, 9.5f, cx, cy, cv.c.textDim, tr(rw.label));
    else rowTxt(cv, app().fontMono, 9.5f, x0, ry, rowH, cv.c.textDim, tr(rw.label));
    dialC(cv, a, t, deckParam(0, rw.param), ax, cy, diam, two ? deckColor(0) : 0);
    if (two) dialC(cv, a, t, deckParam(1, rw.param), bx, cy, diam, deckColor(1));
    if (rw.kill) {
      if (two) {
        killBtn(cv, a, t, deckParam(0, rw.param), x0, cy - kKillH * 0.5f, kKillW, kKillH);
        killBtn(cv, a, t, deckParam(1, rw.param), x1 - kKillW, cy - kKillH * 0.5f, kKillW, kKillH);
      } else {
        killBtn(cv, a, t, deckParam(0, rw.param), x1 - kKillW, cy - kKillH * 0.5f, kKillW, kKillH);
      }
    }
  }
  return y + 6 * rowH;
}

// Curve value bar, CUT, REV.
void curveRow(const Canvas& cv, App& a, const PluginTarget& t, float x, float y, float w, float h) {
  const float bw = 44, g = 6;
  dusk::valueBar(a, t, cv, PXfCurve, x, y, w - 2 * bw - 2 * g, h, tr("Curve"));
  dusk::togglePill(a, t, cv, PXfCut, x + w - 2 * bw - g, y, bw, h, tr("CUT"), false);
  if (ImGui::IsItemHovered()) ui::Tooltip(tr("Cut: the crossfader opens the other side at once, whatever the curve (scratching)"));
  dusk::togglePill(a, t, cv, PXfReverse, x + w - bw, y, bw, h, tr("REV"), false);
  if (ImGui::IsItemHovered()) ui::Tooltip(tr("Reverse the crossfader (B left, A right)"));
}

// The two-channel mixer, bottom-up from the decks' rows: Sync to / Faders on the loop row, the
// crossfader settings ending on the pads' bottom edge, the crossfader, the assign switches, then
// the faders with their meters and the master between the EQ grid and them.
void mixer(const Canvas& cv, App& a, const PluginTarget& t, float x, float y, float w, float h, float loopY, float padsBottom, const LiveView* lv,
           const MixView& mv) {
  dusk::card(cv, x, y, w, h);
  dusk::cardTitle(cv, x + 12, y + 10, tr("Mixer"), true, false);
  const float x0 = x + 12, x1 = x + w - 12, cx = std::round((x0 + x1) * 0.5f), dia = 22;
  const float gridEnd = eqGrid(cv, a, t, x0, x1, y + 34, 24, dia, true);
  const float fa = eqColA(x0, dia, true), fb = eqColB(x1, dia);
  const float hw = (x1 - x0 - 6) * 0.5f;  // the two halves of a row
  // bottom rows
  dusk::comboField(a, t, cv, PSyncTo, x0, loopY, hw, 28, tr("Sync"));
  dusk::comboField(a, t, cv, PFaderCurve, x0 + hw + 6, loopY, hw, 28, tr("Faders"));
  const float curveY = padsBottom - 28;
  curveRow(cv, a, t, x0, curveY, x1 - x0, 28);
  const float xfY = curveY - 6 - 26;
  xFader(cv, a, t, x0, x1, xfY + 13);
  const float asY = xfY - 6 - 20;
  assignSeg(cv, a, t, 0, x0, asY, hw, 20);
  assignSeg(cv, a, t, 1, x0 + hw + 6, asY, hw, 20);
  // faders, pre-fader meters, master
  const float fz0 = gridEnd + 6, fz1 = asY - 6, fh = fz1 - fz0;
  cv.dl->AddLine(cv.p(x0, fz0 - 3), cv.p(x1, fz0 - 3), cv.c.gridSub);
  vFader(cv, a, t, deckParam(0, DVolume), fa, fz0, fz1, deckColor(0));
  dusk::meterBar(cv, fa + 20, fz0 + 6, 6, fh - 12, dbOfLevel(lv[0].pre), false, 48.0f);
  vFader(cv, a, t, deckParam(1, DVolume), fb, fz0, fz1, deckColor(1));
  dusk::meterBar(cv, fb - 26, fz0 + 6, 6, fh - 12, dbOfLevel(lv[1].pre), false, 48.0f);
  const float mh = fh - 12 - 50;
  dusk::meterBar(cv, cx - 8, fz0 + 6, 6, mh, dbOfLevel(mv.masterL), false, 48.0f);
  dusk::meterBar(cv, cx + 2, fz0 + 6, 6, mh, dbOfLevel(mv.masterR), false, 48.0f);
  dialC(cv, a, t, PMaster, cx, fz1 - 31, 22);
  cenTxt(cv, app().fontMono, 9.0f, cx, fz1 - 9, cv.c.textFaint, tr("MASTER"));
}

// One deck's channel strip (one-deck layout): EQ rows, fader with its meter, the master, the fader curve on the loop row.
void strip(const Canvas& cv, App& a, const PluginTarget& t, float x, float y, float w, float h, float loopY, const LiveView* lv, const MixView& mv) {
  dusk::card(cv, x, y, w, h);
  dusk::cardTitle(cv, x + 12, y + 10, tr("Channel"), true, false);
  const float x0 = x + 12, x1 = x + w - 12, dia = 22;
  float yy = eqGrid(cv, a, t, x0, x1, y + 34, 26, dia, false) + 6;
  cv.dl->AddLine(cv.p(x0, yy - 3), cv.p(x1, yy - 3), cv.c.gridSub);
  const float yb = loopY - 10;
  const float fa = eqColA(x0, dia, false);
  vFader(cv, a, t, deckParam(0, DVolume), fa, yy, yb, deckColor(0));
  dusk::meterBar(cv, fa + 20, yy + 6, 6, yb - yy - 12, dbOfLevel(lv[0].pre), false, 48.0f);
  const float mx = x1 - kKillW * 0.5f;  // under the kills' column
  dusk::meterBar(cv, mx - 8, yy + 6, 6, yb - yy - 12 - 50, dbOfLevel(mv.masterL), false, 48.0f);
  dusk::meterBar(cv, mx + 2, yy + 6, 6, yb - yy - 12 - 50, dbOfLevel(mv.masterR), false, 48.0f);
  dialC(cv, a, t, PMaster, mx, yb - 31, 22);
  cenTxt(cv, app().fontMono, 9.0f, mx, yb - 9, cv.c.textFaint, tr("MASTER"));
  dusk::comboField(a, t, cv, PFaderCurve, x0, loopY, x1 - x0, 28, tr("Faders"));
}

// ================================================================ the waveforms
// Design heights: two decks 252 (172 squeezed), one deck 130 (92).
float wavesH(bool two, float f) { return std::round(two ? 252 + (172 - 252) * f : 130 + (92 - 130) * f); }
constexpr float kOvH = 22, kLaneGap = 4, kPhaseH = 16;

struct Lanes {
  float a0 = 0, a1 = 0, b0 = 0, b1 = 0;  // each deck's lane (overview + waveform), design y
};

// The waveform card: A's overview and waveform, the phase meter, B's waveform and overview.
Lanes wavesCard(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, float h, const LiveView* lv, bool two) {
  dusk::card(cv, x, y, w, h);
  const float ix = x + 8, iw = w - 16;
  float yy = y + 8;
  const float waveH = two ? (h - 16 - 2 * kOvH - kPhaseH - 4 * kLaneGap) * 0.5f : h - 16 - kOvH - kLaneGap;
  Lanes ln;
  auto lane = [&](int d, bool overviewFirst) {
    const float l0 = yy;
    if (!deckReady(e, d)) {
      drawEmptyLane(a, t, e, d, cv.p(ix, yy), cv.p(ix + iw, yy + kOvH + kLaneGap + waveH));
      yy += kOvH + kLaneGap + waveH;
    } else if (overviewFirst) {
      drawOverview(a, t, e, d, cv.p(ix, yy), cv.p(ix + iw, yy + kOvH), lv[d]);
      yy += kOvH + kLaneGap;
      drawWave(a, t, e, d, cv.p(ix, yy), cv.p(ix + iw, yy + waveH), lv[d]);
      yy += waveH;
    } else {
      drawWave(a, t, e, d, cv.p(ix, yy), cv.p(ix + iw, yy + waveH), lv[d]);
      yy += waveH + kLaneGap;
      drawOverview(a, t, e, d, cv.p(ix, yy), cv.p(ix + iw, yy + kOvH), lv[d]);
      yy += kOvH;
    }
    (d == 0 ? ln.a0 : ln.b0) = l0;
    (d == 0 ? ln.a1 : ln.b1) = yy;
  };
  lane(0, true);
  if (!two) return ln;
  yy += kLaneGap;
  drawPhase(a, e, cv.p(ix, yy), cv.p(ix + iw, yy + kPhaseH), lv);
  yy += kPhaseH + kLaneGap;
  lane(1, false);
  return ln;
}

// ================================================================ the decks
constexpr float kDeckH = 426, kOneDeckH = 360, kHeadH = 48, kBodyH = 220, kPerfH = 76, kLoopH = 28, kRowGap = 10;
constexpr float kPitchW = 40, kCtlW = 104, kKnobW = 60, kColGap = 10, kCueR = 26;
// The CUE / PLAY block (two CUE / PLAY buttons 8 apart) and the gap to the pads.
constexpr float kCueBlockW = 4 * kCueR + 8, kCueGap = 16;

struct DeckRows {
  float loopY = 0, padsBottom = 0;  // the rows the mixer meets
};

// Two-deck deck card: header / tempo, platter, sync and modes, motor dials / CUE, PLAY, pads / loops.
DeckRows deckCard(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, int d, float x, float y, float w, const LiveView& lv, bool mirror) {
  ImGui::PushID(d);
  dusk::card(cv, x, y, w, kDeckH);
  dusk::cardStripe(cv, x, y, w, deckColor(d));
  const float x0 = x + 12, x1 = x + w - 12;
  float yy = y + 12;
  deckHead(cv, a, t, e, d, x0, yy, x1 - x0, kHeadH, lv, mirror);
  yy += kHeadH + 5;
  cv.dl->AddLine(cv.p(x0, yy), cv.p(x1, yy), cv.c.gridSub);
  yy += 5;
  // body: [tempo] [platter] [sync and modes] [dials], mirrored on deck B
  const float P = (x1 - x0) - kPitchW - kCtlW - kKnobW - 3 * kColGap;
  float px, platX, cx, kx;
  if (!mirror) px = x0, platX = px + kPitchW + kColGap, cx = platX + P + kColGap, kx = cx + kCtlW + kColGap;
  else kx = x0, cx = kx + kKnobW + kColGap, platX = cx + kCtlW + kColGap, px = platX + P + kColGap;
  tempoFader(cv, a, t, d, px, yy, kPitchW, kBodyH, deckTrackBpm(e, d));
  jog(cv, a, t, e, d, platX + P * 0.5f, yy + kBodyH * 0.5f, std::min(P, kBodyH) * 0.5f - 9, lv);
  // SYNC (48) and the four modes (28) spread over the body with equal gaps
  syncButton(cv, a, t, d, cx, yy, kCtlW, 48, lv);
  const float tg = (kBodyH - 48 - 4 * 28) / 4;
  const dusk::OnOffBlock column(cx, kCtlW, {"KEY LOCK", "VINYL", "SLIP", "QUANT"});  // K-545: one pair width down the column
  for (int k = 0; k < 4; ++k) modeToggle(cv, a, t, d, k, cx, yy + 48 + tg + static_cast<float>(k) * (28 + tg), kCtlW, 28);
  // the dials, one column with equal steps over the body
  const float ks = (kBodyH - knobH(26)) / 3;
  for (int k = 0; k < 4; ++k) deckKnob(cv, a, t, d, k, kx + kKnobW * 0.5f, yy + static_cast<float>(k) * ks, 26, kKnobW);
  yy += kBodyH + kRowGap;
  // CUE / PLAY and the pads; the loop row under them on the same columns
  const float cueX0 = mirror ? x1 - kCueBlockW : x0;
  const float padX0 = mirror ? x0 : x0 + kCueBlockW + kCueGap, padX1 = mirror ? x1 - kCueBlockW - kCueGap : x1;
  cueButton(cv, a, t, d, cueX0 + kCueR, yy + kPerfH * 0.5f, kCueR, lv);
  playButton(cv, a, t, d, cueX0 + 3 * kCueR + 8, yy + kPerfH * 0.5f, kCueR, lv);
  padsAt(cv, a, t, e, d, padX0, yy, padX1, yy + kPerfH, lv);
  DeckRows rows;
  rows.padsBottom = yy + kPerfH;
  yy += kPerfH + kRowGap;
  rows.loopY = yy;
  {
    const ImVec2 s0 = cv.p(cueX0, yy), s1 = cv.p(cueX0 + kCueBlockW, yy + kLoopH);
    loopStepper(cv, a, t, d, ImVec2(std::round(s0.x), std::round(s0.y)), ImVec2(std::round(s1.x), std::round(s1.y)), lv);
  }
  static const LoopCell kCellsA[4] = {CellIn, CellOut, CellAuto, CellJumps};
  static const LoopCell kCellsB[4] = {CellJumps, CellIn, CellOut, CellAuto};
  loopCells(cv, a, t, d, padX0, padX1, yy, kLoopH, mirror ? kCellsB : kCellsA, lv);
  ImGui::PopID();
  return rows;
}

// One-deck card: header / [tempo, platter, sync and modes, dials] | [CUE above PLAY] [large pads, loop row].
float oneDeckCard(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, const LiveView& lv) {
  const int d = 0;
  ImGui::PushID(d);
  dusk::card(cv, x, y, w, kOneDeckH);
  dusk::cardStripe(cv, x, y, w, deckColor(d));
  const float x0 = x + 12, x1 = x + w - 12;
  float yy = y + 12;
  deckHead(cv, a, t, e, d, x0, yy, x1 - x0, kHeadH, lv, false);
  yy += kHeadH + 5;
  cv.dl->AddLine(cv.p(x0, yy), cv.p(x1, yy), cv.c.gridSub);
  yy += 5;
  const float bodyH = y + kOneDeckH - 12 - yy, P = 266;
  const float px = x0, platX = px + kPitchW + kColGap, cx = platX + P + kColGap, kx = cx + kCtlW + kColGap;
  tempoFader(cv, a, t, d, px, yy, kPitchW, bodyH, deckTrackBpm(e, d));
  jog(cv, a, t, e, d, platX + P * 0.5f, yy + bodyH * 0.5f, P * 0.5f - 9, lv);
  syncButton(cv, a, t, d, cx, yy, kCtlW, 48, lv);
  const float tg = (bodyH - 48 - 4 * 28) / 4;
  const dusk::OnOffBlock column(cx, kCtlW, {"KEY LOCK", "VINYL", "SLIP", "QUANT"});  // K-545: one pair width down the column
  for (int k = 0; k < 4; ++k) modeToggle(cv, a, t, d, k, cx, yy + 48 + tg + static_cast<float>(k) * (28 + tg), kCtlW, 28);
  const float ks = (bodyH - knobH(28)) / 3;
  for (int k = 0; k < 4; ++k) deckKnob(cv, a, t, d, k, kx + kKnobW * 0.5f, yy + static_cast<float>(k) * ks, 28, kKnobW);
  // right: CUE above PLAY over the body's height, the pads and the loop row under them
  const float rx = kx + kKnobW + 16, r = 28;
  divider(cv, rx - 8, yy, yy + bodyH);
  cueButton(cv, a, t, d, rx + r, yy + bodyH * 0.25f, r, lv);
  playButton(cv, a, t, d, rx + r, yy + bodyH * 0.75f, r, lv);
  const float padX0 = rx + 2 * r + kCueGap;
  const float loopY = yy + bodyH - kLoopH;
  padsAt(cv, a, t, e, d, padX0, yy, x1, loopY - kRowGap, lv);
  static const LoopCell kCells[4] = {CellStep, CellInOut, CellAuto, CellJumps};
  loopCells(cv, a, t, d, padX0, x1, loopY, kLoopH, kCells, lv);
  ImGui::PopID();
  return loopY;
}

// ================================================================ the controller picker
std::vector<std::string> midiIns(App& a) { return a.midi ? a.midi->inputs : std::vector<std::string>{}; }

void setupInit(App& a, Ed& e) {
  if (e.setupInit) return;
  const auto& prof = profiles();
  e.setupInit = true;
  e.setupProfile = 0;
  e.setupLayout = e.m.layout;
  e.setupSide = e.m.map.side == 1 ? 1 : 0;
  e.setupDevice = e.m.map.device;
  for (size_t i = 0; i < prof.size(); ++i)
    if (e.m.map.profile == prof[i].id) e.setupProfile = static_cast<int>(i);
  if (e.m.map.profile.empty())  // first time: a connected controller picks its profile
    for (const auto& in : midiIns(a))
      if (const std::string id = profileForDevice(in); !id.empty()) {
        for (size_t i = 0; i < prof.size(); ++i)
          if (id == prof[i].id) e.setupProfile = static_cast<int>(i);
        e.setupDevice = in;
        break;
      }
}

void answerNone(App& a, const PluginTarget& t, Ed& e) {
  Model m = e.m;
  m.asked = true;
  m.map = Mapping{};
  m.layout = e.setupLayout;
  commit(a, t, e, m, i18n::N_("Setup without a controller"));
  e.setup = false;
}
void answerUse(App& a, const PluginTarget& t, Ed& e) {
  const auto& prof = profiles();
  const Profile& pick = prof[static_cast<size_t>(gl::clampSafe(e.setupProfile, 0, static_cast<int>(prof.size()) - 1))];
  Model m = e.m;
  m.asked = true;
  m.layout = e.setupLayout;
  m.map = profileMapping(pick.id, e.setupLayout == LayoutOne && pick.sides ? e.setupSide : kSideBoth);
  m.map.device = e.setupDevice;
  commit(a, t, e, m, i18n::N_("Setup controller"));
  e.setup = false;
  if (std::string(pick.id) == "generic") e.drawer = true;  // learn the controls next
}

// The MIDI input field (a combo).
void midiField(const Canvas& cv, App& a, Ed& e, float x, float y, float w, float h) {
  const auto inputs = midiIns(a);
  const std::string preview = e.setupDevice.empty() ? tr("Any device") : e.setupDevice;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("##pdevb", ImVec2(p1.x - p0.x, p1.y - p0.y)) && a.midi) ImGui::OpenPopup("##pdevpop");
  a11yName(a11y::Role::ComboBox, tr("MIDI input"), 0, preview);  // K-475 A8c
  const bool hv = ImGui::IsItemHovered();
  if (hv) ui::Tooltip(tr("The MIDI input the controller is on"));
  cv.dl->AddRectFilled(p0, p1, hv ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, cv.d(3.0f));
  cv.dl->AddRect(p0, p1, hv ? cv.c.onBorder : cv.c.fieldBorder, cv.d(3.0f));
  ImGui::PushFont(nullptr, cv.font(10.5f));
  const float ty = (theme::textTop(ImGui::GetFont(), cv.font(10.5f), p0.y, p1.y - p0.y) - cv.o.y) / cv.s;
  ellip(cv, ImGui::GetFont(), 10.5f, x + 9, ty, w - 30, a.midi ? cv.c.text : cv.c.textFaint, a.midi ? preview.c_str() : tr("The host's MIDI input"));
  ImGui::PopFont();
  dusk::chevronDown(cv.dl, cv.p(x + w - 11, y + h * 0.5f), cv.d(3.2f), cv.c.textDim);
  if (ImGui::BeginPopup("##pdevpop")) {
    if (ImGui::Selectable(tr("Any device"), e.setupDevice.empty())) e.setupDevice.clear();
    for (const auto& in : inputs)
      if (ImGui::Selectable(in.c_str(), e.setupDevice == in)) e.setupDevice = in;
    ImGui::EndPopup();
  }
}

// A small drawing of a controller: two jogs and a mixer (one jog and a strip for one deck).
void controllerPicture(const Canvas& cv, float cx, float cy, float s, bool two) {
  ImDrawList* dl = cv.dl;
  const float bw = (two ? 150.0f : 96.0f) * s, bh = 60.0f * s;
  const ImVec2 b0 = cv.p(cx - bw * 0.5f, cy - bh * 0.5f), b1 = cv.p(cx + bw * 0.5f, cy + bh * 0.5f);
  dusk::vgradRect(dl, b0, b1, cv.c.raisedTop, cv.c.raisedBot, cv.d(6 * s));
  dl->AddRect(b0, b1, cv.c.raisedBorder, cv.d(6 * s));
  auto jogAt = [&](float jx, int d) {
    const ImVec2 c = cv.p(jx, cy);
    skin::gradientCircle(dl, c, cv.d(21 * s), cv.c.knobCapTop, cv.c.knobCapBot);
    dl->AddCircle(c, cv.d(21 * s), cv.c.cardBorder, 40, 1.0f);
    dl->AddCircleFilled(c, cv.d(16 * s), cv.c.wellBg, 40);
    for (int k = 0; k < 2; ++k) dl->AddCircle(c, cv.d((9.0f + static_cast<float>(k) * 3.5f) * s), cv.c.gridLine, 40, 1.0f);
    dl->AddCircleFilled(c, cv.d(6 * s), deckColor(d), 24);
  };
  if (two) {
    jogAt(cx - 46 * s, 0);
    jogAt(cx + 46 * s, 1);
    const ImVec2 m0 = cv.p(cx - 13 * s, cy - 22 * s), m1 = cv.p(cx + 13 * s, cy + 22 * s);
    dl->AddRectFilled(m0, m1, cv.c.fieldBg, cv.d(3 * s));
    dl->AddRect(m0, m1, cv.c.fieldBorder, cv.d(3 * s));
    for (int k = 0; k < 2; ++k) {
      const float kx = static_cast<float>(k) * 11 * s;
      dl->AddRectFilled(cv.p(cx - 8 * s + kx, cy - 6 * s), cv.p(cx - 3 * s + kx, cy + 4 * s), cv.c.textFaint, 1);
    }
    dl->AddRectFilled(cv.p(cx - 8 * s, cy + 12 * s), cv.p(cx + 8 * s, cy + 15 * s), cv.c.textDim, 1);
  } else {
    jogAt(cx - 16 * s, 0);
    const ImVec2 m0 = cv.p(cx + 14 * s, cy - 22 * s), m1 = cv.p(cx + 36 * s, cy + 22 * s);
    dl->AddRectFilled(m0, m1, cv.c.fieldBg, cv.d(3 * s));
    dl->AddRect(m0, m1, cv.c.fieldBorder, cv.d(3 * s));
    dl->AddRectFilled(cv.p(cx + 22 * s, cy - 8 * s), cv.p(cx + 28 * s, cy + 4 * s), cv.c.textFaint, 1);
  }
}

const char* profileTitle(const Profile& p) { return std::string(p.id) == "generic" ? tr("Another controller") : p.name; }

// The question in the middle: picture, title, four cards, layout and input on one row, the answers.
void picker(const Canvas& cv, App& a, const PluginTarget& t, Ed& e, float x, float y, float w, float h) {
  setupInit(a, e);
  const auto& prof = profiles();
  const int n = static_cast<int>(prof.size());
  dusk::card(cv, x, y, w, h);
  const float cx = x + w * 0.5f;
  const float gap = 12, cardH = 92, cardW = std::min(220.0f, std::floor((w - 48 - static_cast<float>(n - 1) * gap) / static_cast<float>(n)));
  const float rowW = static_cast<float>(n) * cardW + static_cast<float>(n - 1) * gap;
  const float contentH = 70 + 34 + 26 + cardH + 28 + 28 + 28 + 36 + 30;
  float yy = std::round(y + (h - contentH) * 0.45f);
  controllerPicture(cv, cx, yy + 28, 1.15f, e.setupLayout != LayoutOne);
  yy += 70;
  cenTxt(cv, app().fontBold, 18.0f, cx, yy + 10, cv.c.textHi, tr("Use a DJ controller?"));
  yy += 34;
  cenTxt(cv, app().fontRegular, 11.0f, cx, yy + 7, cv.c.textDim,
         tr("Pick your controller: both of its decks and its mixer are mapped. Every control can be remapped later."));
  yy += 26;
  const float rx = std::round(cx - rowW * 0.5f);
  float xx = rx;
  for (int i = 0; i < n; ++i) {
    const Profile& p = prof[static_cast<size_t>(i)];
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(cv.p(xx, yy));
    const bool cardHit = ImGui::InvisibleButton("##card", cv.sz(cardW, cardH)); gsf::live::item(("profiles/profile[#option:" + std::to_string(i) + "]").c_str()); if (cardHit) e.setupProfile = i;
    const bool sel = e.setupProfile == i;
    a11yName(a11y::Role::Radio, profileTitle(p), sel ? a11y::state::Selected : 0, tr(p.note));  // K-475 A8c: a controller profile
    ImGui::PopID();
    dusk::card(cv, xx, yy, cardW, cardH, sel);
    if (sel) cv.dl->AddRect(cv.p(xx, yy), cv.p(xx + cardW, yy + cardH), cv.c.accent, cv.d(5.0f), 0, cv.d(2.0f));
    const bool generic = std::string(p.id) == "generic";
    ui::drawIcon(cv.dl, generic ? ui::Icon::CatMidi : ui::Icon::CatController, cv.p(xx + 22, yy + 20), cv.d(15), sel ? cv.c.accent : cv.c.textDim);
    ellip(cv, app().fontBold, 11.5f, xx + 36, yy + 12, cardW - 48, cv.c.textHi, profileTitle(p));
    cv.dl->AddText(app().fontRegular, cv.font(10.0f), cv.p(xx + 14, yy + 40), cv.c.textDim, tr(p.note), nullptr, cv.d(cardW - 28));
    xx += cardW + gap;
  }
  yy += cardH + 28;
  const Profile& pick = prof[static_cast<size_t>(gl::clampSafe(e.setupProfile, 0, n - 1))];
  // layout (one deck: which side plays it) | MIDI input, on the cards' outer edges
  cap(cv, rx, yy, 28, tr("LAYOUT"));
  static const char* const kLayouts[2] = {i18n::N_("Two decks"), i18n::N_("One deck")};
  int lay = e.setupLayout == LayoutOne ? 1 : 0;
  if (mseg(cv, "##slay", rx + 64, yy, 200, 28, kLayouts, 2, lay)) e.setupLayout = lay ? LayoutOne : LayoutTwo;
  static const char* const kSides[2] = {i18n::N_("Left"), i18n::N_("Right")};
  mseg(cv, "##sside", rx + 64 + 200 + 6, yy, 120, 28, kSides, 2, e.setupSide, nullptr, e.setupLayout == LayoutOne && pick.sides);
  const float mx = rx + 2 * (cardW + gap);  // the third card's left edge
  cap(cv, mx, yy, 28, tr("MIDI INPUT"));
  midiField(cv, a, e, mx + 86, yy, rx + rowW - mx - 86, 28);
  yy += 28 + 28;
  const float bw = 230, bh = 36;
  traceRect("none", cv.p(cx - bw - 8, yy), cv.p(cx - 8, yy + bh));
  traceRect("use", cv.p(cx + 8, yy), cv.p(cx + 8 + bw, yy + bh));
  if (fbtn(cv, "##pnone", cx - bw - 8, yy, bw, bh, i18n::N_("No controller"), false,
           i18n::N_("Play the decks with the mouse, the keys and automation. Map controls yourself any time."), -1, 10.5f))
    answerNone(a, t, e);
  if (primaryBtn(cv, "##puse", cx + 8, yy, bw, bh, i18n::N_("Use this controller"),
                 i18n::N_("Map the decks and the mixer to the controller's jog wheels, buttons, faders and pads")))
    answerUse(a, t, e);
  if (e.m.asked) {
    yy += bh + 10;
    ImGui::SetCursorScreenPos(cv.p(cx - 40, yy));
    if (ImGui::InvisibleButton("##pcancel", cv.sz(80, 20))) e.setup = false;
    a11yName(a11y::Role::Button, tr("Cancel"));  // K-475
    cenTxt(cv, app().fontRegular, 10.0f, cx, yy + 10, ImGui::IsItemHovered() ? cv.c.text : cv.c.textFaint, tr("Cancel"));
  }
}

}  // namespace

float consoleHeight(bool two, bool pickerShown, float squeeze) {
  if (two || pickerShown) return 64 + wavesH(true, squeeze) + 8 + kDeckH + 8;
  return 64 + wavesH(false, squeeze) + 8 + kOneDeckH + 8;
}

ConsoleRects drawConsole(App& a, const PluginTarget& t, Ed& e, float width, float avail, const LiveView* lv, const MixView& mv) {
  const bool two = e.m.twoDecks();
  const bool pick = e.setup;
  // J-158: in a short window the waveforms give way (down to the most compact layout) before the
  // window has to scroll
  float f = 0;
  if (avail > 0) {
    const float s = width / kW;
    const float natural = consoleHeight(two, pick, 0) * s, compact = consoleHeight(two, pick, 1) * s;
    if (natural > compact) f = std::clamp((natural - avail) / (natural - compact), 0.0f, 1.0f);
  }
  const float H = consoleHeight(two, pick, f);
  ConsoleRects r;
  ImGui::PushID("##platconsole");
  const Canvas cv = dusk::begin(width, kW, H);
  topStrip(cv, a, t, e, lv);
  if (pick) {
    picker(cv, a, t, e, 8, 56, kW - 16, H - 64);
  } else if (two) {
    const float wh = wavesH(true, f);
    const Lanes ln = wavesCard(cv, a, t, e, 8, 56, kW - 16, wh, lv, true);
    const float dy = 64 + wh, deckW = 464, mixW = kW - 16 - 2 * deckW - 16;
    const DeckRows rows = deckCard(cv, a, t, e, 0, 8, dy, deckW, lv[0], false);
    deckCard(cv, a, t, e, 1, kW - 8 - deckW, dy, deckW, lv[1], true);
    mixer(cv, a, t, 8 + deckW + 8, dy, mixW, kDeckH, rows.loopY, rows.padsBottom, lv, mv);
    r.dropsA = r.dropsB = 2;
    r.dropA[0][0] = cv.p(8, ln.a0), r.dropA[0][1] = cv.p(kW - 8, ln.a1);
    r.dropA[1][0] = cv.p(8, dy), r.dropA[1][1] = cv.p(8 + deckW, dy + kDeckH);
    r.dropB[0][0] = cv.p(8, ln.b0), r.dropB[0][1] = cv.p(kW - 8, ln.b1);
    r.dropB[1][0] = cv.p(kW - 8 - deckW, dy), r.dropB[1][1] = cv.p(kW - 8, dy + kDeckH);
  } else {
    const float wh = wavesH(false, f);
    wavesCard(cv, a, t, e, 8, 56, kW - 16, wh, lv, false);
    const float dy = 64 + wh, stripW = 200, deckW = kW - 16 - stripW - 8;
    const float loopY = oneDeckCard(cv, a, t, e, 8, dy, deckW, lv[0]);
    strip(cv, a, t, 8 + deckW + 8, dy, stripW, kOneDeckH, loopY, lv, mv);
    r.dropsA = 2;
    r.dropA[0][0] = cv.p(8, 56), r.dropA[0][1] = cv.p(kW - 8, 56 + wh);
    r.dropA[1][0] = cv.p(8, dy), r.dropA[1][1] = cv.p(8 + deckW, dy + kOneDeckH);
  }
  dusk::end(cv);
  ImGui::PopID();
  r.p0 = cv.p(0, 0);
  r.p1 = cv.p(kW, H);
  return r;
}

}  // namespace gl::packs::platter::pv
