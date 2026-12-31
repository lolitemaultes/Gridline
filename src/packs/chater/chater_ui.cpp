// Gridline - "chater" pack: the Chater editor. One page: the glitch tape (the real captured
// audio with every break marked where it fired, and a read-only lane of where breaks fire),
// eight macro cards, the break odds and quick switches. A card's chevron folds out its page in a
// drawer under a compact row of the macros. Presets, settings, the dice and the knob menu sit on
// top. Drawn at 1100 x 680 form units, scaled to the window. c080 ("Same order, family cards"):
// every surface is the family's (dusk:: cards, wells, faces, machined knobs). K-598 (user 12-22): one
// accent, the family's, and the seven macros keep their seven colours (macroBox marks where).
#include "app/PluginUI.h"
#include "app/GsfLive.h"
#include "app/A11yTree.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include "../../app/App.h"
#include "../../app/ColourKeep.h"
#include "../../app/LayoutAudit.h"
#include "../../app/AuditStill.h"
#include "../../app/ThemeFamily.h"
#include "../../app/AutomationEditor.h"
#include "../../app/EditorZoomUi.h"
#include "../../app/MidiUi.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/Json.h"
#include "../../core/Params.h"
#include "../../core/Presets.h"
#include "../../engine/Program.h"
#include "../PacksUi.h"
#include "chater_widgets.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::chater {

namespace ui {

using i18n::tr;
constexpr float kPi = 3.14159265f;

// ------------------------------------------------------------------ look

const Look& look() {
  static Look L;
  const theme::Palette& P = theme::pal();
  L.dark = P.dark;
  const theme::Palette& D = theme::darkFaces();
  // c080: the family's surfaces in every theme; K-598: the plugin's one accent
  L.accent = theme::rgb(theme::familyRole(theme::familyOf(kType)).rrggbb);
  const ImU32 acc = theme::lit(L.accent);
  L.win = P.surface900, L.top = P.chrome, L.tape = P.well, L.side = P.surface800, L.menu = theme::popupBg(P);
  L.panel = P.dark ? theme::mix(P.surface800, P.surface700, 0.25f) : theme::mix(P.surface800, P.paper, 0.35f);
  L.panel2 = P.surface700, L.line = P.line, L.cell = P.field, L.cellLine = P.line, L.card = P.surface700;
  // K-457: the knob is a black disc with a white arc on dark faces, a light cap with a dark arc on light ones
  L.knob = P.dark ? theme::rgb(0x171B1D) : theme::mix(P.surface900, P.paper, 0.6f);
  L.knobInk = P.dark ? D.paper : P.text;
  // K-457: a pressed button: the text colour as its face on dark faces, a lit accent tint on light ones
  L.onBg = P.dark ? P.text : theme::onTint(P, acc, L.panel2);
  L.onInk = P.dark ? theme::rgb(0x121619) : theme::accentInk(P, acc, {L.onBg});
  L.ink = theme::rgb(0x121619);
  L.text = P.text, L.text2 = P.textDim, L.text3 = P.textFaint;
  L.wave = theme::withAlpha(P.textDim, P.dark ? 0.8f : 0.7f);
  L.accentInk = theme::accentInk(P, acc, {L.tape, L.panel}), L.accentBg = theme::withAlpha(L.accent, 0.13f);
  L.led = acc;
  L.white = D.paper;
  const uint32_t tiles[8] = {0x5FD8FF, 0xFF5FA2, 0xA98BFF, 0xFFB03A, 0xF4EC6A, 0xFF7A4D, 0x6C95FF, 0xC9D3D8};
  for (int i = 0; i < 8; ++i) L.tile[i] = theme::rgb(tiles[i]);
  return L;
}

const char* breakName(int type) {
  static const char* n[BrCount] = {"", i18n::N_("Repeat"), i18n::N_("Reverse"), i18n::N_("Tape"), i18n::N_("Scrub"), i18n::N_("Jump"), i18n::N_("Skip")};
  return type > 0 && type < BrCount ? tr(n[type]) : "";
}
ImU32 breakColour(const Look& L, int type) { return type > 0 && type < BrCount ? pink(L) : L.wave; }

int pageTile(int page) {
  switch (page) {
    case PgGlitter: return 0;
    case PgHaze: return 1;
    case PgFracture: return 5;
    case PgColour: return 4;
    case PgSpace: return 6;
    default: return -1;
  }
}
int tilePage(int tile) {
  static const int p[8] = {PgGlitter, PgHaze, PgHaze, PgFracture, PgColour, PgFracture, PgSpace, PgSpace};
  return p[std::clamp(tile, 0, 7)];
}
int shownTile(const Ui& u) { return u.openTile >= 0 && u.openTile < 8 && tilePage(u.openTile) == u.page ? u.openTile : pageTile(u.page); }

ImU32 groupColour(const Look& L, int k) {
  if (k <= PMix) return L.tile[std::clamp(k, 0, 7)];
  return pink(L);
}

// ------------------------------------------------------------------ prefs

namespace {
std::string prefsPath(App& a) { return a.configDir() + "/chater.json"; }
}  // namespace

Prefs& prefs(App& a) {
  static Prefs p;
  if (!p.loaded) {
    p.loaded = true;
    std::ifstream f(prefsPath(a));
    if (f) {
      std::stringstream ss;
      ss << f.rdbuf();
      Json j;
      if (jsonParse(ss.str(), j)) {
        p.visuals = static_cast<int>(std::clamp(j.num("visuals", 0), 0.0, 2.0));
        p.knobDrag = static_cast<int>(std::clamp(j.num("knobDrag", 1), 0.0, 1.0));
        if (const Json* fv = j.find("favourites"); fv && fv->type == Json::Type::Array)
          for (const Json& e : fv->array)
            if (e.type == Json::Type::String) p.favourites.insert(e.str);
      }
    }
  }
  return p;
}

void savePrefs(App& a) {
  const Prefs& p = prefs(a);
  Json j = Json::makeObject();
  j.object["visuals"] = Json::makeNumber(p.visuals);
  j.object["knobDrag"] = Json::makeNumber(p.knobDrag);
  Json fv = Json::makeArray();
  for (const auto& n : p.favourites) fv.array.push_back(Json::makeString(n));
  j.object["favourites"] = fv;
  std::ofstream f(prefsPath(a));
  if (f) f << jsonStringify(j);
}

// ------------------------------------------------------------------ text and shapes

ImFont* fBold() { return app().fontBold ? app().fontBold : ImGui::GetFont(); }
ImFont* fReg() { return app().fontRegular ? app().fontRegular : ImGui::GetFont(); }
ImFont* fMono() { return app().fontMono ? app().fontMono : ImGui::GetFont(); }
ImFont* fMonoBold() { return app().fontMonoBold ? app().fontMonoBold : fMono(); }

ImVec2 textSize(Ctx& c, ImFont* f, float size, const char* s) {
  const ImVec2 t = f->CalcTextSizeA(c.s(size * kTextScale), 1e9f, 0, s);
  return ImVec2(t.x / c.F.s, t.y / c.F.s);
}
void text(Ctx& c, ImFont* f, float size, ImVec2 pos, ImU32 col, const char* s) {
  const ImVec2 p = c.p(pos.x, pos.y);
  c.dl->AddText(f, c.s(size * kTextScale), ImVec2(std::round(p.x), std::round(p.y)), col, s);
}
void textR(Ctx& c, ImFont* f, float size, float right, float y, ImU32 col, const char* s) {
  text(c, f, size, ImVec2(right - textSize(c, f, size, s).x, y), col, s);
}
void textC(Ctx& c, ImFont* f, float size, float cx, float y, ImU32 col, const char* s) {
  text(c, f, size, ImVec2(cx - textSize(c, f, size, s).x * 0.5f, y), col, s);
}
void rect(Ctx& c, float x, float y, float w, float h, ImU32 col, float r) { c.dl->AddRectFilled(c.p(x, y), c.p(x + w, y + h), col, c.s(r)); }
void rectLine(Ctx& c, float x, float y, float w, float h, ImU32 col, float r, float th) {
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + h), col, c.s(r), 0, c.s(th));
}

double Ctx::v(int k) const {
  const PluginInfo* in = findPlugin(kType);
  const double raw = k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : (in ? in->params[static_cast<size_t>(k)].def : 0.0);
  return in ? in->params[static_cast<size_t>(k)].clamp(raw) : raw;
}
double Ctx::eff(int k) const {
  double m[8];
  for (int i = 0; i < 8; ++i) m[i] = hasLive ? live.macros[i] : v(i);
  return applyMacros(k, v(k), m);
}

// ------------------------------------------------------------------ edits

void setParam(Ctx& c, int k, double v, bool merge) { pui::setParamValue(c.a, c.t, k, v, merge); }

void setState(Ctx& c, const std::vector<float>& params, const char* label) {
  PluginState s = c.st;
  s.params = params;
  setPluginState(c.a, c.t, s, label);
}

void loadFactory(Ctx& c, int index) {
  const PluginInfo* in = findPlugin(kType);
  if (!in || index < 0 || static_cast<size_t>(index) >= in->presets.size()) return;
  PluginState s = presetState(*in, static_cast<size_t>(index));
  // keep the dice locks and the per-instance settings
  for (int k = PQuality; k < PVersion; ++k)
    if (static_cast<size_t>(k) < c.st.params.size()) s.params[static_cast<size_t>(k)] = c.st.params[static_cast<size_t>(k)];
  s.original = c.st.original;
  setPluginState(c.a, c.t, s, std::string(tr("Load preset")) + " " + in->presets[static_cast<size_t>(index)].name);
  c.u.lastPreset = index;
  c.u.presetName = in->presets[static_cast<size_t>(index)].name;
  pui::presetLoaded(c.t, kType, c.u.presetName);
}

// ------------------------------------------------------------------ the family's surfaces

dusk::Canvas canvas(Ctx& c) {
  dusk::Canvas cv;
  cv.dl = c.dl;
  cv.o = c.F.o;
  cv.s = c.F.s;
  cv.w = kW;
  cv.h = kH;
  cv.c = dusk::colors();
  return cv;
}

ImU32 tone(const Look& L, int i) { return theme::lit(L.tile[std::clamp(i, 0, 7)]); }
ImU32 pink(const Look& L) { return theme::lit(L.accent); }
ImU32 onLit(const Look& L) { return theme::pal().dark ? L.ink : theme::readableOn(IM_COL32_WHITE, pink(L)); }
void macroBox(Ctx& c, int i, float x, float y, float w, float h) {
  if (i < 0 || i > 6) return;  // (the eighth, Mix, is grey)
  ++c.u.marks;
  colourlog::keep(c.p(x, y), c.p(x + w, y + h), "macro", i + 1);
}

void face(Ctx& c, float x, float y, float w, float h, bool on, bool hov, ImU32 tn, float r) {
  const theme::Palette& P = theme::pal();
  const dusk::Palette D = dusk::colors();
  const ImVec2 p0 = c.p(x, y), p1 = c.p(x + w, y + h);
  const float rr = c.s(r);
  if (on) {
    dusk::vgradRect(c.dl, p0, p1, theme::mix(P.surface800, tn, P.dark ? 0.24f : 0.16f), theme::mix(P.surface900, tn, P.dark ? 0.15f : 0.10f), rr);
    c.dl->AddRect(p0, p1, theme::withAlpha(tn, P.dark ? 0.68f : 0.80f), rr, 0, 1.0f);
    c.dl->AddRectFilled(ImVec2(p0.x + c.s(4), p1.y - c.s(2.6f)), ImVec2(p1.x - c.s(4), p1.y - c.s(0.8f)), tn, 1.0f);
  } else {
    dusk::vgradRect(c.dl, p0, p1, hov ? theme::mix(D.raisedTop, D.text, 0.08f) : D.raisedTop, D.raisedBot, rr);
    c.dl->AddLine(ImVec2(p0.x + rr, p0.y + 1.0f), ImVec2(p1.x - rr, p0.y + 1.0f), D.cardSheen, 1.0f);
    c.dl->AddRect(p0, p1, D.raisedBorder, rr, 0, 1.0f);
  }
}

void well(Ctx& c, float x, float y, float w, float h) { dusk::well(canvas(c), x, y, w, h); }

