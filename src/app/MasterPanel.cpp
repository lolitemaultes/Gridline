// Gridline — "Master" quick panel (RN-09): the master chain's macros (tilt,
// glue, width, drive, ceiling), its loudness readout against a target, and
// the chain's effects. The chain itself is core/Mastering (Gridline effects
// in master slots), so everything here is undoable and saved with the song.
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include "OnOffPair.h"
#include "KnobKinds.h"
#include "PluginIcons.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/Mastering.h"
#include "../core/PluginInfo.h"
#include "../packs/utility/utility_rt.h"
#include "App.h"
#include "HostedBodies.h"
#include "HostedUi.h"
#include "LayoutShellUi.h"
#include "A11yTree.h"
#include "PluginUI.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace gl {

using theme::pal;

namespace {

packs::utility::LevelState* meterLevels(App& a, const Song& s, int first) {
  if (s.mixer.empty() || first < 0) return nullptr;
  auto rt = a.builder.effectRuntime(s.mixer[0].id, first + mastering::kChainSlots - 1);
  auto* fx = rt && rt->fx ? dynamic_cast<packs::utility::UtilityFx*>(rt->fx.get()) : nullptr;
  return fx ? fx->levels() : nullptr;
}

std::string lufsText(float v) {
  char b[24];
  if (v <= packs::utility::kNoLoudness + 1) return "--.-";
  std::snprintf(b, sizeof b, "%.1f", static_cast<double>(v));
  return b;
}

// K-656: the window's measures. Side by side the two upper cards need kSideBySideW; with less room Loudness stands
// below Macros. The floating window stops at kMinWindowW (the five knobs at their usual distance); a docked one can
// be narrower: the knobs move closer, then onto a second row.
constexpr float kKnobCell = 86, kKnobCellMin = 58, kKnobR = 20, kCardPad = 10, kCardHead = 23, kReadoutW = 124;
constexpr float kCardTop = 28, kCardEnd = 2 + 6;  // a card's content starts and ends there (pui::beginPanel, endPanel)
constexpr float kMacrosW = kKnobCell * 5 + 2 * kCardPad, kLoudnessW = 2 * kReadoutW + theme::kS2 + 2 * kCardPad;
constexpr float kSideBySideW = kMacrosW + theme::kS2 + kLoudnessW, kMinWindowW = kMacrosW + 2 * theme::kS2;
constexpr float kReadoutH = 15 + 28 + 4;  // the caption, the field and the room below it

// LCD readout with a caption above (FL-style dark field, lit digits).
void readout(App& a, const char* caption, const std::string& value, const char* unit, float w, bool lit) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  dl->AddText(a.fontRegular, theme::kFontLabel, p, P.textDim, caption);
  const ImVec2 f0(p.x, p.y + 15), f1(p.x + w, p.y + 15 + 28);
  ui::Lcd(dl, f0, ImVec2(w, 28), (value + " " + unit).c_str(), false, lit);
  ImGui::Dummy(ImVec2(w, kReadoutH));
}

