// Gridline — "plasma" pack: the Synth and Effects tabs (see plasma_ui.h). The sound is a grid of
// blocks, one per part: the layers, Root and Texture, the filters and the amp in signal order,
// the modulation under them. A sidebar at the right holds the parts to drag in (each family
// counts what is free) and a library of tables, LFO shapes and sounds. Adding or removing a block
// switches one of the engine's fixed slots on or off; the block order on screen is the editor's
// own and never changes the sound.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include "../../app/CollabUi.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "plasma_dsp.h"
#include "plasma_ui.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::plasma::ui {
namespace fs = std::filesystem;

int tabOf(int v) {
  switch (v) {
    case VEffects: return TabEffects;
    case VLinks: return TabLinks;
    case VVoices:
    case VKeys:
    case VArp:
    case VPhrases:
    case VZones: return TabPlay;
    case VSetup: return TabSetup;
    default: return TabSynth;
  }
}

float sidebarW(const Ui& u) {
  if (u.patch || isOverlay(u.view) || u.view != VEffects || u.large) return 0;
  return M(284);  // Effects palette sidebar
}

namespace {

// ---- block ids: 0..2 layers, 3 Root, 4 Texture, 10..11 filters, 20 Amp (the sound row);
// 100 + l LFOs, 200 + e envelopes (2..4), 300 Macros, 310 Key and touch, 320 Chance (modulation)
constexpr int kAmpId = 20, kMacroId = 300, kKeysId = 310, kChanceId = 320;

// ---- the parts in the sidebar (the payload "PLASMA_PART": a module family, 100 + an effect
// type, 200 + a table number, 1000 + an LFO shape)
enum Part : int { PLayer = 0, PRoot, PTexture, PFilter, PLfo, PEnv, PMacro, PKeys, PChance, PCount };
constexpr int kAmpTile = 90;  // the sidebar's Amp tile (always 1 of 1, not a part to add)
constexpr int kPartFx = 100, kPartTable = 200, kPartShape = 1000;
const char* partName(int p) {
  static const char* const n[PCount] = {i18n::N_("Layer"), i18n::N_("Root"), i18n::N_("Texture"), i18n::N_("Filter"), i18n::N_("LFO"), i18n::N_("Envelope"), i18n::N_("Macro"), i18n::N_("Key and touch"), i18n::N_("Chance")};
  return p >= 0 && p < PCount ? n[p] : "";
}
// K-545e: "every place of this part is in use", one whole sentence per part (%s: the count) for translators.
const char* partFullHint(int p) {
  switch (p) {
    case PLayer: return i18n::N_("All %s layers are in use: remove one to add another");
    case PFilter: return i18n::N_("All %s filters are in use: remove one to add another");
    case PLfo: return i18n::N_("All %s LFOs are in use: remove one to add another");
    case PEnv: return i18n::N_("All %s envelopes are in use: remove one to add another");
    case PMacro: return i18n::N_("All %s macros are in use: remove one to add another");
    default: return "";  // (the synth has one of each other part: see partTile)
  }
}

bool differsFromDefault(const Ctx& c, int k0, int n) {
  for (int k = k0; k < k0 + n; ++k)
    if (const ParamDesc* d = pdesc(k); d && std::fabs(val(c, k) - d->def) > 1e-9) return true;
  return false;
}
int linksFrom(const Ctx& c, int fam) {
  int n = 0;
  for (int s = 0; s < kModSlots; ++s) {
    const int src = vali(c, modP(s, M_Source));
    if (src > SrcNone && vali(c, modP(s, M_Dest)) > 0 && familyOf(src) == fam && (fam != FamMacro)) ++n;
  }
  return n;
}
bool lfoUsed(const Ctx& c, int l) {
  return linksOf(c, SrcLfo1 + l) + linksOf(c, SrcLfo1Y + l) > 0 || !c.m.lfo[static_cast<size_t>(l)].pts.empty() || differsFromDefault(c, lfoP(l, 0), L_Count);
}
bool envUsed(const Ctx& c, int e) { return linksOf(c, SrcEnv1 + e) > 0 || differsFromDefault(c, envP(e, 0), E_Count); }
int macrosUsed(const Ctx& c) {
  int hi = 0;
  for (int i = 0; i < kMacros; ++i)
    if (linksOf(c, SrcMacro1 + i) > 0 || !c.m.macroName[static_cast<size_t>(i)].empty() || differsFromDefault(c, macroP(i), 1)) hi = i + 1;
  return hi;
}
int macrosShown(const Ctx& c) {
  if (c.u.reachAll) return kMacros;
  const int n = std::max({4, macrosUsed(c), c.u.macrosShown});
  return n > 4 ? kMacros : 4;
}

bool present(const Ctx& c, int id) {
  if (c.u.reachAll) return true;
  if (id < 3) return val(c, oscP(id, O_Enable)) >= 0.5;
  if (id == 3) return val(c, subP(S_Enable)) >= 0.5;
  if (id == 4) return val(c, noiseP(N_Enable)) >= 0.5;
  if (id == 10 || id == 11) return val(c, filtP(id - 10, F_Enable)) >= 0.5;
  if (id == kAmpId || id == kMacroId) return true;
  if (id >= 100 && id < 100 + kLfos) return id == 100 || ((c.u.added >> (id - 100)) & 1u) || lfoUsed(c, id - 100);
  if (id >= 200 && id < 200 + kEnvs) return ((c.u.added >> (10 + id - 200)) & 1u) || envUsed(c, id - 200);
  if (id == kKeysId) return ((c.u.added >> 22) & 1u) || linksFrom(c, FamKey) > 0;
  if (id == kChanceId) return ((c.u.added >> 23) & 1u) || linksFrom(c, FamChance) > 0;
  return false;
}
// In use / slots of a part family.
std::pair<int, int> partCount(const Ctx& c, int p) {
  int n = 0;
  switch (p) {
    case PLayer:
      for (int o = 0; o < kOscs; ++o) n += present(c, o);
      return {n, kOscs};
    case PRoot: return {present(c, 3) ? 1 : 0, 1};
    case PTexture: return {present(c, 4) ? 1 : 0, 1};
    case PFilter: return {present(c, 10) + present(c, 11), kFilters};
    case PLfo:
      for (int l = 0; l < kLfos; ++l) n += present(c, 100 + l);
      return {n, kLfos};
    case PEnv:
      n = 1;  // Envelope 1 is the Amp's
      for (int e = 1; e < kEnvs; ++e) n += present(c, 200 + e);
      return {n, kEnvs};
    case PMacro: return {macrosShown(c), kMacros};
    case PKeys: return {present(c, kKeysId) ? 1 : 0, 1};
    case PChance: return {present(c, kChanceId) ? 1 : 0, 1};
    default: return {0, 0};
  }
}
// Adds a part: the next free slot of its family. Returns the block id (-1: the family is full).
int addPart(Ctx& c, int p) {
  Ui& u = c.u;
  switch (p) {
    case PLayer:
      for (int o = 0; o < kOscs; ++o)
        if (!present(c, o)) return setv(c, oscP(o, O_Enable), 1), u.layer = o, o;
      return -1;
    case PRoot: return present(c, 3) ? -1 : (setv(c, subP(S_Enable), 1), 3);
    case PTexture: return present(c, 4) ? -1 : (setv(c, noiseP(N_Enable), 1), 4);
    case PFilter:
      for (int f = 0; f < kFilters; ++f)
        if (!present(c, 10 + f)) return setv(c, filtP(f, F_Enable), 1), 10 + f;
      return -1;
    case PLfo:
      for (int l = 0; l < kLfos; ++l)
        if (!present(c, 100 + l)) return u.added |= 1u << l, 100 + l;
      return -1;
    case PEnv:
      for (int e = 1; e < kEnvs; ++e)
        if (!present(c, 200 + e)) return u.added |= 1u << (10 + e), 200 + e;
      return -1;
    case PMacro:
      if (macrosShown(c) >= kMacros) return -1;
      u.macrosShown = kMacros;
      return kMacroId;
    case PKeys: return present(c, kKeysId) ? -1 : (u.added |= 1u << 22, kKeysId);
    case PChance: return present(c, kChanceId) ? -1 : (u.added |= 1u << 23, kChanceId);
    default: return -1;
  }
}
void loadShape(Ctx& c, int l, int sh) {
  LfoData& ld = c.m.lfo[static_cast<size_t>(l)];
  ld.pts.clear(), ld.loop = -1, ld.name.clear();
  commitParams(c, "LFO shape", {{lfoP(l, L_Shape), sh}});
}

void partGlyph(Ctx& c, int p, float x, float y, float w, float h, ImU32 col) {
  const float th = std::max(1.2f, c.s(1.4f));
  auto P = [&](float fx, float fy) { return c.p(x + fx * w, y + h - fy * h); };
  switch (p) {
    case PLayer: {
      ImVec2 pts[25];
      for (int i = 0; i <= 24; ++i) {
        const float t = i / 24.f;
        pts[i] = P(t, 0.5f + 0.42f * (std::sin(t * 6.2832f) * 0.7f + std::sin(t * 18.85f) * 0.3f));
      }
      c.dl->AddPolyline(pts, 25, col, 0, th);
      break;
    }
    case PRoot: rootWavePublic(c, 0, x, y, w, h, col); break;
    case PTexture:
      for (int i = 0; i < 18; ++i) {
        const float t = i / 17.f, a = 0.5f + 0.42f * std::sin(i * 2.7f + 1.3f) * std::cos(i * 1.9f);
        c.dl->AddLine(P(t, 0.5f), P(t, a), col, th);
      }
      break;
    case PFilter: {
      const ImVec2 pts[5] = {P(0, 0.62f), P(0.45f, 0.62f), P(0.6f, 0.9f), P(0.72f, 0.3f), P(1, 0.04f)};
      c.dl->AddPolyline(pts, 5, col, 0, th);
      break;
    }
    case PLfo: {
      const ImVec2 pts[5] = {P(0, 0.1f), P(0.25f, 0.9f), P(0.5f, 0.1f), P(0.75f, 0.9f), P(1, 0.1f)};
      c.dl->AddPolyline(pts, 5, col, 0, th);
      break;
    }
    case PEnv: {
      const ImVec2 pts[5] = {P(0, 0.05f), P(0.18f, 0.95f), P(0.42f, 0.55f), P(0.72f, 0.55f), P(1, 0.05f)};
      c.dl->AddPolyline(pts, 5, col, 0, th);
      break;
    }
    case PMacro: {
      const ImVec2 m = c.p(x + w * 0.5f, y + h * 0.55f);
      const float r = c.s(std::min(w, h) * 0.42f);
      c.dl->PathArcTo(m, r, 2.36f, 2.36f + 4.71f, 24);
      c.dl->PathStroke(theme::withAlpha(col, 0.35f), 0, th);
      c.dl->PathArcTo(m, r, 2.36f, 2.36f + 3.0f, 18);
      c.dl->PathStroke(col, 0, th);
      c.dl->AddLine(m, ImVec2(m.x + r * std::cos(5.36f), m.y + r * std::sin(5.36f)), col, th);
      break;
    }
    case PKeys:
      for (int i = 0; i < 5; ++i) c.dl->AddRect(P(i / 5.f, 1), P((i + 1) / 5.f, 0), col, 0, 0, th);
      for (int i : {1, 2, 4}) c.dl->AddRectFilled(P(i / 5.f - 0.07f, 1), P(i / 5.f + 0.07f, 0.42f), col);
      break;
    default:
      for (int i = 0; i < 5; ++i) c.dl->AddCircleFilled(P(0.18f + 0.16f * i, 0.5f + 0.3f * std::sin(i * 2.1f)), c.s(1.8f), col, 8);
      break;
  }
}

// The ghost of a part being dragged (screenshots only; a real drag shows the tooltip).
void devGhost(Ctx& c, int part, float x, float y) {
  const float w = 140, h = 44;
  c.dl->AddRectFilled(c.p(x + 3, y + 4), c.p(x + w + 3, y + h + 4), IM_COL32(0, 0, 0, 60), c.s(6));
  c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), c.P.panelHi, c.s(6));
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), c.P.accent, c.s(6), 0, std::max(1.f, c.s(1.5f)));
  std::string nm;
  if (part >= kPartFx && part < kPartTable) {
    fxTypeGlyphPublic(c, part - kPartFx, x + 8, y + 10, 30, 24, c.P.knob);
    nm = "Reverb";
  } else if (part >= kPartTable && part < kPartShape) {
    partGlyph(c, PLayer, x + 8, y + 12, 30, 20, c.P.knob);
    const auto& n = factoryTableNames();
    nm = part - kPartTable >= 1 && part - kPartTable <= static_cast<int>(n.size()) ? n[static_cast<size_t>(part - kPartTable - 1)] : "Table";
  } else {
    partGlyph(c, part, x + 8, y + 12, 30, 20, c.P.knob);
    nm = partName(part);
  }
  if (textW(c, nm.c_str(), 11.5f, true) > w - 56) nm = "Part";
  labelBeside(c, x + 46, y, h, nm.c_str(), c.P.text, 11.5f, true);
  // the pointer
  const ImVec2 m = c.p(x + w - 18, y + h - 10);
  const float s = c.s(1);
  const ImVec2 pts[7] = {m, ImVec2(m.x, m.y + 16 * s), ImVec2(m.x + 4 * s, m.y + 12 * s), ImVec2(m.x + 7 * s, m.y + 18 * s),
                         ImVec2(m.x + 9.5f * s, m.y + 17 * s), ImVec2(m.x + 6.5f * s, m.y + 11 * s), ImVec2(m.x + 11.5f * s, m.y + 11 * s)};
  c.dl->AddConvexPolyFilled(pts, 7, IM_COL32(250, 250, 250, 255));
  c.dl->AddPolyline(pts, 7, IM_COL32(20, 20, 24, 255), ImDrawFlags_Closed, std::max(1.f, c.s(1.f)));
}

