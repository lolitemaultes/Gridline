// Gridline: the Patch Player's editor. A title band with the two pages, a patch strip that always
// shows the file, the patch (with arrows, a star and its whole list one click away), the page, and
// the patch's zones on the keys underneath:
//   Patches  banks, Starred and Recent; a search that also matches families; family chips; the
//            patch list with program numbers and zone counts; what the patch is made of; a
//            keyboard showing its zones (play it to hear the patch)
//   Sound    output with sends, pitch, voices, filter offsets, the volume envelope (from the
//            patch, scaled or replaced), vibrato, and what the file itself asks for
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include <functional>
#include "knob_cells.h"
#include "../../app/App.h"
#include "../../app/DuskGridUi.h"
#include "../../app/DuskPianoUi.h"
#include "../../app/ExportUi.h"
#include "../../app/LayoutPresets.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/TrackerEditors.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/Platform.h"
#include "../models/b21_ui.h"
#include "patchplayer.h"
#include "patchplayer_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::samplers {

namespace fs = std::filesystem;

namespace {

// The patch families (patchFamilies() in patchplayer_dsp.cpp), marked for translation here.
[[maybe_unused]] constexpr const char* kFamilyNames[] = {
    i18n::N_("Piano"), i18n::N_("Chromatic"), i18n::N_("Organ"), i18n::N_("Guitar"), i18n::N_("Bass"), i18n::N_("Strings"),
    i18n::N_("Ensemble"), i18n::N_("Brass"), i18n::N_("Reed"), i18n::N_("Pipe"), i18n::N_("Synth lead"), i18n::N_("Synth pad"),
    i18n::N_("Synth effects"), i18n::N_("World"), i18n::N_("Percussive"), i18n::N_("Sound effects"), i18n::N_("Drum kits")};

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string noteName(int n) {
  static const char* nm[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  n = std::clamp(n, 0, 127);
  return std::string(nm[n % 12]) + std::to_string(n / 12 - 1);
}
std::string bytesText(size_t b) {
  char t[32];
  if (b >= (1u << 20)) std::snprintf(t, sizeof t, "%.1f MB", static_cast<double>(b) / (1 << 20));
  else std::snprintf(t, sizeof t, "%.0f KB", std::ceil(static_cast<double>(b) / 1024.0));
  return t;
}
std::string bankLabel(int bank) {
  char t[64];
  std::snprintf(t, sizeof t, "Bank %03d \xC2\xB7 %s", bank, bank == 0 ? i18n::tr("Melodic") : bank >= 120 ? i18n::tr("Drum kits") : i18n::tr("Variations"));
  return t;
}

// ------------------------------------------------------------------ per-person lists
// Starred and Recent patches: "<path>|<bank>|<program>" per line, kept in the settings (never in
// a project, never synced).
std::vector<std::string> readList(App& a, const char* key) {
  std::vector<std::string> out;
  std::string s = a.settings.getString(key), line;
  for (char c : s) {
    if (c == '\n') {
      if (!line.empty()) out.push_back(line);
      line.clear();
    } else {
      line += c;
    }
  }
  if (!line.empty()) out.push_back(line);
  return out;
}
void writeList(App& a, const char* key, const std::vector<std::string>& v) {
  std::string s;
  for (const auto& l : v) s += l + "\n";
  a.settings.set(key, s);
}
std::string listKey(const std::string& path, int bank, int program) { return path + "|" + std::to_string(bank) + "|" + std::to_string(program); }
bool parseKey(const std::string& k, std::string& path, int& bank, int& program) {
  const size_t b2 = k.rfind('|');
  if (b2 == std::string::npos || b2 == 0) return false;
  const size_t b1 = k.rfind('|', b2 - 1);
  if (b1 == std::string::npos) return false;
  path = k.substr(0, b1);
  bank = std::atoi(k.c_str() + b1 + 1);
  program = std::atoi(k.c_str() + b2 + 1);
  return true;
}
void pushRecent(App& a, const std::string& k) {
  auto v = readList(a, "patchplayer.recent");
  v.erase(std::remove(v.begin(), v.end(), k), v.end());
  v.insert(v.begin(), k);
  if (v.size() > 40) v.resize(40);
  writeList(a, "patchplayer.recent", v);
}
bool isStarred(App& a, const std::string& k) {
  auto v = readList(a, "patchplayer.starred");
  return std::find(v.begin(), v.end(), k) != v.end();
}
void toggleStar(App& a, const std::string& k) {
  auto v = readList(a, "patchplayer.starred");
  auto it = std::find(v.begin(), v.end(), k);
  if (it != v.end()) v.erase(it);
  else v.push_back(k);
  writeList(a, "patchplayer.starred", v);
}
void pushRecentFile(App& a, const std::string& path) {
  auto v = readList(a, "patchplayer.files");
  v.erase(std::remove(v.begin(), v.end(), path), v.end());
  v.insert(v.begin(), path);
  if (v.size() > 12) v.resize(12);
  writeList(a, "patchplayer.files", v);
}

// ------------------------------------------------------------------ editor state
struct Ui {
  int tab = 0;         // 0 Patches, 1 Sound
  int devTab = -1;     // dev input "patchplayer tab": the page to show next frame (under the B2 header, its tabs too)
  int place = 0;       // 0 a bank, 1 Starred, 2 Recent
  int bank = -1;       // the bank shown (-1: the patch's own)
  char find[64] = {};
  std::string family;  // a family chip (empty: all)
  int kbKey = -1;      // key held on the keyboard strip
  int previewKey = -1;
  double previewOff = 0;
  bool scrollToCurrent = true;
  int devPick = -1;    // dev input: pick this row of the list
};
std::map<uint64_t, Ui> gUi;

struct Row {
  std::string path;
  int preset = -1;  // index into the file's presets
  int bank = 0, program = 0;
  std::string name;
  int zones = 0;
};

const PluginState* stateOf(App& a, const PluginTarget& t) { return t.state(a.doc.song()); }

// One undo step: the channel plays this patch (and its own sends to start with).
void choosePatch(App& a, const PluginTarget& t, const std::string& path, int bank, int program, const std::string& name) {
  const PluginState* cur = stateOf(a, t);
  if (!cur) return;
  PluginState ns = *cur;
  setPatch(ns, path, bank, program, name);
  if (ns.data == cur->data && ns.params == cur->params) return;
  setPluginState(a, t, ns, "change patch");
  pushRecent(a, listKey(path, bank, program));
  pushRecentFile(a, path);
}

void previewNote(App& a, const PluginTarget& t, Ui& ui, int key) {
  if (!t.isChannel()) return;
  if (ui.previewKey >= 0) a.engine.noteOff(t.owner, ui.previewKey);
  a.engine.noteOn(t.owner, key, 0.8f);
  ui.previewKey = key;
  ui.previewOff = ImGui::GetTime() + 0.6;
}

void openFileDialog(App& a, const PluginTarget& t) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = i18n::tr("Open an SF2 file");
  const char* h = gl::platform::homeEnv();
  a.fileDialog.dir = h ? h : ".";
  a.fileDialog.exts = {".sf2", ".sf3"};
  PluginTarget tt = t;
  a.fileDialog.onOk = [&a, tt](const std::string& p) {
    std::string err;
    auto f = loadSf2(p, &err);
    if (!f) {
      a.notify(err.empty() ? std::string(i18n::tr("Cannot read the file: ")) + p : err, true);
      return;
    }
    const auto& pr = f->presets.front();
    choosePatch(a, tt, p, pr.bank, pr.program, pr.name);
  };
}

// ------------------------------------------------------------------ drawing helpers
using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;
namespace pn = dusk::piano;

constexpr const char* kType = "gl.patchplayer";
constexpr float kM = 14.0f, kG = 10.0f, kIn = 14.0f;
// K-499 batch 4: the Sound page's rows (each a 40 px knob cell, diam + 34, between the card's title row and its padding)
// and its main knob size.
// The envelope and vibrato rows keep the kit's 34 px knobs under lower graphs, so the page stays at 100 % in a
// 1440 x 900 window; the patch's file details are behind the Zones card's (i).
// Each knob cell is diam + 34 (knob, label, value); cards end 8 px under it.
constexpr float kKnobD = 40.0f, kKnobRow3 = 34.0f, kGraphH = 60.0f;
constexpr float kSoundRow1 = 150.0f, kSoundRow2 = 34.0f + kKnobD + 34.0f + 8.0f, kSoundRow3 = 36.0f + kGraphH + 8.0f + kKnobRow3 + 34.0f + 8.0f;

// The colours of the zone bars over the keys (theme roles, in turn).
ImU32 zoneColour(size_t i, ImU32 fam) {
  switch (i % 4) {
    case 0: return fam;
    case 1: return theme::litRole(theme::role::kSnap);
    case 2: return theme::litRole(theme::role::kPlay);
    default: return theme::litRole(theme::role::kDraw);
  }
}

// One row of the banks rail: a raised face (lit when chosen), the label and a count.
bool railRow(const Canvas& cv, const char* id, float x, float y, float w, const std::string& label, int count, bool on, ImU32 fam) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + 24);
  ImGui::SetCursorScreenPos(p0);
  const bool hit = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) {  // K-475 A8g: a list of the rail, with how many it holds
    a11ytree::node(a11y::Role::Tab, label.rfind("\xE2", 0) == 0 && label.size() > 5 ? label.substr(5) : label, count >= 0 ? std::to_string(count) : std::string());
    a11ytree::states(on ? a11y::state::Selected : 0);
  }
  const bool hov = ImGui::IsItemHovered();
  lg::face(cv, p0, p1, on, hov, fam);
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(lg::kFBody));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), p0.y, p1.y - p0.y);
  cv.dl->PushClipRect(p0, ImVec2(p1.x - cv.d(34), p1.y), true);
  cv.dl->AddText(ImVec2(p0.x + cv.d(10), ty), on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, label.c_str());
  cv.dl->PopClipRect();
  ImGui::PopFont();
  if (count >= 0) {
    const std::string n = std::to_string(count);
    ImGui::PushFont(app().fontMono, cv.font(lg::kFValue));
    const float tw = ui::TextSizeExact(n.c_str()).x, vy = theme::textTop(ImGui::GetFont(), cv.font(lg::kFValue), p0.y, p1.y - p0.y);
    cv.dl->AddText(ImVec2(p1.x - cv.d(10) - tw, vy), cv.c.textDim, n.c_str());
    ImGui::PopFont();
  }
  lg::geo("btn", label.c_str(), x, y, w, 24);
  return hit;
}