// K-656: where everything stands in a body `bodyW` wide (the scroll bar's room already taken off). One plan for the
// drawing and for the question whether the body has to scroll, so the arrangement follows from the window's size alone.
constexpr float kSlotH = 24, kSwitch = 28, kIcon = 28, kEye = 22;
struct Plan {
  float room = 1;            // the cards' full width
  bool wide = false;         // Macros and Loudness side by side
  float macrosW = 1, macrosH = 1, cell = 1, block = 1, blocks = 1, loudH = 1, chainH = 1, slotW = 1;
  int cols = 5, per = 5;     // knobs and effects on a row
  bool readoutsBeside = true, buttonsBeside = true;
  float height = 1;
};
Plan planFor(App& a, const Song& s, int first, float bodyW) {
  Plan p;
  const ImGuiStyle& st = ImGui::GetStyle();
  const float gapY = st.ItemSpacing.y, lineH = ImGui::GetTextLineHeight(), rowH = ImGui::GetFrameHeight();
  p.room = std::max(1.0f, bodyW - 2 * theme::kS2);
  p.wide = p.room >= kSideBySideW;
  p.macrosW = p.wide ? kMacrosW : p.room;
  const float inner = std::max(1.0f, p.macrosW - 2 * kCardPad);
  p.cols = gl::clampSafe(static_cast<int>(inner / kKnobCellMin), 1, 5);
  p.cell = std::floor(p.cols == 5 ? std::min(kKnobCell, inner / 5) : inner / static_cast<float>(p.cols));
  const int rows = (5 + p.cols - 1) / p.cols;
  p.block = 2 * kKnobR + 2 * (gapY + lineH);
  p.blocks = static_cast<float>(rows) * p.block + static_cast<float>(rows - 1) * theme::kS3;
  const float loudIn = (p.wide ? p.room - kMacrosW - theme::kS2 : p.room) - 2 * kCardPad;
  p.readoutsBeside = loudIn >= 2 * kReadoutW + theme::kS2;
  p.buttonsBeside = loudIn >= ImGui::CalcTextSize(i18n::tr("Match target")).x + ImGui::CalcTextSize(i18n::tr("Reset meter")).x + 4 * st.FramePadding.x + theme::kS2;
  p.loudH = kCardTop + kReadoutH + gapY + (p.readoutsBeside ? 0 : kReadoutH + gapY) + rowH + gapY + rowH + gapY + (p.buttonsBeside ? 0 : rowH + gapY) + kCardEnd;
  p.macrosH = p.wide ? std::max(p.loudH, kCardHead + p.blocks + 2 * theme::kS2) : kCardHead + p.blocks + 2 * theme::kS3;
  if (p.wide) p.loudH = p.macrosH;
  // As many effects on a row as show their names whole: all five, or three, two or one.
  float need = 96;
  for (int k = 0; k < mastering::kChainSlots; ++k)
    if (const PluginInfo* info = findPlugin(s.mixer[0].slots[static_cast<size_t>(first + k)].plugin.type))
      need = std::max(need, kSwitch + kIcon + std::ceil(a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, info->name.c_str()).x) + 4 + kEye);
  const float chainIn = p.room - 2 * kCardPad;
  auto slotW = [&](int n) { return std::floor((chainIn - theme::kS2 * static_cast<float>(n - 1)) / static_cast<float>(n)); };
  p.per = slotW(5) >= need ? 5 : slotW(3) >= need ? 3 : slotW(2) >= need ? 2 : 1;
  p.slotW = slotW(p.per);
  const int slotRows = (mastering::kChainSlots + p.per - 1) / p.per;
  p.chainH = kCardTop + static_cast<float>(slotRows) * kSlotH + static_cast<float>(slotRows - 1) * theme::kS2 + gapY + kCardEnd;
  p.height = p.macrosH + gapY + (p.wide ? 0 : p.loudH + gapY) + p.chainH;
  return p;
}

}  // namespace

