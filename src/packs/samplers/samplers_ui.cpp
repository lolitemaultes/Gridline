// Gridline — "samplers" pack: editors.
//   Multisampler:    toolbar · zone list | key×velocity zone map + keyboard ·
//                    tabs (sample with loop markers, zone, program, modulation)
//   Scratch Sampler: stage (sample card · move card: upright region axis, curve, mute lane, move
//                    tiles) and inspector (Keys · Timing · Sound)
#include "app/PluginUI.h"
#include "app/GsfLive.h"
#include <algorithm>
#include "../../core/PluginBrand.h"
#include "../../core/ThreadName.h"
#include <bitset>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include "../../core/I18n.h"
#include "../../core/SafeCast.h"
#include "../../core/SfzMap.h"
#include "../../app/App.h"
#include "../../app/InstrumentSkin.h"
#include "../../app/KeyGlide.h"
#include "../../app/PluginSkin.h"
#include "../../app/Theme.h"
#include "../../app/UrlImportUi.h"
#include "../../app/ExternalDragUi.h"
#include "../../core/ExternalDrop.h"
#include "../../app/DuskGridUi.h"
#include "../../app/PluginEditorsB2.h"
#include "../../app/Widgets.h"
#include "../../engine/RegionActivity.h"
#include "../../engine/Sample.h"
#include "../PacksUi.h"
#include "samplers.h"
#include "patchplayer.h"
#include "patchplayer_ui.h"
#include "../../core/Platform.h"
#include <complex>
#include <type_traits>
#include "sampler_dusk_ui.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::samplers {

using theme::pal;
namespace fs = std::filesystem;

namespace {

// ------------------------------------------------------------------ helpers
float val(const PluginState& s, int k, float d = 0) {
  audit::stateRead(k);  // J-92 binding audit
  return k >= 0 && static_cast<size_t>(k) < s.params.size() ? s.params[static_cast<size_t>(k)] : d;
}

std::string noteName(int n) {
  static const char* nm[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  n = std::clamp(n, 0, 127);
  return std::string(nm[n % 12]) + std::to_string(n / 12 - 1);
}
bool isBlack(int n) {
  int pc = ((n % 12) + 12) % 12;
  return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

ParamDesc pd(const char* n, const char* u, double mn, double mx, double d, bool log = false) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, log ? ParamScale::Log : ParamScale::Linear, {}};
}

uint64_t mergeKey(const PluginTarget& t, int field) { return (t.key() * 1315423911ull) ^ (0xA11CE000ull + static_cast<uint64_t>(field)); }

// Min/max waveform of frames [f0, f1) into a rect (horizontal).
void drawWave(ImDrawList* dl, const Sample* smp, int64_t f0, int64_t f1, ImVec2 p, ImVec2 sz, ImU32 col) {
  if (!smp || smp->frames() == 0 || f1 <= f0) return;
  float mid = p.y + sz.y * 0.5f;
  int w = std::max(1, static_cast<int>(sz.x));
  const int64_t n = static_cast<int64_t>(smp->frames());
  for (int x = 0; x < w; ++x) {
    int64_t a0 = f0 + (f1 - f0) * x / w, a1 = std::max(a0 + 1, f0 + (f1 - f0) * (x + 1) / w);
    float lo = 0, hi = 0;
    int64_t step = std::max<int64_t>(1, (a1 - a0) / 48);
    for (int64_t i = std::max<int64_t>(0, a0); i < a1 && i < n; i += step) {
      float v = (smp->left[static_cast<size_t>(i)] + smp->right[static_cast<size_t>(i)]) * 0.5f;
      lo = std::min(lo, v), hi = std::max(hi, v);
    }
    dl->AddLine(ImVec2(p.x + static_cast<float>(x), mid - hi * sz.y * 0.46f), ImVec2(p.x + static_cast<float>(x), mid - lo * sz.y * 0.46f + 1), col);
  }
}

void openDialog(App& a, const std::string& title, std::vector<std::string> exts, std::function<void(const std::string&)> ok) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = title;
  const char* h = gl::platform::homeEnv();
  a.fileDialog.dir = h ? h : ".";
  a.fileDialog.exts = std::move(exts);
  a.fileDialog.onOk = std::move(ok);
}
const std::vector<std::string> kAudioExts = {".wav", ".wave", ".flac", ".mp3"};

void preview(App& a, const PluginTarget& t, int key, float vel, bool on) {
  if (!t.isChannel()) return;
  if (on) a.engine.noteOn(t.owner, key, vel);
  else a.engine.noteOff(t.owner, key);
}

// =========================================================================
// Multisampler
// =========================================================================
struct MsEd {
  int sel = 0, tab = 0;
  float viewLo = 0, viewKeys = 128;
  int drag = 0, dragZone = -1, heldKey = -1, marker = -1;
  int kbKey = -1;  // the key the keyboard strip sounds (keyglide)
  Zone orig;
  ImVec2 start;
  bool autoMapOnAdd = true;
};
std::map<uint64_t, MsEd> gMs;

ZoneMap currentMap(const PluginState& st) { return parseZoneMap(st.data, static_cast<int>(val(st, MsFactorySet) + 0.5f)); }

void commitMap(App& a, const PluginTarget& t, const ZoneMap& m, const char* label, uint64_t merge = 0) {
  const PluginState* cur = t.state(a.doc.song());
  if (!cur) return;
  PluginState ns = *cur;
  ns.data = serializeZoneMap(m);
  if (ns.data != cur->data) setPluginState(a, t, ns, label, merge);
}

// Adds files (dropped or chosen), maps them, selects the first new zone. On an untouched instance
// (isUntouchedFactory) the first file takes the factory set's place: one step, one undo brings it back.
void addFiles(App& a, const PluginTarget& t, const std::vector<std::string>& files, bool replace, bool automap, int atKey = -1) {
  const PluginState* cur = t.state(a.doc.song());
  if (!cur || files.empty()) return;
  size_t first = 0, added = 0;
  std::vector<std::string> failed;
  const ZoneMap m = zoneMapAfterAdd(*cur, files, replace, automap, atKey, &first, &failed, &added);
  for (const auto& f : failed) a.notify("Cannot decode " + f, true);
  if (added == 0) return;
  gMs[t.key()].sel = static_cast<int>(first);
  commitMap(a, t, m, files.size() > 1 ? "add samples" : "add sample");
}

// Audio files of a drag (one file, or several from the system / the browser); empty for anything else.
std::vector<std::string> msDroppedAudio(const ImGuiPayload* pl) {
  std::vector<std::string> out;
  if (!pl) return out;
  if (pl->IsDataType("GL_FILES") || xdragui::ownsPayload(pl)) {
    for (const xdrop::Item& it : xdragui::items())
      if (!it.dir && !it.pending && !it.path.empty() && isAudioFile(it.path)) out.push_back(it.path);
    if (!out.empty()) return out;
  }
  if (pl->IsDataType("GL_FILE")) {
    std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
    if (isAudioFile(path)) out.push_back(path);
  }
  return out;
}