// Zones: the patch's sample ranges as coloured bars over a piano strip (A0..C8); holding a key plays it.
// What the patch itself asks for (it was a line on the Sound page; K-499 batch 4 moved it behind the Zones card's (i)).
std::vector<std::pair<std::string, std::string>> fileDetails(const PatchInfo& pi) {
  std::vector<std::pair<std::string, std::string>> rows;
  rows.emplace_back(i18n::tr("Modulators"), std::to_string(pi.defaultMods) + " + " + i18n::plural(pi.ownMods, "%d own", "%d own"));
  rows.emplace_back(i18n::tr("Mod envelope"), i18n::tr(pi.modEnvPitch && pi.modEnvFilter ? i18n::N_("to pitch, to filter")
                                                       : pi.modEnvPitch                  ? i18n::N_("to pitch")
                                                       : pi.modEnvFilter                 ? i18n::N_("to filter")
                                                                                         : i18n::N_("none")));
  rows.emplace_back(i18n::tr("LFOs"), std::to_string(pi.lfos));
  char filt[64];
  if (pi.lowPass || pi.filterQcB > 0) std::snprintf(filt, sizeof filt, i18n::tr("low-pass, Q %d dB"), pi.filterQcB / 10);
  else std::snprintf(filt, sizeof filt, "%s", i18n::tr("open"));
  rows.emplace_back(i18n::tr("Filter"), filt);
  rows.emplace_back(i18n::tr("Exclusive"), pi.exclusiveClasses ? std::to_string(pi.exclusiveClasses) : std::string(i18n::tr("none")));
  rows.emplace_back(i18n::tr("Samples"), std::string(i18n::tr(pi.compressed ? i18n::N_("compressed") : pi.bits24 ? i18n::N_("24-bit") : i18n::N_("16-bit"))) +
                                             (pi.stereoPairs ? i18n::tr(", stereo pairs") : ""));
  return rows;
}

void zonesCard(App& a, const PluginTarget& t, const Canvas& cv, Ui& ui, const PatchInfo* pi, float y, float W, ImU32 fam) {
  lg::card(cv, "zones", kM, y, W, 96, "Zones", 0, i18n::tr("each colour one sample range  \xC2\xB7  play the keys to hear it"));
  if (pi) {  // (i): what the patch itself asks for
    const float ix = kM + lg::kPad + lg::textW(cv, app().fontBold, lg::kFTitle, i18n::tr("Zones")) + 8;
    const bool open = ImGui::IsPopupOpen("##ppfileinfo");
    if (lg::button(cv, "##ppinfo", ix, y + 7, 20, 20, "i", open, "From the file: what the patch itself asks for")) ImGui::OpenPopup("##ppfileinfo");
    {  // anchored to the button: just under it, or just over it when the screen has no room below (the button stays in view)
      const ImVec2 b0 = cv.p(ix, y + 7), b1 = cv.p(ix + 20, y + 27);
      const float gap = cv.d(4.0f), need = ImGui::GetTextLineHeightWithSpacing() * 9.0f + ImGui::GetStyle().WindowPadding.y * 2.0f;
      const ImGuiViewport* vp = ImGui::GetWindowViewport();
      const bool below = b1.y + gap + need <= vp->WorkPos.y + vp->WorkSize.y;
      ImGui::SetNextWindowPos(below ? ImVec2(b0.x, b1.y + gap) : ImVec2(b0.x, b0.y - gap), ImGuiCond_Always, ImVec2(0.0f, below ? 0.0f : 1.0f));
    }
    if (ImGui::BeginPopup("##ppfileinfo")) {
      ImGui::PushFont(app().fontBold, 0.0f);
      ImGui::TextUnformatted(i18n::tr("From the file"));
      ImGui::PopFont();
      ImGui::TextDisabled("%s", i18n::tr("What the patch itself asks for; Gridline plays all of it."));
      ImGui::Separator();
      if (ImGui::BeginTable("##ppfi", 2, ImGuiTableFlags_SizingFixedFit)) {
        for (const auto& [k, v] : fileDetails(*pi)) {
          ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(0);
          ImGui::TextDisabled("%s", k.c_str());
          ImGui::TableSetColumnIndex(1);
          ImGui::TextUnformatted(v.c_str());
        }
        ImGui::EndTable();
      }
      ImGui::EndPopup();
    }
  }
  constexpr int lo = 21, hi = 108;
  const float kx = kM + kIn, kw = W - 2 * kIn, ky = y + 32 + 12, kh = 96 - 32 - 12 - 8;
  const pn::Keys keys = pn::layout(kx, ky, kw, kh, lo, hi);
  if (pi)
    for (size_t i = 0; i < pi->ranges.size(); ++i) {
      const int a0 = std::max(lo, pi->ranges[i].first), a1 = std::min(hi, pi->ranges[i].second);
      if (a1 < a0) continue;
      const float x0 = keys.keyX(a0), x1 = keys.keyX(a1) + keys.keyW(a1);
      cv.dl->AddRectFilled(cv.p(x0 + 1, y + 32), cv.p(x1 - 1, y + 39), zoneColour(i, fam), cv.d(2));
    }
  auto inZone = [&](int k) {
    if (!pi) return true;
    for (const auto& r : pi->ranges)
      if (k >= r.first && k <= r.second) return true;
    return false;
  };
  bool down = false;
  const int over = pn::draw(cv, keys, "##ppkeys", [&](int k) { return k == ui.kbKey || k == ui.previewKey ? fam : 0; }, [&](int k) { return !inZone(k); }, true,
                            &down);
  pn::play(a, t, over, down, &ui.kbKey);
  if (over >= 0) a.setHint(pn::noteName(over) + ": " + i18n::tr("click or drag to play"));
}