// ---- sidebar pieces
// A part tile: picture, count, name. Drag it into the synth (or click to add it).
void partTile(Ctx& c, int part, float x, float y, float w, float h) {
  const bool amp = part == kAmpTile;  // the Amp is always there (1 of 1)
  auto [n, of] = amp ? std::pair<int, int>{1, 1} : partCount(c, part);
  if (part == PEnv) n -= 1, of -= 1;  // Envelope 1 belongs to the Amp
  const bool full = n >= of;
  ImGui::PushID(part + 4700);
  ImGui::SetCursorScreenPos(c.p(x, y));
  const bool click = ImGui::InvisibleButton("##tile", c.F.sz(w, h));
  const bool hv = ImGui::IsItemHovered();
  if (!full && ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("PLASMA_PART", &part, sizeof(int));
    ImGui::Text("%s %s", i18n::tr("Add"), i18n::tr(partName(part)));
    ImGui::EndDragDropSource();
  }
  const char* nm = amp ? "Amp" : partName(part);
  if (hv) {
    if (amp) c.a.setHint("Amp: every sound has one, it is in the Shape section");
    else if (full)
      c.a.setHint(of == 1 ? keycaps::fill(i18n::N_("%s is already in the synth (remove it there to add it again)"), {i18n::tr(nm)})
                          : keycaps::fill(partFullHint(part), {std::to_string(of)}));
    else c.a.setHint(keycaps::fill(i18n::N_("Drag %s into the synth, or click to add it"), {i18n::tr(nm)}));
  }
  if (click && !full && !amp) {
    const int id = addPart(c, part);
    if (id >= 0 && id < 3) c.u.layer = id;
  }
  layoutBox(c, x, y, w, h, nm);
  const float a = full ? 0.5f : 1.f;
  auto fade = [&](ImU32 col) { return theme::withAlpha(col, a * ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.f); };
  if (!full) c.dl->AddRectFilled(c.p(x, y + M(1)), c.p(x + w, y + h + M(1)), IM_COL32(0, 0, 0, c.P.dark ? 50 : 18), c.s(M(4)));
  c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), fade(hv && !full ? c.P.panelHi : c.P.panel), c.s(M(4)));
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), fade(hv && !full ? c.P.lineHi : c.P.line), c.s(M(4)));
  const int fam = amp ? 20 : part == PLayer ? 0 : part == PRoot ? 3 : part == PTexture ? 4 : part == PFilter ? 10 : part == PLfo ? 100 : part == PEnv ? 200 : part == PMacro ? 300 : part == PKeys ? 310 : 320;
  partGlyph(c, amp ? PEnv : part, x + M(8), y + h * 0.5f - M(8), M(22), M(16), fade(partCol(c, fam)));
  float tx = x + M(8 + 22 + 8);
  const float tw = x + w - M(6) - tx;
  // the name (two lines when it is long), then in use / slots
  std::string l1 = nm, l2;
  if (textW(c, nm, T(11.5f), false) > tw) {
    const std::string s = nm;
    for (size_t sp = s.rfind(' '); sp != std::string::npos && sp > 0; sp = s.rfind(' ', sp - 1)) {
      if (textW(c, s.substr(0, sp).c_str(), T(11.5f), false) <= tw) {
        l1 = s.substr(0, sp), l2 = s.substr(sp + 1);
        break;
      }
      if (sp == 0) break;
    }
  }
  char cnt[32];
  std::snprintf(cnt, sizeof cnt, i18n::tr("%d of %d"), n, of);
  // lines as tall as their text; a two-line name steps down a little (to 80 %) when the tile is short
  const auto lineOf = [&](float px) { return std::max(M(12.6f) * px / T(11.5f), font(c, px) / std::max(1e-3f, c.F.s) * 0.92f); };
  float npx = T(11.5f), cpx = T(10);
  float lh = lineOf(npx), ch = std::max(M(13) * 0.85f, lineOf(cpx)), tot = lh * (l2.empty() ? 1 : 2) + ch;
  while (tot > h - M(3) && npx > T(11.5f) * 0.8f) npx -= 0.25f, cpx = std::max(T(9), cpx - 0.2f), lh = lineOf(npx), ch = lineOf(cpx), tot = lh * (l2.empty() ? 1 : 2) + ch;
  float ty = y + (h - tot) * 0.5f;
  textL(c, tx, ty + lh * 0.5f, l1.c_str(), fade(c.P.text), npx, false);
  if (!l2.empty()) ty += lh, textL(c, tx, ty + lh * 0.5f, l2.c_str(), fade(c.P.text), npx, false);
  ty += lh;
  {
    MonoText mono;
    textL(c, tx, ty + ch * 0.5f, cnt, fade(c.P.textFaint), cpx, false);
  }
  ImGui::PopID();
}
void fxTile(Ctx& c, int type, float x, float y, float w, float h, bool full) {
  ImGui::PushID(type + 4800);
  ImGui::SetCursorScreenPos(c.p(x, y));
  const bool click = ImGui::InvisibleButton("##fxt", c.F.sz(w, h));
  const bool hv = ImGui::IsItemHovered();
  const int part = kPartFx + type;
  const char* nm = i18n::tr(fxName(type));
  if (!full && ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("PLASMA_PART", &part, sizeof(int));
    ImGui::Text("%s %s", i18n::tr("Add"), nm);
    ImGui::EndDragDropSource();
  }
  if (hv) c.a.setHint(full ? std::string(i18n::tr("All effect places are in use: remove an effect to add another")) : keycaps::fill(i18n::N_("Drag %s into a lane, or click to add it to the open lane"), {trs(nm)}));
  if (click && !full) addFxAt(c, type, c.u.fxRack, -1);
  layoutBox(c, x, y, w, h, nm);
  const float a = full ? 0.5f : 1.f;
  auto fade = [&](ImU32 col) { return theme::withAlpha(col, a * ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.f); };
  if (!full) c.dl->AddRectFilled(c.p(x, y + M(1)), c.p(x + w, y + h + M(1)), IM_COL32(0, 0, 0, c.P.dark ? 50 : 18), c.s(M(4)));
  c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), fade(hv && !full ? c.P.panelHi : c.P.panel), c.s(M(4)));
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), fade(hv && !full ? c.P.lineHi : c.P.line), c.s(M(4)));
  // the name: whole on one line, else two lines at a word break, never a cut word; a word too wide beside
  // the glyph even at the smallest type gives the tile to the words (the glyph steps aside)
  auto split = [&](float tw, std::string& l1, std::string& l2) {
    l1 = nm, l2.clear();
    if (textW(c, nm, T(11.5f), false) <= tw) return;
    const std::string s = nm;
    for (size_t sp = s.rfind(' '); sp != std::string::npos && sp > 0; sp = s.rfind(' ', sp - 1))
      if (textW(c, s.substr(0, sp).c_str(), T(11.5f), false) <= tw) {
        l1 = s.substr(0, sp), l2 = s.substr(sp + 1);
        return;
      }
    if (const size_t sp = s.find(' '); sp != std::string::npos) l1 = s.substr(0, sp), l2 = s.substr(sp + 1);
  };
  auto widest = [&](const std::string& l1, const std::string& l2, float fs) {
    return std::max(textW(c, l1.c_str(), fs, false), l2.empty() ? 0.f : textW(c, l2.c_str(), fs, false));
  };
  float tx = x + M(7 + 18 + 7), tw = x + w - M(6) - tx;  // (a narrower glyph: the words fit beside it on every tile)
  std::string l1, l2;
  split(tw, l1, l2);
  bool glyph = true;
  if (widest(l1, l2, kTypeFloor) > tw) {  // no room beside the glyph even at the smallest type: the words take the tile
    glyph = false, tx = x + M(7), tw = x + w - M(6) - tx;
    split(tw, l1, l2);
  }
  if (glyph) fxTypeGlyphPublic(c, type, x + M(7), y + h * 0.5f - M(7), M(18), M(14), fade(fxCol(c, type)));
  // one line at the tile's size; two lines a little smaller (10.5) so the pair sits in the tile with a
  // real line gap (1.3 type sizes), centred on it
  float fs = l2.empty() ? T(11.5f) : std::min(T(11.5f), T(10.5f));
  if (const float wd = widest(l1, l2, fs); wd > tw && wd > 0) fs = std::max(kTypeFloor, fs * tw / wd);
  if (l2.empty()) labelBeside(c, tx, y, h, l1.c_str(), fade(c.P.text), fs, false);
  else {
    const float th = textH(c, fs, false), lh = th * 1.08f, top = y + (h - (lh + th)) * 0.5f;
    text(c, tx, top, l1.c_str(), fade(c.P.text), fs, false);
    text(c, tx, top + lh, l2.c_str(), fade(c.P.text), fs, false);
  }
  ImGui::PopID();
}