// Inside BeginDragDropTarget: takes a drop of one or more audio files as zones (atKey >= 0: on that key).
void msAcceptAudioDrop(App& a, const PluginTarget& t, bool automap, int atKey) {
  const ImGuiPayload* cur = ImGui::GetDragDropPayload();
  if (!cur || !(cur->IsDataType("GL_FILE") || cur->IsDataType("GL_FILES"))) return;
  const std::vector<std::string> files = msDroppedAudio(cur);
  if (files.empty()) return;
  if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(cur->DataType)) {
    if (pl->IsDataType("GL_FILES") || xdragui::ownsPayload(pl)) xdragui::markConsumed();
    addFiles(a, t, files, false, automap, atKey);
  }
}

void zoneMenu(App& a, const PluginTarget& t, ZoneMap& m, MsEd& ed, int i) {
  if (i < 0 || i >= static_cast<int>(m.zones.size())) return;
  if (ImGui::MenuItem(i18n::tr("Duplicate zone"))) {
    Zone z = m.zones[static_cast<size_t>(i)];
    m.zones.insert(m.zones.begin() + i + 1, z);
    ed.sel = i + 1;
    commitMap(a, t, m, "duplicate zone");
  }
  if (ImGui::MenuItem(i18n::tr("Delete zone"))) {
    m.zones.erase(m.zones.begin() + i);
    ed.sel = std::max(0, i - 1);
    commitMap(a, t, m, "delete zone");
  }
  if (ImGui::MenuItem(i18n::tr("Full keyboard"))) {
    m.zones[static_cast<size_t>(i)].lo = 0, m.zones[static_cast<size_t>(i)].hi = 127;
    commitMap(a, t, m, "zone full range");
  }
  if (ImGui::MenuItem(i18n::tr("Full velocity"))) {
    m.zones[static_cast<size_t>(i)].vlo = 0, m.zones[static_cast<size_t>(i)].vhi = 127;
    commitMap(a, t, m, "zone full velocity");
  }
  if (ImGui::MenuItem(i18n::tr("Root from file name"))) {
    int n = noteFromName(m.zones[static_cast<size_t>(i)].path);
    if (n >= 0) {
      m.zones[static_cast<size_t>(i)].root = n;
      commitMap(a, t, m, "zone root from name");
    } else {
      a.notify("No note name in this file name");
    }
  }
  {
    const PluginTarget tt = t;
    const int zi = i;
    auto replace = [tt, zi](App& app, const std::string& p) {
      const PluginState* cur = tt.state(app.doc.song());
      if (!cur) return;
      if (isUntouchedFactory(*cur)) {  // the first sample of an untouched instance takes the factory set's place
        addFiles(app, tt, {p}, false, true);
        return;
      }
      ZoneMap mm = currentMap(*cur);
      if (zi >= static_cast<int>(mm.zones.size())) return;
      mm.zones[static_cast<size_t>(zi)].path = p;
      mm.zones[static_cast<size_t>(zi)].name.clear();
      commitMap(app, tt, mm, "replace sample");
    };
    if (ImGui::MenuItem(i18n::tr("Replace sample...")))
      openDialog(a, "Replace sample", kAudioExts, [&a, replace](const std::string& p) { replace(a, p); });
    if (ImGui::MenuItem(i18n::tr("Replace from URL...")))
      urlimportui::openFor(a, urlimportui::Target{std::string(pluginDisplayName("gl.multisampler")) + " (" + i18n::tr("Zone") + " " + std::to_string(zi + 1) + ")",
                                                  [replace](App& app, const std::string& p, const std::string&) { replace(app, p); }, false});
  }
}

struct DwUi {
  int page = 2;     // 0 sample, 1 program, 2 zone
  int zoneTab[5] = {0, 0, 0, 0, 0};
  bool hideKeys = false;  // K-279: the key zone map hidden (a SoundFont shows its patch list there)
  char sf2Filter[64] = {};
};
std::map<uint64_t, DwUi> gDw;

#include "sfz_ui.h"