// ------------------------------------------------------------------ Patches page
void patchesPage(App& a, const PluginTarget& t, const Canvas& cv, Ui& ui, const PatchRef& ref, const Sf2File* f, bool failed, int cur, float y0, float W, ImU32 fam) {
  const auto& C = cv.c;
  constexpr float h = 400, rw = 220, iw = 330;
  const float lw = W - rw - iw - 2 * kG;
  // ---- banks and lists
  lg::card(cv, "banks", kM, y0, rw, h, "Banks");
  std::vector<std::pair<int, int>> banks;  // bank, count
  if (f)
    for (const auto& p : f->presets) {
      if (banks.empty() || banks.back().first != p.bank) banks.emplace_back(p.bank, 0);
      ++banks.back().second;
    }
  const int shownBank = ui.bank >= 0 ? ui.bank : (cur >= 0 && f ? f->presets[static_cast<size_t>(cur)].bank : (banks.empty() ? 0 : banks[0].first));
  float y = y0 + 34;
  const float bx = kM + 10, bw = rw - 20;
  for (const auto& [b, n] : banks) {
    ImGui::PushID(b);
    char lbl[64];
    std::snprintf(lbl, sizeof lbl, "%03d  %s", b, b == 0 ? i18n::tr("Melodic") : b >= 120 ? i18n::tr("Drum kits") : i18n::tr("Variations"));
    if (railRow(cv, "##bank", bx, y, bw, lbl, n, ui.place == 0 && b == shownBank, fam)) ui.place = 0, ui.bank = b, ui.family.clear();
    ImGui::PopID();
    y += 28;
    if (y > y0 + h - 160) break;  // the lists keep their room
  }
  y += 8;
  lg::text(cv, app().fontBold, lg::kFCap, kM + 12, y, C.textDim, lg::upper(i18n::tr("Lists")).c_str());
  y += 18;
  const auto starred = readList(a, "patchplayer.starred");
  const auto recent = readList(a, "patchplayer.recent");
  if (railRow(cv, "##starred", bx, y, bw, std::string("\xE2\x98\x85  ") + i18n::tr("Starred"), static_cast<int>(starred.size()), ui.place == 1, fam))
    ui.place = 1, ui.family.clear();
  y += 28;
  if (railRow(cv, "##recent", bx, y, bw, std::string("\xE2\x86\xBA  ") + i18n::tr("Recent"), static_cast<int>(recent.size()), ui.place == 2, fam))
    ui.place = 2, ui.family.clear();
  y += 28;
  if (railRow(cv, "##other", bx, y, bw, i18n::tr("Other files..."), -1, false, fam)) openFileDialog(a, t);
  // ---- the rows of the place chosen
  std::vector<Row> rows;
  auto addFrom = [&](const std::vector<std::string>& keys) {
    for (const auto& k : keys) {
      Row r;
      if (!parseKey(k, r.path, r.bank, r.program)) continue;
      auto g = requestSf2(r.path);
      if (!g) continue;
      r.preset = sf2FindPreset(*g, r.bank, r.program);
      if (r.preset < 0) continue;
      r.name = g->presets[static_cast<size_t>(r.preset)].name;
      r.zones = static_cast<int>(sf2PresetRegions(*g, static_cast<size_t>(r.preset)).size());
      rows.push_back(r);
    }
  };
  static std::map<const Sf2File*, std::vector<int>> zoneCounts;  // per file: zones of each preset (computed once)
  if (ui.place == 0 && f) {
    auto& zc = zoneCounts[f];
    if (zc.size() != f->presets.size()) {
      zc.clear();
      for (size_t i = 0; i < f->presets.size(); ++i) zc.push_back(static_cast<int>(sf2PresetRegions(*f, i).size()));
    }
    for (size_t i = 0; i < f->presets.size(); ++i) {
      const auto& p = f->presets[i];
      if (p.bank != shownBank) continue;
      rows.push_back(Row{ref.path, static_cast<int>(i), p.bank, p.program, p.name, zc[i]});
    }
  } else if (ui.place == 1) {
    addFrom(starred);
  } else if (ui.place == 2) {
    addFrom(recent);
  }
  // ---- the list: search, family chips, rows
  const float lx = kM + rw + kG, lix = lx + kIn, liw = lw - 2 * kIn;
  {
    char title[80];
    if (ui.place == 1) std::snprintf(title, sizeof title, "%s", i18n::tr("Starred"));
    else if (ui.place == 2) std::snprintf(title, sizeof title, "%s", i18n::tr("Recent"));
    else std::snprintf(title, sizeof title, "%s", bankLabel(shownBank).c_str());
    const std::string note = i18n::plural(static_cast<long>(rows.size()), "%d patch", "%d patches");
    lg::card(cv, "list", lx, y0, lw, h, title, 0, note.c_str());
  }
  {
    const ImVec2 p0 = cv.p(lix, y0 + 34), p1 = cv.p(lix + liw, y0 + 34 + lg::kCtl);
    ImGui::SetCursorScreenPos(p0);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::vec(C.fieldBg));
    ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(C.fieldBorder));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, cv.d(4));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushFont(nullptr, cv.font(lg::kFBody));
    const float padY = std::max(0.0f, ((p1.y - p0.y) - ImGui::GetFontSize()) * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(cv.d(10), padY));
    ImGui::SetNextItemWidth(p1.x - p0.x);
    ImGui::InputTextWithHint("##ppfind", i18n::tr("Search: name, number or family"), ui.find, sizeof ui.find);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    lg::geo("field", "search", lix, y0 + 34, liw, lg::kCtl);
  }
  const std::string want = lower(ui.find);
  // Family chips: All and the families present in these rows (as many as fit; the rest under More).
  {
    std::vector<std::string> fams;
    for (const auto& r : rows) {
      std::string fm = patchFamily(r.bank, r.program);
      if (std::find(fams.begin(), fams.end(), fm) == fams.end()) fams.push_back(fm);
    }
    std::sort(fams.begin(), fams.end(), [](const std::string& x, const std::string& z) {
      const auto& all = patchFamilies();
      return std::find(all.begin(), all.end(), x) < std::find(all.begin(), all.end(), z);
    });
    const float cy = y0 + 68, ch = 24, gap = 4;
    ImGui::PushFont(nullptr, cv.font(10.5f));
    auto chipW = [&](const char* s) { return std::ceil(ui::TextSizeExact(s).x / cv.s) + 20.0f; };
    const float moreW = chipW(i18n::tr("More..."));
    std::vector<float> ws;
    ws.push_back(chipW(i18n::tr("All")));
    for (const auto& fm : fams) ws.push_back(chipW(i18n::tr(fm.c_str())));
    ImGui::PopFont();
    size_t fit = fams.size();
    float total = 0;
    for (float w : ws) total += w + gap;
    if (total - gap > liw) {
      total = ws[0] + gap;
      fit = 0;
      while (fit < fams.size() && total + ws[fit + 1] + gap + moreW <= liw) total += ws[fit + 1] + gap, ++fit;
    }
    // Stretch the chips to the row's width (one grid edge with the search field and the list).
    const size_t nChips = fit + 1 + (fit < fams.size() ? 1 : 0);
    float used = 0;
    for (size_t i = 0; i <= fit; ++i) used += ws[i];
    if (fit < fams.size()) used += moreW;
    const float extra = std::max(0.0f, (liw - used - gap * static_cast<float>(nChips - 1)) / static_cast<float>(nChips));
    float cx = lix;
    for (size_t i = 0; i <= fit; ++i) {
      const bool all = i == 0;
      const std::string& fm = all ? std::string() : fams[i - 1];
      const bool on = all ? ui.family.empty() : ui.family == fm;
      ImGui::PushID(static_cast<int>(i) + 300);
      if (lg::button(cv, "##chip", cx, cy, ws[i] + extra, ch, all ? "All" : fm.c_str(), on, nullptr, fam)) ui.family = all || on ? std::string() : fm;
      ImGui::PopID();
      cx += ws[i] + extra + gap;
    }
    if (fit < fams.size()) {
      const bool onMore = !ui.family.empty() && std::find(fams.begin() + static_cast<std::ptrdiff_t>(fit), fams.end(), ui.family) != fams.end();
      if (lg::button(cv, "##chipmore", cx, cy, moreW + extra, ch, onMore ? ui.family.c_str() : "More...", onMore, "The other families of this list", fam))
        ImGui::OpenPopup("##ppmorefam");
      if (ImGui::BeginPopup("##ppmorefam")) {
        for (size_t i = fit; i < fams.size(); ++i)
          if (ImGui::MenuItem(i18n::tr(fams[i].c_str()), nullptr, ui.family == fams[i])) ui.family = ui.family == fams[i] ? std::string() : fams[i];
        ImGui::EndPopup();
      }
    }
  }
  std::vector<const Row*> shown;
  for (const auto& r : rows) {
    const std::string famName = patchFamily(r.bank, r.program);
    if (!ui.family.empty() && famName != ui.family) continue;
    if (!want.empty()) {
      char num[16];
      std::snprintf(num, sizeof num, "%03d:%03d", r.bank, r.program);
      const std::string hay = lower(r.name) + " " + num + " " + std::to_string(r.program) + " " + lower(famName);
      if (hay.find(want) == std::string::npos) continue;
    }
    shown.push_back(&r);
  }
  const auto lwl = dusk::well(cv, lix, y0 + 100, liw, h - 100 - kIn);
  ImGui::SetCursorScreenPos(ImVec2(lwl.first.x + 1, lwl.first.y + 1));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
  ImGui::BeginChild("##pplist", ImVec2(lwl.second.x - lwl.first.x - 2, lwl.second.y - lwl.first.y - 2), ImGuiChildFlags_None);
  ImDrawList* ld = ImGui::GetWindowDrawList();
  int curRow = -1;
  for (size_t i = 0; i < shown.size(); ++i)
    if (shown[i]->path == ref.path && shown[i]->bank == ref.bank && shown[i]->program == ref.program) curRow = static_cast<int>(i);
  int pick = ui.devPick >= 0 && ui.devPick < static_cast<int>(shown.size()) ? ui.devPick : -1;
  ui.devPick = -1;
  // Up and down step through the list (as in the browser).
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && !shown.empty()) {
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) pick = std::min(static_cast<int>(shown.size()) - 1, curRow + 1), ui.scrollToCurrent = true;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) pick = std::max(0, curRow - 1), ui.scrollToCurrent = true;
  }
  if (shown.empty()) {
    ImGui::SetCursorPos(ImVec2(cv.d(14), cv.d(12)));
    ImGui::PushFont(nullptr, cv.font(lg::kFBody));
    ImGui::TextColored(theme::vec(C.textDim), "%s",
                       !rows.empty()       ? i18n::tr("No patch matches")
                       : ui.place == 1     ? i18n::tr("No starred patches yet: click a star in the list")
                       : ui.place == 2     ? i18n::tr("No patches used yet")
                       : ref.path.empty()  ? i18n::tr("No SF2 file chosen yet")
                       : failed            ? i18n::tr("The file is missing")
                       : !f                ? i18n::tr("The file is still loading")
                                           : i18n::tr("No patch matches"));
    ImGui::PopFont();
  }
  const float rowH = cv.d(26);
  ImGuiListClipper clip;
  clip.Begin(static_cast<int>(shown.size()), rowH);
  if (ui.scrollToCurrent && curRow >= 0) clip.IncludeItemByIndex(curRow);
  while (clip.Step()) {
    for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
      const Row& r = *shown[static_cast<size_t>(i)];
      ImGui::PushID(i);
      const ImVec2 rp = ImGui::GetCursorScreenPos();
      const float rw2 = ImGui::GetContentRegionAvail().x;
      const bool now = i == curRow;
      const std::string key = listKey(r.path, r.bank, r.program);
      const bool star = isStarred(a, key);
      ImGui::SetCursorScreenPos(rp);
      const bool starHit = ImGui::InvisibleButton("##star", ImVec2(cv.d(26), rowH));
      const bool starHov = ImGui::IsItemHovered();
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, star ? i18n::tr("Remove the star") : i18n::tr("Star this patch"));
      if (starHov) a.setHint(star ? i18n::tr("Remove the star") : i18n::tr("Star this patch (Starred list)"));
      ImGui::SetCursorScreenPos(ImVec2(rp.x + cv.d(26), rp.y));
      const bool hit = ImGui::InvisibleButton("##row", ImVec2(std::max(1.0f, rw2 - cv.d(26)), rowH));
      const bool hov = ImGui::IsItemHovered();
      if (a11ytree::collecting()) {
        a11ytree::node(a11y::Role::ListItem, r.name);
        a11ytree::states(now ? a11y::state::Selected : 0);
      }
      if (starHit) toggleStar(a, key);
      if (hit) pick = i;
      const ImVec2 r0(rp.x + cv.d(3), rp.y + cv.d(1)), r1(rp.x + rw2 - cv.d(3), rp.y + rowH - cv.d(1));
      if (now) {
        ld->AddRectFilled(r0, r1, theme::mix(C.wellBg, fam, 0.22f), cv.d(3));
        ld->AddRect(r0, r1, theme::withAlpha(fam, 0.6f), cv.d(3), 0, 1.0f);
      } else if (hov || starHov) {
        ld->AddRectFilled(r0, r1, theme::withAlpha(C.text, 0.06f), cv.d(3));
      }
      const float ty = rp.y + (rowH - cv.font(lg::kFBody)) * 0.5f;
      if (star || starHov) ui::drawIcon(ld, ui::Icon::Star, ImVec2(rp.x + cv.d(14), rp.y + rowH * 0.5f), cv.d(11), star ? fam : C.textFaint);
      char num[16];
      std::snprintf(num, sizeof num, "%03d", r.program);
      ImGui::PushFont(app().fontMono, cv.font(lg::kFValue));
      ld->AddText(ImVec2(rp.x + cv.d(32), ty + cv.d(0.5f)), C.textDim, num);
      char zt[32];
      std::snprintf(zt, sizeof zt, "%s", i18n::plural(r.zones, "%d zone", "%d zones").c_str());
      const float zw = ui::TextSizeExact(zt).x;
      ld->AddText(ImVec2(rp.x + rw2 - cv.d(14) - zw, ty + cv.d(0.5f)), C.textDim, zt);
      ImGui::PopFont();
      ImGui::PushFont(nullptr, cv.font(10.5f));
      const char* famName = i18n::tr(patchFamily(r.bank, r.program));
      const float fw = ui::TextSizeExact(famName).x;
      const float famX = rp.x + rw2 - cv.d(96) - fw;
      ld->AddText(ImVec2(famX, ty + cv.d(1)), C.textFaint, famName);
      ImGui::PopFont();
      ImGui::PushFont(now ? app().fontBold : nullptr, cv.font(lg::kFBody));
      ld->PushClipRect(ImVec2(rp.x + cv.d(70), rp.y), ImVec2(famX - cv.d(8), rp.y + rowH), true);
      ld->AddText(ImVec2(rp.x + cv.d(70), ty), now ? C.textHi : C.text, r.name.c_str());
      ld->PopClipRect();
      ImGui::PopFont();
      if (hov) {
        char hint[160];
        std::snprintf(hint, sizeof hint, "%03d:%03d %s   (%s)", r.bank, r.program, r.name.c_str(), i18n::tr("click to play it on this channel"));
        a.setHint(hint);
      }
      if (now && ui.scrollToCurrent) {
        ImGui::SetScrollHereY(0.4f);
        ui.scrollToCurrent = false;
      }
      ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + rowH));
      ImGui::Dummy(ImVec2(rw2, 0));
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
  if (pick >= 0 && pick < static_cast<int>(shown.size())) {
    const Row& r = *shown[static_cast<size_t>(pick)];
    choosePatch(a, t, r.path, r.bank, r.program, r.name);
    previewNote(a, t, ui, r.bank >= 120 ? 38 : 60);
  }
  // ---- the patch: what it is made of
  const float ix = lx + lw + kG, iix = ix + kIn, iiw = iw - 2 * kIn;
  lg::card(cv, "patch", ix, y0, iw, h, "Patch", fam);
  {
    const std::string nm = cur >= 0 && f ? f->presets[static_cast<size_t>(cur)].name : (ref.name.empty() ? std::string("-") : ref.name);
    const ImVec2 q0 = cv.p(iix, y0 + 34), q1 = cv.p(iix + iiw, y0 + 56);
    cv.dl->PushClipRect(q0, q1, true);
    lg::text(cv, app().fontBold, 15.0f, iix, y0 + 34, C.textHi, nm.c_str());
    cv.dl->PopClipRect();
    char sub[96];
    std::snprintf(sub, sizeof sub, i18n::tr("Bank %03d \xC2\xB7 Program %03d \xC2\xB7 %s"), ref.bank, ref.program, i18n::tr(patchFamily(ref.bank, ref.program)));
    lg::text(cv, nullptr, lg::kFCap + 0.5f, iix, y0 + 58, C.textFaint, sub);
  }
  float yy = y0 + 84;
  if (f && cur >= 0) {
    static std::map<std::pair<const Sf2File*, int>, PatchInfo> infos;
    auto it = infos.find({f, cur});
    if (it == infos.end()) it = infos.emplace(std::make_pair(f, cur), patchInfo(*f, static_cast<size_t>(cur))).first;
    const PatchInfo& pi = it->second;
    auto stat = [&](const char* k, const std::string& v) {
      lg::text(cv, nullptr, 10.5f, iix, yy + 3, C.textDim, k);
      lg::textRight(cv, app().fontMono, lg::kFValue, iix + iiw, yy + 3, C.text, v.c_str());
      yy += 22;
    };
    stat(i18n::tr("Zones"), std::to_string(pi.zones));
    stat(i18n::tr("Samples"), std::to_string(pi.samples) + (pi.stereoPairs ? " (" + i18n::plural(pi.stereoPairs, "%d stereo pair", "%d stereo pairs") + ")" : ""));
    stat(i18n::tr("Keys"), pi.zones ? noteName(pi.keyLo) + " " + i18n::tr("to") + " " + noteName(pi.keyHi) : "-");
    stat(i18n::tr("Velocity layers"), std::to_string(pi.velocityLayers));
    stat(i18n::tr("Loops"), pi.allLoop ? i18n::tr("all zones") : pi.loops ? i18n::tr("some zones") : i18n::tr("none"));
    stat(i18n::tr("Memory"), bytesText(pi.memory));
    stat(i18n::tr("Its own reverb"), std::to_string(static_cast<int>(std::lround(pi.reverb * 100))) + " %");
    stat(i18n::tr("Its own chorus"), std::to_string(static_cast<int>(std::lround(pi.chorus * 100))) + " %");
  }
  lg::text(cv, nullptr, lg::kFCap + 0.5f, iix, yy + 12, C.textFaint, i18n::tr("Click a row to play it on this channel."));
  lg::text(cv, nullptr, lg::kFCap + 0.5f, iix, yy + 30, C.textFaint, i18n::tr("Up and down step through the list."));
}