// K-112 (R3): the chain's content, drawn by the Master chain window or by a layout part's own
// frame (the room it has is the frame's; the body fills its width).
void drawMasterChainBody(App& a, const BodyFrame&) {
  hostbody::drawn(hostbody::Body::MasterChain, kNoId, -1);
  const auto& P = pal();
  const Song& s = a.doc.song();
  const int first = mastering::chainSlot(s);
  mastering::Macros m;
  const bool has = mastering::readMasterChain(s, m);

  // ---- toolbar: presets, add / remove ----
  ui::BeginToolbar("##mastertb");
  {
    static int preset = 1;
    const auto& ps = mastering::presets();
    preset = gl::clampSafe(preset, 0, static_cast<int>(ps.size()) - 1);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "Preset");
    ImGui::SameLine();
    const char* act = has ? "Remove" : "Add to master";
    const float actW = ImGui::CalcTextSize(i18n::tr(act)).x + 2 * ImGui::GetStyle().FramePadding.x;
    const float comboW = std::clamp(ImGui::GetContentRegionAvail().x - theme::kS3 - actW, 60.0f, 170.0f);  // K-656: a narrow dock keeps the button whole
    const bool open = ui::BeginCombo("##mpreset", i18n::tr(ps[static_cast<size_t>(preset)].name), comboW);
    if (!open && a11ytree::collecting()) a11ytree::node(a11y::Role::ComboBox, i18n::tr("Preset"), i18n::tr(ps[static_cast<size_t>(preset)].name));  // K-475
    if (open) {
      for (int i = 0; i < static_cast<int>(ps.size()); ++i)
        if (ImGui::Selectable(i18n::tr(ps[static_cast<size_t>(i)].name), i == preset)) {
          preset = i;
          std::string why;
          if (has) mastering::setMacros(a.doc, ps[static_cast<size_t>(i)].macros);
          else if (!mastering::installMasterChain(a.doc, ps[static_cast<size_t>(i)].macros, &why)) a.notify(why, true);
        }
      ImGui::EndCombo();
    }
    ImGui::SameLine(0, theme::kS3);
    if (!has) {
      if (ui::TextButton("Add to master", false, 0, "Put the chain (EQ, compressor, stereo width, limiter, meter) on the master track")) {
        std::string why;
        if (!mastering::installMasterChain(a.doc, ps[static_cast<size_t>(preset)].macros, &why)) a.notify(why, true);
      }
    } else if (ui::TextButton("Remove", false, 0, "Take the chain's five effects off the master")) {
      mastering::removeMasterChain(a.doc);
    }
  }
  ui::EndToolbar();

  // K-656: what is taller than the window scrolls down under the toolbar; nothing scrolls sideways.
  const ImVec2 bodyRoom = ImGui::GetContentRegionAvail();
  Plan plan;
  if (has) plan = planFor(a, s, first, bodyRoom.x);
  const bool scrolls = has && plan.height > bodyRoom.y;
  if (scrolls) plan = planFor(a, s, first, bodyRoom.x - ImGui::GetStyle().ScrollbarSize);
  ImGui::BeginChild("##masterbody", ImVec2(0, 0), ImGuiChildFlags_None, scrolls ? ImGuiWindowFlags_AlwaysVerticalScrollbar : ImGuiWindowFlags_NoScrollbar);
  if (!has) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 90.0f)), "No master chain",
                   "Choose a preset or \"Add to master\": five of Gridline's effects on the master, driven by the knobs here");
    ImGui::Dummy(av);
    ImGui::EndChild();
    return;
  }

  // ---- macros ----
  auto desc = [](const char* name, const char* unit, double lo, double hi, double def) {
    ParamDesc d;
    d.name = name, d.unit = unit, d.min = lo, d.max = hi, d.def = def;
    return d;
  };
  static const ParamDesc kTilt = desc("Tilt", "dB", -6, 6, 0), kGlue = desc("Glue", "%", 0, 1, 0.3), kWidth = desc("Width", "%", 0, 2, 1),
                         kDrive = desc("Drive", "dB", 0, 12, 0), kCeil = desc("Ceiling", "dB", -6, 0, -1);
  struct K {
    const ParamDesc* d;
    float* v;
    bool bipolar;
    const char* hint;
  } knobs[] = {{&kTilt, &m.tilt, true, "Tilt: brighter (right) or warmer (left) around 1 kHz"},
               {&kGlue, &m.glue, false, "Glue: slow bus compression that holds the mix together"},
               {&kWidth, &m.width, false, "Width of the sides (bass below 120 Hz stays mono)"},
               {&kDrive, &m.drive, false, "Drive into the limiter: louder, until it squashes"},
               {&kCeil, &m.ceiling, false, "Highest peak the limiter lets through"}};
  // The cards keep the windows' margin from both edges (the toolbar's own padding). The knob, its value and its name
  // are one block; the blocks stand in the middle of the room under the card's head.
  const float edge = theme::kS2, kr = kKnobR, cell = plan.cell;
  const int cols = plan.cols;
  ImGui::Indent(edge);
  pui::beginPanel("MACROS##mmacros", plan.macrosW, plan.macrosH);
  const float left = std::floor((plan.macrosW - cell * static_cast<float>(cols)) * 0.5f);
  const float top = std::round(kCardHead + (plan.macrosH - kCardHead - plan.blocks) * 0.5f);
  bool changed = false, released = false;
  static int gesture = 0;
  for (int i = 0; i < 5; ++i) {
    ImGui::PushID(i);
    ImGui::SetCursorPos(ImVec2(left + cell * static_cast<float>(i % cols), top + (plan.block + theme::kS3) * static_cast<float>(i / cols)));
    ImGui::BeginGroup();
    const float x0 = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(x0 + (cell - 2 * kr) * 0.5f);
    double v = *knobs[i].v;
    bool rel = false;
    ui::SetNextKnobKind(ui::KnobKind::Flat);  // K-634
    if (ui::Knob("##k", &v, *knobs[i].d, kr, nullptr, knobs[i].bipolar, &rel)) {
      *knobs[i].v = static_cast<float>(v);
      changed = true;
      if (!gesture) gesture = i + 1;
    }
    released = released || rel;
    ui::Hint(knobs[i].hint);
    char val[32];
    if (i == 1 || i == 2) std::snprintf(val, sizeof val, "%.0f%%", v * 100.0);
    else std::snprintf(val, sizeof val, "%+.1f dB", v);
    const float tw = ImGui::CalcTextSize(val).x;
    ImGui::SetCursorPosX(x0 + (cell - tw) * 0.5f);
    ImGui::TextColored(theme::vec(P.text), "%s", val);
    const float lw = ImGui::CalcTextSize(knobs[i].d->name.c_str()).x;
    ImGui::SetCursorPosX(x0 + (cell - lw) * 0.5f);
    ImGui::TextColored(theme::vec(P.textDim), "%s", knobs[i].d->name.c_str());
    ImGui::SetCursorPosX(x0);
    ImGui::Dummy(ImVec2(cell, 0));
    ImGui::EndGroup();
    ImGui::PopID();
  }
  if (changed) mastering::setMacros(a.doc, m, 0x4D415354ull + static_cast<uint64_t>(gesture));  // one undo step per drag
  if (released) {
    a.doc.endGesture();
    gesture = 0;
  }
  pui::endPanel();

  // ---- loudness ----
  if (plan.wide) ImGui::SameLine(0, theme::kS2);
  packs::utility::LevelState* lv = meterLevels(a, s, first);
  const float shortTerm = lv ? lv->shortTerm.load() : packs::utility::kNoLoudness;
  const float integrated = lv ? lv->integrated.load() : packs::utility::kNoLoudness;
  double target = a.settings.getNumber("master.targetLufs");
  pui::beginPanel("LOUDNESS##mloud", plan.wide ? plan.room - kMacrosW - theme::kS2 : plan.room, plan.loudH);
  {
    const float w = kReadoutW;
    ImGui::BeginGroup();
    readout(a, "Short-term", lufsText(shortTerm), "LUFS", w, shortTerm > -70);
    if (plan.readoutsBeside) ImGui::SameLine(0, theme::kS2);
    readout(a, "Integrated", lufsText(integrated), "LUFS", w, integrated > -70);
    ImGui::EndGroup();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "Target");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(92);
    float t = static_cast<float>(target);
    if (ImGui::DragFloat("##target", &t, 0.1f, -30.0f, -5.0f, "%.1f LUFS")) a.settings.set("master.targetLufs", static_cast<double>(t)), target = t;
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, i18n::tr("Target"));  // K-475
    ui::Hint("Loudness the mix should reach (streaming platforms play around -14 LUFS)");
    const float ref = integrated > -70 ? integrated : shortTerm;
    if (ref > -70) {
      ImGui::SameLine();
      const double diff = ref - target;
      ImGui::TextColored(theme::vec(std::fabs(diff) < 1.0 ? P.led : P.hot), "%+.1f LU", diff);
    }
    if (ui::TextButton("Match target", false, 0, "Set the drive so the mix reaches the target (play the loudest part, then press)") && ref > -70) {
      mastering::Macros k = m;
      k.drive = mastering::driveForTarget(m, ref, target);
      mastering::setMacros(a.doc, k);
      if (lv) lv->resetRequest.store(true);
    }
    if (plan.buttonsBeside) ImGui::SameLine(0, theme::kS2);
    if (ui::TextButton("Reset meter", false, 0, "Start the integrated measurement again") && lv) lv->resetRequest.store(true);
  }
  pui::endPanel();

  // ---- the chain ----
  const MixerTrack& master = s.mixer[0];
  pui::beginPanel("CHAIN##mchain", plan.room, plan.chainH, "master slots");
  const ImVec2 chainAt = ImGui::GetCursorScreenPos();
  for (int k = 0; k < mastering::kChainSlots; ++k) {
    const int slot = first + k;
    const EffectSlot& es = master.slots[static_cast<size_t>(slot)];
    const PluginInfo* info = findPlugin(es.plugin.type);
    ImGui::PushID(slot);
    const float w = plan.slotW;
    const ImVec2 p(chainAt.x + (w + theme::kS2) * static_cast<float>(k % plan.per), chainAt.y + (kSlotH + theme::kS2) * static_cast<float>(k / plan.per));
    ImGui::SetCursorScreenPos(p);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // K-542 option A (user 12-17): a square power switch the bar's height, on its edges, 4 px before it
    if (ui::powerSwitch(dl, "en", p, ImVec2(p.x + 24, p.y + 24), info && es.enabled, ui::onOffName(info ? info->name.c_str() : nullptr), "master::slot"))
      a.doc.setParam(slotEnableParam(master.id, slot), es.enabled ? 0.0 : 1.0, false);
    ui::Hint(es.enabled ? "Bypass this effect" : "Enable this effect");
    const ImVec2 bp(p.x + 28, p.y);
    const float bwid = w - 28;
    const bool hov = ImGui::IsMouseHoveringRect(bp, ImVec2(bp.x + bwid, bp.y + 24));
    dl->AddRectFilled(bp, ImVec2(bp.x + bwid, bp.y + 24), hov ? P.surface700 : P.field, theme::radiusSm());
    const float eyeW = info ? 22.0f : 0.0f;  // Q-6: show / hide toggle at the right end
    // K-450: the effect's own icon before its name.
    float tx = bp.x + 6;
    if (info && ui::drawPluginIcon(dl, info->type, ImVec2(bp.x + 13, bp.y + 12), 14, ui::PluginIconSurface::MixerSlot, es.enabled ? 1.0f : 0.4f))
      tx = bp.x + 28;
    else if (info)
      ui::notePluginIconFallback(info->type, ui::PluginIconSurface::MixerSlot);
    theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(tx, bp.y + 5), bwid - (tx - bp.x) - 4 - eyeW, es.enabled ? P.text : P.textFaint,
                        info ? info->name.c_str() : es.plugin.type.c_str());
    ImGui::SetCursorScreenPos(bp);
    ImGui::InvisibleButton("##slot", ImVec2(bwid - eyeW, 24));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, info ? info->name : es.plugin.type, info && es.enabled ? "" : i18n::tr("bypassed"));  // K-475: as the Mixer's rows
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) togglePluginWindow(a, PluginTarget{master.id, slot});
    ui::Hint("Click: open the effect");
    if (info) {
      ImGui::SetCursorScreenPos(ImVec2(p.x + w - eyeW, p.y + 1));
      if (ui::EyeToggle("##eye", pluginWindowShown(a, PluginTarget{master.id, slot}), 22)) togglePluginWindow(a, PluginTarget{master.id, slot});
    }
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(ImVec2(chainAt.x, chainAt.y));
  pui::endPanel();
  ImGui::Unindent(edge);
  ImGui::Dummy(ImVec2(0, 0));  // the last card's distance from the bottom when the window scrolls
  ImGui::EndChild();
}

void drawMasterPanel(App& a) {
  if (!a.showMaster) return;
  if (hostbody::claimed(hostbody::Body::MasterChain)) return;  // K-112: a layout part draws it in its own frame
  // gap-1118: in a region shell it goes to its home region as it opens.
  layoutui::dockFlags(ui::windowTitle("Master chain").c_str(), 0);
  if (const ImGuiWindow* w = ImGui::FindWindowByName(ui::windowTitle("Master chain").c_str()); !w || !w->DockIsActive)
    ImGui::SetNextWindowSizeConstraints(ImVec2(kMinWindowW, ImGui::GetStyle().WindowMinSize.y), ImVec2(FLT_MAX, FLT_MAX));
  if (!ui::BeginDockWindow("Master chain", &a.showMaster, ImVec2(820, 300))) {
    ui::EndDockWindow();
    return;
  }
  drawMasterChainBody(a, BodyFrame{ImGui::GetContentRegionAvail().x, false, ""});
  ui::EndDockWindow();
}

}  // namespace gl