std::string lowerCopy(std::string t) {
  for (auto& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return t;
}

// K-279: every patch of the loaded SoundFont as a list (bank:program and name); a click loads it.
void dwPatchList(App& a, const PluginTarget& t, const ZoneMap& m, MsEd& ed, DwUi& ui, ImVec2 size) {
  const auto& P = pal();
  auto f = loadSf2(m.sf2Path);
  ImGui::BeginGroup();
  ImGui::SetNextItemWidth(size.x);
  ImGui::InputTextWithHint("##sf2findlist", i18n::tr("Find a patch"), ui.sf2Filter, sizeof ui.sf2Filter);
  const float listH = size.y - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.y;
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.well));
  ImGui::BeginChild("##sf2patches", ImVec2(size.x, listH), ImGuiChildFlags_None);
  if (!f) {
    ImGui::TextDisabled("%s", i18n::tr("The SoundFont cannot be read"));
  } else {
    const std::string want = lowerCopy(ui.sf2Filter);
    for (size_t i = 0; i < f->presets.size(); ++i) {
      const Sf2Preset& pr = f->presets[i];
      char row[96];
      std::snprintf(row, sizeof row, "%03d:%03d  %s##sf2l%zu", pr.bank, pr.program, pr.name.c_str(), i);
      if (!want.empty() && lowerCopy(row).find(want) == std::string::npos) continue;
      const bool now = pr.bank == m.sf2Bank && pr.program == m.sf2Program;
      if (ImGui::Selectable(row, now) && !now) {
        ZoneMap nm = sf2PresetMap(m.sf2Path, i);
        ed.sel = 0;
        commitMap(a, t, nm, "change soundfont preset");
      }
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
  ImGui::EndGroup();
}

#include "multisampler_ui.h"

// =========================================================================
// Scratch Sampler: "Stage and inspector" (K-401 round 3, option A, the user's pick)
//   stage (left):      Sample card: the whole waveform with Start / End handles, Load, From URL, the drop
//                      target. Move card: the move's name, Position / Speed, the Edit menu; the region
//                      waveform standing upright as the curve's height axis, the curve, the mute lane;
//                      one octave of move tiles.
//   inspector (right): Keys, Timing and Sound cards on one pair of knob columns.
// Layout only: every parameter, the saved data and the engine are as before.
// =========================================================================
struct ScEd {
  int move = 0, dragPt = -1, heldKey = -1, marker = -1;
  bool snap = true;
  ScratchMove clip;
  bool hasClip = false;
};
std::map<uint64_t, ScEd> gSc;

void commitScratch(App& a, const PluginTarget& t, const ScratchData& d, const char* label, uint64_t merge = 0) {
  const PluginState* cur = t.state(a.doc.song());
  if (!cur) return;
  PluginState ns = *cur;
  ns.data = serializeScratch(d);
  if (ns.data != cur->data) setPluginState(a, t, ns, label, merge);
}

// The design grid (logical px at 100 %). Two columns: the stage (x 8..628) and the inspector (x 636..892);
// the cards of a row share their top and bottom edges, every card has a 34 px title band and 10 px insets.
namespace scg {
constexpr float kW = 900, kH = 530;
constexpr float kStageX = 8, kStageW = 620, kInX = kStageX + 10, kInW = kStageW - 20;  // stage inner: 18..618
constexpr float kInsX = 636, kInsW = 256, kInsInX = kInsX + 10, kInsInW = kInsW - 20;    // inspector inner: 646..882
constexpr float kRowA = 44, kRowAH = 132;                // Sample | Keys
constexpr float kRowB = kRowA + kRowAH + 8;              // Move | Timing, Sound
constexpr float kTimingH = 132, kSoundY = kRowB + kTimingH + 8, kSoundH = kH - 8 - kSoundY;
constexpr float kMoveH = kH - 8 - kRowB;
constexpr float kBand = 34;                              // title band
constexpr float kCtlH = 22;                              // buttons and switches
constexpr float kPairGap = 8;                            // between the two halves of a pair
constexpr float kPairW = (kInsInW - kPairGap) * 0.5f;    // 114
constexpr float kColL = kInsInX + kPairW * 0.5f;         // knob column centres = the pair halves' centres
constexpr float kColR = kInsInX + kPairW + kPairGap + kPairW * 0.5f;
constexpr float kKnob = 30, kKnobBlock = 58, kKnobCell = 110;
constexpr float kBtnW = 78, kBtnGap = 6;                 // header buttons, right-aligned on the card's inner edge
constexpr float kAxisW = 44, kAxisGap = 6;               // the upright region waveform beside the curve
constexpr float kLaneH = 12, kTileH = 64, kTileGap = 4;
}  // namespace scg

// A two-way switch drawn as two equal buttons with a gap (the inspector's pair grid): click picks a side.
void scPair(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h, float gap,
            const char* l0, const char* l1) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.size() < 2) return;
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, 1);
  const float bw = (w - gap) * 0.5f;
  ImGui::PushID(param);
  for (int i = 0; i < 2; ++i) {
    const ImVec2 p0 = cv.p(x + static_cast<float>(i) * (bw + gap), y), p1 = cv.p(x + static_cast<float>(i) * (bw + gap) + bw, y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool scpairHit = ImGui::InvisibleButton("##scpair", ImVec2(p1.x - p0.x, p1.y - p0.y)); pui::nameParamItem(pid, i); if (scpairHit && i != cur) a.doc.setParam(pid, static_cast<double>(i), false);
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid, *desc);
    dusk::segFace(cv, p0, p1, i == cur, hov, i == 0 ? l0 : l1, 10.0f);
    if (hov) a.setHint(std::string(i18n::trParam(desc->name)) + ": " + i18n::tr(desc->choices[static_cast<size_t>(i)].c_str()));
    ImGui::PopID();
  }
  ImGui::PopID();
}

// A raised header button (Load, From URL, Edit). Returns true when clicked.
bool scButton(const dusk::Canvas& cv, App& a, const char* id, float x, float y, float w, float h, const char* label, const char* hint,
              bool chevron = false) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, label);  // K-475 A8c: named by its shown label (a menu's too)
  const bool hov = ImGui::IsItemHovered();
  if (!chevron) {
    dusk::segFace(cv, p0, p1, false, hov, label, 10.0f);
  } else {  // label and a chevron, centred together
    dusk::segFace(cv, p0, p1, false, hov, "", 10.0f);
    const char* lbl = label;
    ImGui::PushFont(nullptr, cv.font(10.0f));
    const float tw = ui::TextSizeExact(lbl).x, cw = cv.d(8.0f), gap = cv.d(8.0f);
    const float x0 = (p0.x + p1.x - tw - gap - cw) * 0.5f;
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.0f), p0.y, p1.y - p0.y);
    cv.dl->AddText(ImVec2(x0, ty), hov ? cv.c.text : cv.c.textDim, lbl);
    ImGui::PopFont();
    dusk::chevronDown(cv.dl, ImVec2(x0 + tw + gap + cw * 0.5f, (p0.y + p1.y) * 0.5f), cv.d(3.5f), hov ? cv.c.text : cv.c.textDim);
  }
  if (hov) a.setHint(hint);
  return clicked;
}

// Card with its role-colour top edge and its title (and an optional caption at the right of the title band).
void scCard(const dusk::Canvas& cv, float x, float y, float w, float h, ImU32 col, const char* title, const char* caption = nullptr) {
  dusk::card(cv, x, y, w, h);
  dusk::cardStripe(cv, x, y, w, col);
  dusk::cardTitle(cv, x + 10, y + 10, title, true, false);
  if (caption) dusk::caption(cv, x + 10, y + 12, w - 20, "", caption, cv.c.textFaint);
}