// ------------------------------------------------------------------ Sound page
// The SoundFont volume envelope (linear attack; decay and release falling 100 dB over their set times), amplitude
// over time: a note held `hold` seconds after the attack, then released. As the player reads it.
float sf2EnvAt(double tt, double A, double D, double S, double R, double off) {
  auto lvAt = [&](double x) {
    if (x < A) return x / std::max(1e-6, A);
    const double sDb = S > 1e-5 ? 20.0 * std::log10(S) : -100.0;
    const double d = std::min(1.0, (x - A) / std::max(1e-6, D));
    return std::pow(10.0, std::max(sDb, -100.0 * d) / 20.0);
  };
  if (tt < off) return static_cast<float>(lvAt(tt));
  const double l0 = lvAt(off), r = (tt - off) / std::max(1e-6, R);
  return static_cast<float>(l0 * std::pow(10.0, -100.0 * std::min(1.0, r) / 20.0));
}

void envelopeGraph(const Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st, const Sf2File* f, int cur, ImU32 fam) {
  const auto& C = cv.c;
  double a = 0.01, d = 1, s = 1, r = 0.3;
  if (f && cur >= 0) {
    auto regs = sf2PresetRegions(*f, static_cast<size_t>(cur));
    if (!regs.empty()) {
      const auto& g = regs[0].gen;
      a = std::pow(2.0, std::clamp(g[kAttackVolEnv], -12000, 8000) / 1200.0);
      d = std::pow(2.0, std::clamp(g[kDecayVolEnv], -12000, 8000) / 1200.0);
      s = std::pow(10.0, -std::clamp(g[kSustainVolEnv], 0, 1440) / 200.0);
      r = std::pow(2.0, std::clamp(g[kReleaseVolEnv], -12000, 8000) / 1200.0);
    }
  }
  auto prm = [&](int k) { return static_cast<size_t>(k) < st.params.size() ? static_cast<double>(st.params[static_cast<size_t>(k)]) : 0.0; };
  double A = a, D = d, S = s, R = r;
  const int mode = static_cast<int>(std::lround(prm(PpEnvMode)));
  if (mode == PpEnvScale) A *= prm(PpAttackScale), D *= prm(PpDecayScale), S = std::min(1.0, S * prm(PpSustainScale)), R *= prm(PpReleaseScale);
  if (mode == PpEnvReplace) A = prm(PpAttack), D = prm(PpDecay), S = prm(PpSustain), R = prm(PpRelease);
  const double hold = std::clamp(std::max(A, a) + std::max(D, d) * 0.6, 0.3, 8.0);
  const double off = hold, total = b21::niceCeil(off + std::max(R, r) * 0.8 + 0.05);
  for (int k = 1; k < 6; ++k) {
    const float xx = p0.x + (p1.x - p0.x) * static_cast<float>(k) / 6.0f;
    cv.dl->AddLine(ImVec2(xx, p0.y + 1), ImVec2(xx, p1.y - 1), C.gridSub, 1.0f);
  }
  for (int k = 1; k < 4; ++k) {
    const float yy = p0.y + (p1.y - p0.y) * static_cast<float>(k) / 4.0f;
    cv.dl->AddLine(ImVec2(p0.x + 1, yy), ImVec2(p1.x - 1, yy), C.gridSub, 1.0f);
  }
  const float x0 = p0.x + cv.d(4), x1 = p1.x - cv.d(4), y0 = p0.y + cv.d(18), y1 = p1.y - cv.d(4);
  auto X = [&](double tt) { return x0 + static_cast<float>(tt / total) * (x1 - x0); };
  auto Y = [&](float v) { return y1 - std::clamp(v, 0.0f, 1.0f) * (y1 - y0); };
  constexpr int kN = 200;
  ImVec2 mine[kN + 1], patch[kN + 1];
  for (int i = 0; i <= kN; ++i) {
    const double tt = total * i / kN;
    mine[i] = ImVec2(X(tt), Y(sf2EnvAt(tt, A, D, S, R, off)));
    patch[i] = ImVec2(X(tt), Y(sf2EnvAt(tt, a, d, s, r, off)));
  }
  if (mode != PpEnvPatch)
    for (int i = 0; i + 1 <= kN; i += 2) cv.dl->AddLine(patch[i], patch[i + 1], theme::withAlpha(C.textDim, 0.8f), cv.d(1.1f));
  dusk::fillUnder(cv.dl, mine, kN + 1, y1, fam, 0.14f, 0.02f, y0);
  dusk::glowPoly(cv.dl, mine, kN + 1, fam, cv.d(1.7f), C.dark);
  dusk::dashedLine(cv.dl, ImVec2(X(off), p0.y + cv.d(18)), ImVec2(X(off), p1.y - cv.d(2)), C.gridLine, cv.d(3), cv.d(3), 1.0f);
  if (mode != PpEnvPatch) b21::axisText(cv, ImVec2(p0.x + cv.d(6), p0.y + cv.d(3)), i18n::tr("dashed: from the patch"), -1);
  else b21::axisText(cv, ImVec2(p0.x + cv.d(6), p0.y + cv.d(3)), i18n::tr("the patch's own envelope"), -1);
  b21::axisText(cv, ImVec2(X(off) + cv.d(4), p0.y + cv.d(3)), i18n::tr("note off"), -1);
  b21::axisText(cv, ImVec2(p1.x - cv.d(6), p0.y + cv.d(3)), b21::fmt(total < 1 ? "%.1f s" : "%.0f s", total).c_str(), 1);
}