void padlock(Ctx& c, ImVec2 C, float sz, ImU32 col, bool closed) {
  const float w = sz, h = sz * 0.62f;
  c.dl->AddRectFilled(ImVec2(C.x - w / 2, C.y - h / 2 + sz * 0.18f), ImVec2(C.x + w / 2, C.y + h / 2 + sz * 0.18f), col, sz * 0.15f);
  const float sr = sz * 0.28f;
  const ImVec2 sc(C.x, C.y - h / 2 + sz * 0.18f);
  c.dl->PathArcTo(sc, sr, kPi, kPi * 2, 12);
  if (closed) c.dl->PathLineTo(ImVec2(sc.x + sr, sc.y + 1));
  c.dl->PathStroke(col, 0, sz * 0.14f);
  c.dl->AddLine(ImVec2(sc.x - sr, sc.y), ImVec2(sc.x - sr, sc.y + 1), col, sz * 0.14f);
}

// ------------------------------------------------------------------ controls

namespace {
bool blocked(Ctx& c);
}

bool hit(Ctx& c, const char* id, float x, float y, float w, float h, bool* hov) {
  if (hov) *hov = false;
  if (blocked(c)) return false;
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, c.s(w)), std::max(1.0f, c.s(h))));
  if (hov) *hov = ImGui::IsItemHovered();
  return ImGui::IsItemClicked(ImGuiMouseButton_Left);
}

// The parameter's own name, for the choices drawn without a label.
std::string paramName(int k) {
  const PluginInfo* in = findPlugin(kType);
  return in && k >= 0 && static_cast<size_t>(k) < in->params.size() ? tr(in->params[static_cast<size_t>(k)].name.c_str()) : std::string();
}

// K-475 A8c: names the item hit() just drew for screen readers (nothing when the editor is blocked: hit() drew none).
void a11yName(Ctx& c, a11y::Role role, const std::string& name, const std::string& value, uint16_t states) {
  if (!a11ytree::collecting() || blocked(c)) return;
  a11ytree::node(role, name, value);
  if (states) a11ytree::states(states);
}

bool button(Ctx& c, const char* id, float x, float y, float w, float h, const char* label, bool on, float fontSize) {
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  const Look& L = c.L;
  if (label && *label) a11yName(c, a11y::Role::Button, label, {}, on ? a11y::state::Pressed : 0);
  face(c, x, y, w, h, on, hov, pink(L));
  const dusk::Palette D = dusk::colors();
  textC(c, on ? fBold() : fReg(), fontSize, x + w * 0.5f, y + (h - 16) * 0.5f, on ? D.textHi : hov ? D.text : D.textDim, label);
  return clicked;
}

namespace {

// The family's machined knob: a rail with the value arc in `tint`, the macros' (and links') share as
// a thin second arc outside it, the cap and its pointer. `diam` is the knob's size in form units.
void drawKnob(Ctx& c, ImVec2 C, float diam, float n, float ne, bool bip, ImU32 tint, ImU32 shareCol, bool hov, bool act) {
  const dusk::Palette D = dusk::colors();
  ImDrawList* dl = c.dl;
  const float r = c.s(diam * 0.5f);
  constexpr float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float an = a0 + std::clamp(n, 0.0f, 1.0f) * (a1 - a0), from = bip ? (a0 + a1) * 0.5f : a0;
  const float th = c.s(diam >= 60 ? 4.0f : diam >= 36 ? 2.8f : 2.4f), rr = r - th * 0.5f - c.s(diam >= 36 ? 3.0f : 1.0f);
  dl->PathArcTo(ImVec2(C.x, C.y + c.s(0.7f)), rr, a0, a1, 40);
  dl->PathStroke(D.cardSheen, 0, th);
  dl->PathArcTo(C, rr, a0, a1, 40);
  dl->PathStroke(D.knobRail, 0, th);
  if (std::fabs(an - from) > 0.015f) {
    if (D.dark && diam >= 36) {
      dl->PathArcTo(C, rr, std::min(from, an), std::max(from, an), 40);
      dl->PathStroke(theme::withAlpha(tint, 0.16f), 0, th + c.s(3));
    }
    dl->PathArcTo(C, rr, std::min(from, an), std::max(from, an), 40);
    dl->PathStroke(tint, 0, th * 0.92f);
  }
  if (std::fabs(ne - n) > 0.004f) {
    const float ae = a0 + (a1 - a0) * std::clamp(ne, 0.0f, 1.0f);
    dl->PathArcTo(C, rr + th * 0.5f + c.s(2.4f), std::min(an, ae), std::max(an, ae), 24);
    dl->PathStroke(shareCol, 0, c.s(1.5f));
  }
  const float cr = rr - th * 0.5f - c.s(diam >= 60 ? 5.0f : 3.0f);
  dl->AddCircleFilled(ImVec2(C.x, C.y + c.s(1.5f)), cr + c.s(0.5f), D.knobShadow, 32);
  dl->AddCircleFilled(C, cr, D.knobCapBot, 32);
  dl->AddCircleFilled(ImVec2(C.x, C.y - cr * 0.08f), cr * 0.92f, theme::mix(D.knobCapBot, D.knobCapTop, 0.65f), 32);
  dl->PathArcTo(C, cr - c.s(0.8f), kPi * 1.12f, kPi * 1.88f, 16);
  dl->PathStroke(theme::withAlpha(theme::pal().paper, D.dark ? 0.16f : 0.45f), 0, 1.0f);
  dl->AddCircle(C, cr, hov || act ? tint : D.fieldBorder, 32, 1.0f);
  const ImVec2 q0(C.x + std::cos(an) * cr * 0.24f, C.y + std::sin(an) * cr * 0.24f);
  const ImVec2 q1(C.x + std::cos(an) * cr * 0.84f, C.y + std::sin(an) * cr * 0.84f);
  dl->AddLine(q0, q1, act ? tint : D.textHi, c.s(diam >= 60 ? 2.8f : 1.9f));
}

std::map<uint64_t, Ui>& uis() {
  static std::map<uint64_t, Ui> m;
  return m;
}

bool gBlock = false;
bool blocked(Ctx& c) {
  (void)c;
  return gBlock;
}

double gClipboard = 0;
bool gHasClip = false;

}  // namespace

bool knob(Ctx& c, int k, float cx, float cy, float r, ImU32 col, int kind, const char* label, bool valueText) {
  const PluginInfo* in = findPlugin(kType);
  if (!in) return false;
  const ParamDesc& d = in->params[static_cast<size_t>(k)];
  double val = c.v(k);
  bool changed = false, hov = false, act = false;
  const ImVec2 C = c.p(cx, cy);
  const float R = c.s(r);
  ImGui::PushID(k);
  if (!blocked(c)) {
    ImGui::SetCursorScreenPos(ImVec2(C.x - R, C.y - R));
    ImGui::InvisibleButton("##k", ImVec2(R * 2, R * 2));
    hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    ImGuiIO& io = ImGui::GetIO();
    const bool right = hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    const bool savedClick = io.MouseClicked[ImGuiMouseButton_Right];
    if (right) io.MouseClicked[ImGuiMouseButton_Right] = false;  // Chater's own knob menu instead of the stock one
    if (c.u.typeParam == k) {
      ImGui::OpenPopup("##type");
      c.u.typeParam = -1;
    }
    if (prefs(c.a).knobDrag == 0 && act && d.kind != ParamKind::Choice) {
      // circular drag: the pointer's angle around the knob sets the value
      const ImVec2 m = io.MousePos;
      float ang = std::atan2(m.y - C.y, m.x - C.x);
      if (ang < kPi * 0.5f) ang += 2 * kPi;
      const double n = std::clamp((ang - kPi * 0.75f) / (kPi * 1.5f), 0.0f, 1.0f);
      const double nv = d.fromNormalized(n);
      if (nv != val) val = nv, setParam(c, k, val, true), changed = true;
      if (ImGui::IsItemDeactivated()) c.a.doc.endGesture();
      if (hov || act) c.a.setHint(d.name + ": " + display(k, val));
    } else {
      changed = pui::dragParamItem(c.a, c.t.pid(k), d, val, 160.0f, false);
    }
    io.MouseClicked[ImGuiMouseButton_Right] = savedClick;
    if (right) openKnobMenu(c, k), c.u.menuPos = io.MousePos;
    if (hov && ImGui::IsKeyPressed(ImGuiKey_L, false)) {
      std::vector<float> p = c.st.params;
      setLocked(p, k, !locked(p, k));
      setState(c, p, locked(p, k) ? tr("Lock from dice") : tr("Unlock from dice"));
    }
  }
  ImGui::PopID();
  const float n = static_cast<float>(d.toNormalized(val));
  const float ne = static_cast<float>(d.toNormalized(c.eff(k)));
  int mac = -1;
  for (const auto& row : macroRows())
    if (row.param == k && row.kind != MkInner && mac < 0) mac = row.macro;
  if (mac >= 0 && std::fabs(ne - n) > 0.004f) {  // the macro's share, in its colour
    const float o = c.s(r + 4);
    if (mac < 7) colourlog::keep(ImVec2(C.x - o, C.y - o), ImVec2(C.x + o, C.y + o), "macro", mac + 1);
  }
  drawKnob(c, C, r * 2, n, ne, d.min < 0 && d.max > 0, col, mac >= 0 ? tone(c.L, mac) : col, hov, act);
  if (pui::paramLinked(c.a, c.t.pid(k))) c.dl->AddCircleFilled(ImVec2(C.x + R * 0.78f, C.y - R * 0.78f), c.s(2.4f), theme::pal().hot, 12);
  if (k > PMix && locked(c.st.params, k)) padlock(c, ImVec2(C.x + R * 0.95f, C.y - R * 0.95f), c.s(7), c.L.text2, true);
  if (kind == KnobArc && label) {
    textC(c, fReg(), 11, cx, cy + r + 6, act ? col : c.L.text2, label);
    if (valueText) textC(c, fMono(), 10.5f, cx, cy + r + 22, c.L.text, display(k, val).c_str());
  }
  return changed;
}

void openKnobMenu(Ctx& c, int param) {
  c.u.menuParam = param;
  c.u.wantMenu = true;
}