int scRootOctave(const PluginState& st) { return (static_cast<int>(val(st, ScRoot, 60) + 0.5f) / 12) * 12; }
const char* scNote(int k) {
  static const char* nm[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  return nm[((k % 12) + 12) % 12];
}

// The curve (time across, height = place between Start and End, or the platter speed) and the mute lane.
// Interactions as before: click adds a point, drag moves it, double-click deletes it, right-click picks the
// shape of the segment that starts at it; a click on a lane step mutes or unmutes it.
void scCurve(App& a, const PluginTarget& t, const dusk::Canvas& cv, ScratchData& d, ScEd& ed, bool speed, float x, float y, float w, float h,
             float laneY) {
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  ScratchMove& mv = d.moves[static_cast<size_t>(ed.move)];
  const auto wr = dusk::well(cv, x, y, w, h);
  const ImVec2 p0 = wr.first, p1 = wr.second;
  const float W = p1.x - p0.x, H = p1.y - p0.y, pad = cv.d(8.0f);
  ImGuiIO& io = ImGui::GetIO();
  auto px = [&](float tt) { return p0.x + pad + tt * (W - 2 * pad); };
  auto py = [&](float yy) { return p0.y + pad + (1 - yy) * (H - 2 * pad); };
  auto tAt = [&](float mx) { return std::clamp((mx - p0.x - pad) / (W - 2 * pad), 0.0f, 1.0f); };
  auto yAt = [&](float my) { return std::clamp(1 - (my - p0.y - pad) / (H - 2 * pad), 0.0f, 1.0f); };
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##curve", ImVec2(W, H));
  gsf::live::item("curve");
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  // Grid: the 16 steps (every 4th stronger), quarters across.
  for (int s = 0; s <= kMuteSteps; ++s) {
    const float gx = px(static_cast<float>(s) / kMuteSteps);
    dl->AddLine(ImVec2(gx, p0.y + 2), ImVec2(gx, p1.y - 2), s % 4 == 0 ? C.gridLine : C.gridSub);
  }
  for (int k = 1; k < 4; ++k) dl->AddLine(ImVec2(p0.x + 2, py(k / 4.f)), ImVec2(p1.x - 2, py(k / 4.f)), C.gridSub);
  if (speed) dusk::dashedLine(dl, ImVec2(p0.x + 2, py(0.5f)), ImVec2(p1.x - 2, py(0.5f)), C.textFaint, cv.d(4.0f), cv.d(3.0f), 1.0f);
  for (int s = 0; s < kMuteSteps; ++s)  // muted steps shaded
    if ((mv.mutes >> s) & 1u)
      dl->AddRectFilled(ImVec2(px(static_cast<float>(s) / kMuteSteps), p0.y + 1), ImVec2(px(static_cast<float>(s + 1) / kMuteSteps), p1.y - 1),
                        theme::withAlpha(C.danger, 0.10f));
  // Curve with its fill.
  std::vector<ImVec2> pts;
  const int n = std::max(2, static_cast<int>((W - 2 * pad) / 2));
  pts.reserve(static_cast<size_t>(n) + 1);
  for (int i = 0; i <= n; ++i) {
    const float tt = static_cast<float>(i) / static_cast<float>(n);
    pts.emplace_back(px(tt), py(evalMove(mv, tt)));
  }
  dusk::fillUnder(dl, pts.data(), static_cast<int>(pts.size()), p1.y - pad, C.hot, C.dark ? 0.24f : 0.18f, 0.02f, p0.y + pad);
  dusk::glowPoly(dl, pts.data(), static_cast<int>(pts.size()), C.hot, cv.d(2.0f), C.dark);
  // Points: hit test, add, drag.
  int hit = -1;
  const float hr = cv.d(7.0f);
  for (size_t i = 0; i < mv.pts.size(); ++i) {
    const ImVec2 q(px(mv.pts[i].t), py(mv.pts[i].y));
    const float dx = io.MousePos.x - q.x, dy = io.MousePos.y - q.y;
    if (dx * dx + dy * dy < hr * hr) hit = static_cast<int>(i);
  }
  if (ImGui::IsItemActivated()) {
    if (hit >= 0) {
      ed.dragPt = hit;
    } else {
      float tt = tAt(io.MousePos.x);
      if (ed.snap) tt = std::round(tt * kMuteSteps) / kMuteSteps;
      size_t at = 0;
      while (at < mv.pts.size() && mv.pts[at].t <= tt) ++at;
      if (at > 0 && at < mv.pts.size()) {
        ScratchPoint np{tt, yAt(io.MousePos.y), mv.pts[at - 1].curve};
        mv.pts.insert(mv.pts.begin() + static_cast<long>(at), np);
        ed.dragPt = static_cast<int>(at);
        commitScratch(a, t, d, "add move point", mergeKey(t, 3000));
      }
    }
  }
  if (act && ed.dragPt >= 0 && ed.dragPt < static_cast<int>(mv.pts.size())) {
    ScratchPoint& pt = mv.pts[static_cast<size_t>(ed.dragPt)];
    const ScratchPoint o = pt;
    pt.y = yAt(io.MousePos.y);
    const size_t i = static_cast<size_t>(ed.dragPt);
    if (i > 0 && i + 1 < mv.pts.size()) {
      float tt = tAt(io.MousePos.x);
      if (ed.snap) tt = std::round(tt * kMuteSteps) / kMuteSteps;
      pt.t = gl::clampSafe(tt, mv.pts[i - 1].t + 0.005f, mv.pts[i + 1].t - 0.005f);
    }
    if (o.t != pt.t || o.y != pt.y) commitScratch(a, t, d, "move point", mergeKey(t, 3001));
  }
  if (ImGui::IsItemDeactivated()) ed.dragPt = -1;
  for (size_t i = 0; i < mv.pts.size(); ++i) {
    const ImVec2 q(px(mv.pts[i].t), py(mv.pts[i].y));
    const bool hl = static_cast<int>(i) == hit || static_cast<int>(i) == ed.dragPt;
    if (hl) {
      dusk::glowDot(dl, q, cv.d(5.5f), C.hot, C.dark);
    } else {
      dl->AddCircleFilled(q, cv.d(4.5f), C.wellBg, 16);
      dl->AddCircle(q, cv.d(4.5f), C.hot, 16, cv.d(1.6f));
    }
  }
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hit > 0 && hit + 1 < static_cast<int>(mv.pts.size())) {
    mv.pts.erase(mv.pts.begin() + hit);
    ed.dragPt = -1;
    commitScratch(a, t, d, "delete move point");
  }
  {  // K-538 (--dev-input "sdlpt / pts scratch.move"): the points where they are drawn
    pui::DevPoints dp;
    dp.x0 = px(0), dp.y0 = p0.y + pad, dp.x1 = px(1), dp.y1 = p1.y - pad, dp.drag = ed.dragPt, dp.hot = hit;
    for (const auto& q : mv.pts) dp.pts.push_back({q.t, q.y, 0.0}), dp.at.emplace_back(px(q.t), py(q.y));
    pui::devPointsSet("scratch.move", dp);
  }
  static int menuPt = -1;
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hit >= 0) {
    menuPt = hit;
    ImGui::OpenPopup("##ptmenu");
  }
  if (ImGui::BeginPopup("##ptmenu")) {
    if (menuPt >= 0 && menuPt < static_cast<int>(mv.pts.size())) {
      static const char* names[] = {"Linear", "Smooth", "Ease in", "Ease out", "Hold"};
      ImGui::TextDisabled("%s", i18n::tr("Segment shape"));
      for (int c = 0; c <= CurveHold; ++c)
        if (ImGui::MenuItem(i18n::tr(names[c]), nullptr, mv.pts[static_cast<size_t>(menuPt)].curve == c)) {
          mv.pts[static_cast<size_t>(menuPt)].curve = c;
          commitScratch(a, t, d, "point shape");
        }
      if (menuPt > 0 && menuPt + 1 < static_cast<int>(mv.pts.size()) && ImGui::MenuItem(i18n::tr("Delete point"))) {
        mv.pts.erase(mv.pts.begin() + menuPt);
        commitScratch(a, t, d, "delete move point");
      }
    }
    ImGui::EndPopup();
  }
  if (hov)
    a.setHint(speed ? "Move curve: time → , platter speed ↑ (top: forward 2x, middle: stopped, bottom: reverse 2x)   click: add point · drag · "
                      "double-click: delete · right-click: segment shape"
                    : "Move curve: time → , position ↑ (between Start and End)   click: add point · drag · double-click: delete · "
                      "right-click: segment shape");

  // Mute lane: one cell per step, under the curve's own time axis.
  const ImVec2 l0(px(0), cv.p(0, laneY).y), l1(px(1), cv.p(0, laneY + scg::kLaneH).y);
  ImGui::SetCursorScreenPos(l0);
  ImGui::InvisibleButton("##mutes", ImVec2(l1.x - l0.x, l1.y - l0.y));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Mute lane"));  // K-475 A8c: the moves' mutes (pointer edits)
  if (ImGui::IsItemClicked()) {
    const int s = std::clamp(static_cast<int>(tAt(io.MousePos.x) * kMuteSteps), 0, kMuteSteps - 1);
    mv.mutes ^= 1u << s;
    commitScratch(a, t, d, "toggle mute step");
  }
  const bool lhov = ImGui::IsItemHovered();
  if (lhov) a.setHint("Mute lane: click a step to cut the sound there (crossfader cuts)");
  const int hs = lhov ? std::clamp(static_cast<int>(tAt(io.MousePos.x) * kMuteSteps), 0, kMuteSteps - 1) : -1;
  for (int s = 0; s < kMuteSteps; ++s) {
    const bool mu = (mv.mutes >> s) & 1u;
    const float x0 = px(static_cast<float>(s) / kMuteSteps) + cv.d(1.0f), x1 = px(static_cast<float>(s + 1) / kMuteSteps) - cv.d(1.0f);
    dl->AddRectFilled(ImVec2(x0, l0.y), ImVec2(x1, l1.y), mu ? C.danger : C.fieldBg, cv.d(2.0f));
    dl->AddRect(ImVec2(x0, l0.y), ImVec2(x1, l1.y), s == hs ? C.textDim : C.fieldBorder, cv.d(2.0f), 0, 1.0f);
  }
}