void vibratoGraph(const Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st, ImU32 col) {
  const auto& C = cv.c;
  auto prm = [&](int k, float d) { return static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : d; };
  const bool own = std::lround(prm(PpVibMode, 0)) == PpVibOwn;
  const double depth = prm(PpVibDepth, 0), rate = std::max(0.01f, prm(PpVibRate, 5)), delay = std::max(0.f, prm(PpVibDelay, 0)) / 1000.0;
  const double total = b21::niceCeil(std::max(1.0, delay + 4.0 / rate));
  for (int k = 1; k < 4; ++k) {
    const float xx = p0.x + (p1.x - p0.x) * static_cast<float>(k) / 4.0f;
    cv.dl->AddLine(ImVec2(xx, p0.y + 1), ImVec2(xx, p1.y - 1), C.gridSub, 1.0f);
  }
  const float mid = (p0.y + p1.y) * 0.5f + cv.d(6);
  cv.dl->AddLine(ImVec2(p0.x + 1, mid), ImVec2(p1.x - 1, mid), C.gridSub, 1.0f);
  const float x0 = p0.x + cv.d(4), x1 = p1.x - cv.d(4), amp = (p1.y - p0.y - cv.d(26)) * 0.5f;
  const double scale = std::max(25.0, b21::niceCeil(depth));
  constexpr int kN = 240;
  ImVec2 pts[kN + 1];
  for (int i = 0; i <= kN; ++i) {
    const double tt = total * i / kN;
    const double v = own && tt >= delay ? std::sin(2.0 * 3.14159265358979 * rate * (tt - delay)) * depth / scale : 0.0;
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / kN, mid - static_cast<float>(v) * amp);
  }
  dusk::glowPoly(cv.dl, pts, kN + 1, own ? col : theme::withAlpha(C.textDim, 0.7f), cv.d(1.6f), C.dark);
  const std::string cap = own ? b21::fmt("\xC2\xB1%.0f ct", depth) + b21::fmt("  \xC2\xB7  %.1f Hz", rate) + b21::fmt("  \xC2\xB7  after %.0f ms", delay * 1000.0)
                              : std::string(i18n::tr("as the patch sets it (its own LFO)"));
  b21::axisText(cv, ImVec2(p0.x + cv.d(6), p0.y + cv.d(3)), cap.c_str(), -1);
}

std::string signedText(double v, const char* unit) { return std::fabs(v) < 0.005 ? std::string("0 ") + unit : b21::fmt("%+.0f ", v) + unit; }