std::string lowerStr(std::string s) {
  for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return s;
}

// The library: every table, every shape (LFO, Root, Texture), the sounds; by group with its
// size, filtered by the search field (a search shows every group's matches).
float libraryList(Ctx& c, float x, float y, float w) {
  Ui& u = c.u;
  const std::string f = lowerStr(u.sbFilter);
  const float rh = M(30), gap = M(2);
  static std::map<std::string, bool> folded;  // groups folded by the user (Library groups start folded)
  auto groupHead = [&](const std::string& name, int count, bool startFolded) {
    const auto it = folded.find(name);
    const bool fold = f.empty() && (it == folded.end() ? startFolded : it->second);
    if (!ImGui::IsRectVisible(c.p(x, y), c.p(x + w, y + M(22)))) {  // scrolled out of the list
      y += M(22) + gap;
      return !fold;
    }
    ImGui::PushID(name.c_str());
    ImGui::SetCursorScreenPos(c.p(x, y));
    if (ImGui::InvisibleButton("##grp", c.F.sz(w, M(22))) && f.empty()) folded[name] = !fold;
    const bool hv = ImGui::IsItemHovered();
    if (hv) c.a.setHint(fold ? "Show this group" : "Fold this group");
    ImGui::PopID();
    const ImVec2 m = c.p(x + M(5), y + M(11));
    const float d = c.s(M(2.6f));
    const ImU32 ac = hv ? c.P.text : c.P.textFaint;
    if (fold) c.dl->AddTriangleFilled(ImVec2(m.x - d * 0.5f, m.y - d), ImVec2(m.x - d * 0.5f, m.y + d), ImVec2(m.x + d * 0.7f, m.y), ac);
    else c.dl->AddTriangleFilled(ImVec2(m.x - d, m.y - d * 0.5f), ImVec2(m.x + d, m.y - d * 0.5f), ImVec2(m.x, m.y + d * 0.7f), ac);
    char cnt[16];
    std::snprintf(cnt, sizeof cnt, "%d", count);
    MonoText mono;
    const float cw = textW(c, cnt, T(10), false);
    std::string shown = name;
    shown = fitCut(c, shown, w - M(16) - cw - M(8), T(10), false, 3);  // (translated, whole characters)
    textL(c, x + M(14), y + M(11), shown.c_str(), hv ? c.P.text : c.P.label, T(10), false);
    textL(c, x + w - cw - M(4), y + M(11), cnt, c.P.textFaint, T(10), false);
    y += M(22) + gap;
    return !fold;
  };
  int idx = 0;
  auto row = [&](const std::string& name, int part, bool on, ImU32 picCol, const std::function<void(float, float, float, float, ImU32)>& pic,
                 const std::function<void()>& onClick, const char* hint) {
    ImGui::PushID(idx++);
    if (!ImGui::IsRectVisible(c.p(x, y), c.p(x + w, y + rh))) {  // scrolled out of the list: no item under other controls
      ImGui::PopID();
      y += rh + gap;
      return;
    }
    ImGui::SetCursorScreenPos(c.p(x, y));
    const bool click = ImGui::InvisibleButton("##lib", c.F.sz(w, rh));
    const bool hv = ImGui::IsItemHovered();
    if (part >= 0 && ImGui::BeginDragDropSource()) {
      ImGui::SetDragDropPayload("PLASMA_PART", &part, sizeof(int));
      ImGui::TextUnformatted(name.c_str());
      ImGui::EndDragDropSource();
    }
    if (hv) c.a.setHint(name + ": " + hint);
    if (click) onClick();
    if (on || hv) c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + rh), on ? c.P.panel : c.P.panelHi, c.s(M(4)));
    float tx = x + M(8);
    if (pic) {
      pic(x + M(8), y + rh * 0.5f - M(8), M(30), M(16), on ? picCol : c.P.textFaint);
      tx = x + M(8 + 30 + 10);
    }
    std::string shown = name;
    shown = fitCut(c, shown, x + w - M(6) - tx, T(11.5f), false, 3);  // (translated, whole characters)
    if (shown.size() < name.size()) {  // never a cut word: the full name is in the hint
      while (!shown.empty() && shown.back() != ' ') shown.pop_back();
      if (shown.empty()) shown = name.substr(0, 1);
      while (!shown.empty() && shown.back() == ' ') shown.pop_back();
    }
    labelBeside(c, tx, y, rh, shown.c_str(), on || hv ? c.P.text : c.P.label, T(11.5f), false);
    ImGui::PopID();
    y += rh + gap;
  };
  auto match = [&](const std::string& a, const std::string& b) { return f.empty() || lowerStr(a + " " + b).find(f) != std::string::npos; };
  auto squiggle = [&](float px, float py, float pw, float ph, ImU32 col) {
    ImVec2 pts[25];
    for (int j = 0; j <= 24; ++j) {
      const float t = j / 24.f;
      pts[j] = c.p(px + pw * t, py + ph * 0.5f - ph * 0.42f * (std::sin(t * 6.2832f) * 0.75f + std::sin(t * 18.85f) * 0.25f));
    }
    c.dl->AddPolyline(pts, 25, col, 0, std::max(1.f, c.s(M(1.3f))));
  };
  if (u.sbLib == 0) {
    const TableCatalog& cat = tableCatalogUi(c);
    const auto& mips = factoryMips();
    int o = u.layer;
    if (o < 0 || o > 2) o = 0;
    const std::string curRef = c.m.osc[static_cast<size_t>(o)].table;
    const int curT = vali(c, oscP(o, O_Table));
    size_t at = 0;
    for (const auto& g : cat.groups) {
      int n = 0;
      for (size_t i = at; i < at + static_cast<size_t>(g.count); ++i) n += match(cat.entries[i].name, g.name);
      if (n > 0 && groupHead(g.name, n, g.name.rfind("Library", 0) == 0))
        for (size_t i = at; i < at + static_cast<size_t>(g.count); ++i) {
          const TableEntry& e = cat.entries[i];
          if (!match(e.name, g.name)) continue;
          const bool on = present(c, o) && (e.factory > 0 ? curRef.empty() && curT == e.factory : curRef == e.ref);
          const int part = e.factory > 0 ? kPartTable + e.factory : -1;
          const int fi = e.factory - 1;
          row(e.name, part, on, partCol(c, o),
              [&, fi](float px, float py, float pw, float ph, ImU32 col) {
                if (fi < 0 || fi >= static_cast<int>(mips.size()) || !mips[static_cast<size_t>(fi)]) return squiggle(px, py, pw, ph, col);
                const MipTable* m = mips[static_cast<size_t>(fi)].get();
                const int lv = 4, len = m->len[static_cast<size_t>(lv)];
                const float* d = m->frame(lv, m->frames / 2);
                ImVec2 pts[25];
                for (int j = 0; j <= 24; ++j) pts[j] = c.p(px + pw * j / 24.f, py + ph * 0.5f - std::clamp(d[std::min(len - 1, len * j / 24)], -1.f, 1.f) * ph * 0.45f);
                c.dl->AddPolyline(pts, 25, col, 0, std::max(1.f, c.s(M(1.3f))));
              },
              [&c, &u, i] {
                const TableCatalog& ct = tableCatalogUi(c);
                if (i >= ct.entries.size()) return;
                int lo = u.layer;
                if (!present(c, lo)) lo = addPart(c, PLayer);
                if (lo >= 0 && lo < 3) chooseTableEntry(c, lo, ct.entries[i]);
              },
              e.factory > 0 ? "drag onto a layer (or empty space: a new layer), click: load into the selected layer" : "click: load into the selected layer");
        }
      at += static_cast<size_t>(g.count);
    }
  } else if (u.sbLib == 1) {
    {  // LFO shapes
      const auto& sn = lfoShapeNames();
      int n = 0;
      for (int i = 1; i < static_cast<int>(sn.size()); ++i) n += match(sn[static_cast<size_t>(i)], "LFO shapes");
      if (n > 0 && groupHead("LFO shapes", n, false))
        for (int i = 1; i < static_cast<int>(sn.size()); ++i)
          if (match(sn[static_cast<size_t>(i)], "LFO shapes"))
            row(sn[static_cast<size_t>(i)], kPartShape + i, false, c.P.fam[FamLfo],
                [&, i](float px, float py, float pw, float ph, ImU32 col) { drawCurve(c, lfoFactoryShape(i), px, py, pw, ph, col, false); },
                [&, i] { loadShape(c, std::clamp(u.lfoTab, 0, kLfos - 1), i); }, "drag onto an LFO, click: give it to the LFO last opened");
    }
    {  // Root shapes
      static const char* const rn[SubShapeCount] = {"Sine", "Round Rect", "Triangle", "Saw", "Square", "Pulse"};
      const int curS = present(c, 3) ? vali(c, subP(S_Shape)) : -1;
      int n = 0;
      for (const char* r : rn) n += match(r, "Root shapes");
      if (n > 0 && groupHead("Root shapes", n, false))
        for (int i = 0; i < SubShapeCount; ++i)
          if (match(rn[i], "Root shapes"))
            row(rn[i], -1, curS == i, partCol(c, 3),
                [&, i](float px, float py, float pw, float ph, ImU32 col) {
                  ImVec2 pts[33];
                  for (int j = 0; j <= 32; ++j) pts[j] = c.p(px + pw * j / 32.f, py + ph * 0.5f - rootWaveAt(i, j / 32.f) * ph * 0.42f);
                  c.dl->AddPolyline(pts, 33, col, 0, std::max(1.f, c.s(M(1.3f))));
                },
                [&, i] {
                  if (!present(c, 3)) addPart(c, PRoot);
                  setv(c, subP(S_Shape), i);
                },
                "click: give the Root this shape");
    }
    {  // Texture sources
      const auto& nn = noiseNames();
      const int curN = present(c, 4) ? vali(c, noiseP(N_Type)) : -1;
      int n = 0;
      for (int i = 1; i < static_cast<int>(nn.size()); ++i) n += match(nn[static_cast<size_t>(i)], "Texture sources");
      if (n > 0 && groupHead("Texture sources", n, false))
        for (int i = 1; i < static_cast<int>(nn.size()); ++i)
          if (match(nn[static_cast<size_t>(i)], "Texture sources"))
            row(nn[static_cast<size_t>(i)], -1, curN == i, partCol(c, 4),
                [&, i](float px, float py, float pw, float ph, ImU32 col) {
                  for (int j = 0; j < 14; ++j) {
                    const float t = j / 13.f, a = 0.5f + 0.42f * std::sin(j * 2.7f + i * 1.3f) * std::cos(j * 1.9f + i);
                    c.dl->AddLine(c.p(px + pw * t, py + ph * 0.5f), c.p(px + pw * t, py + ph * (1 - a)), col, std::max(1.f, c.s(M(1.1f))));
                  }
                },
                [&, i] {
                  if (!present(c, 4)) addPart(c, PTexture);
                  setv(c, noiseP(N_Type), i);
                },
                "click: give the Texture this source");
    }
  } else {
    int n = 0;
    std::vector<std::pair<std::string, std::function<void()>>> sounds;
    if (const PluginInfo* in = findPlugin(kType))
      for (const auto& p : in->presets) {
        if (p.name == "Init") continue;
        const auto v = p.values;
        const std::string nm = p.name;
        sounds.push_back({nm, [&c, v, nm] { applyPreset(c, v, "", nm); }});
      }
    for (const auto& p : factoryDataPresets()) {
      const auto v = p.values;
      const std::string nm = p.name, data = p.data;
      sounds.push_back({nm, [&c, v, data, nm] { applyPreset(c, v, data, nm); }});
    }
    for (const auto& s : sounds) n += match(s.first, "Factory sounds");
    if (n > 0 && groupHead("Factory sounds", n, false))
      for (const auto& s : sounds)
        if (match(s.first, "Factory sounds")) row(s.first, -1, s.first == c.m.presetName, c.P.accent, {}, s.second, "click to load this sound");
  }
  return y;
}

}  // namespace