// The region (Start..End) standing upright as the curve's height axis: End at the top, Start at the bottom.
// In Speed the height is the platter speed, not a place, so the axis shows the speed marks instead.
void scAxis(App& a, const dusk::Canvas& cv, const Sample* smp, float s0, float s1, bool speed, float x, float y, float w, float h) {
  const auto& C = cv.c;
  const auto wr = dusk::well(cv, x, y, w, h);
  const ImVec2 p0 = wr.first, p1 = wr.second;
  const float pad = cv.d(8.0f);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##scaxis", ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Time axis"));  // K-475 A8c
  if (ImGui::IsItemHovered())
    a.setHint(speed ? "Speed axis: forward 2x at the top, stopped in the middle, reverse 2x at the bottom (the head wraps inside Start..End)"
                    : "The region between Start and End, upright: the curve's height is the place in it (End at the top)");
  ImGui::PushFont(a.fontMonoBold, cv.font(9.0f));
  if (speed) {
    const char* lab[3] = {"+2x", "stop", "-2x"};
    const float ys[3] = {p0.y + pad, (p0.y + p1.y) * 0.5f, p1.y - pad};
    for (int i = 0; i < 3; ++i) {
      const ImVec2 ts = ui::TextSizeExact(lab[i]);
      const float ty = i == 0 ? ys[i] - cv.d(3.0f) : i == 2 ? ys[i] - ts.y + cv.d(3.0f) : ys[i] - ts.y * 0.5f;
      cv.dl->AddText(ImVec2((p0.x + p1.x - ts.x) * 0.5f, ty), i == 1 ? C.textDim : C.textFaint, lab[i]);
    }
  } else {
    if (smp && smp->frames() > 1) {
      const int64_t n = static_cast<int64_t>(smp->frames());
      const int64_t a0 = static_cast<int64_t>(s0 * static_cast<float>(n - 1)), a1 = static_cast<int64_t>(s1 * static_cast<float>(n - 1));
      const float top = p0.y + pad + cv.d(10.0f), bot = p1.y - pad - cv.d(10.0f);
      const int rows = std::max(1, static_cast<int>(bot - top));
      const float cx = (p0.x + p1.x) * 0.5f, half = (p1.x - p0.x) * 0.42f;
      for (int r = 0; r < rows; ++r) {  // row 0 = top = position 1 (End)
        const double y0 = 1.0 - static_cast<double>(r) / rows, y1 = 1.0 - static_cast<double>(r + 1) / rows;
        int64_t f0 = a0 + static_cast<int64_t>(static_cast<double>(a1 - a0) * y1), f1 = a0 + static_cast<int64_t>(static_cast<double>(a1 - a0) * y0);
        if (f0 > f1) std::swap(f0, f1);
        f1 = std::max(f1, f0 + 1);
        float lo = 0, hi = 0;
        const int64_t step = std::max<int64_t>(1, (f1 - f0) / 32);
        for (int64_t i = std::max<int64_t>(0, f0); i < f1 && i < n; i += step) {
          const float v = smp->left[static_cast<size_t>(i)];
          lo = std::min(lo, v), hi = std::max(hi, v);
        }
        const float yy = top + static_cast<float>(r);
        cv.dl->AddLine(ImVec2(cx + lo * half, yy), ImVec2(cx + hi * half + 1, yy), C.textDim);
      }
    }
    cv.dl->AddText(ImVec2(p0.x + cv.d(4.0f), p0.y + cv.d(3.0f)), C.hot, "END");
    const ImVec2 ts = ui::TextSizeExact("START");
    cv.dl->AddText(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f) - ts.y), C.textHi, "START");
  }
  ImGui::PopFont();
}

// From URL (K-408): the URL import popup aimed at this plugin; the audio loads into the sampler through
// samplers::loadAudioIntoPlugin.
void scFromUrl(App& a, const PluginTarget& t) { urlimportui::openForPlugin(a, t, 0); }

std::string scLengthText(double v, bool sync) {
  char b[32];
  if (sync) {
    const bool whole = std::fabs(v - std::round(v)) < 0.005;
    std::snprintf(b, sizeof b, whole ? "%.0f %s" : "%.2f %s", v, std::fabs(v - 1.0) < 0.005 ? "beat" : "beats");
  } else {
    std::snprintf(b, sizeof b, "%.2f s", v);
  }
  return b;
}