void soundPage(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, const Sf2File* f, int cur, float y0, float W, ImU32 fam) {
  const auto& C = cv.c;
  const ImU32 vibCol = theme::litRole(theme::role::kSnap);
  auto prm = [&](int k, float d) { return static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : d; };
  // ---- row 1: output, pitch, voices, filter (K-499 batch 4: 40 px knobs, the kit's medium)
  const float h1 = kSoundRow1, fr[4] = {0.28f, 0.28f, 0.21f, 0.23f};
  float x = kM;
  const float avail = W - 3 * kG;
  float cw[4];
  for (int i = 0; i < 4; ++i) cw[i] = std::round(avail * fr[i]);
  cw[3] = W - 3 * kG - cw[0] - cw[1] - cw[2];
  const float ky = y0 + 34, kd = kKnobD, by = y0 + h1 - 8 - lg::kCtl;  // (8 px under the knob cells, 8 above the card edge)
  auto knobs = [&](float cx0, float w, std::initializer_list<std::pair<int, const char*>> ks, const std::function<std::string(int, double)>& fmt) {
    // K-544 (Q-16 de "Transponieren"; coordinator 12-17): equal cells when the widest label fits one, label-sized
    // cells otherwise (knob_cells.h)
    const int n = std::min(8, static_cast<int>(ks.size()));
    float need[8] = {}, cx[8] = {}, cw[8] = {};
    int i = 0;
    for (const auto& [k, nm] : ks) {
      (void)k;
      if (i < 8) need[i] = lg::textW(cv, nullptr, lg::kFLabel, i18n::tr(nm)) + 12.0f;
      ++i;
    }
    gl::packs::samplers::knobCells(cx0 + kIn, w - 2 * kIn, need, n, cx, cw);
    i = 0;
    for (const auto& [k, nm] : ks) {
      if (i >= 8) break;
      const int pk = k;
      lg::knob(a, t, cv, k, cx[i], ky, kd, nm, cw[i], fam, [&fmt, pk](double v) { return fmt(pk, v); });
      ++i;
    }
  };
  auto fmtOf = [](int k, double v) -> std::string {
    switch (k) {
      case PpVolume: return b21::fmt("%.1f dB", v);
      case PpPan: return std::fabs(v) < 0.005 ? std::string("C") : b21::fmt(v < 0 ? "L %.0f" : "R %.0f", std::fabs(v) * 100.0);
      case PpReverb:
      case PpChorus:
      case PpRevAmount:
      case PpRevRoom:
      case PpChoAmount:
      case PpChoDepth:
      case PpRevTone:
      case PpKeyTrack: return b21::fmt("%.0f%%", v * 100.0);
      case PpChoRate: return b21::fmt("%.2f Hz", v);
      case PpTranspose: return signedText(v, "st");
      case PpFine: return signedText(v, "ct");
      case PpBendRange: return b21::fmt("%.0f st", v);
      case PpGlide: return b21::fmt("%.0f ms", v);
      case PpPolyphony: return b21::fmt("%.0f", v);
      case PpCutoff:
      case PpResonance: return b21::fmt("%+.0f%%", v * 100.0);
      default: return b21::fmt("%.2f", v);
    }
  };
  lg::card(cv, "output", x, y0, cw[0], h1, "Output");
  knobs(x, cw[0], {{PpVolume, "Volume"}, {PpPan, "Pan"}}, fmtOf);  // (the sends are on the Reverb and Chorus cards)
  if (t.isChannel()) {  // the sends: two outputs of the channel; one click routes them to a reverb and a chorus track
    const Song& s = a.doc.song();
    const auto [rv, chn] = patchSendTracks(s, t.owner);
    const int ri = rv == kNoId ? -1 : s.mixerIndex(rv), ci = chn == kNoId ? -1 : s.mixerIndex(chn);
    if (lg::button(cv, "##ppsends", x + kIn, by, 130, lg::kCtl, i18n::N_("Sends to mixer"), false,
                   i18n::N_("Make a reverb track and a chorus track (Gridline's own effects), send the Reverb and Chorus outputs to them, "
                            "and switch both effects To mixer")) &&
        ri < 0 && ci < 0)
      a.doc.editSong("send reverb and chorus to mixer tracks", [&](Song& song) { routePatchSends(song, t.owner); });
    if (ri >= 0 || ci >= 0) {
      const std::string where = std::string(i18n::tr("to tracks")) + " " + (ri >= 0 ? std::to_string(ri) : std::string("-")) + ", " + (ci >= 0 ? std::to_string(ci) : std::string("-"));
      lg::text(cv, nullptr, lg::kFCap + 0.5f, x + kIn + 140, by + 7, C.textFaint, where.c_str());
      b21::hintOver(a, cv, x + kIn + 140, by, cw[0] - 2 * kIn - 140, lg::kCtl,
                    [&] {  // one sentence for the translators (Q-16)
                      char b[256];
                      const std::string rn = ri >= 0 ? mixerTrackName(s, static_cast<size_t>(ri)) : "-", cn = ci >= 0 ? mixerTrackName(s, static_cast<size_t>(ci)) : "-";
                      std::snprintf(b, sizeof b, i18n::tr("Reverb send to %s, chorus send to %s"), rn.c_str(), cn.c_str());
                      return std::string(b);
                    }());
    }
  }
  x += cw[0] + kG;
  lg::card(cv, "pitch", x, y0, cw[1], h1, "Pitch");
  knobs(x, cw[1], {{PpTranspose, "Transpose"}, {PpFine, "Fine"}, {PpBendRange, "Bend"}, {PpGlide, "Glide"}}, fmtOf);
  x += cw[1] + kG;
  lg::card(cv, "voices", x, y0, cw[2], h1, "Voices");
  knobs(x, cw[2], {{PpPolyphony, "Polyphony"}}, fmtOf);
  {
    const float half = (cw[2] - 2 * kIn - 8) / 2.0f;
    static const char* pm[2] = {i18n::N_("Poly"), i18n::N_("Mono")};
    lg::seg(a, t, cv, PpMono, x + kIn, by, half, lg::kCtl, pm, 2, false, fam, false, "voices");
    lg::combo(a, t, cv, PpVelocity, x + kIn + half + 8, by, half, lg::kCtl, "");
    b21::hintOver(a, cv, x + kIn + half + 8, by, half, lg::kCtl, i18n::tr("Velocity: how the notes' velocity sets their level (Normal, Soft, Hard, Fixed)"));
  }
  x += cw[2] + kG;
  lg::card(cv, "filter", x, y0, cw[3], h1, "Filter");
  knobs(x, cw[3], {{PpCutoff, "Cutoff"}, {PpResonance, "Reso"}, {PpKeyTrack, "Key track"}}, fmtOf);
  lg::text(cv, nullptr, lg::kFCap + 0.5f, x + kIn, by + 7, C.textFaint, i18n::tr("offsets on the patch's own filter"));
  // ---- row 2 (K-499 batch 4, GitHub #93): the reverb and chorus. On, where they play (Built-in: inside the player,
  // each zone sending its own amount; To mixer: outputs 2 and 3 at the send levels), and their knobs.
  {
    const float yr = y0 + h1 + kG, hr = kSoundRow2, half = std::round((W - kG) / 2.0f);
    struct Fx {
      const char* name;
      int on, route, amount, send;
      int more[2];
      const char* moreName[2];
      const char* inHint;
      const char* mixHint;
    };
    const Fx fxs[2] = {{i18n::N_("Reverb"), PpRevOn, PpRevRoute, PpRevAmount, PpReverb, {PpRevRoom, PpRevTone}, {i18n::N_("Room"), i18n::N_("Tone")},
                        i18n::N_("Built-in: Gridline's reverb inside the player; each zone sends as much as the SoundFont sets (Amount scales it)"),
                        i18n::N_("To mixer: the Reverb output (output 2) carries the sound at the Send level, for a reverb on a mixer track")},
                       {i18n::N_("Chorus"), PpChoOn, PpChoRoute, PpChoAmount, PpChorus, {PpChoRate, PpChoDepth}, {i18n::N_("Rate"), i18n::N_("Depth")},
                        i18n::N_("Built-in: Gridline's chorus inside the player; each zone sends as much as the SoundFont sets (Amount scales it)"),
                        i18n::N_("To mixer: the Chorus output (output 3) carries the sound at the Send level, for a chorus on a mixer track")}};
    static const char* routes[2] = {i18n::N_("Built-in"), i18n::N_("To mixer")};  // drawn through tr()
    for (int k = 0; k < 2; ++k) {
      const Fx& fx = fxs[k];
      const float fx0 = kM + static_cast<float>(k) * (half + kG), fw = k == 0 ? half : W - half - kG;
      const bool on = prm(fx.on, 1) >= 0.5f, mixer = std::lround(prm(fx.route, PpRouteMixer)) == PpRouteMixer;
      // K-542: the effect's switch is an [Off | On] pair right after the card's name (it was the lamp before the name);
      // the segments on the right say where it plays.
      lg::card(cv, k == 0 ? "reverb" : "chorus", fx0, yr, fw, hr, fx.name);  // (no section dot: it read as a lamp beside the pair)
      {
        const float px = fx0 + lg::kPad + lg::textW(cv, app().fontBold, lg::kFTitle, i18n::tr(fx.name)) + 10.0f;
        dusk::OnOffOpts oo;
        oo.accent = vibCol, oo.name = fx.name;
        dusk::onOff(a, t, cv, fx.on, px, yr + 6, dusk::onOffPairW(cv, oo.fontPt), 22, "", oo);  // the route segments' line and height
      }
      const float sw = 180;
      lg::seg(a, t, cv, fx.route, fx0 + fw - kIn - sw, yr + 6, sw, 22, routes, 2, false, vibCol, false, k == 0 ? "reverb route" : "chorus route", 10.5f);
      b21::hintOver(a, cv, fx0 + fw - kIn - sw, yr + 6, sw, 22, i18n::tr(mixer ? fx.mixHint : fx.inHint));
      const float cell = (fw - 2 * kIn) / 3.0f;  // three knob cells on both cards
      const int first = mixer ? fx.send : fx.amount;
      lg::knob(a, t, cv, first, fx0 + kIn + cell * 0.5f, yr + 34, kd, mixer ? "Send" : "Amount", cell, vibCol,
               [first, &fmtOf](double v) { return fmtOf(first, v); }, !on);
      for (int i = 0; i < 2; ++i) {
        const int q = fx.more[i];
        lg::knob(a, t, cv, q, fx0 + kIn + cell * (static_cast<float>(i + 1) + 0.5f), yr + 34, kd, fx.moreName[i], cell, vibCol,
                 [q, &fmtOf](double v) { return fmtOf(q, v); }, !on || mixer);
      }
    }
  }
  // ---- row 3: volume envelope, vibrato
  const float y1 = y0 + h1 + kG + kSoundRow2 + kG, h2 = kSoundRow3, ew = std::round((W - kG) * 0.6f), vw = W - kG - ew;
  {
    lg::card(cv, "envelope", kM, y1, ew, h2, "Volume envelope");
    static const char* em[3] = {i18n::N_("From the patch"), i18n::N_("Scale"), i18n::N_("Replace")};  // lg::seg draws through tr()
    const float sw = 290;
    lg::seg(a, t, cv, PpEnvMode, kM + ew - kIn - sw, y1 + 6, sw, 22, em, 3, false, fam, false, "envelope", 10.5f);
    const auto gw = dusk::well(cv, kM + kIn, y1 + 36, ew - 2 * kIn, kGraphH);
    envelopeGraph(cv, gw.first, gw.second, st, f, cur, fam);
    const int mode = static_cast<int>(std::lround(prm(PpEnvMode, 0)));
    const int base = mode == PpEnvReplace ? PpAttack : PpAttackScale;
    const float cell = (ew - 2 * kIn) / 4.0f, ky2 = y1 + 36 + kGraphH + 8;
    static const char* nm[4] = {i18n::N_("Attack"), i18n::N_("Decay"), i18n::N_("Sustain"), i18n::N_("Release")};
    for (int k = 0; k < 4; ++k) {
      const int pk = base + k;
      lg::knob(a, t, cv, pk, kM + kIn + cell * (static_cast<float>(k) + 0.5f), ky2, kKnobRow3, nm[k], cell, fam,
               [pk](double v) {
                 if (pk >= PpAttackScale && pk <= PpReleaseScale) return b21::fmt("%.2fx", v);
                 if (pk == PpSustain) return b21::fmt("%.0f%%", v * 100.0);
                 return v < 1.0 ? b21::fmt("%.0f ms", v * 1000.0) : b21::fmt("%.2f s", v);
               },
               mode == PpEnvPatch);
    }
    if (mode == PpEnvPatch) b21::hintOver(a, cv, kM + kIn, ky2, ew - 2 * kIn, kKnobRow3 + 34, i18n::tr("Scale or Replace the patch's envelope to change it here"));
  }
  {
    const float vx = kM + ew + kG;
    lg::card(cv, "vibrato", vx, y1, vw, h2, "Vibrato");  // K-542: no section dot (as Reverb and Chorus, whose dot was their switch)
    static const char* vm[2] = {i18n::N_("From the patch"), i18n::N_("Own")};
    const float sw = 180;
    lg::seg(a, t, cv, PpVibMode, vx + vw - kIn - sw, y1 + 6, sw, 22, vm, 2, false, vibCol, false, "vibrato", 10.5f);
    const auto gw = dusk::well(cv, vx + kIn, y1 + 36, vw - 2 * kIn, kGraphH);
    vibratoGraph(cv, gw.first, gw.second, st, vibCol);
    const bool own = std::lround(prm(PpVibMode, 0)) == PpVibOwn;
    const float cell = (vw - 2 * kIn) / 4.0f, ky2 = y1 + 36 + kGraphH + 8;
    lg::knob(a, t, cv, PpVibDepth, vx + kIn + cell * 0.5f, ky2, kKnobRow3, "Depth", cell, vibCol, [](double v) { return b21::fmt("%.0f ct", v); }, !own);
    lg::knob(a, t, cv, PpVibRate, vx + kIn + cell * 1.5f, ky2, kKnobRow3, "Rate", cell, vibCol, [](double v) { return b21::fmt("%.1f Hz", v); }, !own);
    lg::knob(a, t, cv, PpVibDelay, vx + kIn + cell * 2.5f, ky2, kKnobRow3, "Delay", cell, vibCol, [](double v) { return b21::fmt("%.0f ms", v); }, !own);
    lg::knob(a, t, cv, PpModWheel, vx + kIn + cell * 3.5f, ky2, kKnobRow3, "Mod wheel", cell, vibCol, [](double v) { return b21::fmt("%.0f ct", v); });
  }
}