// ------------------------------------------------------------------ the Library (a full panel)
namespace {

// A table seen small: up to 16 frames of 96 points each, peak-normalised (kept for every table
// shown, so a long library costs little memory).
struct Thumb {
  int frames = 0, rows = 0;
  std::vector<float> pts;  // rows * 96
};
constexpr int kThumbPts = 96;
bool gRescanTables = false;  // a table was imported: list the folders again

Thumb makeThumb(const Table& t) {
  Thumb th;
  th.frames = t.frames;
  th.rows = std::clamp(t.frames, 1, 16);
  th.pts.resize(static_cast<size_t>(th.rows * kThumbPts));
  float peak = 1e-6f;
  for (int r = 0; r < th.rows; ++r) {
    const int f = th.rows == 1 ? 0 : static_cast<int>(std::lround(r * (t.frames - 1) / static_cast<float>(th.rows - 1)));
    const float* d = t.frame(gl::clampSafe(f, 0, t.frames - 1));
    for (int j = 0; j < kThumbPts; ++j) {
      const float v = d[j * kFrameSize / kThumbPts];
      th.pts[static_cast<size_t>(r * kThumbPts + j)] = v;
      peak = std::max(peak, std::fabs(v));
    }
  }
  for (float& v : th.pts) v /= peak;
  return th;
}

// The thumbnail of catalog entry i: factory tables at once, files a few per frame (nullptr until read).
const Thumb* thumbOf(const TableEntry& e, int& budget) {
  static std::map<std::string, Thumb> cache;
  const std::string key = e.factory > 0 ? "#" + std::to_string(e.factory) : e.ref;
  if (auto it = cache.find(key); it != cache.end()) return it->second.rows ? &it->second : nullptr;
  std::shared_ptr<const Table> t;
  if (e.factory > 0) {
    t = factoryTable(e.factory - 1);
  } else {
    if (budget <= 0) return nullptr;
    --budget;
    if (e.ref.rfind("file:", 0) == 0) t = loadTableFile(e.ref.substr(5));
  }
  Thumb& th = cache[key];
  if (t && t->frames > 0) th = makeThumb(*t);
  return th.rows ? &th : nullptr;
}

// Frames stacked back and up in perspective; the middle one lit.
void drawStack(const Ctx& c, const Thumb& th, float x, float y, float w, float h, ImU32 col, bool glow) {
  const int R = th.rows;
  auto proj = [&](float d, float& x0, float& pw, float& y0, float& a) {
    x0 = x + w * 0.05f + d * w * 0.24f, pw = w * 0.68f * (1.f - 0.14f * d), y0 = y + h * 0.72f - d * h * 0.46f, a = h * 0.2f * (1.f - 0.2f * d);
  };
  std::vector<ImVec2> pts(kThumbPts);
  auto line = [&](int r) {
    const float d = R == 1 ? 0.f : r / static_cast<float>(R - 1);
    float x0, pw, y0, a;
    proj(R == 1 ? 0.5f : d, x0, pw, y0, a);
    for (int j = 0; j < kThumbPts; ++j)
      pts[static_cast<size_t>(j)] = c.p(x0 + pw * j / (kThumbPts - 1.f), y0 - th.pts[static_cast<size_t>(r * kThumbPts + j)] * a);
  };
  const int lit = R / 2;
  for (int r = R - 1; r >= 0; --r) {
    if (r == lit) continue;
    line(r);
    const float d = R == 1 ? 0.f : r / static_cast<float>(R - 1);
    c.dl->AddPolyline(pts.data(), kThumbPts, theme::withAlpha(c.P.text, (0.08f + 0.2f * (1.f - d)) * (c.P.dark ? 1.f : 1.4f)), 0, 1.f);
  }
  line(lit);
  if (glow) {
    float x0, pw, y0, a;
    proj(R == 1 ? 0.5f : lit / static_cast<float>(R - 1), x0, pw, y0, a);
    fillUnder(c, pts, c.p(0, y0).y, col, 0.26f, 0.02f, c.p(0, y0 - a).y);
    glowLine(c, pts, col, M(2), 0.8f);
  } else {
    c.dl->AddPolyline(pts.data(), kThumbPts, col, 0, std::max(1.f, c.s(M(1.6f))));
  }
}

// One shape (the Shapes tab): kind 1 LFO, 2 Root, 3 Texture; n its number there.
struct ShapeItem {
  int kind = 0, n = 0;
  std::string name;
};
std::vector<ShapeItem> shapeItems() {
  std::vector<ShapeItem> v;
  const auto& sn = lfoShapeNames();
  for (int i = 1; i < static_cast<int>(sn.size()); ++i) v.push_back({1, i, sn[static_cast<size_t>(i)]});
  static const char* const rn[SubShapeCount] = {"Sine", "Round Rect", "Triangle", "Saw", "Square", "Pulse"};
  for (int i = 0; i < SubShapeCount; ++i) v.push_back({2, i, rn[i]});
  const auto& nn = noiseNames();
  for (int i = 1; i < static_cast<int>(nn.size()); ++i) v.push_back({3, i, nn[static_cast<size_t>(i)]});
  return v;
}

void drawShape(Ctx& c, const ShapeItem& s, float x, float y, float w, float h, ImU32 col, bool glow) {
  std::vector<ImVec2> pts;
  if (s.kind == 1) {
    if (glow) {
      drawCurve(c, lfoFactoryShape(s.n), x, y, w, h, col, true);
      return;
    }
    drawCurve(c, lfoFactoryShape(s.n), x, y, w, h, col, false);
    return;
  }
  if (s.kind == 2) {
    for (int j = 0; j <= 64; ++j) pts.push_back(c.p(x + w * j / 64.f, y + h * 0.5f - rootWaveAt(s.n, j / 64.f) * h * 0.42f));
  } else {
    for (int j = 0; j < 28; ++j) {
      const float t = j / 27.f, a = 0.5f + 0.42f * std::sin(j * 2.7f + s.n * 1.3f) * std::cos(j * 1.9f + s.n);
      c.dl->AddLine(c.p(x + w * t, y + h * 0.5f + (a - 0.5f) * h * 0.4f), c.p(x + w * t, y + h * (1 - a)), col, std::max(1.f, c.s(M(1.4f))));
    }
    return;
  }
  if (glow) glowLine(c, pts, col, M(2), 0.8f);
  else c.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, 0, std::max(1.f, c.s(M(1.5f))));
}

// A text field with a magnifier (the Library's search).
void searchField(Ctx& c, const char* id, float x, float y, float w, float h, std::string& s, const char* hint) {
  layoutBox(c, x, y, w, h, "search");
  c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), c.P.field, c.s(M(4)));
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), ImGui::IsMouseHoveringRect(c.p(x, y), c.p(x + w, y + h)) ? c.P.lineHi : c.P.line, c.s(M(4)));
  const ImVec2 m = c.p(x + M(16), y + h * 0.5f - M(1));
  c.dl->AddCircle(m, c.s(M(4.2f)), c.P.textFaint, 14, std::max(1.f, c.s(M(1.3f))));
  c.dl->AddLine(ImVec2(m.x + c.s(M(3.2f)), m.y + c.s(M(3.2f))), ImVec2(m.x + c.s(M(6.5f)), m.y + c.s(M(6.5f))), c.P.textFaint, std::max(1.f, c.s(M(1.3f))));
  const ImVec2 at = c.p(x + M(30), y);
  ImGui::SetCursorScreenPos(ImVec2(at.x, std::round(at.y)));
  ImGui::PushItemWidth(c.s(w - M(36)));
  char buf[96];
  std::snprintf(buf, sizeof buf, "%s", s.c_str());
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(c.s(M(2)), std::max(0.f, fieldPadY(c, y, h, T(11.5f), ImGui::GetFont(), ImGui::GetFontSize()))));
  ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_TextDisabled, c.P.textFaint);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
  if (ImGui::InputTextWithHint(id, hint, buf, sizeof buf)) s = buf;
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(4);
  ImGui::PopItemWidth();
}