void knobMenu(Ctx& c) {
  ImGui::PushID("chmenu");
  if (c.u.wantMenu) {
    ImGui::OpenPopup("##chknob");
    c.u.wantMenu = false;
  }
  const Look& L = c.L;
  ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::vec(L.menu));
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme::vec(theme::mix(L.menu, L.text, 0.1f)));
  ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 8);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(5, 5));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 2));
  ImGui::SetNextWindowSizeConstraints(ImVec2(214, 0), ImVec2(FLT_MAX, FLT_MAX));  // as wide as its longest row (a pattern's name can be in one)
  if (c.u.menuParam >= 0) ImGui::SetNextWindowPos(c.u.menuPos, ImGuiCond_Appearing);
  if (ImGui::BeginPopup("##chknob")) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    const int k = c.u.menuParam;
    const PluginInfo* in = findPlugin(kType);
    if (in && k >= 0 && k < PCount) {
      const ParamDesc& d = in->params[static_cast<size_t>(k)];
      const double val = c.v(k);
      const ImU32 hc = groupColour(L, k);
      // header: the knob's name and value on its own colour
      {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float w = std::max(204.0f, ImGui::GetContentRegionAvail().x);
        dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + 26), hc, 5);
        dl->AddText(fBold(), 12.5f, ImVec2(p0.x + 9, p0.y + 6), L.ink, d.name.c_str());
        const std::string vs = display(k, val);
        const float tw = fMono()->CalcTextSizeA(11, 1e9f, 0, vs.c_str()).x;
        dl->AddText(fMono(), 11, ImVec2(p0.x + w - 9 - tw, p0.y + 7), L.ink, vs.c_str());
        ImGui::Dummy(ImVec2(204, 30));  // (not w: the menu would never get narrower again)
      }
      if (ImGui::MenuItem(tr("Type a value..."), "Enter")) c.u.typeParam = k;
      if (ImGui::MenuItem(tr("Reset to default"), display(k, d.def).c_str(), false, !d.isDefault(val))) setParam(c, k, d.def);
      if (ImGui::MenuItem(tr("Copy value"))) gClipboard = d.toNormalized(val), gHasClip = true;
      if (ImGui::MenuItem(tr("Paste value"), nullptr, false, gHasClip)) setParam(c, k, d.fromNormalized(gClipboard));
      ImGui::Separator();
      const bool lk = locked(c.st.params, k);
      const bool rolls = diceScope(k) != 0;
      if (ImGui::MenuItem(tr("Lock from dice"), "L", lk, rolls)) {
        std::vector<float> p = c.st.params;
        setLocked(p, k, !lk);
        setState(c, p, lk ? tr("Unlock from dice") : tr("Lock from dice"));
      }
      if (ImGui::MenuItem(tr("Roll this knob only"), nullptr, false, rolls && !lk)) {
        const auto p = roll(c.st.params, 0, DiceShake, c.u.rollSeed++ * 2654435761u + static_cast<uint32_t>(k), -1, k);
        setState(c, p, tr("Roll this knob"));
      }
      ImGui::Separator();
      const bool linkable = d.kind == ParamKind::Continuous && std::find(linkTargets().begin(), linkTargets().end(), k) != linkTargets().end();
      if (ImGui::BeginMenu(tr("Link to"), linkable)) {
        static const char* srcN[] = {"", i18n::N_("Sway A"), i18n::N_("Sway B"), i18n::N_("Follower"), i18n::N_("Breaks")};
        for (int s = SrcSwayA; s < SrcCount; ++s) {
          int slot = -1, free = -1;
          for (int l = 0; l < kLinks; ++l) {
            const int src = static_cast<int>(std::lround(c.v(linkParam(l, LkSource))));
            if (src == s && static_cast<int>(std::lround(c.v(linkParam(l, LkTarget)))) == k) slot = l;
            if (src == SrcOff && free < 0) free = l;
          }
          if (ImGui::MenuItem(tr(srcN[s]), nullptr, slot >= 0, slot >= 0 || free >= 0)) {
            std::vector<float> p = c.st.params;
            if (slot >= 0) {
              p[static_cast<size_t>(linkParam(slot, LkSource))] = SrcOff;
              p[static_cast<size_t>(linkParam(slot, LkDepth))] = 0;
              setState(c, p, tr("Remove link"));
            } else {
              p[static_cast<size_t>(linkParam(free, LkSource))] = static_cast<float>(s);
              p[static_cast<size_t>(linkParam(free, LkTarget))] = static_cast<float>(k);
              p[static_cast<size_t>(linkParam(free, LkDepth))] = 0.5f;
              setState(c, p, tr("Link"));
            }
          }
        }
        ImGui::EndMenu();
      }
      if (k <= PMix) {
        ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::vec(L.menu));
        if (c.u.devDrives) ImGui::OpenPopup(tr("What it drives")), c.u.devDrives = false;  // screenshots
        if (ImGui::BeginMenu(tr("What it drives"))) {
          ImDrawList* dl = ImGui::GetWindowDrawList();
          const ImVec2 p0 = ImGui::GetCursorScreenPos();
          const float w = 236;
          dl->AddRectFilled(p0, ImVec2(p0.x + w - 10, p0.y + 26), L.tile[k], 5);
          const std::string head = std::string(in->params[static_cast<size_t>(k)].name) + " " + tr("drives");
          dl->AddText(fBold(), 12.5f, ImVec2(p0.x + 9, p0.y + 6), L.ink, head.c_str());
          ImGui::Dummy(ImVec2(w - 10, 30));
          double m0[8], m1[8];
          for (int i = 0; i < 8; ++i) m0[i] = m1[i] = c.v(i);
          m0[k] = 0, m1[k] = 1;
          for (const auto& row : macroRows()) {
            if (row.macro != k) continue;
            std::string range;
            if (row.kind == MkInner && row.param == PMix) {
              range = "0 to 100%";
            } else if (row.kind == MkInner) {
              char b[32];
              std::snprintf(b, sizeof b, "0 to %.0f ct", row.span);
              range = b;
            } else {
              range = display(row.param, applyMacros(row.param, c.v(row.param), m0)) + " " + tr("to") + " " +
                      display(row.param, applyMacros(row.param, c.v(row.param), m1));
            }
            const ImVec2 q = ImGui::GetCursorScreenPos();
            dl->AddText(fReg(), 11.5f, ImVec2(q.x + 8, q.y + 5), L.text2, tr(row.label));
            const float tw = fMono()->CalcTextSizeA(10.5f, 1e9f, 0, range.c_str()).x;
            dl->AddText(fMono(), 10.5f, ImVec2(q.x + w - 18 - tw, q.y + 6), L.text, range.c_str());
            ImGui::Dummy(ImVec2(w - 10, 24));
          }
          ImGui::EndMenu();
        }
        ImGui::PopStyleColor();
      }
      if (!c.a.singlePlugin) {  // (App::singlePlugin: the host automates and links it)
        ImGui::Separator();
        automationMenuItems(c.a, c.t.pid(k));
        ImGui::Separator();
        remoteLinkMenuItems(c.a, c.t.pid(k));
      }
    }
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  ImGui::PopID();
}

float segmented(Ctx& c, int k, float x, float y, float h, const char* const* labels, int count, float w) {
  const dusk::Palette D = dusk::colors();
  const int cur = static_cast<int>(std::lround(c.v(k)));
  constexpr float gap = 3;
  float widths[16] = {};
  float total = -gap;
  for (int i = 0; i < count && i < 16; ++i) widths[i] = textSize(c, fMono(), 10.5f, labels[i]).x + 16, total += widths[i] + gap;
  if (w > total) {
    const float extra = (w - total) / static_cast<float>(count);
    for (int i = 0; i < count; ++i) widths[i] += extra;
    total = w;
  }
  float cx = x;
  for (int i = 0; i < count && i < 16; ++i) {
    char id[16];
    std::snprintf(id, sizeof id, "##sg%d", i);
    bool hov = false;
    ImGui::PushID(k);
    if (hit(c, id, cx, y, widths[i], h, &hov) && i != cur) setParam(c, k, i);
    a11yName(c, a11y::Role::Radio, labels[i], paramName(k), i == cur ? a11y::state::Selected : 0);
    ImGui::PopID();
    const bool on = i == cur;
    face(c, cx, y, widths[i], h, on, hov, pink(c.L));
    textC(c, on ? fMonoBold() : fMono(), 10.5f, cx + widths[i] * 0.5f, y + (h - 13) * 0.5f, on ? pink(c.L) : hov ? D.text : D.textDim,
          labels[i]);
    cx += widths[i] + gap;
  }
  return total;
}

float ledToggle(Ctx& c, int k, float x, float y, const char* label) {
  {  // K-542 (user 2026-12-17): the name and an [Off | On] pair in Chater's pink, no LED dot; returns the width used
    const dusk::Canvas cv = canvas(c);
    const float w = textSize(c, fReg(), 11, label).x + 12 + dusk::onOffPairW(cv, 10.0f), h = 22;
    const bool on = c.v(k) >= 0.5;
    dusk::OnOffOpts o;
    o.accent = pink(c.L);
    ImGui::PushID(k);
    const int pick = dusk::onOffDraw(cv, "##led", x, y, w, h, label, on, o);
    ImGui::PopID();
    if (pick >= 0) setParam(c, k, pick == 1 ? 1.0 : 0.0);
    return w;
  }
  const Look& L = c.L;
  const dusk::Palette D = dusk::colors();
  const bool on = c.v(k) >= 0.5;
  const float w = textSize(c, fReg(), 11, label).x + 32, h = 22;
  bool hov = false;
  ImGui::PushID(k);
  if (hit(c, "##led", x, y, w, h, &hov)) setParam(c, k, on ? 0.0 : 1.0);
  a11yName(c, a11y::Role::Toggle, label, {}, on ? a11y::state::Pressed : 0);
  ImGui::PopID();
  face(c, x, y, w, h, on, hov, pink(L));
  const ImVec2 d = c.p(x + 11, y + h * 0.5f);
  if (on) {
    if (D.dark) c.dl->AddCircleFilled(d, c.s(6), theme::withAlpha(L.led, 0.25f), 16);
    c.dl->AddCircleFilled(d, c.s(3.2f), L.led, 16);
  } else {
    c.dl->AddCircleFilled(d, c.s(3.2f), D.fieldBg, 16);
    c.dl->AddCircle(d, c.s(3.2f), D.textFaint, 16, 1.0f);
  }
  text(c, on ? fBold() : fReg(), 11, ImVec2(x + 21, y + 4), on ? D.textHi : hov ? D.text : D.textDim, label);
  return w;
}

void dropdown(Ctx& c, int k, float x, float y, float w, float h, const char* label) {
  const Look& L = c.L;
  const dusk::Palette D = dusk::colors();
  const PluginInfo* in = findPlugin(kType);
  if (!in) return;
  const ParamDesc& d = in->params[static_cast<size_t>(k)];
  float bx = x;
  if (label) {
    text(c, fReg(), 11, ImVec2(x, y + (h - 14) * 0.5f), D.textDim, label);
    bx = x + textSize(c, fReg(), 11, label).x + 8;
  }
  const float bw = w - (bx - x);
  bool hov = false;
  ImGui::PushID(k);
  ImGui::PushID("dd");
  if (hit(c, "##dd", bx, y, bw, h, &hov)) ImGui::OpenPopup("##ddm");
  a11yName(c, a11y::Role::ComboBox, label ? std::string(label) : paramName(k), c.v(k) >= 0 && static_cast<size_t>(std::lround(c.v(k))) < d.choices.size() ? d.choices[static_cast<size_t>(std::lround(c.v(k)))] : "");
  rect(c, bx, y, bw, h, hov ? theme::mix(D.fieldBg, D.raisedTop, 0.25f) : D.fieldBg, 3);
  rectLine(c, bx, y, bw, h, hov ? theme::withAlpha(pink(L), 0.8f) : D.fieldBorder, 3);
  const int cur = static_cast<int>(std::lround(c.v(k)));
  const std::string cv = cur >= 0 && static_cast<size_t>(cur) < d.choices.size() ? d.choices[static_cast<size_t>(cur)] : "";
  c.dl->PushClipRect(c.p(bx, y), c.p(bx + bw - 18, y + h), true);
  text(c, fReg(), 11.5f, ImVec2(bx + 8, y + (h - 15) * 0.5f), D.text, cv.c_str());
  c.dl->PopClipRect();
  dusk::chevronDown(c.dl, c.p(bx + bw - 11, y + h * 0.5f), c.s(3.2f), D.textDim);
  ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::vec(L.menu));
  if (ImGui::BeginPopup("##ddm")) {
    for (size_t i = 0; i < d.choices.size(); ++i)
      if (ImGui::MenuItem(d.choices[i].c_str(), nullptr, static_cast<int>(i) == cur)) setParam(c, k, static_cast<double>(i));
    ImGui::EndPopup();
  }
  ImGui::PopStyleColor();
  ImGui::PopID();
  ImGui::PopID();
}