// B2: the two pages as the plugin header's page tabs.
pui::HeaderParts ppHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.pages = {i18n::N_("Patches"), i18n::N_("Sound")};
  return p;
}
const pui::HeaderPartsReg kPpHeader(kType, ppHeader);

}  // namespace

void drawPatchPlayerEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = stateOf(a, t);
  if (!sp) return;
  const PluginState st = *sp;
  Ui& ui = gUi[t.key()];
  const PatchRef ref = parsePatchRef(st.data);
  bool failed = false;
  std::string err;
  auto file = ref.path.empty() ? nullptr : requestSf2(ref.path, &failed, &err);
  const Sf2File* f = file.get();
  int cur = -1;
  if (f) cur = sf2FindPreset(*f, ref.bank, ref.program);
  if (ui.previewKey >= 0 && ImGui::GetTime() > ui.previewOff) {
    if (t.isChannel()) a.engine.noteOff(t.owner, ui.previewKey);
    ui.previewKey = -1;
  }
  constexpr float kW = 1100.0f;
  // B2: under the plugin header the pages are its tabs (ppHeader) and the band is left out; drawn alone the band
  // keeps the name-free band with the tabs.
  const bool hdr = pui::headerDrawn(t);
  if (ui.devTab >= 0) {
    ui.tab = std::clamp(ui.devTab, 0, 1), ui.devTab = -1;
    if (hdr) pui::editorPage(t) = ui.tab;
  }
  if (hdr) ui.tab = std::clamp(pui::editorPage(t), 0, 1);
  auto heightOf = [](int tab) {
    return tab == 1 ? 54 + lg::kCtl + kG + kSoundRow1 + kG + kSoundRow2 + kG + kSoundRow3 + kG + 96 + kM : 54 + lg::kCtl + kG + 400 + kG + 96 + kM;
  };
  const float kH = heightOf(ui.tab);
  ImGui::PushID(kType);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 46.0f : -1.0f);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const float W = kW - 2 * kM;
  // ---- title band: wordmark, tagline, the two pages
  if (!hdr) {
    static const char* pages[2] = {i18n::N_("Patches"), i18n::N_("Sound")};
    const float tw = dusk::pageTabWidth(cv, i18n::tr(pages[0])) + dusk::pageTabWidth(cv, i18n::tr(pages[1])) + 8;
    k401fx::titleBand(a, cv, kType, kW, tw);
    k401fx::pageTabs(a, cv, "##pppages", pages, 2, ui.tab, kW - kM - tw, 7, fam);
    pui::editorPage(t) = ui.tab;
  }
  // ---- the patch strip: file, patch with arrows and star, the file's summary
  const float sy = 54;
  {
    const std::string fname = ref.path.empty() ? std::string(i18n::tr("Choose an SF2 file...")) : fs::u8path(ref.path).filename().u8string();
    if (lg::field(cv, "##ppfile", kM, sy, 250, lg::kCtl, fname.c_str(), true, 0, nullptr)) ImGui::OpenPopup("##ppfiles");
    a11ytree::node(a11y::Role::ComboBox, i18n::tr("SoundFont file"), fname);  // K-475 A8g
    if (ImGui::IsItemHovered()) a.setHint(ref.path.empty() ? std::string(i18n::tr("Open a .sf2 or .sf3 file")) : ref.path);
    if (ImGui::BeginPopup("##ppfiles")) {
      if (ImGui::MenuItem(i18n::tr("Open an SF2 file..."))) openFileDialog(a, t);
      const auto files = readList(a, "patchplayer.files");
      if (!files.empty()) ImGui::Separator();
      for (const auto& p : files) {
        if (p == ref.path) continue;
        if (ImGui::MenuItem(fs::u8path(p).filename().u8string().c_str())) {
          if (auto g = loadSf2(p)) choosePatch(a, t, p, g->presets.front().bank, g->presets.front().program, g->presets.front().name);
          else a.notify(std::string(i18n::tr("Cannot read")) + " " + p, true);
        }
      }
      ImGui::EndPopup();
    }
  }
  constexpr float infoW = 260;
  const float px = kM + 250 + kG, pw = W - 250 - kG - 2 * lg::kCtl - 8 - 34 - kG - infoW - kG;
  auto step = [&](int d) {
    if (!f || f->presets.empty()) return;
    const int i = cur < 0 ? 0 : gl::clampSafe(cur + d, 0, static_cast<int>(f->presets.size()) - 1);
    const auto& pr = f->presets[static_cast<size_t>(i)];
    choosePatch(a, t, ref.path, pr.bank, pr.program, pr.name);
  };
  if (lg::button(cv, "##ppprev", px, sy, lg::kCtl, lg::kCtl, "<", false, "Previous patch")) step(-1);
  {
    char num[16];
    std::snprintf(num, sizeof num, "%03d : %03d", ref.bank, ref.program);
    const std::string nm = cur >= 0 && f ? f->presets[static_cast<size_t>(cur)].name : ref.name;
    const std::string shown = std::string(num) + "   " + nm;
    if (lg::field(cv, "##ppfield", px + lg::kCtl + 4, sy, pw, lg::kCtl, shown.c_str(), true, C.textHi, "Every patch of the file in a searchable list"))
      ImGui::OpenPopup("##pppatches");
    a11ytree::node(a11y::Role::ComboBox, i18n::tr("Patch"), shown);  // K-475 A8g
  }
  if (lg::button(cv, "##ppnext", px + lg::kCtl + 8 + pw, sy, lg::kCtl, lg::kCtl, ">", false, "Next patch")) step(1);
  {
    const std::string key = listKey(ref.path, ref.bank, ref.program);
    const bool star = !ref.path.empty() && isStarred(a, key);
    if (lg::button(cv, "##ppstar", px + 2 * lg::kCtl + 12 + pw, sy, 34, lg::kCtl, "\xE2\x98\x85", star, star ? "Remove the star" : "Star this patch (Starred list)", fam) &&
        !ref.path.empty())
      toggleStar(a, key);
  }
  ImGui::SetNextWindowSizeConstraints(ImVec2(300, 0), ImVec2(460, 380));
  if (ImGui::BeginPopup("##pppatches")) {
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##pppfind", i18n::tr("name, number or family"), ui.find, sizeof ui.find);
    const std::string want = lower(ui.find);
    ImGui::BeginChild("##ppprows", ImVec2(0, 320));
    if (f)
      for (size_t i = 0; i < f->presets.size(); ++i) {
        const auto& pr = f->presets[i];
        char row[128];
        std::snprintf(row, sizeof row, "%03d:%03d  %s##ppp%zu", pr.bank, pr.program, pr.name.c_str(), i);
        if (!want.empty() && (lower(row) + " " + lower(patchFamily(pr.bank, pr.program))).find(want) == std::string::npos) continue;
        const bool now = static_cast<int>(i) == cur;
        if (ImGui::Selectable(row, now)) {
          choosePatch(a, t, ref.path, pr.bank, pr.program, pr.name);
          ImGui::CloseCurrentPopup();
        }
        if (now && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY(0.4f);
      }
    ImGui::EndChild();
    ImGui::EndPopup();
  }
  {
    std::string info;
    if (f) {
      std::vector<int> banks;
      for (const auto& p : f->presets)
        if (std::find(banks.begin(), banks.end(), p.bank) == banks.end()) banks.push_back(p.bank);
      std::error_code ec;
      const auto size = fs::file_size(fs::u8path(ref.path), ec);
      info = (ec ? std::string() : bytesText(static_cast<size_t>(size)) + " \xC2\xB7 ") + i18n::plural(static_cast<long>(f->presets.size()), "%d patch", "%d patches") + " \xC2\xB7 " +
             i18n::plural(static_cast<long>(banks.size()), "%d bank", "%d banks") + " \xC2\xB7 " + i18n::tr("loaded");
      if (f->undecodable) info += " \xC2\xB7 " + i18n::plural(static_cast<long>(f->undecodable), "%d sample could not be decoded", "%d samples could not be decoded");
    } else if (failed && !ref.path.empty()) {
      info = i18n::tr("The file is missing");
    } else if (!ref.path.empty()) {
      info = i18n::tr("loading...");
    }
    const float ix = kM + W - infoW;
    if (failed && !ref.path.empty()) {
      lg::text(cv, nullptr, lg::kFCap + 0.5f, ix, sy + 7, theme::litRole(theme::role::kPaint), info.c_str());
      if (lg::button(cv, "##ppfind2", kM + W - 120, sy, 120, lg::kCtl, "Find the file...", false, "Search for the missing file, as for samples"))
        exportui::openMissingSamples(a);
    } else {
      const ImVec2 q0 = cv.p(ix, sy), q1 = cv.p(kM + W, sy + lg::kCtl);
      cv.dl->PushClipRect(q0, q1, true);
      lg::textRight(cv, nullptr, lg::kFCap + 0.5f, kM + W, sy + 7, C.textFaint, info.c_str());
      cv.dl->PopClipRect();
    }
  }
  // ---- the page
  const float y0 = sy + lg::kCtl + kG;
  if (ui.tab == 0) patchesPage(a, t, cv, ui, ref, f, failed, cur, y0, W, fam);
  else soundPage(a, t, cv, st, f, cur, y0, W, fam);
  // ---- zones on the keys
  PatchInfo pi;
  const bool havePi = f && cur >= 0;
  if (havePi) pi = patchInfo(*f, static_cast<size_t>(cur));
  // K-539: under the page drawn (a click on the band's page tabs switches the page after kH was taken: for that
  // frame the zones card sat on the Sound page's envelope row)
  zonesCard(a, t, cv, ui, havePi ? &pi : nullptr, heightOf(ui.tab) - kM - 96, W, fam);
  dusk::end(cv);
  ImGui::PopID();
}