void editorScratch(App& a, const PluginTarget& t, float width) {
  using namespace scg;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ScEd& ed = gSc[t.key()];
  ScratchData d = parseScratch(st.data);
  SamplePtr smp = d.path.empty() ? scratchDefaultSample() : resolveSample(d.path);
  ImGui::PushID("sc");
  // B2: the host's header (or the device card) names the plugin: the name line is left out (the canvas starts
  // under it); an editor drawn by none of them keeps it.
  const bool named = pui::hostShowsName();
  const dusk::Canvas cv = dusk::begin(width, kW, kH, named ? 36.0f : -1.0f);
  const auto& C = cv.c;
  ImGuiIO& io = ImGui::GetIO();
  const ImU32 keysCol = theme::litRole(theme::role::kLfo[5]), timeCol = C.led, soundCol = theme::litRole(theme::role::kLfo[0]);
  const bool pitched = val(st, ScKeyMode) >= 0.5f, speed = val(st, ScMotion) >= 0.5f, sync = val(st, ScSync, 1) >= 0.5f;
  const int rootPc = static_cast<int>(val(st, ScRoot, 60) + 0.5f) % 12;

  // ---- header: the plugin's name and what it does
  if (!named) {
    ImGui::PushFont(a.fontBold, cv.font(14.0f));
    const char* title = "Scratch Sampler";
    const float tw = ui::TextSizeExact(title).x;
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(14.0f), cv.p(0, 8).y, cv.d(28.0f));
    cv.dl->AddText(ImVec2(cv.p(kInX, 0).x, ty), C.textHi, title);
    ImGui::PopFont();
    ImGui::PushFont(nullptr, cv.font(10.5f));
    const float sy = theme::textTop(ImGui::GetFont(), cv.font(10.5f), cv.p(0, 8).y, cv.d(28.0f));
    cv.dl->AddText(ImVec2(cv.p(kInX, 0).x + tw + cv.d(12.0f), sy), C.textDim, i18n::tr("Plays a sample along a drawn move, picked by key"));
    ImGui::PopFont();
  }

  // ---- Sample card
  scCard(cv, kStageX, kRowA, kStageW, kRowAH, C.hot, i18n::tr("Sample"));
  {
    const float bx1 = kInX + kInW - kBtnW, bx0 = bx1 - kBtnGap - kBtnW, by = kRowA + 6;
    const PluginTarget tt = t;
    const bool scloadHit = scButton(cv, a, "##scload", bx0, by, kBtnW, kCtlH, i18n::tr("Load..."), i18n::tr("Load a sample to scratch (or drop one on the waveform)")); gsf::live::item("loadSample"); if (scloadHit) {
      openDialog(a, "Load sample", kAudioExts, [&a, tt](const std::string& p) {
        const PluginState* cur = tt.state(a.doc.song());
        if (!cur) return;
        ScratchData dd = parseScratch(cur->data);
        dd.path = p;
        if (!resolveSample(p)) a.notify("Cannot decode " + p, true);
        commitScratch(a, tt, dd, "load sample");
      });
    }
    if (scButton(cv, a, "##scurl", bx1, by, kBtnW, kCtlH, i18n::tr("From URL..."), i18n::tr("Import from URL: a web link's audio to scratch"))) scFromUrl(a, t);
    // Sample name and length, between the title and the buttons.
    ImGui::PushFont(a.fontBold, cv.font(11.5f));
    const float titleW = ui::TextSizeExact(i18n::tr("Sample")).x;
    ImGui::PopFont();
    std::string nm = d.path.empty() ? std::string(i18n::tr("Built-in phrase")) : fs::u8path(d.path).filename().u8string();
    char len[24] = "";
    if (smp && smp->sampleRate > 0) std::snprintf(len, sizeof len, "%.2f s", static_cast<double>(smp->frames()) / smp->sampleRate);
    const float fs9 = cv.font(9.5f);
    ImGui::PushFont(a.fontMono, fs9);
    const float ix = cv.p(kInX, 0).x + titleW + cv.d(20.0f), iy = theme::textTop(ImGui::GetFont(), fs9, cv.p(0, by).y, cv.d(kCtlH));
    const float lenW = ui::TextSizeExact(len).x;
    const float room = cv.p(bx0 - 12, 0).x - ix - (len[0] ? lenW + cv.d(16.0f) : 0.0f);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fs9, ImVec2(ix, iy), std::max(0.0f, room), smp ? C.textDim : C.danger, nm.c_str());
    if (len[0]) {
      const float nw = std::min(room, ui::TextSizeExact(nm.c_str()).x);
      cv.dl->AddText(ImVec2(ix + nw + cv.d(16.0f), iy), C.textDim, len);
    }
    ImGui::PopFont();
  }
  // The waveform with the Start / End handles (drag them) and the region shaded.
  {
    const float wy = kRowA + kBand, wh = kRowAH - kBand - 10;
    const auto wr = dusk::well(cv, kInX, wy, kInW, wh);
    const ImVec2 w0 = wr.first, w1 = wr.second;
    const float WW = w1.x - w0.x, WH = w1.y - w0.y;
    ImGui::SetCursorScreenPos(w0);
    ImGui::InvisibleButton("##scwave", ImVec2(WW, WH));
    const bool whov = ImGui::IsItemHovered(), wact = ImGui::IsItemActive();
    const float s0 = val(st, ScStart), s1 = val(st, ScEnd, 0.5f);
    const float xs = w0.x + s0 * WW, xe = w0.x + s1 * WW;
    const float xa = std::min(xs, xe), xb = std::max(xs, xe);
    cv.dl->AddRectFilled(ImVec2(xa, w0.y + 1), ImVec2(xb, w1.y - 1), theme::withAlpha(C.hot, C.dark ? 0.16f : 0.14f));
    if (smp) {
      const int64_t nf = static_cast<int64_t>(smp->frames());
      const ImVec2 ip(w0.x + 1, w0.y + cv.d(4.0f)), isz(WW - 2, WH - cv.d(8.0f));
      cv.dl->PushClipRect(w0, w1, true);
      drawWave(cv.dl, smp.get(), 0, nf, ip, isz, theme::withAlpha(C.textDim, 0.55f));
      cv.dl->PopClipRect();
      cv.dl->PushClipRect(ImVec2(xa, w0.y), ImVec2(xb, w1.y), true);
      drawWave(cv.dl, smp.get(), 0, nf, ip, isz, C.dark ? theme::mix(C.textDim, C.text, 0.6f) : C.text);
      cv.dl->PopClipRect();
    }
    // Handles: Start (ink) with its flag at the top, End (accent) with its flag at the bottom.
    const float fl = cv.d(6.0f);
    cv.dl->AddLine(ImVec2(xs, w0.y), ImVec2(xs, w1.y), C.textHi, cv.d(1.5f));
    cv.dl->AddTriangleFilled(ImVec2(xs, w0.y), ImVec2(xs + fl, w0.y), ImVec2(xs, w0.y + fl), C.textHi);
    cv.dl->AddLine(ImVec2(xe, w0.y), ImVec2(xe, w1.y), C.hot, cv.d(1.5f));
    cv.dl->AddTriangleFilled(ImVec2(xe, w1.y), ImVec2(xe - fl, w1.y), ImVec2(xe, w1.y - fl), C.hot);
    char sl[24], el[24];
    std::snprintf(sl, sizeof sl, "START %.0f%%", s0 * 100.0);
    std::snprintf(el, sizeof el, "END %.0f%%", s1 * 100.0);
    ImGui::PushFont(a.fontMonoBold, cv.font(9.0f));
    {
      const ImVec2 ts = ui::TextSizeExact(sl), te = ui::TextSizeExact(el);
      float sx = xs + cv.d(5.0f);
      if (sx + ts.x > w1.x - cv.d(4.0f)) sx = xs - cv.d(5.0f) - ts.x;
      float ex = xe - cv.d(9.0f) - te.x;
      if (ex < w0.x + cv.d(4.0f)) ex = xe + cv.d(5.0f);
      cv.dl->AddText(ImVec2(sx, w0.y + cv.d(4.0f)), C.textHi, sl);
      cv.dl->AddText(ImVec2(ex, w1.y - cv.d(4.0f) - te.y), C.hot, el);
    }
    ImGui::PopFont();
    if (whov && !wact) {
      a.setHint("Drag the START / END lines: the part of the sample the moves travel through (drop a sample here)");
      if (std::fabs(io.MousePos.x - xs) < cv.d(6.0f) || std::fabs(io.MousePos.x - xe) < cv.d(6.0f)) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }
    if (ImGui::IsItemActivated()) ed.marker = std::fabs(io.MousePos.x - xs) <= std::fabs(io.MousePos.x - xe) ? 0 : 1;
    if (wact && ed.marker >= 0) {
      const double f = std::clamp((io.MousePos.x - w0.x) / WW, 0.0f, 1.0f);
      a.doc.setParam(t.pid(ed.marker == 0 ? ScStart : ScEnd), f, true);
    }
    if (ImGui::IsItemDeactivated()) ed.marker = -1;
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
        std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
        if (isAudioFile(path)) {
          d.path = path;
          commitScratch(a, t, d, "load sample");
        }
      }
      ImGui::EndDragDropTarget();
    }
  }

  // ---- Move card
  scCard(cv, kStageX, kRowB, kStageW, kMoveH, C.hot, i18n::tr("Move"));
  {
    ImGui::PushFont(a.fontBold, cv.font(11.5f));
    const float mw = ui::TextSizeExact(i18n::tr("Move")).x;
    char nb[64];
    std::snprintf(nb, sizeof nb, "%s  ·  %s", scNote(ed.move), factoryMoveName(ed.move));
    cv.dl->AddText(ImVec2(cv.p(kInX, 0).x + mw + cv.d(20.0f), cv.p(0, kRowB + 10).y), C.hot, nb);
    ImGui::PopFont();
    const float ex = kInX + kInW - kBtnW, sx = ex - kBtnGap - kBtnW, px0 = sx - kBtnGap - kBtnW, by = kRowB + 6;
    scPair(a, t, cv, ScMotion, px0, by, kBtnW * 2 + kBtnGap, kCtlH, kBtnGap, i18n::tr("Position"), i18n::tr("Speed"));
    if (scButton(cv, a, "##scedit", ex, by, kBtnW, kCtlH, i18n::tr("Edit"), i18n::tr("Move tools: reset, copy, paste, mirror, clear mutes, snap"), true))
      ImGui::OpenPopup("##sceditmenu");
    if (ImGui::BeginPopup("##sceditmenu")) {
      ScratchMove& mv = d.moves[static_cast<size_t>(ed.move)];
      if (ImGui::MenuItem(i18n::tr("Reset move"))) {
        mv = factoryMove(ed.move);
        commitScratch(a, t, d, "reset move");
      }
      if (ImGui::MenuItem(i18n::tr("Copy move"))) ed.clip = mv, ed.hasClip = true;
      if (ImGui::MenuItem(i18n::tr("Paste move"), nullptr, false, ed.hasClip)) {
        mv = ed.clip;
        commitScratch(a, t, d, "paste move");
      }
      if (ImGui::MenuItem(i18n::tr("Mirror move"))) {
        for (auto& p : mv.pts) p.y = 1 - p.y;
        commitScratch(a, t, d, "mirror move");
      }
      if (ImGui::MenuItem(i18n::tr("Clear mutes"), nullptr, false, mv.mutes != 0)) {
        mv.mutes = 0;
        commitScratch(a, t, d, "clear mutes");
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Snap to steps"), nullptr, ed.snap)) ed.snap = !ed.snap;
      ImGui::EndPopup();
    }
  }
  {
    const float cy = kRowB + kBand, laneY = kRowB + kMoveH - 10 - kTileH - 6 - kLaneH, ch = laneY - 6 - cy;
    const float cx = kInX + kAxisW + kAxisGap;
    scAxis(a, cv, smp.get(), val(st, ScStart), val(st, ScEnd, 0.5f), speed, kInX, cy, kAxisW, ch);
    scCurve(a, t, cv, d, ed, speed, cx, cy, kInX + kInW - cx, ch, laneY);
    dusk::caption(cv, kInX, laneY + 1, kAxisW, "MUTE");
  }
  // One octave of move tiles: held, the key under the pointer plays its move and selects it; a drag glides
  // from move to move (KeyGlide.h). In Pitched every key plays Root's move: the others are dimmed.
  {
    const float ty = kRowB + kMoveH - 10 - kTileH, tw = (kInW - kTileGap * 11) / 12, pitch = tw + kTileGap;
    const ImVec2 r0 = cv.p(kInX, ty), r1 = cv.p(kInX + kInW, ty + kTileH);
    ImGui::SetCursorScreenPos(r0);
    ImGui::InvisibleButton("##movekeys", ImVec2(r1.x - r0.x, r1.y - r0.y));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Move keys"));  // K-475 A8c: the keys that pick a move (pointer)
    const bool khov = ImGui::IsItemHovered();
    const int octave = scRootOctave(st);
    const int under = gl::toIntClamped(std::floor((io.MousePos.x - r0.x) / cv.d(pitch)), 0, 11);  // no mouse: -FLT_MAX
    if (keyglide::follow(a, t.isChannel() ? t.owner : kNoId, ImGui::IsItemActive(), octave + under, ed.heldKey, 0.9f) || ImGui::IsItemActivated())
      ed.move = under;
    keyglide::devNoteStrip("scratch", r0, r1, octave, r0.x, cv.d(pitch), ed.heldKey);
    for (int k = 0; k < 12; ++k) {
      const float x0 = kInX + static_cast<float>(k) * pitch;
      const ImVec2 p0 = cv.p(x0, ty), p1 = cv.p(x0 + tw, ty + kTileH);
      const bool black = isBlack(k), sel = ed.move == k, hov = khov && under == k, idle = pitched && k != rootPc;
      const float r = cv.d(4.0f);
      if (sel) {
        dusk::vgradRect(cv.dl, p0, p1, C.onTop, C.onBot, r);
        cv.dl->AddRect(p0, p1, C.onBorder, r, 0, 1.0f);
      } else if (black) {
        cv.dl->AddRectFilled(p0, p1, C.wellBg, r);
        cv.dl->AddRect(p0, p1, hov ? C.textDim : C.wellBorder, r, 0, 1.0f);
      } else {
        dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
        cv.dl->AddRect(p0, p1, hov ? C.textDim : C.raisedBorder, r, 0, 1.0f);
      }
      const ImU32 ink = sel ? C.hot : idle ? C.textFaint : C.textDim;
      const ImU32 line = sel ? C.hot : idle ? C.textFaint : C.text;
      ImGui::PushFont(a.fontMonoBold, cv.font(9.0f));
      cv.dl->AddText(cv.p(x0 + 5, ty + 4), ink, scNote(k));
      ImGui::PopFont();
      if (pitched && k == rootPc) cv.dl->AddCircleFilled(cv.p(x0 + tw - 7, ty + 9), cv.d(3.0f), C.led, 12);
      const ScratchMove& mv = d.moves[static_cast<size_t>(k)];
      ImVec2 mp[25];
      for (int s = 0; s <= 24; ++s) {
        const float tt = static_cast<float>(s) / 24.0f;
        mp[s] = cv.p(x0 + 6 + tt * (tw - 12), ty + 46 - evalMove(mv, tt) * 28);
      }
      cv.dl->AddPolyline(mp, 25, line, 0, cv.d(sel ? 1.8f : 1.4f));
      ImGui::PushFont(nullptr, cv.font(9.5f));
      const char* nm = factoryMoveName(k);
      const float fs = cv.font(9.5f);
      const float ny = theme::textTop(ImGui::GetFont(), fs, cv.p(0, ty + 49).y, cv.d(13.0f));
      const float nw = ui::TextSizeExact(nm).x;
      theme::textEllipsis(cv.dl, ImGui::GetFont(), fs, ImVec2(std::max(p0.x + cv.d(3.0f), (p0.x + p1.x - nw) * 0.5f), ny), p1.x - p0.x - cv.d(6.0f),
                          sel ? C.textHi : ink, nm);
      ImGui::PopFont();
      if (idle) cv.dl->AddRectFilled(p0, p1, theme::withAlpha(C.stageBg, C.dark ? 0.45f : 0.40f), r);
    }
    if (khov) {
      std::string h = std::string("Move ") + noteName(octave + under) + ": " + factoryMoveName(under) + "   click: select and play";
      if (pitched) h += under == rootPc ? "   (Pitched: every key plays this move)" : "   (Pitched: only Root's move plays)";
      a.setHint(h);
    }
  }

  // ---- Inspector: Keys
  scCard(cv, kInsX, kRowA, kInsW, kRowAH, keysCol, i18n::tr("Keys"), pitched ? i18n::tr("one move, pitched") : i18n::tr("one move per key"));
  scPair(a, t, cv, ScKeyMode, kInsInX, kRowA + kBand, kInsInW, kCtlH, kPairGap, i18n::tr("Move per key"), i18n::tr("Pitched"));
  {
    const float ky = kRowA + kBand + kCtlH + 8;
    dusk::tintKnob(a, t, cv, ScRoot, kColL, ky, kKnob, "Root", kKnobCell, keysCol);
    dusk::tintKnob(a, t, cv, ScPitchFollow, kColR, ky, kKnob, "Pitch follow", kKnobCell, keysCol);
  }
  // ---- Timing
  scCard(cv, kInsX, kRowB, kInsW, kTimingH, timeCol, i18n::tr("Timing"), sync ? i18n::tr("move length in beats") : i18n::tr("move length in seconds"));
  {
    const float ky = kRowB + kBand;
    dusk::tintKnob(a, t, cv, ScLength, kColL, ky, kKnob, sync ? "Beats" : "Seconds", kKnobCell, timeCol, false,
                   [sync](double v) { return scLengthText(v, sync); });
    dusk::tintKnob(a, t, cv, ScSpeed, kColR, ky, kKnob, "Speed", kKnobCell, timeCol, false, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.2fx", v);
      return std::string(b);
    });
    const float py = ky + kKnobBlock + 8;
    dusk::togglePill(a, t, cv, ScSync, kInsInX, py, kPairW, kCtlH, i18n::tr("Tempo sync"));
    dusk::togglePill(a, t, cv, ScLoopMove, kInsInX + kPairW + kPairGap, py, kPairW, kCtlH, i18n::tr("Loop move"));
  }
  // ---- Sound
  scCard(cv, kInsX, kSoundY, kInsW, kSoundH, soundCol, i18n::tr("Sound"));
  {
    const float k1 = kSoundY + kBand, k2 = k1 + kKnobBlock + 8;
    dusk::tintKnob(a, t, cv, ScSmoothing, kColL, k1, kKnob, "Smoothing", kKnobCell, soundCol);
    dusk::tintKnob(a, t, cv, ScVolume, kColR, k1, kKnob, "Volume", kKnobCell, soundCol);
    dusk::tintKnob(a, t, cv, ScAttack, kColL, k2, kKnob, "Attack", kKnobCell, soundCol);
    dusk::tintKnob(a, t, cv, ScRelease, kColR, k2, kKnob, "Release", kKnobCell, soundCol);
    scPair(a, t, cv, ScInterp, kInsInX, k2 + kKnobBlock + 8, kInsInW, kCtlH, kPairGap, i18n::tr("Linear"), i18n::tr("Cubic"));
  }
  dusk::end(cv);
  ImGui::PopID();
}