namespace {

// ---- text on the family canvas (design sizes as drawn, without the pages' kTextScale)
void cText(const dusk::Canvas& cv, ImFont* f, float pt, float x, float y, ImU32 col, const char* s) { cv.dl->AddText(f, cv.font(pt), cv.p(x, y), col, s); }
float cTextW(const dusk::Canvas& cv, ImFont* f, float pt, const char* s) { return f->CalcTextSizeA(cv.font(pt), 1e9f, 0, s).x / cv.s; }
void cTextR(const dusk::Canvas& cv, ImFont* f, float pt, float right, float y, ImU32 col, const char* s) { cText(cv, f, pt, right - cTextW(cv, f, pt, s), y, col, s); }
void cTextC(const dusk::Canvas& cv, ImFont* f, float pt, float x0, float y0, float x1, float y1, ImU32 col, const char* s) {
  theme::centreText(cv.dl, f, cv.font(pt), cv.p(x0, y0), cv.p(x1, y1), col, s);
}

void diceGlyph(Ctx& c, float x, float y, float sz, ImU32 col) {
  rectLine(c, x, y, sz, sz, col, 3, 1.6f);
  for (auto [dx, dy] : {std::pair<float, float>{0.32f, 0.32f}, {0.5f, 0.5f}, {0.68f, 0.68f}}) c.dl->AddCircleFilled(c.p(x + sz * dx, y + sz * dy), c.s(1.3f), col, 8);
}

// A top-bar button in the family face: centred label, or after an LED (`led`) or a colour key
// (`dot`); `count` >= 0 adds a small badge (Motion's links in use).
bool faceButton(Ctx& c, const dusk::Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on, ImU32 tn, ImU32 dot = 0,
                int count = -1, bool led = false) {
  if (led) {  // K-542 (user 2026-12-17): an [Off | On] pair beside the name, no LED dot (true: the caller flips the state)
    dusk::OnOffOpts o;
    o.accent = dot ? dot : tn;
    const int pick = dusk::onOffDraw(cv, id, x, y, w, h, label, on, o, [&](int side) {
      if (side < 0) gsf::live::autoItem(id);
    });
    (void)count;
    return pick >= 0;
  }
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  a11yName(c, a11y::Role::Toggle, label, count > 0 ? std::to_string(count) : std::string(), on ? a11y::state::Pressed : 0);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  face(c, x, y, w, h, on, hov, tn);
  float tx = x + 10;
  if (led) {
    const ImVec2 lc = cv.p(x + 11, y + h * 0.5f);
    if (on) {
      if (cv.c.dark) cv.dl->AddCircleFilled(lc, cv.d(6.0f), theme::withAlpha(dot, 0.25f), 14);
      cv.dl->AddCircleFilled(lc, cv.d(3.2f), dot, 14);
    } else {
      cv.dl->AddCircleFilled(lc, cv.d(3.2f), theme::withAlpha(dot, 0.35f), 14);
      cv.dl->AddCircle(lc, cv.d(3.2f), theme::withAlpha(dot, 0.8f), 14, 1.0f);
    }
    tx = x + 21;
  } else if (dot) {
    cv.dl->AddRectFilled(cv.p(x + 9, y + h * 0.5f - 3.5f), cv.p(x + 16, y + h * 0.5f + 3.5f), dot, cv.d(1.5f));
    tx = x + 22;
  }
  const float fs = 10.6f;
  ImFont* f = on ? fBold() : fReg();
  const float lw = cTextW(cv, f, fs, label);
  const float bw = count >= 0 ? 24.0f : 0.0f;
  if (!led && !dot) tx = x + (w - lw - bw) * 0.5f;
  const float ty = theme::textTop(f, cv.font(fs), p0.y, p1.y - p0.y);
  cv.dl->PushClipRect(p0, p1, true);
  cv.dl->AddText(f, cv.font(fs), ImVec2(cv.p(tx, 0).x, ty), on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, label);
  if (count >= 0) {
    char n[12];
    std::snprintf(n, sizeof n, "%d", count);
    const float bx = tx + lw + 6;
    cv.dl->AddRectFilled(cv.p(bx, y + h * 0.5f - 8), cv.p(bx + 18, y + h * 0.5f + 8), cv.c.fieldBg, cv.d(3.0f));
    cTextC(cv, fMono(), 9.4f, bx, y + h * 0.5f - 8, bx + 18, y + h * 0.5f + 8, count > 0 ? tn : cv.c.textFaint, n);
  }
  cv.dl->PopClipRect();
  return clicked;
}

// A field that opens a menu or steps on: colour key, label left, value right, chevron. The value
// keeps its room; the label is cut with an ellipsis (or left out) when the two would meet.
bool fieldButton(Ctx& c, const dusk::Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, const char* value, ImU32 dot) {
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  a11yName(c, a11y::Role::ComboBox, label, value ? value : "");
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : cv.c.fieldBg, cv.d(3.0f));
  cv.dl->AddRect(p0, p1, hov ? theme::withAlpha(dot, 0.8f) : cv.c.fieldBorder, cv.d(3.0f), 0, 1.0f);
  cv.dl->AddRectFilled(cv.p(x + 9, y + h * 0.5f - 3.5f), cv.p(x + 16, y + h * 0.5f + 3.5f), dot, cv.d(1.5f));
  // label and value in one font and size (the read-outs' 9.4), on one baseline
  const float fs = 9.4f;
  const float ty = theme::textTop(fReg(), cv.font(fs), p0.y, p1.y - p0.y - cv.d(2.0f)), ly = ty;
  const float vw = cTextW(cv, fReg(), fs, value);
  const float vx = x + w - 22 - vw;
  cv.dl->PushClipRect(p0, p1, true);
  if (vx - (x + 22) > 24)
    theme::textEllipsis(cv.dl, fReg(), cv.font(fs), ImVec2(cv.p(x + 22, 0).x, ly), cv.d(vx - 8 - (x + 22)), cv.c.textDim, label);
  cv.dl->AddText(fReg(), cv.font(fs), ImVec2(cv.p(vx, 0).x, ty), cv.c.text, value);
  cv.dl->PopClipRect();
  dusk::chevronDown(cv.dl, cv.p(x + w - 11, y + h * 0.5f), cv.d(3.2f), cv.c.textDim);
  return clicked;
}

// ------------------------------------------------------------------ the top bar

// Form rows: the top bar 14 .. 50, the tape from 58, the macro cards 242 .. 494, the break odds
// and Quick 502 .. 666 (a page: the compact row 188 .. 304 and the drawer from 314). 14 px
// outside, 8 px between cards; the cards share the eight macro columns' edges (127 wide, 8 apart).
constexpr float kBarY = 14, kBarH = 36, kTapeY = 58;

// B2: the bar's preset group (the preset box, Presets, Roll: kPresetGroupW from x0) and Chater's own
// switches (Motion, Settings, the output knob, level and meter: kSwitchesW from x0). The plugin header
// draws them on its row; the bar (an editor drawn alone) draws them at their places.
constexpr float kPresetGroupW = 414, kSwitchesW = 300;
void presetGroup(Ctx& c, float x0) {
  const Look& L = c.L;
  const dusk::Canvas cv = canvas(c);
  const ImU32 pk = pink(L);
  const float py = kBarY + 5, ph = 26;
  // preset box: < name [bank] >
  const float px = x0, pw = 250;
  const PluginInfo* in = findPlugin(kType);
  const int np = in ? static_cast<int>(in->presets.size()) : 1;
  bool hl = false, hr = false, hm = false;
  c.dl->AddRectFilled(cv.p(px, py), cv.p(px + pw, py + ph), cv.c.fieldBg, cv.d(3.0f));
  gl::audit::track(cv.p(px, py), cv.p(px + pw, py + ph));  // K-544: <, the name and > are one box (crowd::joined)
  const bool pprevHit = hit(c, "##pprev", px, py, 24, ph, &hl); gsf::live::item("previousPreset"); a11yName(c, a11y::Role::Button, tr("Previous preset")); if (pprevHit) loadFactory(c, (c.u.lastPreset - 1 + np) % np);
  const bool pnextHit = hit(c, "##pnext", px + pw - 24, py, 24, ph, &hr); gsf::live::item("nextPreset"); a11yName(c, a11y::Role::Button, tr("Next preset")); if (pnextHit) loadFactory(c, (c.u.lastPreset + 1) % np);
  const bool pnameHit = hit(c, "##pname", px + 24, py, pw - 48, ph, &hm); gsf::live::item("presetName"); a11yName(c, a11y::Role::Button, tr("Preset"), c.u.presetName); if (pnameHit) c.u.presets = !c.u.presets, c.u.settings = c.u.dice = false;
  c.dl->AddRect(cv.p(px, py), cv.p(px + pw, py + ph), hm ? theme::withAlpha(pk, 0.8f) : cv.c.fieldBorder, cv.d(3.0f), 0, 1.0f);
  ::gl::ui::drawIconFit(c.dl, ::gl::ui::Icon::ChevronLeft, cv.p(px + 9, py + 8), cv.p(px + 15, py + ph - 8), hl ? cv.c.textHi : cv.c.textDim);
  ::gl::ui::drawIconFit(c.dl, ::gl::ui::Icon::Chevron, cv.p(px + pw - 15, py + 8), cv.p(px + pw - 9, py + ph - 8), hr ? cv.c.textHi : cv.c.textDim);
  float nameRight = px + pw - 30;
  int bank = -1;
  if (c.u.lastPreset >= 0 && static_cast<size_t>(c.u.lastPreset) < presetMeta().size()) bank = presetMeta()[static_cast<size_t>(c.u.lastPreset)].bank;
  if (bank >= 0) {
    std::string bn = tr(bankName(bank));
    bn = i18n::upper(bn);
    const float bw = cTextW(cv, fMonoBold(), 8.8f, bn.c_str()) + 12;
    const ImU32 bt = cv.c.textDim;
    const float bx = px + pw - 28 - bw;
    gl::ui::face::plate(c.dl, cv.p(bx, py + 5), cv.p(bx + bw, py + ph - 5), cv.d(3.0f));  // K-536: read-only, no lit rim
    cTextC(cv, fMonoBold(), 8.8f, bx, py + 5, bx + bw, py + ph - 5, dusk::plateInk(cv, bt), bn.c_str());
    nameRight = bx - 6;
  }
  c.dl->PushClipRect(cv.p(px + 24, py), cv.p(nameRight, py + ph), true);
  c.dl->AddText(fBold(), cv.font(11.2f), ImVec2(cv.p(px + 26, 0).x, theme::textTop(fBold(), cv.font(11.2f), cv.p(0, py).y, cv.d(ph))), cv.c.textHi,
                c.u.presetName.c_str());
  c.dl->PopClipRect();
  // Presets, Roll
  const bool presetsHit = faceButton(c, cv, "##presets", x0 + 256, py, 76, ph, tr("Presets"), c.u.presets, pk); gsf::live::item("presets"); if (presetsHit) c.u.presets = !c.u.presets, c.u.settings = c.u.dice = false;
  {
    bool hov = false;
    const bool on = c.u.dice;
    const bool rollHit = hit(c, "##roll", x0 + 338, py, 76, ph, &hov); gsf::live::item("randomizer"); a11yName(c, a11y::Role::Toggle, tr("Roll"), {}, on ? a11y::state::Pressed : 0); if (rollHit) c.u.dice = !c.u.dice, c.u.settings = c.u.presets = false;
    face(c, x0 + 338, py, 76, ph, on, hov, pk);
    diceGlyph(c, x0 + 350, py + 6.5f, 13, on ? pk : cv.c.text);
    const float fs = 10.6f;
    c.dl->AddText(on ? fBold() : fReg(), cv.font(fs), ImVec2(cv.p(x0 + 370, 0).x, theme::textTop(fReg(), cv.font(fs), cv.p(0, py).y, cv.d(ph))),
                  on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, tr("Roll"));
  }
}

void ownSwitches(Ctx& c, float x0) {
  const Look& L = c.L;
  const dusk::Canvas cv = canvas(c);
  const ImU32 pk = pink(L);
  const float py = kBarY + 5, ph = 26;
  const float dx = x0 - 788;  // (the bar's places: Motion at 788)
  // Motion (with the count of links in use), Settings
  int links = 0;
  for (int l = 0; l < kLinks; ++l) links += static_cast<int>(std::lround(c.v(linkParam(l, LkSource)))) != SrcOff;
  {
    const bool on = c.u.page == PgMotion && !c.u.presets;
    if (faceButton(c, cv, "##motion", dx + 788, py, 96, ph, tr("Motion"), on, pk, 0, links)) c.u.page = on ? PgMain : PgMotion, c.u.presets = c.u.settings = c.u.dice = false;
  }
  if (faceButton(c, cv, "##settings", dx + 890, py, 80, ph, tr("Settings"), c.u.settings, pk)) c.u.settings = !c.u.settings, c.u.dice = c.u.presets = false;
  // Output knob, level and meter
  knob(c, POutput, dx + 990, py + ph * 0.5f, 12, pk, KnobTile);
  {  // the level on the badge's baseline (both mono 9.4 in the same 16 px band)
    const float fs = cv.font(9.4f);
    c.dl->AddText(fMono(), fs, ImVec2(cv.p(dx + 1008, 0).x, theme::textTop(fMono(), fs, cv.p(0, py + ph * 0.5f - 8).y, cv.d(16))), cv.c.textDim,
                  display(POutput, c.v(POutput)).c_str());
  }
  {
    const float lv = c.hasLive ? std::max(c.live.outL, c.live.outR) : 0.0f;
    const float db = 20 * std::log10(std::max(1e-5f, lv));
    colourlog::keep(cv.p(dx + 1051, py), cv.p(dx + 1081, py + ph), "meter");
    for (int i = 0; i < 5; ++i) {
      const float h = 6 + i * 3.6f;
      const float on = std::clamp((db + 48 - i * 9) / 9.0f, 0.0f, 1.0f);
      const ImU32 col = i == 4 && db > -3 ? cv.c.danger : i >= 3 ? cv.c.meterMid : cv.c.meterLow;
      c.dl->AddRectFilled(cv.p(dx + 1052 + i * 6, py + ph - 3 - h), cv.p(dx + 1056 + i * 6, py + ph - 3), theme::mix(cv.c.fieldBg, col, 0.25f + 0.75f * on), cv.d(1.0f));
    }
  }
}