// A folder row in the Library's left column; true on a click.
bool folderRow(Ctx& c, const char* id, float y, const char* label, int count, bool on, int depth) {
  const float x = kLibX0 + M(10), w = kLibSideW - M(20), h = M(28);
  ImGui::PushID(id);
  ImGui::SetCursorScreenPos(c.p(x, y));
  const bool hit = ImGui::InvisibleButton("##fr", c.F.sz(w, h));
  const bool hv = ImGui::IsItemHovered();
  ImGui::PopID();
  const ImU32 ink = on ? onFace(c, c.p(x, y), c.p(x + w, y + h - 1), c.s(M(4)), c.P.hot, underFace(c), "plasma::folderRow") : c.P.textDim;
  if (!on && hv) c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h - 1), theme::withAlpha(c.P.panelHi, 0.5f), c.s(M(4)));
  const float fx = x + M(10) + depth * M(20);
  {  // a folder mark
    const ImU32 fc = on ? ink : c.P.textFaint;
    const float fy = y + h * 0.5f;
    c.dl->AddRect(c.p(fx, fy - M(3.5f)), c.p(fx + M(11), fy + M(4.5f)), fc, c.s(M(1)), 0, std::max(1.f, c.s(M(1))));
    c.dl->AddLine(c.p(fx, fy - M(3.5f)), c.p(fx + M(4), fy - M(3.5f)), fc, std::max(1.f, c.s(M(2))));
  }
  const float tx = fx + M(21);
  char cnt[16] = "";
  float cw = 0;
  if (count >= 0) {
    std::snprintf(cnt, sizeof cnt, "%d", count);
    MonoText mono;
    cw = textW(c, cnt, T(10), false);
    textLR(c, x + w - M(8), y + h * 0.5f, cnt, on ? ink : c.P.textFaint, T(10), false);
  }
  c.dl->PushClipRect(c.p(tx, y), c.p(x + w - M(14) - cw, y + h), true);
  const float lp = depth ? T(11.5f) : T(12), room = x + w - M(14) - cw - tx;
  if (textW(c, label, lp, false) > room) {  // K-545i: a long name (es "Encontrado en este ordenador") on two smaller lines
    const float sp = T(10.5f), lh = textH(c, sp, false);
    textWrap(c, tx, y + h * 0.5f - lh, room, label, ink, sp, false);
  } else {
    textL(c, tx, y + h * 0.5f, label, ink, lp, false);
  }
  c.dl->PopClipRect();
  return hit;
}

void libHead(const Ctx& c, float y, const char* s) { capsText(c, kLibX0 + M(18), y + M(8) - T(9.5f) * 0.62f, s, c.P.textFaint, T(9.5f), M(1.2f)); }

// A rounded filter chip; true on a click.
bool chip(Ctx& c, const char* id, float x, float y, float& w, const char* label, bool on) {
  w = textW(c, label, T(11.5f), false) + M(24);
  const float h = M(26);
  ImGui::PushID(id);
  ImGui::SetCursorScreenPos(c.p(x, y));
  const bool hit = ImGui::InvisibleButton("##chip", c.F.sz(w, h));
  const bool hv = ImGui::IsItemHovered();
  ImGui::PopID();
  layoutBox(c, x, y, w, h, label);
  const ImVec2 a = c.p(x, y), b = c.p(x + w, y + h);
  ImU32 ink = c.P.textDim;
  if (on) {
    ink = onFace(c, a, b, c.s(h * 0.5f), c.P.hot, underFace(c), "plasma::filterChip");
  } else {
    c.dl->AddRectFilled(a, b, hv ? c.P.headOn : c.P.panelHi, c.s(h * 0.5f));
    c.dl->AddRect(a, b, c.P.line, c.s(h * 0.5f));
  }
  textMid(c, x, x + w, y + h * 0.5f, label, ink, T(11.5f), false);
  return hit;
}

// The middle column's card grid: n cards, 4 across, scrolled; draw(i, x, y, w, h) for the visible ones.
void cardGrid(Ctx& c, int n, const std::function<void(Ctx&, int, float, float, float, float)>& draw) {
  const float x = kLibX0 + kLibSideW + M(16), x1 = kLibInfoX - M(16), y0 = kLibBodyY + M(52), y1 = kLibY1 - M(4);
  scrollBody(c, x - 12, y0, x1 - x + 24, y1, c.u.libScroll, c.u.libContent, [&](Ctx& cc, float bx, float by, float bw) {
    const float gap = M(10), cw = (bw - gap * 3) / 4, ch = M(124), rowP = ch + M(11);
    const float clipY0 = cc.dl->GetClipRectMin().y, clipY1 = cc.dl->GetClipRectMax().y;
    for (int i = 0; i < n; ++i) {
      const float cx = bx + (i % 4) * (cw + gap), cy = by + (i / 4) * rowP;
      if (cc.p(0, cy + ch).y < clipY0 || cc.p(0, cy).y > clipY1) continue;
      draw(cc, i, cx, cy, cw, ch);
    }
    return by + ((n + 3) / 4) * rowP;
  });
}

// One card: a picture well, the name, a mono note at the right; true on a click (dbl: double-click).
bool card(Ctx& c, int i, float x, float y, float w, float h, bool on, const char* name, const char* note, bool& dbl,
          const std::function<void(float, float, float, float)>& pic) {
  ImGui::PushID(i);
  ImGui::SetCursorScreenPos(c.p(x, y));
  const bool hit = ImGui::InvisibleButton("##card", c.F.sz(w, h));
  const bool hv = ImGui::IsItemHovered();
  dbl = hv && ImGui::IsMouseDoubleClicked(0);
  ImGui::PopID();
  if (on) {
    onFace(c, c.p(x, y), c.p(x + w, y + h), c.s(M(5)), c.P.hot, underFace(c), "plasma::card");
  } else {
    c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), hv ? c.P.headOn : c.P.panelHi, c.s(M(5)));
    c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), hv ? c.P.lineHi : c.P.line, c.s(M(5)), 0, 1.f);
  }
  wellLook(c, x + M(8), y + M(8), w - M(16), M(84));
  c.dl->PushClipRect(c.p(x + M(8), y + M(8)), c.p(x + w - M(8), y + M(92)), true);
  pic(x + M(8), y + M(8), w - M(16), M(84));
  c.dl->PopClipRect();
  // the name line only when the scroll body shows all of it: a card half out of view keeps its frame and
  // picture, never a word cut at the body's edge (plasma_fit_app, the library's bottom row)
  {
    const float top = c.p(0, y + M(107) - T(12) * 0.68f).y, bot = top + font(c, T(12)) * 1.3f;
    if (top < c.dl->GetClipRectMin().y || bot > c.dl->GetClipRectMax().y) {
      if (hv) c.a.setHint(keycaps::fill(i18n::N_("%s: click to choose it, double-click to load it"), {std::string(name)}));
      return hit;
    }
  }
  float nw = 0;
  if (note && *note) {
    MonoText mono;
    nw = textW(c, note, T(10), false) + M(8);
    textLR(c, x + w - M(8), y + M(107), note, c.P.textFaint, T(10), false);
  }
  std::string nm = name;
  nm = fitCut(c, nm, w - M(16) - nw, T(12), false, 3);  // (translated, whole characters)
  if (nm.size() < std::strlen(name)) nm += "\xE2\x80\xA6";
  textL(c, x + M(8), y + M(107), nm.c_str(), on ? c.P.text : c.P.textDim, T(12), false);
  if (hv) c.a.setHint(keycaps::fill(i18n::N_("%s: click to choose it, double-click to load it"), {name}));
  return hit;
}

// A tag with a round outline; returns its width.
float tag(const Ctx& c, float x, float y, const char* s) {
  const float w = textW(c, s, T(10.5f), false) + M(18);
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + M(20)), c.P.line, c.s(M(10)));
  textL(c, x + M(9), y + M(10), s, c.P.textDim, T(10.5f), false);
  return w;
}

std::string lower(std::string s) {
  for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return s;
}

void openFolderOf(const std::string& path) {
  std::string url = "file://";
  std::error_code ec;
  for (unsigned char ch : fs::absolute(fs::u8path(path), ec).parent_path().generic_u8string()) {
    if (std::isalnum(ch) || ch == '/' || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
      url += static_cast<char>(ch);
    } else {
      char b[4];
      std::snprintf(b, sizeof b, "%%%02X", ch);
      url += b;
    }
  }
  collabui::openUrl(url);
}