// B2: the Multisampler's disk and mapping tools on the plugin header row (b2ed strip pass).
const pui::HeaderPartsReg kHdrMultisampler("gl.multisampler", b2ed::stripParts<editorMultisampler, 348, 968, 20>);

}  // namespace

void drawWaveProgramEditor(App& a, const PluginTarget& t, float width);  // dwave_ui.cpp (J-33)

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  if (st->type == "gl.waveprogram") {
    drawWaveProgramEditor(a, t, width);
    return true;
  }
  if (st->type == "gl.multisampler") {
    editorMultisampler(a, t, width);
    return true;
  }
  if (st->type == "gl.scratch") {
    editorScratch(a, t, width);
    return true;
  }
  if (st->type == kPatchPlayerType) {
    drawPatchPlayerEditor(a, t, width);
    return true;
  }
  return false;
}

bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path, int /*subTarget*/) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  if (st->type == "gl.multisampler") {
    MsEd& ed = gMs[t.key()];
    addFiles(a, t, {path}, false, ed.autoMapOnAdd);
    return true;
  }
  if (st->type == "gl.scratch") {
    ScratchData dd = parseScratch(st->data);
    dd.path = path;
    if (!resolveSample(path)) a.notify("Cannot decode " + path, true);
    commitScratch(a, t, dd, "import sample from URL");
    return true;
  }
  return false;
}

}  // namespace gl::packs::samplers