void topBar(Ctx& c) {
  const dusk::Canvas cv = canvas(c);
  dusk::card(cv, 14, kBarY, 1072, kBarH);
  pui::wordmarkAt(c.dl, kType, cv.p(24, kBarY + 7), cv.d(22), cv.c.textHi);
  presetGroup(c, 124);
  ownSwitches(c, 788);
}

// ------------------------------------------------------------------ the glitch tape

double laneChance(Ctx& c, int beatIdx) {
  const int mode = static_cast<int>(std::lround(c.v(PTrigMode)));
  if (mode == TrigHits) return 0;
  const double dens = std::clamp(c.eff(PDensity), 0.0, 1.0);
  if (dens <= 0) return 0;
  const double grid = gridBeats(static_cast<int>(std::lround(c.v(PGrid))));
  const double barBeats = c.hasLive ? c.live.barBeats : 4.0;
  double none = 1;
  const int lean = static_cast<int>(std::lround(c.v(PLean)));
  for (double b = beatIdx; b < beatIdx + 1 - 1e-9; b += grid) {
    const double inBar = std::fmod(b, barBeats);
    const bool onBeat = std::fabs(inBar - std::round(inBar)) < 1e-6;
    double ch = dens;
    if (lean == LeanDown) ch *= onBeat ? 1.6 : 0.5;
    else if (lean == LeanOff) ch *= onBeat ? 0.25 : 1.6;
    else if (lean == LeanBarEnd) ch *= 0.25 + 2.0 * (inBar / barBeats) * (inBar / barBeats);
    none *= 1 - std::min(1.0, ch);
  }
  if (grid > 1) none = 1 - (1 - none) / grid;  // a step longer than a beat
  return 1 - none;
}

// The tape card: a well with the captured audio of the last four bars (every break marked where it
// fired, its soft edges and washed tail), the playhead and the BPM / bar chips; under it the lane,
// one cell per beat, read-only: the grid's chance and the breaks that fired.
void tape(Ctx& c, bool compact) {
  const Look& L = c.L;
  const dusk::Canvas cv = canvas(c);
  const ImU32 pk = pink(L);
  const float x0 = 14, y0 = kTapeY, w = 1072, h = compact ? 180 - kTapeY : 234 - kTapeY;
  const float lh = compact ? 40 : 54;
  dusk::card(cv, x0, y0, w, h);
  dusk::well(cv, x0 + 8, y0 + 8, w - 16, h - 16 - lh - 6);
  const float wx = x0 + 16, ww = w - 32, wy = y0 + 10, wh = h - 16 - lh - 10;
  const double barBeats = c.hasLive ? std::max(0.25, c.live.barBeats) : 4.0;
  const double win = 4 * barBeats;
  const double rel = c.hasLive ? c.live.beat - c.live.barOrigin : 0.0;
  double inWin = std::fmod(rel, win);
  if (inWin < 0) inWin += win;
  // bar lines and numbers
  for (int b = 0; b < 4; ++b) {
    const float bx = wx + ww * static_cast<float>(b / 4.0);
    if (b > 0) c.dl->AddLine(cv.p(bx, wy + 2), cv.p(bx, wy + wh), cv.c.gridSub, 1.0f);
    if (!compact) {
      char n[8];
      std::snprintf(n, sizeof n, "%d", b + 1);
      cTextC(cv, fMono(), 9.4f, bx + 1, wy + 1, bx + 13, wy + 16, cv.c.textFaint, n);  // on one line with the tempo and bar tags
    }
  }
  // break regions (the live events of this pass)
  const float top = wy + (compact ? 4 : 19), bot = wy + wh - 4;  // under the tempo and bar tags: they hid the last bar's breaks
  const double now = c.hasLive ? c.live.beat : 0.0;
  struct Name { float x; ImU32 col; std::string s; };
  std::vector<Name> names;  // drawn over the waveform, not under it
  if (c.hasLive)
    for (const FiredBreak& e : c.live.events) {
      if (!e.seq || e.type <= BrNone || e.beat > now + 1e-6 || now - e.beat >= win - 1e-6) continue;
      double s = std::fmod(e.beat - c.live.barOrigin, win);
      if (s < 0) s += win;
      const float rx0 = wx + ww * static_cast<float>(s / win);
      const float rx1 = std::min(wx + ww, wx + ww * static_cast<float>((s + std::min(e.beats, now - e.beat + 1e-9)) / win));
      if (rx1 <= rx0 + 0.5f) continue;
      const ImU32 col = breakColour(L, e.type);
      // soft edges fade the region in and out; a washed break leaves a tail into the space
      const float soft = static_cast<float>(c.eff(PSoftness)), wash = static_cast<float>(c.eff(PWash));
      const float ew = std::min((rx1 - rx0) * 0.45f, (rx1 - rx0) * 0.3f * soft);
      const ImU32 fill = theme::withAlpha(col, 0.16f), clear = theme::withAlpha(col, 0.0f);
      if (ew > 1) {
        c.dl->AddRectFilledMultiColor(cv.p(rx0, top), cv.p(rx0 + ew, bot), clear, fill, fill, clear);
        c.dl->AddRectFilled(cv.p(rx0 + ew, top), cv.p(rx1 - ew, bot), fill);
        c.dl->AddRectFilledMultiColor(cv.p(rx1 - ew, top), cv.p(rx1, bot), fill, clear, clear, fill);
      } else {
        c.dl->AddRectFilled(cv.p(rx0, top), cv.p(rx1, bot), fill, cv.d(2.0f));
      }
      const double ended = e.beat + e.beats;
      if (wash > 0.02f && ended < now) {
        const float tx1 = std::min({wx + ww, rx1 + (rx1 - rx0) * 1.2f * wash, wx + ww * static_cast<float>(inWin / win)});
        if (tx1 > rx1 + 1)
          c.dl->AddRectFilledMultiColor(cv.p(rx1, top + (bot - top) * 0.35f), cv.p(tx1, bot), theme::withAlpha(pink(L), 0.14f * wash + 0.04f), clear, clear,
                                        theme::withAlpha(pink(L), 0.14f * wash + 0.04f));
      }
      c.dl->AddRectFilled(cv.p(rx0 + ew * 0.5f, top), cv.p(rx1 - ew * 0.5f, top + 2), col);
      if (!compact && rx1 - rx0 > 26) {
        // The region grows while the break plays: its label shows once it fits whole (the count
        // dropped first), never cut off at the region's edge.
        char lab[40];
        if (e.type == BrRepeat && e.repeats > 1) std::snprintf(lab, sizeof lab, "%s x%d", breakName(e.type), e.repeats);
        else std::snprintf(lab, sizeof lab, "%s", breakName(e.type));
        const float room = rx1 - rx0 - 8;
        if (cTextW(cv, fBold(), 9.2f, lab) > room) std::snprintf(lab, sizeof lab, "%s", breakName(e.type));
        if (cTextW(cv, fBold(), 9.2f, lab) <= room) names.push_back({rx0 + 4, col, lab});
      }
    }
  // the waveform: one column per slice of the four bars
  const float cy = (top + 2 + bot) * 0.5f, half = (bot - top - 6) * 0.5f;
  const float colW = ww / kTapeCols;
  for (int i = 0; i < kTapeCols; ++i) {
    const float pkv = c.hasLive ? std::min(1.0f, std::sqrt(c.live.peak[i]) * 1.1f) : 0.0f;
    const float hh = std::max(0.6f, pkv * half);
    const int ty = c.hasLive ? c.live.type[i] : 0;
    const float xx = wx + i * colW + colW * 0.5f;
    c.dl->AddLine(cv.p(xx, cy - hh), cv.p(xx, cy + hh), ty ? breakColour(L, ty) : theme::withAlpha(cv.c.textDim, 0.75f), std::max(1.0f, cv.d(colW * 0.62f)));
  }
  if (c.hasLive) {
    const float px = wx + ww * static_cast<float>(inWin / win);
    c.dl->AddLine(cv.p(px, top - 4), cv.p(px, bot), pk, cv.d(1.5f));
  }
  for (const Name& n : names) {
    ImGui::PushFont(fBold(), cv.font(9.2f));
    dusk::plotLabel(c.dl, cv.p(n.x, top + 4), n.col, n.s.c_str());
    ImGui::PopFont();
  }
  // chips: tempo and bar
  if (!compact) {
    char t1[24], t2[24];
    std::snprintf(t1, sizeof t1, "%.0f BPM", c.hasLive ? c.live.tempo : 120.0);
    std::snprintf(t2, sizeof t2, "%s %d", tr("Bar"), c.hasLive ? static_cast<int>(std::floor(inWin / barBeats)) + 1 : 1);
    const float w2 = cTextW(cv, fMono(), 9.4f, t2) + 14, w1 = cTextW(cv, fMono(), 9.4f, t1) + 14;
    const float r = wx + ww;
    auto chip = [&](float cx, float cw, const char* s) {
      c.dl->AddRectFilled(cv.p(cx, wy + 1), cv.p(cx + cw, wy + 16), cv.c.fieldBg, cv.d(3.0f));
      c.dl->AddRect(cv.p(cx, wy + 1), cv.p(cx + cw, wy + 16), cv.c.fieldBorder, cv.d(3.0f), 0, 1.0f);
      cTextC(cv, fMono(), 9.4f, cx, wy + 1, cx + cw, wy + 16, cv.c.textDim, s);
    };
    chip(r - w2, w2, t2);
    chip(r - w2 - 6 - w1, w1, t1);
  }
  // the lane
  const float lx = x0 + 8, lw = w - 16, ly = y0 + h - 8 - lh;
  const float gap = 4, cw = (lw - 15 * gap) / 16.0f;
  const int nowBeat = static_cast<int>(std::floor(inWin));
  for (int b = 0; b < 16; ++b) {
    const float cx = lx + b * (cw + gap);
    c.dl->AddRectFilled(cv.p(cx, ly), cv.p(cx + cw, ly + lh), cv.c.fieldBg, cv.d(3.0f));
    c.dl->AddRect(cv.p(cx, ly), cv.p(cx + cw, ly + lh), b % 4 == 0 ? cv.c.gridLine : cv.c.fieldBorder, cv.d(3.0f), 0, 1.0f);
    int fired = BrNone;
    if (c.hasLive)
      for (const FiredBreak& e : c.live.events) {
        if (!e.seq || e.type <= BrNone || e.beat > now + 1e-6 || now - e.beat >= win - 1e-6) continue;
        double s = std::fmod(e.beat - c.live.barOrigin, win);
        if (s < 0) s += win;
        if (static_cast<int>(std::floor(s + 1e-6)) == b) fired = e.type;
      }
    const double chance = laneChance(c, b);
    const float fillH = static_cast<float>(fired ? std::max(chance, 0.35) : chance) * (lh - 2);
    if (fillH > 0.5f) {
      const ImU32 col = fired ? breakColour(L, fired) : pk;
      const float a0 = fired ? 0.30f : 0.10f, a1 = fired ? 0.70f : 0.28f;
      c.dl->AddRectFilledMultiColor(cv.p(cx + 1, ly + lh - 1 - fillH), cv.p(cx + cw - 1, ly + lh - 1), theme::withAlpha(col, a0), theme::withAlpha(col, a0),
                                    theme::withAlpha(col, a1), theme::withAlpha(col, a1));
    }
    if (!compact && chance > 0.005) {
      char n[8];
      std::snprintf(n, sizeof n, "%d", static_cast<int>(std::lround(chance * 100)));
      cTextC(cv, fMono(), 9.0f, cx, ly + 3, cx + cw, ly + 15, cv.c.textDim, n);
    }
    // the break that fired here (its initial), or "?" where one may fire
    char mark[8] = {};
    if (fired) {
      const char* nm = breakName(fired);
      int n = 1;
      while (nm[n] && (static_cast<unsigned char>(nm[n]) & 0xC0) == 0x80) ++n;  // one UTF-8 letter
      std::memcpy(mark, nm, static_cast<size_t>(std::min(n, 4)));
    } else if (chance > 0.005) {
      mark[0] = '?';
    }
    if (mark[0]) cTextC(cv, fBold(), 9.6f, cx, ly + lh - 18, cx + cw, ly + lh - 4, fired ? cv.c.textHi : cv.c.textDim, mark);
    if (c.hasLive && b == nowBeat) c.dl->AddRect(cv.p(cx - 1, ly - 1), cv.p(cx + cw + 1, ly + lh + 1), pk, cv.d(3.0f), 0, cv.d(1.5f));
  }
}