void tablesTab(Ctx& c) {
  Ui& u = c.u;
  const TableCatalog& cat = tableCatalogUi(c, gRescanTables);
  gRescanTables = false;
  std::string& grp = u.libGroup[0];
  if (grp.empty()) grp = "Factory";
  // the folder column: Factory, your folders, the installed library (all, then each folder)
  auto groupCount = [&](const std::string& prefix, bool exact) {
    int n = 0;
    for (const auto& g : cat.groups) n += (exact ? g.name == prefix : g.name.rfind(prefix, 0) == 0) ? g.count : 0;
    return n;
  };
  float y = kLibBodyY + M(16);
  libHead(c, y, "Factory");
  y += M(24);
  if (folderRow(c, "fac", y, "All factory", groupCount("Factory", true), grp == "Factory", 0)) grp = "Factory", u.libScroll = 0;
  y += M(28) + M(14);
  libHead(c, y, "Your folders");
  y += M(24);
  if (folderRow(c, "mine", y, "My tables", groupCount("My tables", false), grp == "*My tables", 0)) grp = "*My tables", u.libScroll = 0;
  y += M(28);
  for (const auto& g : cat.groups)
    if (g.name.rfind("My tables: ", 0) == 0 && y < kLibY1 - M(60)) {
      if (folderRow(c, g.name.c_str(), y, g.name.c_str() + 11, g.count, grp == g.name, 1)) grp = g.name, u.libScroll = 0;
      y += M(28);
    }
  y += M(14);
  libHead(c, y, "Installed library");
  y += M(24);
  const int libN = groupCount("Library", false);
  if (folderRow(c, "lib", y, "Found on this computer", libN, grp == "*Library", 0)) grp = "*Library", u.libScroll = 0;
  y += M(28);
  for (const auto& g : cat.groups)
    if (g.name.rfind("Library: ", 0) == 0 && y < kLibY1 - M(110)) {
      if (folderRow(c, g.name.c_str(), y, g.name.c_str() + 9, g.count, grp == g.name, 1)) grp = g.name, u.libScroll = 0;
      y += M(28);
    }
  {  // a note: read in place, and Read again
    const float ny = kLibY1 - M(96), nx = kLibX0 + M(16), nw = kLibSideW - M(32);
    c.dl->AddRect(c.p(nx, ny), c.p(nx + nw, ny + M(80)), theme::withAlpha(c.P.line, 0.8f), c.s(M(4)));
    // K-545h: wrapped to the note's width (de "Keine installierten Wavetables gefunden."); the button below it
    const float ty = textWrap(c, nx + M(10), ny + M(12), nw - M(20), libN ? "Read in place, nothing is copied." : "No installed tables found.", c.P.textFaint, T(10.5f), false);
    if (btnLook(c, "rescan", nx + M(10), std::max(ny + M(40), ty + M(4)), M(100), M(26), "Read again", false, false, T(11))) tableCatalogUi(c, true);
    if (ImGui::IsItemHovered()) c.a.setHint("Lists the tables again: your table folder and the installed wavetable library");
  }
  // what is shown: the folder (or every table while searching), the chip, the sort
  const std::string f = lower(u.sbFilter);
  static bool az = false;
  std::vector<int> shown;
  for (size_t i = 0; i < cat.entries.size(); ++i) {
    const TableEntry& e = cat.entries[i];
    if (!f.empty()) {
      if (lower(e.name + " " + e.group).find(f) == std::string::npos) continue;
    } else if (grp[0] == '*' ? e.group.rfind(grp.substr(1), 0) != 0 : e.group != grp) {
      continue;
    }
    shown.push_back(static_cast<int>(i));
  }
  if (az) std::stable_sort(shown.begin(), shown.end(), [&](int a, int b) { return lower(cat.entries[static_cast<size_t>(a)].name) < lower(cat.entries[static_cast<size_t>(b)].name); });
  {  // chips: all, single cycles, short and long tables (by their frames, known once read)
    static const char* const names[4] = {i18n::N_("All"), i18n::N_("Single cycle"), i18n::N_("Up to 16 frames"), i18n::N_("Long tables")};
    float cx = kLibX0 + kLibSideW + M(16);
    for (int k = 0; k < 4; ++k) {
      float w = 0;
      if (chip(c, names[k], cx, kLibBodyY + M(14), w, names[k], u.libChip == k)) u.libChip = k, u.libScroll = 0;
      cx += w + M(6);
    }
    // K-545i: as wide as the longer of its two labels in the interface language needs (de "Sortierung: Ordner"), 84 at least
    const float sw = std::max(M(84), std::ceil(std::max(textW(c, "Sort: Name", T(11), false), textW(c, "Sort: Folder", T(11), false)) + M(20)));
    if (btnLook(c, "sort", kLibInfoX - M(16) - sw, kLibBodyY + M(14), sw, M(26), az ? "Sort: Name" : "Sort: Folder", false, false, T(11)))
      az = !az;
  }
  int budget = 4;
  if (u.libChip > 0) {
    std::vector<int> keep;
    for (int i : shown) {
      const Thumb* th = thumbOf(cat.entries[static_cast<size_t>(i)], budget);
      const int fr = th ? th->frames : -1;
      if (fr < 0 || (u.libChip == 1 && fr == 1) || (u.libChip == 2 && fr > 1 && fr <= 16) || (u.libChip == 3 && fr > 16)) keep.push_back(i);
    }
    shown.swap(keep);
  }
  int& sel = u.libSel[0];
  if (sel < 0 || sel >= static_cast<int>(cat.entries.size())) {
    // the open layer's table, else the first shown
    const int o = std::clamp(u.layer, 0, 2);
    const std::string& ref = c.m.osc[static_cast<size_t>(o)].table;
    const int ft = vali(c, oscP(o, O_Table));
    for (int i : shown) {
      const TableEntry& e = cat.entries[static_cast<size_t>(i)];
      if (e.factory > 0 ? ref.empty() && ft == e.factory : ref == e.ref) sel = i;
    }
    if (sel < 0 && !shown.empty()) sel = shown[0];
  }
  auto loadSel = [&] {
    if (sel < 0 || sel >= static_cast<int>(cat.entries.size())) return;
    int lo = std::clamp(u.libInto, 0, 2);
    if (!present(c, lo)) lo = addPart(c, PLayer);
    if (lo >= 0 && lo < 3) chooseTableEntry(c, lo, cat.entries[static_cast<size_t>(sel)]);
  };
  cardGrid(c, static_cast<int>(shown.size()), [&](Ctx& cc, int k, float x, float y0, float w, float h) {
    const int i = shown[static_cast<size_t>(k)];
    const TableEntry& e = cat.entries[static_cast<size_t>(i)];
    const Thumb* th = thumbOf(e, budget);
    char note[24] = "";
    if (th) std::snprintf(note, sizeof note, "%d fr", th->frames);
    bool dbl = false;
    const bool on = sel == i;
    if (card(cc, i, x, y0, w, h, on, e.name.c_str(), note, dbl, [&](float px, float py, float pw, float ph) {
          if (th) drawStack(cc, *th, px + M(4), py + M(4), pw - M(8), ph - M(8), on ? cc.P.accent : cc.P.text, on);
        }))
      sel = i;
    if (dbl) sel = i, loadSel();
  });
  if (shown.empty())
    textC(c, (kLibX0 + kLibSideW + kLibInfoX) * 0.5f, kLibBodyY + M(120), f.empty() ? "No tables in this folder" : "No table has that in its name", c.P.textFaint, T(12), false);
  // the chosen table
  const float x = kLibInfoX + M(16), w = kLibX1 - M(16) - x, iy = kLibBodyY + M(16);
  if (sel < 0 || sel >= static_cast<int>(cat.entries.size())) return;
  const TableEntry& e = cat.entries[static_cast<size_t>(sel)];
  c.dl->PushClipRect(c.p(x, iy - M(4)), c.p(x + w, iy + M(24)), true);
  textL(c, x, iy + M(10), e.name.c_str(), c.P.text, T(15), true);
  textL(c, x + textW(c, e.name.c_str(), T(15), true) + M(8), iy + M(11), e.group.c_str(), c.P.textFaint, T(11), false);
  c.dl->PopClipRect();
  const float wy = iy + M(24), wh = M(200);
  wellLook(c, x, wy, w, wh);
  gridLook(c, x, wy, w, wh, 8, 4, false);
  capsText(c, x + M(9), wy + M(8), "Preview", c.P.textFaint, T(9), M(1));
  int b2 = 4;
  const Thumb* th = thumbOf(e, b2);
  if (th) drawStack(c, *th, x + M(8), wy + M(16), w - M(16), wh - M(20), partCol(c, std::clamp(u.libInto, 0, 2)), true);
  float ty = wy + wh + M(12), tx = x;
  if (th) {
    char b[32];
    std::snprintf(b, sizeof b, "%s", i18n::plural(th->frames, "%d frame", "%d frames").c_str());
    tx += tag(c, tx, ty, b) + M(6);
    std::snprintf(b, sizeof b, "%d points", kFrameSize);
    tx += tag(c, tx, ty, b) + M(6);
  }
  ty += M(36);
  text(c, x, ty, "Load into", c.P.textDim, T(12), false);
  ty += M(20);
  const int hit = segPick(c, "into", x, ty, w, M(28), {"Layer 1", "Layer 2", "Layer 3"}, std::clamp(u.libInto, 0, 2), false, T(11.5f));
  if (hit >= 0) u.libInto = hit;
  const float by = kLibY1 - M(16) - M(30), bw = (w - M(8)) * 0.5f;
  if (e.factory == 0 && e.ref.rfind("file:", 0) == 0) {
    if (btnLook(c, "where", x, by, bw, M(30), "Show in folder", false, false, T(12))) openFolderOf(e.ref.substr(5));
  } else {
    textL(c, x, by + M(15), "Built in", c.P.textFaint, T(11), false);
  }
  if (btnLook(c, "load", x + bw + M(8), by, bw, M(30), "Load", false, true, T(12))) loadSel();
  if (ImGui::IsItemHovered()) c.a.setHint("Load the table into the chosen layer (or double-click its card)");
}