std::string patchPlayerTitle(const PluginState& st) {
  const PatchRef r = parsePatchRef(st.data);
  if (r.path.empty()) return "";
  char num[16];
  std::snprintf(num, sizeof num, "%03d:%03d", r.bank, r.program);
  std::string name = r.name;
  if (auto f = requestSf2(r.path)) {
    const int i = sf2FindPreset(*f, r.bank, r.program);
    if (i >= 0) name = f->presets[static_cast<size_t>(i)].name;
  }
  return std::string(num) + " " + name;
}

// Dev input: "patchplayer tab <0|1>", "patchplayer find <text>", "patchplayer pick <row>",
// "patchplayer family <name|->", "patchplayer place <0..2>", "patchplayer state".
bool patchPlayerDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (cmd != "patchplayer") return false;
  if (args.empty()) return true;
  for (auto& [k, ui] : gUi) {
    (void)k;
    if (args[0] == "tab" && args.size() > 1) ui.devTab = std::atoi(args[1].c_str());  // (applied when it draws: the B2 header's page too)
    else if (args[0] == "find") {
      std::string s;
      for (size_t i = 1; i < args.size(); ++i) s += (i > 1 ? " " : "") + args[i];
      std::snprintf(ui.find, sizeof ui.find, "%s", s.c_str());
    } else if (args[0] == "pick" && args.size() > 1) {
      ui.devPick = std::atoi(args[1].c_str());
    } else if (args[0] == "family" && args.size() > 1) {
      ui.family = args[1] == "-" ? std::string() : args[1];
    } else if (args[0] == "place" && args.size() > 1) {
      ui.place = std::atoi(args[1].c_str());
    }
  }
  if (args[0] == "open") {  // the first Patch Player channel's window (in the Tracker, as "Open plugin window")
    for (const auto& c : a.doc.song().channels)
      if (c.plugin.type == kPatchPlayerType) {
        if (layoutui::active() == layout::Preset::Tracker) trackereditors::openPluginWindow(a, c.id);
        else a.settingsChannel = c.id;
        break;
      }
  }
  if (args[0] == "sends") {  // the Sends to mixer button of the first Patch Player channel
    for (const auto& c : a.doc.song().channels)
      if (c.plugin.type == kPatchPlayerType) {
        const ObjectId id = c.id;
        a.doc.editSong("send reverb and chorus to mixer tracks", [&](Song& song) { routePatchSends(song, id); });
        break;
      }
  }
  if (args[0] == "state") {
    for (const auto& c : a.doc.song().channels)
      if (c.plugin.type == kPatchPlayerType) {
        const PatchRef r = parsePatchRef(c.plugin.data);
        const auto [rv, ch] = patchSendTracks(a.doc.song(), c.id);
        const MixerTrack* rt = a.doc.song().mixerTrack(rv);
        const MixerTrack* ct = a.doc.song().mixerTrack(ch);
        std::printf("PATCHPLAYER channel=%s bank=%d program=%d name=%s reverb=%.2f chorus=%.2f sends=%s,%s undo=\"%s\" file=%s\n", c.name.c_str(), r.bank,
                    r.program, r.name.c_str(), c.plugin.params.size() > PpChorus ? static_cast<double>(c.plugin.params[PpReverb]) : 0.0,
                    c.plugin.params.size() > PpChorus ? static_cast<double>(c.plugin.params[PpChorus]) : 0.0,
                    rt ? rt->slots[0].plugin.type.c_str() : "-", ct ? ct->slots[0].plugin.type.c_str() : "-", a.doc.history().undoLabel().c_str(),
                    r.path.c_str());
      }
    std::fflush(stdout);
  }
  return true;
}

}  // namespace gl::packs::samplers