// ------------------------------------------------------------------ the macro cards

const char* tileText(int i) {
  static const char* d[8] = {i18n::N_("Soft grains, shimmer, fairy twinkle"), i18n::N_("Damp, warmth, softer breaks"),
                             i18n::N_("Wow, flutter, worn tape, ensemble"),    i18n::N_("Slow reverses, tape sighs, pitch dips"),
                             i18n::N_("Crystal ring, halo lift, twinkle"),     i18n::N_("Sharp cuts, jumps, bits and rate"),
                             i18n::N_("Long hall, shimmer, echoes"),           i18n::N_("Dry, wet and duck")};
  return tr(d[std::clamp(i, 0, 7)]);
}

const char* macroName(int i) {
  const PluginInfo* in = findPlugin(kType);
  return in ? tr(in->params[static_cast<size_t>(i)].name.c_str()) : "";
}

// A macro's card: the family card with the macro's colour as its top edge and a faint wash; quiet
// diagonal stripes in its colour when the last roll moved it.
void macroCard(Ctx& c, const dusk::Canvas& cv, int i, float x, float y, float w, float h) {
  macroBox(c, i, x - 2, y - 2, w + 4, h + 4);  // the card, its knob, number and lock
  dusk::card(cv, x, y, w, h);
  const ImU32 tc = tone(c.L, i);
  c.dl->AddRectFilledMultiColor(cv.p(x + 1, y + 1), cv.p(x + w - 1, y + h * 0.55f), theme::withAlpha(tc, cv.c.dark ? 0.10f : 0.08f),
                                theme::withAlpha(tc, cv.c.dark ? 0.10f : 0.08f), theme::withAlpha(tc, 0.0f), theme::withAlpha(tc, 0.0f));
  dusk::cardStripe(cv, x, y, w, tc);
  if (c.u.dice && (c.u.rolledMask >> i & 1u)) {
    c.dl->PushClipRect(cv.p(x, y), cv.p(x + w, y + h), true);
    const ImU32 col = theme::withAlpha(tc, 0.10f);
    for (float s = -h; s < w + h; s += 18) c.dl->AddQuadFilled(cv.p(x + s, y), cv.p(x + s + 8, y), cv.p(x + s + 8 - h, y + h), cv.p(x + s - h, y + h), col);
    c.dl->PopClipRect();
  }
}

// The macro's lock (lit in its colour when locked) and the chevron that opens its page.
void lockButton(Ctx& c, const dusk::Canvas& cv, int i, float x, float y, float s) {
  const bool lk = locked(c.st.params, i);
  bool lh = false;
  ImGui::PushID(i + 600);
  const bool lockHit = hit(c, "##lock", x, y, s, s, &lh); gsf::live::item(("locks/lock[#param:" + std::to_string(i) + "]").c_str());
  a11yName(c, a11y::Role::Toggle, std::string(tr("Lock from dice")) + ": " + macroName(i), {}, lk ? a11y::state::Pressed : 0);
  if (lockHit) {
    std::vector<float> p = c.st.params;
    setLocked(p, i, !lk);
    setState(c, p, lk ? tr("Unlock from dice") : tr("Lock from dice"));
  }
  ImGui::PopID();
  face(c, x, y, s, s, lk, lh, tone(c.L, i));
  padlock(c, cv.p(x + s * 0.5f, y + s * 0.5f - (lk ? 1.0f : 0.0f)), cv.d(s * 0.44f), lk ? tone(c.L, i) : lh ? cv.c.text : cv.c.textFaint, lk);
  if (lh) c.a.setHint(lk ? tr("Locked: the dice leave this macro alone (click to unlock)") : tr("Lock this macro from the dice"));
}

void openButton(Ctx& c, const dusk::Canvas& cv, int i, float x, float y, float s) {
  bool oh = false;
  ImGui::PushID(i + 700);
  const bool openHit = hit(c, "##open", x, y, s, s, &oh); gsf::live::item(("open[#param:" + std::to_string(i) + "]").c_str()); a11yName(c, a11y::Role::Button, std::string(tr("Open page")) + ": " + macroName(i)); if (openHit) c.u.page = tilePage(i), c.u.openTile = i;  // GSF: keyed like locks/lock[#param:i]
  ImGui::PopID();
  face(c, x, y, s, s, false, oh, tone(c.L, i));
  dusk::chevronDown(c.dl, cv.p(x + s * 0.5f, y + s * 0.5f), cv.d(3.4f), oh ? tone(c.L, i) : cv.c.textDim);
  if (oh) c.a.setHint(tr("Open this macro's page"));
}

constexpr float kTileW = 127, kTileGap = 8;
float tileX(int i) { return 14 + static_cast<float>(i) * (kTileW + kTileGap); }

// Main page: eight tall cards (name and lock, the value in the macro's colour, the knob, what it
// does, the chevron to its page).
void tiles(Ctx& c) {
  const dusk::Canvas cv = canvas(c);
  const float y = 242, h = 252, w = kTileW;
  for (int i = 0; i < 8; ++i) {
    const float x = tileX(i);
    ImGui::PushID(i);
    macroCard(c, cv, i, x, y, w, h);
    cText(cv, fBold(), 13.0f, x + 12, y + 14, cv.c.textHi, macroName(i));
    lockButton(c, cv, i, x + w - 32, y + 11, 22);
    char val[8];
    std::snprintf(val, sizeof val, "%d", static_cast<int>(std::lround(c.v(i) * 100)));
    cText(cv, fMonoBold(), 24.0f, x + 12, y + 34, tone(c.L, i), val);
    knob(c, i, x + w * 0.5f, y + 68 + 44, 44, tone(c.L, i), KnobTile);
    {
      const char* d = tileText(i);
      const float fs = cv.font(10.4f);
      const ImVec2 dp = cv.p(x + 12, y + 172);
      c.dl->AddText(fReg(), fs, ImVec2(std::round(dp.x), std::round(dp.y)), cv.c.textDim, d, nullptr, cv.d(w - 24));
    }
    openButton(c, cv, i, x + w - 32, y + h - 32, 22);
    ImGui::PopID();
  }
}

// A page is open: the eight macros as a compact row (name, value, knob); a click on a card's left
// part opens its page or closes it again. The open one is outlined in its colour.
void compactTiles(Ctx& c) {
  const dusk::Canvas cv = canvas(c);
  const int open = shownTile(c.u);
  const float y = 188, h = 116, w = kTileW;
  for (int i = 0; i < 8; ++i) {
    const float x = tileX(i);
    const bool pick = open == i;
    ImGui::PushID(i);
    macroCard(c, cv, i, x, y, w, h);
    // the chosen one's frame, on the card's edge: its top and the card's coloured edge are one line (it stood 3 px outside)
    if (pick) c.dl->AddRect(cv.p(x + 1, y + 1), cv.p(x + w - 1, y + h - 1), tone(c.L, i), cv.d(4.0f), 0, cv.d(2.0f));
    bool hov = false;
    if (hit(c, "##tile", x, y, 66, h, &hov)) c.u.page = pick ? PgMain : tilePage(i), c.u.openTile = pick ? -1 : i;
    a11yName(c, a11y::Role::Button, std::string(tr("Open page")) + ": " + macroName(i), {}, pick ? a11y::state::Expanded : 0);
    cText(cv, fBold(), 12.0f, x + 10, y + 12, pick || hov ? cv.c.textHi : cv.c.text, macroName(i));
    char val[8];
    std::snprintf(val, sizeof val, "%d", static_cast<int>(std::lround(c.v(i) * 100)));
    cText(cv, fMonoBold(), 15.0f, x + 10, y + 30, tone(c.L, i), val);
    knob(c, i, x + w - 34, y + (h - 48) * 0.5f + 2 + 24, 24, tone(c.L, i), KnobTile);
    ImGui::PopID();
  }
}

// ------------------------------------------------------------------ main page: break odds and quick

void cardHead(const dusk::Canvas& cv, float x, float y, const char* title, const char* sub) {
  cText(cv, fBold(), 11.5f, x, y, cv.c.textHi, title);
  if (sub && *sub) cText(cv, fReg(), 10.0f, x + cTextW(cv, fBold(), 11.5f, title) + 8, y + 1.5f, cv.c.textFaint, sub);
}