void shapesTab(Ctx& c) {
  Ui& u = c.u;
  static const std::vector<ShapeItem> items = shapeItems();
  std::string& grp = u.libGroup[1];
  if (grp.empty()) grp = "*";
  int counts[4] = {static_cast<int>(items.size()), 0, 0, 0};
  for (const auto& s : items) ++counts[s.kind];
  static const char* const kinds[4] = {"All shapes", "LFO shapes", "Root shapes", "Texture sources"};
  static const char* const keys[4] = {"*", "lfo", "root", "tex"};
  float y = kLibBodyY + M(16);
  libHead(c, y, "Factory");
  y += M(24);
  for (int k = 0; k < 4; ++k) {
    if (folderRow(c, keys[k], y, kinds[k], counts[k], grp == keys[k], k ? 1 : 0)) grp = keys[k], u.libScroll = 0;
    y += M(28);
  }
  int kind = 0;
  for (int k = 1; k < 4; ++k)
    if (grp == keys[k]) kind = k;
  {  // chips: the same kinds
    static const char* const chipNames[4] = {"All", "LFO", "Root", "Texture"};
    float cx = kLibX0 + kLibSideW + M(16);
    for (int k = 0; k < 4; ++k) {
      float w = 0;
      if (chip(c, chipNames[k], cx, kLibBodyY + M(14), w, chipNames[k], kind == k)) grp = keys[k], u.libScroll = 0, kind = k;
      cx += w + M(6);
    }
  }
  const std::string f = lower(u.sbFilter);
  std::vector<int> shown;
  for (size_t i = 0; i < items.size(); ++i)
    if ((!f.empty() || kind == 0 || items[i].kind == kind) && (f.empty() || lower(items[i].name).find(f) != std::string::npos)) shown.push_back(static_cast<int>(i));
  int& sel = u.libSel[1];
  if ((sel < 0 || sel >= static_cast<int>(items.size())) && !shown.empty()) sel = shown[0];
  static const char* const kindNote[4] = {"", "LFO", "Root", "Texture"};
  auto colOf = [&](const ShapeItem& s) { return s.kind == 1 ? c.P.fam[FamLfo] : partCol(c, s.kind == 2 ? 3 : 4); };
  auto loadSel = [&] {
    if (sel < 0 || sel >= static_cast<int>(items.size())) return;
    const ShapeItem& s = items[static_cast<size_t>(sel)];
    if (s.kind == 1) {
      loadShape(c, std::clamp(u.libInto, 0, 3), s.n);
    } else if (s.kind == 2) {
      if (!present(c, 3)) addPart(c, PRoot);
      setv(c, subP(S_Shape), s.n);
    } else {
      if (!present(c, 4)) addPart(c, PTexture);
      setv(c, noiseP(N_Type), s.n);
    }
  };
  cardGrid(c, static_cast<int>(shown.size()), [&](Ctx& cc, int k, float x, float y0, float w, float h) {
    const int i = shown[static_cast<size_t>(k)];
    const ShapeItem& s = items[static_cast<size_t>(i)];
    bool dbl = false;
    const bool on = sel == i;
    if (card(cc, i, x, y0, w, h, on, s.name.c_str(), kindNote[s.kind], dbl,
             [&](float px, float py, float pw, float ph) { drawShape(cc, s, px + M(6), py + M(8), pw - M(12), ph - M(16), on ? colOf(s) : cc.P.textDim, false); }))
      sel = i;
    if (dbl) sel = i, loadSel();
  });
  if (shown.empty()) textC(c, (kLibX0 + kLibSideW + kLibInfoX) * 0.5f, kLibBodyY + M(120), "No shape has that in its name", c.P.textFaint, T(12), false);
  if (sel < 0 || sel >= static_cast<int>(items.size())) return;
  const ShapeItem& s = items[static_cast<size_t>(sel)];
  const float x = kLibInfoX + M(16), w = kLibX1 - M(16) - x, iy = kLibBodyY + M(16);
  textL(c, x, iy + M(10), s.name.c_str(), c.P.text, T(15), true);
  textL(c, x + textW(c, s.name.c_str(), T(15), true) + M(8), iy + M(11), kinds[s.kind], c.P.textFaint, T(11), false);
  const float wy = iy + M(24), wh = M(200);
  wellLook(c, x, wy, w, wh);
  gridLook(c, x, wy, w, wh, 8, 4, true);
  capsText(c, x + M(9), wy + M(8), "Preview", c.P.textFaint, T(9), M(1));
  drawShape(c, s, x + M(8), wy + M(22), w - M(16), wh - M(30), colOf(s), true);
  float ty = wy + wh + M(12);
  tag(c, x, ty, kinds[s.kind]);
  ty += M(36);
  text(c, x, ty, "Load into", c.P.textDim, T(12), false);
  ty += M(20);
  if (s.kind == 1) {
    const int hit = segPick(c, "into", x, ty, w, M(28), {"LFO 1", "LFO 2", "LFO 3", "LFO 4"}, std::clamp(u.libInto, 0, 3), false, T(11.5f));
    if (hit >= 0) u.libInto = hit;
  } else {
    segPick(c, "into1", x, ty, w, M(28), {s.kind == 2 ? "Root" : "Texture"}, 0, false, T(11.5f));
  }
  const float by = kLibY1 - M(16) - M(30), bw = (w - M(8)) * 0.5f;
  if (btnLook(c, "load", x + bw + M(8), by, bw, M(30), "Load", false, true, T(12))) loadSel();
  if (ImGui::IsItemHovered()) c.a.setHint("Give the chosen part this shape (or double-click its card)");
}

}  // namespace

void libraryPage(Ctx& c) {
  Ui& u = c.u;
  u.sbLib = std::clamp(u.sbLib, 0, 2);
  // the frame: header, then folders | items | the chosen one
  const float X0 = kLibX0, X1 = kLibX1, Y0 = kLibY0, Y1 = kLibY1;
  c.dl->AddRectFilled(c.p(X0, Y0), c.p(X1, Y1), c.P.panel, c.s(M(6)));
  c.dl->AddRectFilled(c.p(X0 + kLibSideW, kLibBodyY), c.p(kLibInfoX, Y1), theme::mix(c.P.panel, c.P.panelHi, 0.3f));
  c.dl->AddRect(c.p(X0, Y0), c.p(X1, Y1), c.P.line, c.s(M(6)));
  hline(c, X0, X1, kLibBodyY, c.P.line);
  vline(c, X0 + kLibSideW, kLibBodyY, Y1, c.P.line);
  vline(c, kLibInfoX, kLibBodyY, Y1, c.P.line);
  // the header: Back, the title, the search, the kind, Import
  if (btnLook(c, "back", X0 + M(16), Y0 + M(14), M(62), M(28), C_("go back", "Back"), false, false, T(12))) closeOverlay(u);
  if (ImGui::IsItemHovered()) c.a.setHint("Back to where you were (Esc)");
  textL(c, X0 + M(90), Y0 + M(28), "Library", c.P.text, T(16), true);
  {
    char hint[96];
    if (u.sbLib == 0) std::snprintf(hint, sizeof hint, "%s", i18n::plural(static_cast<long>(tableCatalogUi(c).entries.size()), "Search %d table by name or folder", "Search %d tables by name or folder").c_str());
    else if (u.sbLib == 1) std::snprintf(hint, sizeof hint, "%s", i18n::plural(static_cast<long>(shapeItems().size()), "Search %d shape", "Search %d shapes").c_str());
    else std::snprintf(hint, sizeof hint, "%s", i18n::tr("Search sounds by name or folder"));
    // K-545h: the search starts after the title in the interface language (de "Bibliothek"), its right edge stays
    const float sx0 = std::max(M(158), M(90) + std::ceil(textW(c, "Library", T(16), true)) + M(14));
    searchField(c, "##libfind", X0 + sx0, Y0 + M(13), M(420) - (sx0 - M(158)), M(30), u.sbLib == 2 ? u.browserFilter : u.sbFilter, hint);
  }
  {
    const float iw = std::max(M(62), std::ceil(textW(c, "Import", T(12), false)) + M(20)), sw = segWidth(c, M(194), {"Tables", "Shapes", "Sounds"}, false, T(11.5f)), ix = X1 - M(16) - iw, sx = ix - M(12) - sw;
    const int hit = segPick(c, "libkind", sx, Y0 + M(14), sw, M(28), {"Tables", "Shapes", "Sounds"}, u.sbLib, false, T(11.5f));
    if (hit >= 0 && hit != u.sbLib) u.sbLib = hit, u.libScroll = 0, u.libInto = 0;
    if (btnLook(c, "import", ix, Y0 + M(14), iw, M(28), "Import", false, false, T(12))) {
      if (u.sbLib == 2) {
        importPresetDialog(c);
        u.browserDir = "user";
      } else {
        openFile(c, i18n::tr("Import a wavetable"), {".wav"}, [](App& a, const PluginTarget&, const std::string& p) {
          std::error_code ec;
          const fs::path dir = fs::u8path(userTableDir(a.configDir()));
          fs::create_directories(dir, ec);
          fs::copy_file(fs::u8path(p), dir / fs::u8path(p).filename(), fs::copy_options::skip_existing, ec);
          if (ec) {
            a.notify(i18n::tr("Could not copy the wavetable"), true);
          } else {
            a.notify(i18n::tr("Added to My tables"), false);
            gRescanTables = true;
          }
        });
        u.libGroup[0] = "*My tables";
      }
    }
    if (ImGui::IsItemHovered()) c.a.setHint(u.sbLib == 2 ? "Import a preset file into Plasma's user preset folder" : "Copy a wavetable WAV into My tables");
  }
  if (u.sbLib == 0) tablesTab(c);
  else if (u.sbLib == 1) shapesTab(c);
  else presetBrowser(c);
}