void quick(Ctx& c) {
  const Look& L = c.L;
  const dusk::Canvas cv = canvas(c);
  const PluginInfo* in = findPlugin(kType);
  // Break odds over the first five macro columns: six bars in the break colours, dragged up and down
  const float by = 502, bh = 164;
  const float ox = tileX(0), ow = tileX(4) + kTileW - ox;
  dusk::card(cv, ox, by, ow, bh);
  cardHead(cv, ox + 14, by + 12, tr("Break odds"), tr("which break fires when one does"));
  {
    const float x = ox + 14, y = by + 40, w = ow - 28, h = bh - 50, gap = 10;
    for (int i = 0; i < 6; ++i) {
      const int k = POddRepeat + i;
      const ImU32 col = pink(L);
      double val = c.v(k);
      const float f = static_cast<float>(std::clamp(val / 100.0, 0.0, 1.0));
      char n[12];
      std::snprintf(n, sizeof n, "%d", static_cast<int>(std::lround(val)));
      ImGui::PushID(k);
      const float cw = (w - gap * 5) / 6.0f, cx = x + i * (cw + gap), barH = h - 20;
      c.dl->AddRectFilled(cv.p(cx, y), cv.p(cx + cw, y + barH), cv.c.fieldBg, cv.d(4.0f));
      c.dl->AddRect(cv.p(cx, y), cv.p(cx + cw, y + barH), cv.c.fieldBorder, cv.d(4.0f), 0, 1.0f);
      const float fh = (barH - 2) * f;
      if (fh > 0.5f) {
        c.dl->AddRectFilledMultiColor(cv.p(cx + 1, y + barH - 1 - fh), cv.p(cx + cw - 1, y + barH - 1), theme::withAlpha(col, cv.c.dark ? 0.55f : 0.45f),
                                      theme::withAlpha(col, cv.c.dark ? 0.55f : 0.45f), theme::withAlpha(col, cv.c.dark ? 0.30f : 0.22f),
                                      theme::withAlpha(col, cv.c.dark ? 0.30f : 0.22f));
        c.dl->AddRectFilled(cv.p(cx + 1, y + barH - 1 - fh), cv.p(cx + cw - 1, y + barH + 1 - fh), col);
      }
      cText(cv, fReg(), 10.4f, cx, y + barH + 5, cv.c.text, breakName(i + 1));
      cTextR(cv, fMono(), 9.8f, cx + cw, y + barH + 6, cv.c.textDim, n);
      if (!gBlock && in) {
        ImGui::SetCursorScreenPos(cv.p(cx, y));
        ImGui::InvisibleButton("##odds", cv.sz(cw, barH));
        pui::dragParamTrack(c.a, c.t.pid(k), in->params[static_cast<size_t>(k)], val, cv.p(0, y).y, cv.d(barH), false);
        if (ImGui::IsItemHovered()) c.a.setHint(keycaps::fill(i18n::N_("%s odds: %s   (drag)"), {std::string(breakName(i + 1)), n}));
      }
      ImGui::PopID();
    }
  }
  // Quick over the last three: Hold, Freeze, Breaks on hits, Scale (menu, with Root), Lean (steps
  // on) and Density, as a 2 x 3 grid of equal cells
  const float qx = tileX(5), qw = tileX(7) + kTileW - qx;
  dusk::card(cv, qx, by, qw, bh);
  {
    const int mode = static_cast<int>(std::lround(c.v(PTrigMode)));
    const std::string sub = mode == TrigHits ? std::string(tr("breaks fire on the input's hits"))
                                             : std::string(tr("grid")) + " " + display(PGrid, c.v(PGrid)) + ", " + tr("density") + " " +
                                                   display(PDensity, c.eff(PDensity));
    cardHead(cv, qx + 14, by + 12, tr("Quick"), sub.c_str());
  }
  const float x = qx + 14, y = by + 40, w = qw - 28, h = bh - 50;
  const float gap = 6, cw = (w - gap) / 2, ch = (h - gap * 2) / 3;
  auto cell = [&](int i, float& cx, float& cy) { cx = x + static_cast<float>(i % 2) * (cw + gap), cy = y + static_cast<float>(i / 2) * (ch + gap); };
  float cx, cy;
  const dusk::OnOffBlock column(x, cw, {"Hold capture", "Breaks on hits"});  // K-545: one pair width down the column
  cell(0, cx, cy);
  const bool holdHit = faceButton(c, cv, "##hold", cx, cy, cw, ch, tr("Hold capture"), c.v(PHold) >= 0.5, pink(L), pink(L), -1, true); pui::nameParamItem(c.t.pid(PHold)); if (holdHit) setParam(c, PHold, c.v(PHold) >= 0.5 ? 0.0 : 1.0);
  cell(1, cx, cy);
  const bool freezeHit = faceButton(c, cv, "##freeze", cx, cy, cw, ch, tr("Freeze space"), c.v(PRmFreeze) >= 0.5, pink(L), pink(L), -1, true); pui::nameParamItem(c.t.pid(PRmFreeze)); if (freezeHit)
    setParam(c, PRmFreeze, c.v(PRmFreeze) >= 0.5 ? 0.0 : 1.0);
  cell(2, cx, cy);
  {
    const int mode = static_cast<int>(std::lround(c.v(PTrigMode)));
    const bool hits = mode != TrigGrid;
    const bool hitsHit = faceButton(c, cv, "##hits", cx, cy, cw, ch, tr("Breaks on hits"), hits, pink(L), pink(L), -1, true); pui::nameParamItem(c.t.pid(PTrigMode)); if (hitsHit) {
      setParam(c, PTrigMode, hits ? TrigGrid : TrigBoth);
      if (mode == TrigHits) setParam(c, PTrigMode, TrigGrid);
    }
  }
  cell(3, cx, cy);
  {
    const int scale = static_cast<int>(std::lround(c.v(PScale)));
    std::string lab;
    if (scale == 0) lab = tr("None");
    else lab = display(PRoot, c.v(PRoot)) + " " + display(PScale, scale);
    for (size_t i = 1; i < lab.size(); ++i) lab[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(lab[i])));
    const bool scaleHit = fieldButton(c, cv, "##scale", cx, cy, cw, ch, tr("Scale"), lab.c_str(), pink(L)); pui::nameParamItem(c.t.pid(PScale)); if (scaleHit) ImGui::OpenPopup("##scalemenu");
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::vec(L.menu));
    if (ImGui::BeginPopup("##scalemenu")) {
      if (in) {
        for (size_t i = 0; i < in->params[PScale].choices.size(); ++i)
          if (ImGui::MenuItem(in->params[PScale].choices[i].c_str(), nullptr, static_cast<int>(i) == scale)) setParam(c, PScale, static_cast<double>(i));
        ImGui::Separator();
        if (ImGui::BeginMenu(tr("Root"))) {
          const int root = static_cast<int>(std::lround(c.v(PRoot)));
          for (size_t i = 0; i < in->params[PRoot].choices.size(); ++i)
            if (ImGui::MenuItem(in->params[PRoot].choices[i].c_str(), nullptr, static_cast<int>(i) == root)) setParam(c, PRoot, static_cast<double>(i));
          ImGui::EndMenu();
        }
      }
      ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
  }
  cell(4, cx, cy);
  const bool leanHit = fieldButton(c, cv, "##lean", cx, cy, cw, ch, tr("Lean"), display(PLean, c.v(PLean)).c_str(), pink(L)); pui::nameParamItem(c.t.pid(PLean)); if (leanHit)
    setParam(c, PLean, (static_cast<int>(std::lround(c.v(PLean))) + 1) % 4);
  cell(5, cx, cy);
  if (!gBlock) dusk::valueBar(c.a, c.t, cv, PDensity, cx, cy, cw, ch, i18n::N_("Density"), pink(L), [](double v) { return display(PDensity, v); });
  else dusk::readout(cv, cx, cy, cw, ch, tr("Density"), display(PDensity, c.v(PDensity)).c_str(), static_cast<float>(std::clamp(c.v(PDensity), 0.0, 1.0)), pink(L));
}

// ------------------------------------------------------------------ dev views (screenshots)

// Scripted checks (--dev-input "chater ..."): a click at a point of the 1100 x 680 form, the
// knob menu, and the editor's state to stdout (tests/k189_chater_pages.cmake).
struct DevQueue {
  ImVec2 at{0, 0};
  int tries = 0;
  int stage = 0;  // 1: move, 2: press once the pointer arrived, 3: release
  float fx = 0, fy = 0;
  bool report = false, menu = false;
  bool header = false;  // the point is on the plugin header's copy of the bar (B2), not in the editor
} gDev;

// B2: where the plugin header drew the bar's parts this frame (the preset group from the bar's x 124,
// the own switches from 788), so a dev click on a point of the bar lands on the header's copy.
struct HeaderPart {
  int frame = -10;
  skin::Form F;
};
HeaderPart gHeaderParts[2];
constexpr float kHeaderPartX[2] = {124, 788}, kHeaderPartW[2] = {414, 300};

void devClick(Ctx& c) {
  ImGuiIO& io = ImGui::GetIO();
  // Move, then press, then release on later frames, so hover is settled before the press. The
  // editor is drawn at its design size and zoomed as one picture, and the window maps the
  // pointer back into design space: inject where it shows, then correct by what arrives.
  ImVec2 want = c.p(gDev.fx, gDev.fy);
  if (gDev.stage == 1) {
    gDev.header = false;
    if (gDev.fy < kBarY + kBarH)
      for (int k = 0; k < 2; ++k)
        if (gHeaderParts[k].frame >= ImGui::GetFrameCount() - 1 && gDev.fx >= kHeaderPartX[k] && gDev.fx < kHeaderPartX[k] + kHeaderPartW[k])
          gDev.header = true;
  }
  if (gDev.header)
    for (int k = 0; k < 2; ++k)
      if (gDev.fx >= kHeaderPartX[k] && gDev.fx < kHeaderPartX[k] + kHeaderPartW[k]) want = gHeaderParts[k].F.p(gDev.fx - kHeaderPartX[k], gDev.fy);
  const float z = gDev.header ? 1.0f : std::max(0.1f, edzoomui::currentZoom());  // (the header is not zoomed)
  if (gDev.stage == 1) {
    gDev.at = gDev.header ? want : edzoomui::toScreenHere(want), gDev.tries = 0;
    io.AddMousePosEvent(gDev.at.x, gDev.at.y);
    gDev.stage = 2;
  } else if (gDev.stage == 2) {
    const ImVec2 got = io.MousePos;
    if ((std::fabs(got.x - want.x) > 1 || std::fabs(got.y - want.y) > 1) && gDev.tries++ < 4) {
      gDev.at.x += (want.x - got.x) * z, gDev.at.y += (want.y - got.y) * z;
      io.AddMousePosEvent(gDev.at.x, gDev.at.y);
    } else {
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      gDev.stage = 3;
    }
  } else if (gDev.stage == 3) {
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    gDev.stage = 0;
  }
  if (gDev.menu) {
    gDev.menu = false;
    openKnobMenu(c, PSparkle);
    c.u.menuPos = c.p(110, 210);
  }
}

void devReport(Ctx& c) {
  if (!gDev.report) return;
  gDev.report = false;
  ImGui::PushID("chmenu");
  const bool menu = ImGui::IsPopupOpen("##chknob");
  ImGui::PopID();
  std::printf("chater state: page=%d settings=%d presets=%d dice=%d menu=%d tight=%d macros=%d\n", c.u.page, c.u.settings ? 1 : 0, c.u.presets ? 1 : 0, c.u.dice ? 1 : 0, menu ? 1 : 0, c.u.tight, c.u.marks);
  std::fflush(stdout);
}

void devView(Ctx& c) {
  static const char* view = std::getenv("GL_CHATER_VIEW");
  static const char* preset = std::getenv("GL_CHATER_PRESET");
  ++c.u.devFrames;
  if (c.u.devFrames == 2 && preset) {
    const PluginInfo* in = findPlugin(kType);
    if (in)
      for (size_t i = 0; i < in->presets.size(); ++i)
        if (in->presets[i].name == preset) loadFactory(c, static_cast<int>(i));
  }
  if (c.u.devFrames != 4 || !view) return;  // after the preset has reached the state
  const std::string v = view;
  if (v == "fracture") c.u.page = PgFracture;
  else if (v == "glitter") c.u.page = PgGlitter;
  else if (v == "colour") c.u.page = PgColour;
  else if (v == "space") c.u.page = PgSpace;
  else if (v == "haze") c.u.page = PgHaze;
  else if (v == "motion") c.u.page = PgMotion;
  else if (v == "presets") c.u.presets = true;
  else if (v == "settings") c.u.settings = true;
  else if (v == "random") {
    c.u.dice = true;
    std::vector<float> p = c.st.params;
    setLocked(p, PSparkle, true), setLocked(p, PShine, true), setLocked(p, PMix, true);
    c.u.history = {p};
    c.u.historyAt = 0;
    const auto r = roll(p, c.u.diceScopes, DiceShake, 4, 0);
    c.u.rolledMask = 0;
    for (int i = 0; i < 8; ++i)
      if (r[static_cast<size_t>(i)] != p[static_cast<size_t>(i)]) c.u.rolledMask |= 1u << i;
    c.u.history.push_back(r);
    c.u.historyAt = 1;
    setState(c, r, tr("Roll the dice"));
  } else if (v == "menu") {
    openKnobMenu(c, PSparkle);
    c.u.menuPos = c.p(110, 210);
    c.u.devDrives = true;
  }
}

}  // namespace

// ------------------------------------------------------------------ the dice popover

void drawDice(Ctx& c) {
  const Look& L = c.L;
  const float x = 364, y = 52, w = 330, h = 208;
  c.dl->AddRectFilled(c.p(x + 2, y + 8), c.p(x + w + 2, y + h + 12), theme::withAlpha(L.ink, 0.35f), c.s(10));
  audit::overlay(c.p(x, y), c.p(x + w, y + h), c.dl);  // (the page under the panel is hidden there on purpose)
  rect(c, x, y, w, h, L.menu, 5);
  rectLine(c, x, y, w, h, L.line, 5);
  text(c, fBold(), 13.5f, ImVec2(x + 14, y + 13), L.text, tr("Roll the dice"));
  textR(c, fReg(), 11, x + w - 14, y + 15, L.text3, tr("Locked knobs stay put"));
  text(c, fReg(), 11.5f, ImVec2(x + 14, y + 44), L.text2, tr("Amount"));
  {
    static const char* am[3] = {i18n::N_("Nudge"), i18n::N_("Shake"), i18n::N_("New sound")};
    float cx = x + 94;
    for (int i = 0; i < 3; ++i) {
      const char* lab = tr(am[i]);
      const float bw = textSize(c, fMono(), 10.5f, lab).x + 16;
      char id[12];
      std::snprintf(id, sizeof id, "##am%d", i);
      bool hov = false;
      if (hit(c, id, cx, y + 40, bw, 22, &hov)) c.u.diceAmount = i;
      a11yName(c, a11y::Role::Radio, lab, tr("Amount"), c.u.diceAmount == i ? a11y::state::Selected : 0);
      const bool on = c.u.diceAmount == i;
      face(c, cx, y + 40, bw, 22, on, hov, pink(L));
      textC(c, on ? fMonoBold() : fMono(), 10.5f, cx + bw * 0.5f, y + 44, on ? pink(L) : hov ? L.text : L.text2, lab);
      cx += bw + 3;
    }
  }
  text(c, fReg(), 11.5f, ImVec2(x + 14, y + 86), L.text2, tr("What rolls"));
  {
    float cx = x + 94, cy = y + 72;
    for (int i = 0; i < kDiceScopes; ++i) {
      const char* lab = tr(scopeName(i));
      const float bw = textSize(c, fReg(), 11, lab).x + 18;
      if (cx + bw > x + w - 10) cx = x + 94, cy += 26;
      char id[12];
      std::snprintf(id, sizeof id, "##sc%d", i);
      bool hov = false;
      if (hit(c, id, cx, cy, bw, 22, &hov)) c.u.diceScopes ^= 1 << i;
      a11yName(c, a11y::Role::Toggle, lab, tr("What rolls"), c.u.diceScopes & (1 << i) ? a11y::state::Pressed : 0);
      const bool on = c.u.diceScopes & (1 << i);
      face(c, cx, cy, bw, 22, on, hov, pink(L));
      textC(c, on ? fBold() : fReg(), 11, cx + bw * 0.5f, cy + 4, on ? L.text : hov ? L.text2 : L.text3, lab);
      cx += bw + 4;
    }
  }
  text(c, fReg(), 11.5f, ImVec2(x + 14, y + 132), L.text2, tr("History"));
  {
    const int n = static_cast<int>(c.u.history.size());
    char hs[48];
    std::snprintf(hs, sizeof hs, "%s %d %s %d", tr("Roll"), std::max(0, c.u.historyAt), tr("of"), std::max(0, n - 1));
    bool hl = false, hr = false;
    if (hit(c, "##hprev", x + 92, y + 128, 16, 20, &hl) && c.u.historyAt > 0) {
      --c.u.historyAt;
      setState(c, c.u.history[static_cast<size_t>(c.u.historyAt)], tr("Earlier roll"));
    }
    a11yName(c, a11y::Role::Button, tr("Earlier roll"));
    textC(c, fBold(), 13, x + 100, y + 129, c.u.historyAt > 0 ? L.text2 : L.text3, "\xE2\x80\xB9");
    text(c, fReg(), 11.5f, ImVec2(x + 112, y + 132), L.text, hs);
    const float tw = textSize(c, fReg(), 11.5f, hs).x;
    if (hit(c, "##hnext", x + 116 + tw, y + 128, 16, 20, &hr) && c.u.historyAt + 1 < n) {
      ++c.u.historyAt;
      setState(c, c.u.history[static_cast<size_t>(c.u.historyAt)], tr("Later roll"));
    }
    a11yName(c, a11y::Role::Button, tr("Later roll"));
    textC(c, fBold(), 13, x + 124 + tw, y + 129, c.u.historyAt + 1 < n ? L.text2 : L.text3, "\xE2\x80\xBA");
  }
  c.dl->AddLine(c.p(x + 14, y + 158), c.p(x + w - 14, y + 158), L.line, c.s(1));
  {
    bool hov = false;
    bool all = true;
    for (int i = 0; i < 8; ++i) all = all && locked(c.st.params, i);
    const char* lab = all ? tr("Unlock all macros") : tr("Lock all macros");
    const float bw = textSize(c, fReg(), 11.5f, lab).x + 24;
    if (hit(c, "##lockall", x + 14, y + 168, bw, 28, &hov)) {
      std::vector<float> p = c.st.params;
      for (int i = 0; i < 8; ++i) setLocked(p, i, !all);
      setState(c, p, lab);
    }
    a11yName(c, a11y::Role::Button, lab);
    face(c, x + 14, y + 168, bw, 28, false, hov, pink(L));
    textC(c, fReg(), 11.5f, x + 14 + bw * 0.5f, y + 174, hov ? L.text : L.text2, lab);
  }
  {
    bool hov = false;
    if (hit(c, "##doroll", x + w - 60, y + 168, 46, 28, &hov)) {
      int bank = c.u.lastPreset >= 0 && static_cast<size_t>(c.u.lastPreset) < presetMeta().size() ? presetMeta()[static_cast<size_t>(c.u.lastPreset)].bank : -1;
      const std::vector<float> before = c.st.params;
      const auto r = roll(before, c.u.diceScopes, c.u.diceAmount, c.u.rollSeed++ * 2654435761u + static_cast<uint32_t>(c.now * 1000), bank);
      if (c.u.history.empty()) c.u.history.push_back(before), c.u.historyAt = 0;
      c.u.history.resize(static_cast<size_t>(c.u.historyAt + 1));
      c.u.history.push_back(r);
      if (c.u.history.size() > 17) c.u.history.erase(c.u.history.begin());
      c.u.historyAt = static_cast<int>(c.u.history.size()) - 1;
      c.u.rolledMask = 0;
      for (int i = 0; i < 8; ++i)
        if (r[static_cast<size_t>(i)] != before[static_cast<size_t>(i)]) c.u.rolledMask |= 1u << i;
      c.u.rolledAt = c.now;
      setState(c, r, tr("Roll the dice"));
    }
    a11yName(c, a11y::Role::Button, tr("Roll the dice"));
    face(c, x + w - 60, y + 168, 46, 28, true, hov, pink(L));
    textC(c, fBold(), 11.5f, x + w - 37, y + 174, L.text, tr("Roll"));
  }
}

}  // namespace ui

// ------------------------------------------------------------------ entry

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  (void)a;
  if (cmd != "chater") return false;
  const std::string op = args.empty() ? "" : args[0];
  if (op == "click" && args.size() >= 3) ui::gDev.stage = 1, ui::gDev.fx = std::strtof(args[1].c_str(), nullptr), ui::gDev.fy = std::strtof(args[2].c_str(), nullptr);
  else if (op == "menu") ui::gDev.menu = true;
  else ui::gDev.report = true;
  return true;
}

namespace {
// B2: Chater's preset group and its own switches on the plugin header row: the bar's parts, drawn on a
// form scaled to the row (the bar's 26 px controls at 24 px).
constexpr float kHdrScale = 24.f / 26.f;
template <class Fn>
void withHeaderCtx(App& a, const PluginTarget& t, float x0, float w, int part, Fn&& fn) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType) return;
  const PluginState st = *sp;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  skin::Form F;
  F.s = kHdrScale;
  F.o = ImVec2(at.x - x0 * F.s, std::round(at.y + (22.f - 26.f * F.s) * 0.5f) - (ui::kBarY + 5) * F.s);
  ui::gHeaderParts[part].frame = ImGui::GetFrameCount(), ui::gHeaderParts[part].F = F;  // (dev clicks on the bar's points)
  ui::Ctx c{a, t, F, ImGui::GetWindowDrawList(), st, ui::uis()[t.key()], ui::look(), {}, false, ImGui::GetTime()};
  if (!t.isChannel())
    if (auto rt = a.builder.effectRuntime(t.owner, t.slot); rt && rt->fx) c.hasLive = liveView(rt->fx.get(), c.live);
  fn(c);
  ImGui::SetCursorScreenPos(at);
  ImGui::Dummy(ImVec2(w, 22.f));
}
pui::HeaderParts chaterHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.presetW = std::ceil(ui::kPresetGroupW * kHdrScale);
  const float pw = p.presetW;
  p.presetGroup = [pw](App& a2, const PluginTarget& t2) { withHeaderCtx(a2, t2, 0.f, pw, 0, [](ui::Ctx& c) { ui::presetGroup(c, 0.f); }); };
  p.switchesW = std::ceil(ui::kSwitchesW * kHdrScale);
  const float sw = p.switchesW;
  p.switches = [sw](App& a2, const PluginTarget& t2) { withHeaderCtx(a2, t2, 0.f, sw, 1, [](ui::Ctx& c) { ui::ownSwitches(c, 0.f); }); };
  return p;
}
const pui::HeaderPartsReg kChaterHeader(kType, chaterHeader);
}  // namespace

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType) return false;
  PluginState st = *sp;
  // a state saved before version 2: rewrite it once into the new layout (the engine already
  // plays it that way), so the knobs show what plays
  if (needsMigration(st.params.data(), st.params.size())) {
    migrateV1(st.params.data(), st.params.size());
    setPluginState(a, t, st, i18n::tr("Update the saved Chater sound"));
  }
  using namespace ui;
  Ui& u = uis()[t.key()];
  const Look& L = look();
  skin::Form F = skin::Form::fit(width, kW);
  // B2: under the plugin header the bar is the header's: the form moves up by the bar (its 50 px clipped away)
  const bool hdr = pui::headerDrawn(t);
  constexpr float kCrop = 50.f;
  if (hdr) F.o.y -= kCrop * F.s;
  Ctx c{a, t, F, ImGui::GetWindowDrawList(), st, u, L, {}, false, ImGui::GetTime()};
  if (!t.isChannel())
    if (auto rt = a.builder.effectRuntime(t.owner, t.slot); rt && rt->fx) c.hasLive = liveView(rt->fx.get(), c.live);
  // Visuals: Calm keeps the tape and meters but stills the grain sparkle, Still draws nothing live
  if (prefs(a).visuals >= 1 && c.hasLive)
    for (auto& g : c.live.grains) g.alive = false;
  if (prefs(a).visuals == 2 || audit::stillPictures) c.hasLive = false;
  // the preset name: follow what the header knows (a browser drop names it there)
  if (u.devFrames == 0) {
    std::string type;
    bool onB = false;
    const std::string shown = pui::devHeaderPreset(t, &type, &onB);
    if (!shown.empty() && type == kType) u.presetName = shown;
  }
  // The window opens on the main page: a page, sheet, popover or menu left open when it closed
  // (or in an earlier session of this instance) never comes back with it.
  {
    const int fr = ImGui::GetFrameCount();
    if (fr - u.lastFrame > 2) {
      u.page = PgMain;
      u.settings = u.presets = u.dice = false;
      u.wantMenu = false, u.menuParam = -1, u.typeParam = -1;
      u.saving = false;
    }
    u.lastFrame = fr;
    u.tight = u.marks = 0;
  }
  ImGui::PushID("gl.chater");
  devView(c);
  devClick(c);
  // Leaving any overlay or page (nothing may trap the user): Escape steps back one level
  // (sheet or popover, then the preset browser, then a page) whether the editor has keyboard
  // focus or just the pointer; the top bar's buttons always work and toggle; a click outside
  // the settings sheet or the dice popover closes it and still reaches what it lands on.
  const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
  if ((ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) || hovered) && ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
      !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
    if (u.settings || u.dice) u.settings = u.dice = false;
    else if (u.presets) u.presets = false;
    else u.page = PgMain;
  }
  if ((u.settings || u.dice) && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
    const ImVec2 m = ImGui::GetIO().MousePos;
    auto in = [&](float x0, float y0, float x1, float y1) {
      const ImVec2 a = c.p(x0, y0), b = c.p(x1, y1);
      return m.x >= a.x && m.x <= b.x && m.y >= a.y && m.y <= b.y;
    };
    if (!in(0, 0, kW, 50)) {  // the top bar handles its own clicks
      if (u.settings && !in(690, 50, kW, kH)) u.settings = false;
      if (u.dice && !in(364, 52, 694, 260)) u.dice = false;
    }
  }
  if (hdr) ImGui::PushClipRect(c.p(0, kCrop), c.p(kW, kH), true);
  rect(c, 0, hdr ? kCrop : 0, kW, kH - (hdr ? kCrop : 0), L.win, 5);
  rectLine(c, 0, hdr ? kCrop : 0, kW, kH - (hdr ? kCrop : 0), L.line, 5);
  const bool modal = u.settings || u.dice;
  gBlock = false;
  if (!hdr) topBar(c);
  gBlock = modal && (u.settings || u.dice);
  if (u.presets) {
    drawPresets(c, 58);
  } else {
    const bool compact = u.page != PgMain;
    tape(c, compact);
    if (compact) {
      compactTiles(c);
      drawDrawer(c, 314);
    } else {
      tiles(c);
      quick(c);
    }
  }
  gBlock = false;
  if (u.dice) drawDice(c);
  if (u.settings) drawSettings(c);
  devReport(c);
  knobMenu(c);
  if (hdr) ImGui::PopClipRect();
  F.end(kW, kH);
  ImGui::PopID();
  return true;
}

}  // namespace gl::packs::chater