void macroRenamePopup(Ctx& c, int i) {
  static char buf[48];
  if (macroRenameRequest() == i) {
    macroRenameRequest() = -1;
    std::snprintf(buf, sizeof buf, "%s", c.m.macroName[static_cast<size_t>(i)].c_str());
    ImGui::OpenPopup("##mren");
  }
  if (ImGui::BeginPopup("##mren")) {
    ImGui::TextUnformatted(i18n::tr("Macro name"));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    if (ImGui::InputText("##mn", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue)) {
      c.m.macroName[static_cast<size_t>(i)] = buf;
      commit(c, "Rename macro");
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void synthTab(Ctx& c) {
  Ui& u = c.u;
  static int devFrames = 0;
  if (u.devLayers > 0 && ++devFrames > 3) {
    for (int o = 0; o < kOscs; ++o)
      if ((val(c, oscP(o, O_Enable)) >= 0.5) != (o < u.devLayers)) setv(c, oscP(o, O_Enable), o < u.devLayers ? 1 : 0);
    u.devLayers = 0;
  }
  if (u.devPlay && ++devFrames > 4) {
    setv(c, modP(0, M_Source), SrcLfo1), setv(c, modP(0, M_Amount), 0.8), setv(c, modP(0, M_Dest), oscP(0, O_WtPos) + 1);
    previewKey(c, 60, true);
    u.devPlay = false;
  }
  panelRect(c, 0, kTopH, kW, kPlayY - kTopH, c.P.frame);
  drawStageGrid(c);
}

void effectsTab(Ctx& c) {
  Ui& u = c.u;
  const Pal& P = c.P;
  if (u.devFx > 0) {  // dev (fit tests): Drive, Chorus and Echo on the main chain, one a frame until they are there
    static const int kTypes[3] = {FxDistortion, FxChorus, FxDelay};
    int have = 0;
    for (const auto& n : resolvedFx(c.m, c.st.params))
      if (n.rack == 0 && vali(c, fxP(n.slot, X_Type)) != FxNone) ++have;
    if (have >= 3) u.devFx = 0;
    else if (c.t.state(c.a.doc.song())) addFxAt(c, kTypes[have], 0, -1);
  }
  panelRect(c, 0, kTopH, kW, kPlayY - kTopH, P.frame);
  const auto nodes = resolvedFx(c.m, c.st.params);
  static const char* const names[3] = {C_("main chain", "Main"), "Send A", "Send B"};
  static const char* const subs[3] = {"every sound goes through it", "fed by each part's send", "fed by each part's send"};
  const float x0 = M(20), x1 = kW - sidebarW(u), gap = M(12), lw = (x1 - x0 - gap * 2) / 3;
  const float y0 = kTopH + M(16), y1 = kPlayY - M(16) - drawerH(u);
  for (int r = 0; r < 3; ++r) {
    const float x = x0 + r * (lw + gap);
    ImGui::PushID(r + 7800);
    c.dl->AddRectFilled(c.p(x, y0), c.p(x + lw, y1), barBg(c), c.s(M(6)));
    c.dl->AddRect(c.p(x, y0), c.p(x + lw, y1), u.fxRack == r ? P.lineHi : P.line, c.s(M(6)));
    int n = 0;
    for (const auto& q : nodes) n += q.rack == r && vali(c, fxP(q.slot, X_Type)) != FxNone;
    const float ix = x + M(12), iw = lw - M(24), hy = y0 + M(12), hh = M(28), hc = hy + hh * 0.5f;
    textL(c, ix, hc, names[r], P.text, T(14), true);
    float rx = ix + iw;
    {  // "...": copy, paste or empty the lane (before the head's own button, which would take the click)
      const float bw = M(22), by = hc - M(11);
      rx -= M(kDotsEnd);  // (the dots end with the lane's blocks, the button around them reaches further)
      const bool open = btnLook(c, "lanemenu", rx, by, bw, bw, "", true, false, T(11.5f));
      const bool mhv = ImGui::IsItemHovered();
      sgA11y(r == 0 ? i18n::N_("Main chain menu") : r == 1 ? i18n::N_("Send A menu") : i18n::N_("Send B menu"));
      if (open) ImGui::OpenPopup("##lanemenu");
      if (mhv) c.a.setHint("Copy, paste or empty this chain");
      moreDots(c, rx, by, mhv ? P.text : P.textFaint);
      menuUnder(c, "##lanemenu", rx, by, bw, bw);
      if (ImGui::BeginPopup("##lanemenu")) {
        fxLaneMenu(c, r);
        ImGui::EndPopup();
      }
      rx -= M(4);
    }
    {  // its level setting as a small bar (Main: the output, a send: its return)
      const float mw = M(30), mh = M(10);
      rx -= mw;
      const int lk = r == 0 ? G_MasterVol : (r == 1 ? G_Bus1Vol : G_Bus2Vol);
      const float by = hc - mh * 0.5f, fw = mw * std::clamp(valf(c, lk), 0.f, 1.f);
      c.dl->AddRectFilled(c.p(rx, by), c.p(rx + mw, by + mh), P.field, c.s(M(1)));
      if (fw > 0.5f) c.dl->AddRectFilled(c.p(rx, by), c.p(rx + fw, by + mh), n ? P.good : P.textFaint, c.s(M(1)));
      rx -= M(8);
    }
    {
      char b[24];
      std::snprintf(b, sizeof b, "%s", i18n::plural(n, "%d effect", "%d effects").c_str());
      MonoText mono;
      const float bw = textW(c, b, T(10.5f), false);
      rx -= bw;
      textL(c, rx, hc, b, P.textFaint, T(10.5f), false);
      rx -= M(8);
    }
    {
      const float tx = ix + textW(c, names[r], T(14), true) + M(10);
      if (textW(c, subs[r], T(11.5f), false) < rx - tx) textL(c, tx, hc, subs[r], P.textFaint, T(11.5f), false);
    }
    ImGui::SetCursorScreenPos(c.p(x, y0));
    if (ImGui::InvisibleButton("##lanehead", c.F.sz(lw, M(48)))) u.fxRack = r;
    if (ImGui::IsItemHovered()) c.a.setHint(keycaps::fill(i18n::N_("%s: click to make it the lane the sidebar adds to"), {trs(names[r])}));
    // the foot, then the effects between
    const float fy = y1 - M(18) - M(28);
    hline(c, ix, ix + iw, fy - M(15), P.line);
    fxLaneFoot(c, r, ix, fy, iw);
    scrollBody(c, ix - 12, y0 + M(48) - 4, iw + 24, fy - M(22), u.fxScroll[r], u.fxContent[r],
               [r](Ctx& cc, float bx, float by, float bw) { return fxLane(cc, r, bx, by, bw); });
    ImGui::PopID();
  }
  if (u.devDrag >= kPartFx && u.devDrag < kPartTable) devGhost(c, u.devDrag, x1 - 220, 300);
}

void sidebar(Ctx& c) {
  Ui& u = c.u;
  const bool fxTab = u.view == VEffects;
  const Pal& P = c.P;
  const float sx = kW - M(20) - M(248), sw = M(248), sy = kTopH + M(16), sb = kPlayY - M(16) - drawerH(u);
  if (sb - sy < M(60)) return;
  c.dl->AddRectFilled(c.p(sx, sy), c.p(sx + sw, sb), barBg(c), c.s(M(6)));
  c.dl->AddRect(c.p(sx, sy), c.p(sx + sw, sb), P.line, c.s(M(6)));
  const float ix = sx + M(14), iw = sw - M(28);
  float y = sy + M(14);
  auto head = [&](const char* title, const char* note) {  // a mono capitals head with a note at the right
    {
      MonoText mono;
      capsLine(c, ix, y + M(7.5f), title, P.label, T(10.5f), M(1.05f));
    }
    if (note && *note) textLR(c, ix + iw, y + M(7.5f), note, P.textFaint, T(10.5f), false);
    y += M(15) + M(12);
  };
  auto group = [&](const char* title) {
    MonoText mono;
    y += M(2);
    capsLine(c, ix, y + M(6.75f), title, P.textFaint, T(10), M(0.8f));
    y += M(13.5f) - M(4) + M(12) - M(2);
  };
  if (fxTab) {  // the effect types by what they do
    int used = 0;
    for (int s = 0; s < kFxSlots; ++s) used += vali(c, fxP(s, X_Type)) != FxNone;
    const bool full = used >= kFxSlots;
    char b[48];
    std::snprintf(b, sizeof b, "%d of %d free", kFxSlots - used, kFxSlots);
    head("Effects", b);
    scrollBody(c, ix - 12, y - 4, iw + 24, sb - M(8), u.sbModScroll, u.sbModContent, [full](Ctx& cc, float bx, float by, float bw) {
      struct G {
        const char* name;
        std::vector<int> types;
      };
      static const std::vector<G> groups = {{"Tone", {FxDistortion, FxFilter, FxEq}},
                                            {"Movement", {FxChorus, FxFlanger, FxPhaser, FxHyper, FxBode}},
                                            {"Room and echo", {FxDelay, FxReverb, FxConvolve}},
                                            {"Level", {FxComp, FxUtility}},
                                            {"Split into bands", {FxSplitLH, FxSplitLMH, FxSplitMS}}};
      const float tw = (bw - M(6)) / 2, th = M(40);
      for (const auto& g : groups) {
        {
          MonoText mono;
          capsText(cc, bx, by + M(2), g.name, cc.P.textFaint, T(10), M(0.8f));
        }
        by += M(13.5f) + M(8);
        int i = 0;
        for (int t : g.types) fxTile(cc, t, bx + (i % 2) * (tw + M(6)), by + (i / 2) * (th + M(6)), tw, th, full), ++i;
        by += ((i + 1) / 2) * (th + M(6)) + M(6);
      }
      return by;
    });
    return;
  }
  head("Parts", "drag into a section");
  {
    const float tw = (iw - M(6)) / 2, th = M(40);
    auto tiles = [&](std::initializer_list<int> parts) {
      int i = 0;
      for (int p : parts) partTile(c, p, ix + (i % 2) * (tw + M(6)), y + (i / 2) * (th + M(6)), tw, th), ++i;
      y += ((i + 1) / 2) * (th + M(6)) - M(6) + M(12);
    };
    group("Sources");
    tiles({PLayer, PRoot, PTexture});
    group("Shape");
    tiles({PFilter, kAmpTile});
    group("Movement");
    tiles({PLfo, PEnv, PMacro, PKeys, PChance});
  }
  hline(c, ix, ix + iw, y + M(2), P.line);
  y += M(1 + 4) + M(12);
  head("Library", "");
  {  // search
    const float h = M(28);
    static const char* const ph[3] = {"Search tables", "Search shapes", "Search sounds"};
    layoutBox(c, ix, y, iw, h, "search");
    c.dl->AddRectFilled(c.p(ix, y), c.p(ix + iw, y + h), P.field, c.s(M(4)));
    c.dl->AddRect(c.p(ix, y), c.p(ix + iw, y + h), ImGui::IsMouseHoveringRect(c.p(ix, y), c.p(ix + iw, y + h)) ? P.lineHi : P.line, c.s(M(4)));
    {  // a magnifier
      const ImVec2 m = c.p(ix + M(9 + 5), y + h * 0.5f - M(1));
      c.dl->AddCircle(m, c.s(M(3.8f)), P.textFaint, 14, std::max(1.f, c.s(M(1.3f))));
      c.dl->AddLine(ImVec2(m.x + c.s(M(2.9f)), m.y + c.s(M(2.9f))), ImVec2(m.x + c.s(M(6)), m.y + c.s(M(6))), P.textFaint, std::max(1.f, c.s(M(1.3f))));
    }
    const ImVec2 at = c.p(ix + M(9 + 12 + 6), y);
    ImGui::SetCursorScreenPos(ImVec2(at.x, std::round(at.y)));
    ImGui::PushItemWidth(c.s(iw - M(9 + 12 + 6 + 6)));
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s", u.sbFilter.c_str());
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(c.s(M(2)), std::max(0.f, fieldPadY(c, y, h, T(11.5f), ImGui::GetFont(), ImGui::GetFontSize()))));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, P.textFaint);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    if (ImGui::InputTextWithHint("##sbfind", i18n::tr(ph[std::clamp(u.sbLib, 0, 2)]), buf, sizeof buf)) u.sbFilter = buf;
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(4);
    ImGui::PopItemWidth();
    y += h + M(12);
  }
  {
    const int hit = segPick(c, "libtabs", ix, y, iw, M(28), {"Tables", "Shapes", "Sounds"}, u.sbLib, false, T(11.5f));
    if (hit >= 0 && hit != u.sbLib) u.sbLib = hit, u.sbScroll = 0;
    y += M(28) + M(12);
  }
  // the list ends under a whole row (its first group's head, then rows of M(30) + M(2)): no name is cut at the start
  float lb = sb - M(8);
  if (const float rows = std::floor((lb - (y - 4) - 4 - M(24) + M(2)) / M(32)); rows > 0) lb = (y - 4) + 4 + M(24) + rows * M(32) - M(2) + 2;
  scrollBody(c, ix - 12, y - 4, iw + 24, lb, u.sbScroll, u.sbContent, [](Ctx& cc, float bx, float by, float bw) { return libraryList(cc, bx, by, bw); });
}

}  // namespace gl::packs::plasma::ui
