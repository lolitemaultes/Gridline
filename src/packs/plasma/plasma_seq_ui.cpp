// Gridline — "plasma" pack: the Arpeggiator view (on the stage: the pattern
// list, then cards for order and rate, climb, velocity, length and chance,
// start over, and the offsets) and the Phrases editor (an overlay: settings
// column, note grid with lanes, the phrase list at the right).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include "../../core/I18n.h"
#include "../../core/Motion.h"  // K-475 A1
#include "plasma_ui.h"
#include "../../app/Widgets.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::plasma::ui {

namespace {


bool sameArp(const ArpSlot& p, const ArpSlot& q) {
  if (p.steps.size() != q.steps.size()) return false;
  for (size_t i = 0; i < p.steps.size(); ++i) {
    const auto &x = p.steps[i], &y = q.steps[i];
    if (x.time != y.time || x.len != y.len || x.row != y.row || x.vel != y.vel || x.accent != y.accent || x.strum != y.strum) return false;
  }
  return p.shape == q.shape && p.rate == q.rate && p.hz == q.hz && p.bpm == q.bpm && p.trip == q.trip && p.dot == q.dot && p.shift == q.shift &&
         p.range == q.range && p.rangeShape == q.rangeShape && p.latch == q.latch && p.thru == q.thru && p.offset == q.offset && p.repeats == q.repeats &&
         p.gate == q.gate && p.chance == q.chance && p.chancePre == q.chancePre && p.retrigLaunch == q.retrigLaunch && p.retrigRate == q.retrigRate &&
         p.retrigNote == q.retrigNote && p.retrigFirst == q.retrigFirst && p.retrigDiv == q.retrigDiv && p.velo == q.velo && p.veloRetrig == q.veloRetrig &&
         p.veloDecay == q.veloDecay && p.veloTarget == q.veloTarget && p.patternBeats == q.patternBeats && p.stepMode == q.stepMode && p.wrap == q.wrap &&
         p.wrapPitch == q.wrapPitch && p.rangeWrap == q.rangeWrap && p.patTime == q.patTime;
}


// The value a data knob shows: range, default (ArpSlot's), unit and mapping.
ParamDesc dataDesc(const char* name, double lo, double hi, double def, const char* unit = "", ParamScale scale = ParamScale::Linear) {
  ParamDesc d;
  d.name = name, d.unit = unit, d.min = lo, d.max = hi, d.def = def, d.scale = scale;
  return d;
}

// A knob bound to a float of the model (described by d); commits one undo step per drag.
bool dataKnob(Ctx& c, const char* id, float& v, const ParamDesc& d, float cx, float cy, const char* label, const std::string& valueText, int what) {
  float n = static_cast<float>(d.toNormalized(v));
  if (knobFree(c, id, n, cx, cy, 18.0f, label, false, valueText.c_str(), d)) {
    v = static_cast<float>(d.fromNormalized(std::clamp(n, 0.f, 1.f)));
    commit(c, label, what);
    return true;
  }
  return false;
}
bool dataStepper(Ctx& c, const char* id, int& v, int lo, int hi, float x, float y, float w, float h, const char* shown, const char* label) {
  int t = v;
  if (stepperFree(c, id, t, lo, hi, x, y, w, h, shown)) {
    v = t;
    commit(c, label);
    return true;
  }
  return false;
}
bool dataCheck(Ctx& c, const char* id, bool& v, float x, float y, const char* label, float px = 8.5f) {
  ImGui::PushID(id);
  // the box as tall as the words' capitals and centred on them, the words after it (the box was a fixed
  // 8.5-unit square on the line's top, small and high beside 9.5-10.5-unit words)
  const float bs = std::round(std::max(9.0f, px * 1.0f)), gap = 5.0f;
  const float w = bs + gap + textW(c, label, px, true);
  const float mid = capsMid(c, y, px, true), cy = y + (mid - c.p(0, y).y) / c.F.s;  // the middle of the words' capitals
  ImGui::SetCursorScreenPos(c.p(x, cy - 7));
  const bool click = ImGui::InvisibleButton("##c", c.F.sz(w, 14));
  const bool hv = ImGui::IsItemHovered();
  if (click) {
    v = !v;
    commit(c, label);
  }
  const float bpx = std::round(c.s(bs)), ax = std::round(c.p(x, 0).x), ay = std::round(mid - bpx * 0.5f);
  const ImVec2 a(ax, ay), b(ax + bpx, ay + bpx);
  if (v) skin::gradientRect(c.dl, a, b, skin::lighten(c.P.accent, 0.2f), c.P.accent, c.s(2.5f));
  else c.dl->AddRectFilled(a, b, c.P.field, c.s(2.5f)), c.dl->AddRect(a, b, hv ? c.P.lineHi : c.P.boxEdge, c.s(2.5f));
  text(c, x + bs + gap, y, label, v || hv ? c.P.text : c.P.textDim, px, true);
  ImGui::PopID();
  return click;
}
bool dataToggle(Ctx& c, const char* id, bool& v, float x, float y, float w, float h, const char* label, float px = 8.f) {
  if (button(c, id, x, y, w, h, label, v, px)) {
    v = !v;
    commit(c, label);
    return true;
  }
  return false;
}
// Division drop-down bound to an int of the model.
void divisionDrop(Ctx& c, const char* id, int& div, float x, float y, float w, float h) {
  const auto& dn = divisionNames();
  const std::string shown = dn[static_cast<size_t>(gl::clampSafe(div, 0, static_cast<int>(dn.size()) - 1))];
  int step = 0;
  dropField(c, id, x, y, w, h, shown.c_str(),
            [&] {
              for (int i = 0; i < static_cast<int>(dn.size()); ++i)
                if (ImGui::Selectable(dn[static_cast<size_t>(i)].c_str(), i == div)) {
                  div = i;
                  commit(c, "Division");
                }
            },
            false, &step);
}

// Widths for a row of buttons across w with `gap` between them: each its word and a margin, the room
// left shared evenly ("" is an icon button, 26 wide before its share).
std::vector<float> fitRow(const Ctx& c, float w, float gap, const std::vector<const char*>& words, float px) {
  std::vector<float> out;
  float sum = 0;
  for (const char* s : words) out.push_back(*s ? textW(c, s, px, false) + 14 : 26.f), sum += out.back();
  const float spare = (w - gap * (static_cast<float>(words.size()) - 1) - sum) / static_cast<float>(words.size());
  for (float& v : out) v = std::floor(v + spare);
  return out;
}

// ------------------------------------------------------------------ pattern / phrase list (one row each)
void slotList(Ctx& c, bool clip, float x, float y, float w, float h) {
  // rows with a gap between them, the name and its subline set as one block centred in the row (the
  // subline sat on the row's bottom edge, on the selected row's outline, nearly on the next name)
  constexpr float kRowGap = 4;
  const float rh = std::min(46.f, h / 12.f);
  int& edit = clip ? c.u.clipSlot : c.u.arpSlot;
  int& active = clip ? c.m.clipActive : c.m.arpActive;
  for (int i = 0; i < 12; ++i) {
    const float ry = y + i * rh;
    ImGui::PushID(i + (clip ? 8100 : 8000));
    const bool ed = edit == i, act = active == i;
    const bool live = c.hasLive && act && ((clip && val(c, G_ClipOn) >= 0.5) || (!clip && val(c, G_ArpOn) >= 0.5));
    // play button first (the row button below would take its hover otherwise)
    const float px = x + w - 30;
    ImGui::SetCursorScreenPos(c.p(px, ry + 3));
    if (ImGui::InvisibleButton("##go", c.F.sz(26, rh - 6))) {
      active = i;
      commit(c, clip ? "Choose phrase" : "Choose arp pattern");
    }
    const bool gh = ImGui::IsItemHovered();
    if (gh) c.a.setHint(clip ? i18n::tr("Play this phrase (the trigger octave on the keyboard also picks them)") : i18n::tr("Play this pattern (the trigger octave on the keyboard also picks them)"));
    ImGui::SetCursorScreenPos(c.p(x, ry));
    if (ImGui::InvisibleButton("##sl", c.F.sz(w - 32, rh - kRowGap))) edit = i;
    const bool hv = ImGui::IsItemHovered();
    const ImVec2 a = c.p(x, ry), b = c.p(x + w, ry + rh - kRowGap);
    const ImU32 ink = ed ? onFace(c, a, b, c.s(4), c.P.hot, underFace(c), "plasma::patternRow") : c.P.textDim;
    if (!ed) c.dl->AddRectFilled(a, b, hv ? c.P.panel : c.P.panelLo, c.s(4));
    std::string l1, l2;
    if (clip) {
      const ClipSlot& cs = c.m.clip[static_cast<size_t>(i)];
      l1 = cs.name.empty() ? (cs.notes.empty() ? std::string("Empty") : std::to_string(cs.notes.size()) + " notes") : cs.name;
      char t[24];
      std::snprintf(t, sizeof t, "%g beats", static_cast<double>(cs.lengthBeats));
      l2 = t;
    } else {
      const ArpSlot& as = c.m.arp[static_cast<size_t>(i)];
      const auto& sn = arpShapeNames();
      l1 = as.name.empty() ? sn[static_cast<size_t>(gl::clampSafe(as.shape, 0, static_cast<int>(sn.size()) - 1))] : as.name;
      const auto& dn = divisionNames();
      l2 = as.bpm ? dn[static_cast<size_t>(gl::clampSafe(as.rate, 0, static_cast<int>(dn.size()) - 1))] : std::to_string(static_cast<int>(as.hz)) + " Hz";
    }
    char num[16];
    std::snprintf(num, sizeof num, "%d", i + 1);
    const float boxH = rh - kRowGap;
    {
      MonoText mono;
      textR(c, x + 22, besideY(c, ry, boxH, 9.5f), num, ink, 9.5f, false);
    }
    float h2;
    {
      MonoText mono;
      h2 = textH(c, 9.0f);
    }
    const float h1 = textH(c, 10.0f, ed), ty = ry + (boxH - (h1 + h2)) * 0.5f;
    c.dl->PushClipRect(c.p(x + 26, ry), c.p(px - 2, ry + boxH), true);
    text(c, x + 30, ty, ellipsize(c, l1.c_str(), px - 4 - (x + 30), 10.0f, ed).c_str(), ink, 10.0f, ed);
    {
      MonoText mono;
      text(c, x + 30, ty + h1, l2.c_str(), ed ? ink : c.P.textFaint, 9.0f, false);
    }
    c.dl->PopClipRect();
    const ImVec2 q = c.p(px + 13, ry + boxH * 0.5f);
    const float r = c.s(5);
    ::gl::ui::drawIconFit(c.dl, ::gl::ui::Icon::Play, ImVec2(q.x - r * 0.7f, q.y - r), ImVec2(q.x + r, q.y + r),
                          act ? (live ? c.P.good : c.P.accent) : (gh ? c.P.text : c.P.textFaint));
    ImGui::PopID();
  }
}

// ------------------------------------------------------------------ arp pattern editor (shape = Pattern)
void patternEditor(Ctx& c, ArpSlot& a, float x, float y, float w, float h) {
  displayWellPublic(c, x, y, w, h);
  constexpr int rows = 8;
  const float beats = std::max(0.25f, a.patternBeats);
  const int cols = std::max(1, static_cast<int>(std::lround(beats / 0.25f)));
  for (int i = 1; i < cols; ++i) vline(c, x + w * i / cols, y, y + h, (i % 4) ? c.P.grid : c.P.gridStrong);
  for (int r = 1; r < rows; ++r) hline(c, x, x + w, y + h * r / rows, c.P.grid);
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::InvisibleButton("##pat", c.F.sz(w, h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const ImVec2 m = ImGui::GetIO().MousePos, p0 = c.p(x, y), p1 = c.p(x + w, y + h);
  const float fx = std::clamp((m.x - p0.x) / (p1.x - p0.x), 0.f, 0.9999f), fy = std::clamp((m.y - p0.y) / (p1.y - p0.y), 0.f, 0.9999f);
  const int col = static_cast<int>(fx * cols), row = rows - 1 - static_cast<int>(fy * rows);
  int hit = -1;
  for (size_t i = 0; i < a.steps.size(); ++i) {
    const auto& st = a.steps[i];
    if (st.row == row && st.time <= col * 0.25f + 1e-3f && st.time + st.len > col * 0.25f + 1e-3f) hit = static_cast<int>(i);
  }
  if (ImGui::IsItemClicked(0)) {
    if (hit >= 0) a.steps.erase(a.steps.begin() + hit);
    else a.steps.push_back({col * 0.25f, 0.25f, row, 0.8f, false, 0});
    std::sort(a.steps.begin(), a.steps.end(), [](const ArpSlot::Step& p, const ArpSlot::Step& q) { return p.time < q.time || (p.time == q.time && p.row < q.row); });
    commit(c, "Edit arp pattern");
  }
  if (ImGui::IsItemClicked(1) && hit >= 0) {
    a.steps[static_cast<size_t>(hit)].accent = !a.steps[static_cast<size_t>(hit)].accent;
    commit(c, "Accent");
  }
  if (ImGui::IsItemHovered() && hit >= 0 && ImGui::GetIO().MouseWheel != 0) {
    auto& v = a.steps[static_cast<size_t>(hit)].vel;
    v = std::clamp(v + ImGui::GetIO().MouseWheel * 0.05f, 0.05f, 1.f);
    commit(c, "Step velocity", 8200);
  }
  for (const auto& st : a.steps) {
    const float sx0 = x + w * st.time / beats, sx1 = x + w * std::min(beats, st.time + st.len) / beats;
    const float sy = y + h * (rows - 1 - gl::clampSafe(st.row, 0, rows - 1)) / rows;
    c.dl->AddRectFilled(c.p(sx0 + 1, sy + 2), c.p(sx1 - 1, sy + h / rows - 2), theme::withAlpha(st.accent ? c.P.warn : c.P.accent, 0.35f + 0.65f * st.vel),
                        c.s(2));
  }
  if (c.hasLive && c.live.arpStep >= 0 && !a.steps.empty()) {
    const auto& st = a.steps[static_cast<size_t>(c.live.arpStep % static_cast<int>(a.steps.size()))];
    vline(c, x + w * st.time / beats, y, y + h, c.P.mod);
  }
  if (ImGui::IsItemHovered())
    c.a.setHint("Pattern: rows are the held notes from the lowest (rows past them wrap) \xC2\xB7 click: add / remove \xC2\xB7 right-click: accent \xC2\xB7 wheel: velocity");
}

}  // namespace

// ================================================================== Arpeggiator view
void arpView(Ctx& c) {
  const bool editAll = c.u.arpEditAll;
  ArpSlot& a = c.m.arp[static_cast<size_t>(std::clamp(c.u.arpSlot, 0, kArpSlots - 1))];
  // with "Edit every pattern", the change made to this pattern is copied to all of them after the frame
  const ArpSlot before = a;
  float hx = stageHead(c, "Arpeggiator");
  {  // named as on the Phrases page, on the pages' line and as tall; the pair's words at the size of the page's
     // Beats | Hz switch (ty::kCap)
    const float cw = chipW(c, i18n::N_("Playing"), 26, ty::kCap);
    chip(c, G_ArpOn, hx, kStageHeadY + 3, cw, 26, i18n::N_("Playing"), ty::kCap);
    hx += cw + 10;
  }
  if (button(c, "editall", hx, kStageHeadY + 3, textW(c, "Edit every pattern", 11.5f, false) + 28, 26, "Edit every pattern", editAll, 11.5f)) c.u.arpEditAll = !c.u.arpEditAll;
  if (ImGui::IsItemHovered()) c.a.setHint("Changes apply to all twelve patterns at once (their names stay)");
  // patterns (left)
  {
    const float x = 4, w = 180;
    float y = card(c, x, kStageY + 4, w, kStageB - kStageY - 8, "Patterns");
    slotList(c, false, x + 12, y, w - 24, 12 * 36.f);
    y += 12 * 36.f + 8;
    text(c, x + 12, y, "Switch on", c.P.textDim, 11.0f, false);
    divisionDrop(c, "lq", c.m.arpLaunchQuant, x + 12, y + 20, w - 24, 22);  // (at +14 it covered the label's lower half)
    if (ImGui::IsItemHovered()) c.a.setHint("A newly chosen pattern starts on this beat grid");
    std::string nm = a.name.empty() ? std::string("Pattern ") + std::to_string(c.u.arpSlot + 1) : a.name;
    dropField(c, "bank", x + 12, y + 50, w - 24, 22, nm.c_str(), [&] {
      static ArpSlot clip;
      static bool has = false;
      if (ImGui::MenuItem(i18n::tr("Copy pattern"))) clip = a, has = true;
      if (ImGui::MenuItem(i18n::tr("Paste pattern"), nullptr, false, has)) {
        a = clip;
        commit(c, "Paste arp pattern");
      }
      if (ImGui::MenuItem(i18n::tr("Reset pattern"))) {
        a = ArpSlot{};
        commit(c, "Reset arp pattern");
      }
      ImGui::Separator();
      char buf[64];
      std::snprintf(buf, sizeof buf, "%s", a.name.c_str());
      ImGui::SetNextItemWidth(c.s(140));
      if (ImGui::InputText(i18n::tr("Name"), buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue)) {
        a.name = buf;
        commit(c, "Rename arp pattern");
      }
    });
  }
  const float X = 188, Wc = (kStageW - 4 - X) / 3.f;
  const float y1 = kStageY + 4, h1 = 178;
  // order and rate
  {
    const float x = X;
    float y = card(c, x, y1, Wc, h1, "Order and rate");
    const auto& sn = arpShapeNames();
    int step = 0;
    dropField(c, "shape", x + 12, y, Wc - 24, 22, sn[static_cast<size_t>(gl::clampSafe(a.shape, 0, static_cast<int>(sn.size()) - 1))].c_str(),
              [&] {
                for (int i = 0; i < static_cast<int>(sn.size()); ++i)
                  if (ImGui::Selectable(sn[static_cast<size_t>(i)].c_str(), i == a.shape)) {
                    a.shape = i;
                    commit(c, "Arp order");
                  }
              },
              true, &step);
    if (step) {
      a.shape = (a.shape + step + ArpShapeCount) % ArpShapeCount;
      commit(c, "Arp order");
    }
    y += 32;
    if (seg2(c, "bpm", x + 12, y, 96, 22, "Beats", "Hz", !a.bpm, "Rate in beat divisions or in Hz")) {
      a.bpm = !a.bpm;
      commit(c, "Arp rate unit");
    }
    dataToggle(c, "trip", a.trip, x + 116, y, 44, 22, "x3", 11.0f);
    if (ImGui::IsItemHovered()) c.a.setHint("Triplets");
    dataToggle(c, "dot", a.dot, x + 164, y, 50, 22, "x1.5", 11.0f);
    if (ImGui::IsItemHovered()) c.a.setHint("Dotted");
    const float ky = y + 64;
    if (a.bpm) {
      float r = static_cast<float>(a.rate);
      const auto& dn = divisionNames();
      const int nd = static_cast<int>(dn.size()) - 1;
      // the division list runs from long to short: the knob turns faster to the right
      float rn = static_cast<float>(nd) - r;
      ParamDesc rd = dataDesc("Rate", 0, nd, nd - ArpSlot{}.rate);
      rd.kind = ParamKind::Choice;
      for (int i = nd; i >= 0; --i) rd.choices.push_back(dn[static_cast<size_t>(i)]);
      if (dataKnob(c, "rate", rn, rd, x + 40, ky, "Rate", dn[static_cast<size_t>(gl::clampSafe(a.rate, 0, nd))], 8300)) {
        a.rate = gl::clampSafe(nd - static_cast<int>(std::lround(rn)), 0, nd);
        commit(c, "Arp rate", 8300);
      }
      MonoText mono;
      textL(c, x + 70, ky, dn[static_cast<size_t>(gl::clampSafe(a.rate, 0, nd))].c_str(), c.P.text, 10.5f, false);
    } else {
      char b[24];
      std::snprintf(b, sizeof b, "%.2f Hz", static_cast<double>(a.hz));
      float hz = std::max(0.05f, a.hz);  // 0.05 .. 20 Hz on a log travel
      if (dataKnob(c, "hz", hz, dataDesc("Rate", 0.05, 20.0, ArpSlot{}.hz, "Hz", ParamScale::Log), x + 40, ky, "Rate", b, 8301)) {
        a.hz = hz;
        commit(c, "Arp rate", 8301);
      }
      MonoText mono;
      textL(c, x + 70, ky, b, c.P.text, 10.5f, false);
    }
    if (a.shape == ArpPattern) {
      if (button(c, "editpat", x + Wc - 120, ky - 11, 108, 22, c.u.arpPattern ? "Hide steps" : "Edit steps", c.u.arpPattern, 11.0f))
        c.u.arpPattern = !c.u.arpPattern;
    }
  }
  // notes: transpose steps
  {
    const float x = X + Wc;
    float y = card(c, x, y1, Wc, h1, "Climb");
    // K-545h: the fields start after the widest label in the interface language (de "Jeder Schritt"), at x + 100 at least
    float fo = 100.f;
    for (const char* l : {"Direction", "Octaves", C_("note shift", "Shift"), "Each step"}) fo = std::max(fo, 12.f + std::ceil(textW(c, l, 11.0f, false)) + 10.f);
    const char* rs[] = {C_("climb direction", "Up"), C_("climb direction", "Down"), C_("climb direction", "Up/Down"), i18n::N_("Random")};
    int step = 0;
    labelBeside(c, x + 12, y, 22, "Direction", c.P.textDim, 11.0f, false);
    dropField(c, "rs", x + fo, y, Wc - fo - 12, 22, rs[std::clamp(a.rangeShape, 0, 3)], [&] {
      for (int i = 0; i < 4; ++i)
        if (ImGui::Selectable(i18n::tr(rs[i]), i == a.rangeShape)) {
          a.rangeShape = i;
          commit(c, "Climb direction");
        }
    }, true, &step);
    if (step) {
      a.rangeShape = (a.rangeShape + step + 4) % 4;
      commit(c, "Climb direction");
    }
    y += 30;
    labelBeside(c, x + 12, y, 22, "Octaves", c.P.textDim, 11.0f, false);
    dataStepper(c, "range", a.range, 0, 8, x + fo, y, 70, 22, std::to_string(a.range).c_str(), "Arp octaves");
    y += 30;
    labelBeside(c, x + 12, y, 22, C_("note shift", "Shift"), c.P.textDim, 11.0f, false);
    dataStepper(c, "shift", a.shift, -24, 24, x + fo, y, 70, 22, (a.shift > 0 ? "+" + std::to_string(a.shift) : std::to_string(a.shift)).c_str(),
                "Arp shift");
    y += 30;
    labelBeside(c, x + 12, y, 22, "Each step", c.P.textDim, 11.0f, false);
    const std::string cyc = i18n::plural(a.rangeWrap + 1, "%d cycle", "%d cycles");
    dataStepper(c, "rw", a.rangeWrap, 0, 3, x + fo, y, Wc - fo - 12, 22, cyc.c_str(), "Cycles per climb step");
  }
  // velocity
  {
    const float x = X + 2 * Wc;
    float y = card(c, x, y1, Wc, h1, "Velocity");
    dataCheck(c, "ve", a.velo, x + 12, y + 4, "Shape the velocity", 11.0f);
    dataCheck(c, "vr", a.veloRetrig, x + 12, y + 26, "Start again on each restart", 11.0f);
    char b[24];
    std::snprintf(b, sizeof b, "%.0f%%", a.veloDecay * 100.0);
    dataKnob(c, "vd", a.veloDecay, dataDesc("Velocity fall", 0, 1, ArpSlot{}.veloDecay, "%"), x + 50, y + 82, "Fall", b, 8330);
    std::snprintf(b, sizeof b, "%.0f%%", a.veloTarget * 100.0);
    dataKnob(c, "vt", a.veloTarget, dataDesc("Velocity floor", 0, 1, ArpSlot{}.veloTarget, "%"), x + 120, y + 82, "Floor", b, 8331);
  }
  const float y2 = y1 + h1, h2 = 160;
  if (a.shape == ArpPattern && c.u.arpPattern) {
    // the step editor takes the lower part
    const float x = X, w = kStageW - 4 - X, h = kStageB - 4 - y2;
    const float top = card(c, x, y2, w, h, "Steps");
    patternEditor(c, a, x + 12, top, w - 190, h - 40);
    const float px = x + w - 168;
    float pb = a.patternBeats;
    char b[24];
    std::snprintf(b, sizeof b, "%g beats", static_cast<double>(pb));
    if (dataKnob(c, "plen", pb, dataDesc("Pattern length", 0.25, 16.0, ArpSlot{}.patternBeats, "beats"), px + 34, top + 26, "Length", b, 8310)) {
      a.patternBeats = std::round(pb * 4.f) / 4.f;
      commit(c, "Pattern length", 8310);
    }
    std::snprintf(b, sizeof b, "x%.2f", static_cast<double>(a.patTime));
    dataKnob(c, "ptime", a.patTime, dataDesc("Step length", 0.0625, 4.0, ArpSlot{}.patTime, "times"), px + 110, top + 26, "Step length", b, 8311);
    const char* wraps[] = {"Octave", "Interval", "Repeat", "Skip"};
    float yy = top + 70;
    dropField(c, "wrap", px, yy, 156, 22, (std::string("Past the top: ") + wraps[std::clamp(a.wrap, 0, 3)]).c_str(), [&] {
      for (int i = 0; i < 4; ++i)
        if (ImGui::Selectable(i18n::tr(wraps[i]), i == a.wrap)) {
          a.wrap = i;
          commit(c, "Pattern wrap");
        }
    });
    yy += 28;
    if (a.wrap == 1) {
      dataStepper(c, "wp", a.wrapPitch, -48, 48, px, yy, 156, 22, (std::to_string(a.wrapPitch) + " st").c_str(), "Wrap interval");
      yy += 28;
    }
    const char* sm[] = {"Gate", "Tie", "Short", i18n::N_("Accents only")};
    dropField(c, "sm", px, yy, 156, 22, (std::string("Steps: ") + sm[std::clamp(a.stepMode, 0, 3)]).c_str(), [&] {
      for (int i = 0; i < 4; ++i)
        if (ImGui::Selectable(i18n::tr(sm[i]), i == a.stepMode)) {
          a.stepMode = i;
          commit(c, "Pattern steps");
        }
    });
    yy += 28;
    if (button(c, "clr", px, yy, 156, 22, "Clear the steps", false, 11.0f)) {
      a.steps.clear();
      commit(c, "Clear pattern");
    }
  } else {
    // note length and chance
    {
      const float x = X, w = 2 * Wc;
      float y = card(c, x, y2, w, h2, "Length and chance");
      dataToggle(c, "latch", a.latch, x + 12, y, 76, 22, "Hold", 11.0f);
      if (ImGui::IsItemHovered()) c.a.setHint("Hold: keeps playing after the keys are let go");
      dataToggle(c, "thru", a.thru, x + 12, y + 30, 76, 22, "Keys too", 11.0f);
      if (ImGui::IsItemHovered()) c.a.setHint("Keys too: the held notes also play");
      char b[24];
      std::snprintf(b, sizeof b, "%.0f%%", a.gate * 100.0);
      dataKnob(c, "gate", a.gate, dataDesc("Note length", 0.05, 2.0, ArpSlot{}.gate, "%"), x + 140, y + 34, "Note length", b, 8322);
      std::snprintf(b, sizeof b, "%.0f%%", a.chance * 100.0);
      dataKnob(c, "chance", a.chance, dataDesc("Chance", 0, 1, ArpSlot{}.chance, "%"), x + 220, y + 34, "Chance", b, 8323);
      float off = static_cast<float>(a.offset);
      std::snprintf(b, sizeof b, "%d", a.offset);
      if (dataKnob(c, "off", off, dataDesc("Start step", -16, 16, ArpSlot{}.offset), x + 300, y + 34, "Start step", b, 8320))
        a.offset = static_cast<int>(std::lround(off)), commit(c, "Arp start step", 8320);
      float rep = static_cast<float>(a.repeats);
      std::snprintf(b, sizeof b, "%s", a.repeats <= 0 ? "Endless" : std::to_string(a.repeats).c_str());
      if (dataKnob(c, "rep", rep, dataDesc("Repeats", 0, 16, ArpSlot{}.repeats), x + 380, y + 34, "Repeats", b, 8321))
        a.repeats = std::max(0, static_cast<int>(std::lround(rep))), commit(c, "Arp repeats", 8321);
      dataCheck(c, "pre", a.chancePre, x + 12, y + 94, "Roll the chance before the repeats", 11.0f);
    }
    // restart
    {
      const float x = X + 2 * Wc;
      float y = card(c, x, y2, Wc, h2, "Start over");
      dataCheck(c, "rl", a.retrigLaunch, x + 12, y + 2, "When chosen", 11.0f);
      dataCheck(c, "rn", a.retrigNote, x + 12, y + 26, "On each new key", 11.0f);
      dataCheck(c, "rf", a.retrigFirst, x + 12, y + 50, "On the first key only", 11.0f);
      dataCheck(c, "rr", a.retrigRate, x + 12, y + 76, i18n::N_("Every"), 11.0f);
      // K-545i: the division after "Every" as its name in the interface language needs (fr "Tous les"), at 80 at least
      const float dx = std::max(80.f, 14.f + 11.f + 5.f + std::ceil(textW(c, "Every", 11.0f, true)) + 8.f);
      divisionDrop(c, "rd", a.retrigDiv, x + dx, y + 74, 80, 22);
    }
    // the parameter offsets (the links and automation move these)
    {
      const float x = X, w = kStageW - 4 - X, y3 = y2 + h2;
      float y = card(c, x, y3, w, kStageB - 4 - y3, "Offsets that links and automation move");
      // three across (four left 'Wrap ghost notes' ending on its bar's centre mark)
      fieldGrid(c, x + 12, y, w - 24, 3, 30,
                {{G_ArpRate, "Rate"}, {G_ArpShift, "Shift"}, {G_ArpRange, "Octaves"}, {G_ArpOffset, "Start step"},
                 {G_ArpRepeats, "Repeats"}, {G_ArpGate, "Note length"}, {G_ArpChance, "Chance"}, {G_ArpRetrigRate, "Start over rate"},
                 {G_ArpVeloDecay, "Velocity fall"}, {G_ArpVeloTarget, "Velocity floor"}, {G_ArpTranspose, "Transpose"},
                 {G_ArpWrapTranspose, "Wrap transpose"}, {G_ArpWrapRange, "Wrap range"}, {G_ArpWrapPhantom, "Wrap ghost notes"},
                 {G_Swing, "Groove"}, {G_SwingDiv, "Groove grid"}},
                24);
    }
  }
  // "Edit every pattern": copy the change to all of them (names stay)
  if (editAll && !sameArp(before, a)) {
    for (auto& s : c.m.arp) {
      const std::string nm = s.name;
      s = a;
      s.name = nm;
    }
    commit(c, "Edit every arp pattern");
  }
}

// ================================================================== Phrases editor
namespace {
// (K-plasma-fit: the settings column fits its widest label and field; the key strip is wide enough for a
// name beside a black key, "C#-1" included)
// (K-plasma-fit: one 34-unit header band across the page, as the phrase list's: the left column's macro
// switch, then the roll's own toolbar (snap, fold, audition) with 22-unit controls; the ruler starts under it)
constexpr float kToolH = 34;
// K-545h: the clip column is wide enough for the longest translated row label (de "Transponieren") with the fields
// as wide as in English; the keys and the roll move right with it.
constexpr float kCx0 = 0, kCw = 214, kRollX = 278, kRollY = kPageY + kToolH, kRollR = kW - 190, kRulerH = 18, kMarkH = 16, kLaneH = 70;
constexpr int kGridCount = 8;
const char* const kGridName[kGridCount] = {"1/4", "1/8", "1/16", "1/32", "1/64", "1/8T", "1/16T", "Off"};
const float kGridBeats[kGridCount] = {1.f, 0.5f, 0.25f, 0.125f, 0.0625f, 1.f / 3, 1.f / 6, 0.f};
float snapOf(const Ctx& c) { return kGridBeats[std::clamp(c.u.clipGrid, 0, kGridCount - 1)]; }

std::string beatsText(float b) {
  const int bars = static_cast<int>(b / 4), beats = static_cast<int>(std::fmod(b, 4.f)), sixteenth = static_cast<int>(std::lround(std::fmod(b, 1.f) * 4));
  char t[24];
  std::snprintf(t, sizeof t, "%d. %d. %d", bars, beats, sixteenth);
  return t;
}

void clipSettings(Ctx& c, ClipSlot& cs) {
  const float x = kCx0 + 8, w = kCw - 16;
  frameBox(c, kCx0, kPageY, kCw, kStripY - kPageY, c.P.panelLo);
  {  // the header band: a switch row centred on the band (its box beside its words, the arrow after them)
    bool sm = c.u.clipMacros;
    const float hy = kPageY + kToolH * 0.5f;
    ImGui::SetCursorScreenPos(c.p(x, kPageY + 6));
    if (ImGui::InvisibleButton("##showmac", c.F.sz(w, kToolH - 12))) c.u.clipMacros = !sm;
    const bool hv = ImGui::IsItemHovered();
    const ImVec2 a = c.p(x + 2, hy - 5.5f), b = c.p(x + 13, hy + 5.5f);
    if (sm) skin::gradientRect(c.dl, a, b, skin::lighten(c.P.accent, 0.2f), c.P.accent, c.s(2.5f));
    else c.dl->AddRectFilled(a, b, c.P.field, c.s(2.5f)), c.dl->AddRect(a, b, hv ? c.P.lineHi : c.P.boxEdge, c.s(2.5f));
    const char* lbl = i18n::tr("Show macro lanes");
    const ImU32 lc = sm || hv ? c.P.text : c.P.textDim;
    const float room = w - 20 - 16;  // the words between the box and the arrow
    float lw = textW(c, lbl, 10.5f, true);
    const std::string all = lbl;
    size_t cut = std::string::npos;  // K-545i: a name longer than the column (fr) takes two lines, split at the last space that fits
    if (lw > room)
      for (size_t sp = all.rfind(' '); sp != std::string::npos && sp > 0; sp = all.rfind(' ', sp - 1))
        if (textW(c, all.substr(0, sp).c_str(), 10.5f, true) <= room) {
          cut = sp;
          break;
        }
    if (cut == std::string::npos) {
      labelBeside(c, x + 20, kPageY, kToolH, lbl, lc, 10.5f, true);
    } else {
      const std::string l1 = all.substr(0, cut), l2 = all.substr(cut + 1);
      const float pitch = 13.5f;
      textL(c, x + 20, hy - pitch * 0.5f, l1.c_str(), lc, 10.5f, true);
      textL(c, x + 20, hy + pitch * 0.5f, l2.c_str(), lc, 10.5f, true);
      lw = std::max(textW(c, l1.c_str(), 10.5f, true), textW(c, l2.c_str(), 10.5f, true));
    }
    iconArrow(c.dl, c.p(std::min(x + w - 4, x + 20 + lw + 9), hy), c.s(7), 1, c.P.textDim);
  }
  float y = kPageY + kToolH + 8;
  hline(c, kGutter + 1, kCw - kGutter - 1, kPageY + kToolH, c.P.line);
  if (c.u.clipMacros) {
    // the eight macros (same as the lower panel), in two columns
    const float cw = w / 2, ch = 64;
    for (int i = 0; i < kMacros; ++i) {
      const float mx = x + (i / 4) * cw, my = y + (i % 4) * ch;
      ImGui::PushID(i + 8700);
      frameBox(c, mx, my, cw, ch, c.P.panelHi);
      knob(c, macroP(i), mx + cw * 0.5f, my + 24, 15.0f, nullptr, KnobNoLabel);
      const std::string& nm = c.m.macroName[static_cast<size_t>(i)];
      textMid(c, mx + 2, mx + cw - 2, my + ch - 11, nm.empty() ? ("Macro " + std::to_string(i + 1)).c_str() : nm.c_str(), nm.empty() ? c.P.textDim : c.P.text, ty::kCap, !nm.empty());
      ImGui::PopID();
    }
    return;
  }
  caption(c, x, x + w, y, i18n::N_("Playing"));
  y += 18;
  {  // three buttons as wide as their words and a margin, with even gaps ("Per key" filled an equal third)
    const auto bw = fitRow(c, w, 4, {"Single", "Per key", "All"}, 9.5f);
    if (button(c, "mono", x, y, bw[0], 20, "Single", !c.m.clipPoly, 9.5f)) c.m.clipPoly = false, commit(c, "Clip trigger mode");
    if (button(c, "poly", x + bw[0] + 4, y, bw[1], 20, "Per key", c.m.clipPoly, 9.5f)) c.m.clipPoly = true, commit(c, "Clip trigger mode");
    if (button(c, "eall", x + w - bw[2], y, bw[2], 20, "All", c.u.clipEditAll, 9.5f)) c.u.clipEditAll = !c.u.clipEditAll;
  }
  y += 30;
  caption(c, x, x + w, y, i18n::N_("This phrase"));
  y += 18;
  {
    std::string nm = cs.name.empty() ? "Clip " + std::to_string(c.u.clipSlot + 1) : cs.name;
    int step = 0;
    dropField(c, "clip", x, y, w, 20, nm.c_str(), [&] {
      static ClipSlot clip;
      static bool has = false;
      if (ImGui::MenuItem(i18n::tr("Copy clip"))) clip = cs, has = true;
      if (ImGui::MenuItem(i18n::tr("Paste clip"), nullptr, false, has)) cs = clip, commit(c, "Paste clip");
      if (ImGui::MenuItem(i18n::tr("Clear notes"))) cs.notes.clear(), commit(c, "Clear clip");
      if (ImGui::MenuItem(i18n::tr("Double the length"))) {
        const size_t n = cs.notes.size();
        for (size_t i = 0; i < n; ++i) {
          ClipNote d = cs.notes[i];
          d.start += cs.lengthBeats;
          cs.notes.push_back(d);
        }
        cs.lengthBeats = std::min(64.f, cs.lengthBeats * 2);
        commit(c, "Double clip");
      }
      ImGui::Separator();
      char buf[64];
      std::snprintf(buf, sizeof buf, "%s", cs.name.c_str());
      ImGui::SetNextItemWidth(c.s(140));
      if (ImGui::InputText(i18n::tr("Name"), buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue)) cs.name = buf, commit(c, "Rename clip");
    }, true, &step);
    if (step) c.u.clipSlot = (c.u.clipSlot + step + kClipSlots) % kClipSlots;
  }
  y += 26;
  float labelRoom = 1e9f;  // K-545i: the room before the fields (set once they are placed)
  auto row = [&](const char* label) {
    // a name a little wider than its room (fr "Plage de touches") steps down (to 85 % at most) on the row's
    // baseline; one wider still (pt "Extensão de teclas") takes two lines, centred on the row, instead of running
    // under its field
    float px = 10.5f;
    while (px > 10.5f * 0.85f && textW(c, label, px, true) > labelRoom) px -= 0.25f;
    if (textW(c, label, px, true) > labelRoom)
      textWrap(c, x, y + 5 - textH(c, 10.5f, true) * 0.5f, labelRoom, label, c.P.textDim, 10.5f, true);
    else  // on its field's baseline (the label sat 3 px off the value beside it; K-545i fr / es brought them close)
      text(c, x, fieldTextY(c, y, 20, px, true), label, c.P.textDim, px, true);
  };
  // the fields start after the widest label (+8), so no label runs under its field
  float lw = 0;
  for (const char* l : {i18n::N_("Length"), i18n::N_("Key span"), i18n::N_("Transpose"), i18n::N_("Mode"), C_("step time", "Time"), i18n::N_("Rate"), C_("launch quantize", "Start")}) lw = std::max(lw, textW(c, i18n::tr(l), 10.5f, true));
  const float fx = x + std::min(std::ceil(lw) + 8, w - 72), fw = x + w - fx;
  labelRoom = fx - x - 6;
  row(i18n::N_("Length"));
  {
    int sixteenths = static_cast<int>(std::lround(cs.lengthBeats * 4));
    if (dataStepper(c, "len", sixteenths, 1, 256, fx, y, fw, 20, beatsText(cs.lengthBeats).c_str(), "Clip length")) cs.lengthBeats = sixteenths / 4.f, commit(c, "Clip length");
  }
  y += 26;
  row(i18n::N_("Key span"));
  {
    const char* sp[] = {"Off", "Mono", "Poly", "Offset"};
    dropField(c, "span", fx, y, fw, 20, i18n::tr(sp[std::clamp(cs.span, 0, 3)]), [&] {
      for (int i = 0; i < 4; ++i)
        if (ImGui::Selectable(i18n::tr(sp[i]), i == cs.span)) cs.span = i, commit(c, "KB span");
    });
  }
  y += 26;
  row(i18n::N_("Transpose"));
  dataStepper(c, "tr", cs.transpose, -48, 48, fx, y, fw, 20, (std::to_string(cs.transpose) + " st").c_str(), "Clip transpose");
  y += 26;
  row(i18n::N_("Mode"));
  {
    const char* md[] = {"Normal", "Reverse", i18n::N_("Pendulum"), "Random", i18n::N_("Random No Repeat"), i18n::N_("Random Start"), i18n::N_("Random End"), "One Shot", i18n::N_("Static")};
    dropField(c, "mode", fx, y, fw, 20, i18n::tr(md[std::clamp(cs.mode, 0, 8)]), [&] {
      for (int i = 0; i < 9; ++i)
        if (ImGui::Selectable(i18n::tr(md[i]), i == cs.mode)) cs.mode = i, commit(c, "Clip mode");
    });
  }
  y += 26;  // K-523: every row of the column on one 26 px pitch, every field 20 tall
  row(C_("step time", "Time"));
  {
    int sixteenths = static_cast<int>(std::lround(cs.modeTime * 4));
    // the step time in the interface language ("1 beat" stayed English)
    const std::string b = i18n::pluralf(cs.modeTime == 1.f ? 1 : 2, "%g beat", "%g beats", static_cast<double>(cs.modeTime));
    if (dataStepper(c, "mt", sixteenths, 1, 64, fx, y, fw, 20, b.c_str(), "Mode time")) cs.modeTime = sixteenths / 4.f, commit(c, "Mode time");
  }
  y += 26;
  row(i18n::N_("Rate"));
  {
    static const float rates[] = {0.25f, 0.5f, 1.f, 2.f, 4.f};
    int ri = 2;
    for (int i = 0; i < 5; ++i)
      if (std::fabs(cs.rate - rates[i]) < 1e-3f) ri = i;
    char b[16];
    std::snprintf(b, sizeof b, "%gx", static_cast<double>(cs.rate));
    if (dataStepper(c, "rate", ri, 0, 4, fx, y, fw, 20, b, "Clip rate")) cs.rate = rates[ri], commit(c, "Clip rate");
  }
  y += 24;
  dataCheck(c, "cbpm", cs.bpm, x, y + 4, i18n::N_("Beats"), 9.5f);
  dataToggle(c, "ctrip", cs.trip, fx, y, (fw - 2) * 0.5f, 18, "x3", 9.5f);
  dataToggle(c, "cdot", cs.dot, fx + (fw + 2) * 0.5f, y, (fw - 2) * 0.5f, 18, "x1.5", 9.5f);
  y += 28;
  row(C_("launch quantize", "Start"));
  divisionDrop(c, "clq", cs.launchQuant, fx, y, fw, 20);
  y += 28;
  dataCheck(c, "crt", cs.retrig, x, y, i18n::N_("Restart"), 9.5f);
  // K-545i: "By velocity" moves under "Restart" when Restart's name reaches its column (fr "Redémarrer"), and then
  // starts at the left column like "Note gate" under it
  const bool rvWrap = x + 9.5f + 5.f + textW(c, "Restart", 9.5f, true) + 8.f > fx || fx + 9.5f + 5.f + textW(c, "By velocity", 9.5f, true) > x + w;
  if (rvWrap) y += 18;
  dataCheck(c, "cvt", cs.veloTrig, rvWrap ? x : fx, y, i18n::N_("By velocity"), 9.5f);
  y += 18;
  dataCheck(c, "cng", cs.noteGate, x, y, i18n::N_("Note gate"), 9.5f);
  y += 22;
  // offsets (parameters, modulatable)
  moreButton(c, "clipmod", x, y, {G_ClipTranspose, G_ClipRate, G_ClipOffset, G_Swing, G_SwingDiv}, [&] {
    ImGui::Separator();
    ImGui::SetNextItemWidth(c.s(150));
    float so = cs.startOffset;
    if (ImGui::SliderFloat(i18n::tr("Start offset (beats)"), &so, 0.f, std::max(0.25f, cs.lengthBeats))) cs.startOffset = so, commit(c, "Clip start", 8400);
  }, "Clip offsets (modulatable), swing and start offset");
  labelBeside(c, x + 24, y, 16, "Offsets", c.P.textDim, 9.5f);
}

// RECORD / OVERDUB / EXTEND / quantize (bottom of the left column)
void clipRecordBlock(Ctx& c) {
  const float x = kCx0 + 8, w = kCw - 16, y = kStripY - 80;
  hline(c, 0, kCw, y - 10, c.P.line);
  Ui& u = c.u;
  ImGui::SetCursorScreenPos(c.p(x, y));
  if (ImGui::InvisibleButton("##rec", c.F.sz(w, 26))) {
    u.clipRec = !u.clipRec;
    u.clipRecStart = -1, u.clipRecCleared = false;
    for (float& v : u.clipRecOn) v = 0;
  }
  const bool hv = ImGui::IsItemHovered();
  layoutBox(c, x, y, w, 26, "Record");
  panelRect(c, x, y, w, 26, u.clipRec ? theme::withAlpha(c.P.danger, 0.25f) : (hv ? c.P.panelHi : c.P.panel), 4);
  c.dl->AddRect(c.p(x, y), c.p(x + w, y + 26), u.clipRec ? c.P.danger : c.P.line, c.s(4));
  const bool blink = u.clipRec && motion::blink(ImGui::GetTime(), 1.0, 0.6);  // K-475 A1: lit steady under reduced motion
  {  // the dot and the word as one group, centred; the dot on the middle of the capitals (it sat 3 px high)
    const float tw = textW(c, "Record", 9, true), gx = x + (w - (9 + 6 + tw)) * 0.5f;
    const float my = capMid(c, y, 26, 9, true);
    c.dl->AddCircleFilled(ImVec2(c.p(gx + 4.5f, 0).x, my), c.s(4.5f), u.clipRec ? (blink ? c.P.danger : theme::withAlpha(c.P.danger, 0.5f)) : c.P.textDim);
    labelBeside(c, gx + 15, y, 26, "Record", u.clipRec ? c.P.text : c.P.textDim, 9, true);
  }
  if (hv)
    c.a.setHint(u.clipRec ? "Recording: played notes go into this clip (they sound directly while recording)"
                          : "Record played notes into the clip (from the first note; aligned to the bar when the song plays)");
  const float ry = y + 34;
  panelRect(c, x, ry, w, 24, c.P.panel, 4);
  {  // Layer, Extend and the snap switch across the row, each as wide as its word and a margin (the words
     // filled their buttons edge to edge); the snap switch shows the snap icon (the drawn lines read as broken)
    const auto bw = fitRow(c, w - 4, 2, {C_("record over", "Layer"), "Extend", ""}, 9.5f);
    float bx = x + 2;
    if (button(c, "ovd", bx, ry + 2, bw[0], 20, C_("record over", "Layer"), u.clipOverdub, 9.5f)) u.clipOverdub = !u.clipOverdub;
    if (ImGui::IsItemHovered()) c.a.setHint("Overdub: keep the notes already in the clip (off: the first recorded note clears it)");
    bx += bw[0] + 2;
    if (button(c, "ext", bx, ry + 2, bw[1], 20, "Extend", u.clipExtend, 9.5f)) u.clipExtend = !u.clipExtend;
    if (ImGui::IsItemHovered()) c.a.setHint("Extend: the clip grows (by bars) while you record past its end, instead of wrapping");
    bx += bw[1] + 2;
    if (button(c, "qnt", bx, ry + 2, bw[2], 20, "", u.clipQuant, ty::kCap)) u.clipQuant = !u.clipQuant;
    const bool qh = ImGui::IsItemHovered();
    const ImU32 col = u.clipQuant ? c.P.accentText : (qh ? c.P.text : c.P.label);
    const ImVec2 q = c.p(bx + bw[2] * 0.5f, ry + 12);
    const float r = c.s(6.5f);
    ::gl::ui::drawIconFit(c.dl, ::gl::ui::Icon::Magnet, ImVec2(q.x - r, q.y - r), ImVec2(q.x + r, q.y + r), col);
    if (qh) c.a.setHint("Quantize recorded notes to the grid");
  }
}

// Recorded notes from the instance into the clip (UI side of RECORD).
void clipRecordPoll(Ctx& c, ClipSlot& cs) {
  Ui& u = c.u;
  if (!c.t.isChannel()) return;
  auto rt = c.a.builder.channelRuntime(c.t.owner);
  if (!rt || !rt->gen) return;
  Generator* g = rt->gen.get();
  static bool wasOn = false;
  if (u.clipRec != wasOn) {
    setClipRecording(g, u.clipRec);
    wasOn = u.clipRec;
    // start reading from now
    RecordedEvent skip[64];
    while (recordedEvents(g, u.clipRecRead, skip, 64) > 0) {
    }
    if (!u.clipRec) return;
  }
  if (!u.clipRec) return;
  setClipRecording(g, true);  // keep it on (the instance may have been rebuilt)
  RecordedEvent ev[64];
  const int n = recordedEvents(g, u.clipRecRead, ev, 64);
  bool changed = false;
  const float snap = snapOf(c) > 0 ? snapOf(c) : 0.25f;
  for (int i = 0; i < n; ++i) {
    const RecordedEvent& e = ev[i];
    if (u.clipRecStart < 0) {
      if (!e.on) continue;
      u.clipRecHost = e.playing;
      // with the song playing the take is aligned to the bar the first note falls in
      u.clipRecStart = e.playing ? std::floor(e.beat / 4.0) * 4.0 : e.clock;
      if (!u.clipOverdub && !u.clipRecCleared) cs.notes.clear(), u.clipRecCleared = true;
    }
    double p = (u.clipRecHost ? e.beat : e.clock) - u.clipRecStart;
    if (p < 0) p = 0;
    const double len = std::max(0.25f, cs.lengthBeats);
    if (u.clipExtend) {
      if (p >= len && p < 64) cs.lengthBeats = static_cast<float>(std::min(64.0, std::ceil((p + 1e-3) / 4.0) * 4.0)), changed = true;
    } else {
      p = std::fmod(p, len);
    }
    const int k = std::clamp(e.key, 0, 127);
    if (e.on) {
      u.clipRecOn[k] = static_cast<float>(p) + 1, u.clipRecVel[k] = e.vel;
    } else if (u.clipRecOn[k] > 0) {
      ClipNote nn;
      float st = u.clipRecOn[k] - 1;
      float ln = static_cast<float>(p) - st;
      if (ln <= 0) ln += static_cast<float>(len);  // wrapped past the clip end
      if (u.clipQuant) st = std::round(st / snap) * snap, ln = std::max(snap, std::round(ln / snap) * snap);
      nn.start = gl::clampSafe(st, 0.f, std::max(0.f, cs.lengthBeats - 1.f / 64));
      nn.len = std::max(1.f / 64, ln);
      nn.key = k;
      nn.vel = std::clamp(u.clipRecVel[k], 0.02f, 1.f);
      cs.notes.push_back(nn);
      u.clipRecOn[k] = 0;
      changed = true;
    }
  }
  if (changed) commit(c, "Record clip", 8510);
}

void pianoRoll(Ctx& c, ClipSlot& cs) {
  if (c.u.devNotes) {  // dev (fit tests): a few notes, sharps among them, so Fold has keys to show
    c.u.devNotes = false;
    const int keys[5] = {75, 70, 61, 56, 46};
    for (int i = 0; i < 5; ++i) {
      ClipNote n;
      n.start = 0.5f * static_cast<float>(i), n.len = 0.5f, n.key = keys[i], n.vel = 0.8f;
      cs.notes.push_back(n);
    }
  }
  const float x0 = kRollX, y0 = kRollY + kRulerH + kMarkH, x1 = kRollR - 4, y1 = kStripY - 4 - kLaneH - 22;
  const float len = std::max(0.25f, cs.lengthBeats);
  const float view = len;  // the whole clip in view
  int& top = c.u.clipTopKey;
  if (c.u.devClipFill) {  // dev (K-523, "+fill"): an empty phrase gets a chromatic run, one note a key
    c.u.devClipFill = false;
    if (cs.notes.empty()) {
      for (int k = 36; k <= 84; ++k) cs.notes.push_back({(k - 36) * len / 49.f, len / 49.f, k, 0.8f, false});
      commit(c, "Fill clip");
    }
  }
  // rows: every key from `top` down, or (FOLD) only the keys the clip uses
  std::vector<int> rows;
  if (c.u.clipFold) {
    bool used[128] = {};
    for (const auto& n : cs.notes) used[std::clamp(n.key, 0, 127)] = true;
    for (int k = 127; k >= 0; --k)
      if (used[k]) rows.push_back(k);
    if (rows.empty()) rows.push_back(60);
  }
  // (12 units a key: a key's name fits inside its own key at every editor zoom; 9 put it across the seam)
  const float keyH = c.u.clipFold ? std::clamp((y1 - y0) / static_cast<float>(rows.size()), 12.f, 22.f) : 12.f;
  const int visible = static_cast<int>((y1 - y0) / keyH);
  if (!c.u.clipFold) {
    // scrolls to the notes when none is in view (a newly shown clip or preset)
    bool inView = cs.notes.empty();
    for (const auto& n : cs.notes) inView = inView || (n.key <= top && n.key > top - visible);
    static size_t shown = 0;
    const size_t sig = std::hash<std::string>{}(c.m.presetName + "\x1f" + cs.name) * 31u + static_cast<size_t>(c.u.clipSlot);
    const bool fresh = sig != shown;
    shown = sig;
    if ((fresh || !inView) && !cs.notes.empty() && !ImGui::IsMouseDown(0) && !ImGui::IsMouseDown(1)) {
      int lo = 127, hi = 0;
      for (const auto& n : cs.notes) lo = std::min(lo, n.key), hi = std::max(hi, n.key);
      top = std::min(127, std::max(std::min(hi + 4, 127), (lo + hi) / 2 + visible / 2));
    }
    top = gl::clampSafe(top, visible - 1, 127);
    for (int k = top; k > top - visible && k >= 0; --k) rows.push_back(k);
  }
  int rowOf[128];
  std::fill(std::begin(rowOf), std::end(rowOf), -1);
  for (size_t i = 0; i < rows.size(); ++i) rowOf[rows[i]] = static_cast<int>(i);
  auto keyY = [&](int k) { return rowOf[std::clamp(k, 0, 127)] >= 0 ? y0 + rowOf[std::clamp(k, 0, 127)] * keyH : -1e6f; };
  auto beatX = [&](float b) { return x0 + (x1 - x0) * b / view; };
  // the roll's toolbar (the page's header band): Snap [grid], Fold, Audition, at the editor's 22-unit
  // control height (they were 14-unit buttons squeezed left of the ruler)
  {
    const float ty0 = kPageY, by = kPageY + 6, bh = 22;
    panelRect(c, kCw, ty0, kRollR - kCw, kToolH, c.P.head);
    hline(c, kCw, kRollR, ty0 + kToolH - 0.5f, c.P.line);
    float bx = kCw + 10;
    const char* snapL = i18n::tr("Snap");
    labelBeside(c, bx, ty0, kToolH, snapL, c.P.textDim, 10.5f, false);
    bx += textW(c, snapL, 10.5f, false) + 8;
    dropField(c, "cgrid", bx, by, 74, bh, i18n::tr(kGridName[std::clamp(c.u.clipGrid, 0, kGridCount - 1)]), [&] {
      for (int i = 0; i < kGridCount; ++i)
        if (ImGui::Selectable(i18n::tr(kGridName[i]), i == c.u.clipGrid)) c.u.clipGrid = i;
    }, false, nullptr, false, 10.5f);
    if (ImGui::IsItemHovered()) c.a.setHint("Snap grid for notes and lane points (Shift: no snap)");
    bx += 74 + 12;
    const char* foldL = i18n::tr("Fold");
    const float fw = std::max(56.f, textW(c, foldL, 10.5f, false) + 24);
    if (button(c, "fold", bx, by, fw, bh, foldL, c.u.clipFold, 10.5f)) c.u.clipFold = !c.u.clipFold;
    if (ImGui::IsItemHovered()) c.a.setHint("Fold: show only the keys the clip uses");
    bx += fw + 6;
    const char* audL = i18n::tr("Audition");
    const float aw = textW(c, audL, 10.5f, false) + 40;
    if (button(c, "aud", bx, by, aw, bh, "", c.u.clipAudition, 10.5f)) c.u.clipAudition = !c.u.clipAudition;
    if (ImGui::IsItemHovered()) c.a.setHint("Audition: hear notes while you place them");
    const ImU32 col = c.u.clipAudition ? c.P.accent : c.P.textDim;
    ::gl::ui::drawIconGlyph(c.dl, ::gl::ui::Icon::Headphones, c.p(bx + 14, by + bh * 0.5f), c.s(6.5f), c.s(1.4f), col);
    labelBeside(c, bx + 26, by, bh, audL, c.u.clipAudition ? c.P.text : c.P.textDim, 10.5f, false);
  }
  // left of the ruler, over the keys: the head colour only
  panelRect(c, kCw, kRollY, kRollX - kCw, kRulerH + kMarkH, c.P.head);
  // start / end markers (clip start offset, clip length)
  panelRect(c, kRollX, kRollY + kRulerH, kRollR - kRollX, kMarkH, c.P.panelLo);
  {
    static int mdrag = -1;
    const float my = kRollY + kRulerH;
    for (int mk2 = 0; mk2 < 2; ++mk2) {
      const float mx = mk2 == 0 ? beatX(gl::clampSafe(cs.startOffset, 0.f, len)) : beatX(len);
      ImGui::PushID(mk2 + 8800);
      ImGui::SetCursorScreenPos(c.p(mx - (mk2 ? 10 : 0), my));
      ImGui::InvisibleButton("##mk", c.F.sz(10, kMarkH));
      if (ImGui::IsItemActivated()) mdrag = mk2;
      if (ImGui::IsItemDeactivated()) mdrag = -1;
      if (ImGui::IsItemActive() && mdrag == mk2) {
        const float b = (ImGui::GetIO().MousePos.x - c.p(x0, 0).x) / c.s(x1 - x0) * view;
        const float g = snapOf(c) > 0 ? snapOf(c) : 0.25f;
        if (mk2 == 0) cs.startOffset = gl::clampSafe(std::round(b / g) * g, 0.f, len - g), commit(c, "Clip start", 8520);
        else cs.lengthBeats = gl::clampSafe(std::round(b / g) * g, g, 64.f), commit(c, "Clip length", 8521);
      }
      if (ImGui::IsItemHovered()) c.a.setHint(mk2 ? "Clip end: drag to change the length" : "Clip start: playback begins here");
      const ImVec2 q = c.p(mx, my + 2);
      const float s = c.s(8);
      if (mk2 == 0) c.dl->AddTriangleFilled(q, ImVec2(q.x + s, q.y), ImVec2(q.x, q.y + s), c.P.accent);
      else c.dl->AddTriangleFilled(ImVec2(q.x - s, q.y), q, ImVec2(q.x, q.y + s), c.P.accent);
      ImGui::PopID();
    }
  }
  // ruler
  panelRect(c, kRollX, kRollY, kRollR - kRollX, kRulerH, c.P.head);
  for (int b = 0; b <= static_cast<int>(len * 4); ++b) {
    const float bx = beatX(b / 4.f);
    if (b % 4 == 0) {
      vline(c, bx, kRollY + 4, kRollY + kRulerH, c.P.textDim);
      char t[16];
      std::snprintf(t, sizeof t, "%d.%d", b / 16 + 1, (b / 4) % 4 + 1);
      MonoText mono;
      const float tx = bx + (b == 0 ? 5.0f : 3.0f);  // (the first one clear of the grid box's edge)
      if (tx + textW(c, t, ty::kCap, false) <= kRollR - 2)  // (a bar number past the roll's end is left out)
        text(c, tx, kRollY + 3, t, c.P.textDim, ty::kCap, false);
    } else {
      vline(c, bx, kRollY + 12, kRollY + kRulerH, c.P.textFaint);
    }
  }
  // keyboard
  for (int k : rows) {
    const int pc = k % 12;
    const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    const float ky = keyY(k);
    // J-202: a piano: white ground, short black keys, seams between white keys
    {
      const float kx0 = kCw + 2, kx1 = kRollX - 2, bw = (kx1 - kx0) * 0.5f;
      const ImU32 seam = theme::withAlpha(c.P.keyBlack, 0.35f);
      panelRect(c, kx0, ky, kx1 - kx0, keyH, c.P.keyWhite);
      layoutKey(c, kx0, ky, kx1 - kx0, keyH, k, false);
      if (black) {
        c.dl->AddRectFilled(c.p(kx0, ky + 0.5f), c.p(kx0 + bw, ky + keyH - 0.5f), c.P.keyBlack, c.s(1.5f), ImDrawFlags_RoundCornersRight);
        layoutKey(c, kx0, ky + 0.5f, bw, keyH - 1, k, true);
        hline(c, kx0 + bw, kx1, ky + keyH * 0.5f, seam);
      } else if (pc == 0 || pc == 5) {
        hline(c, kx0, kx1, ky + keyH - 0.5f, seam);
      }
    }
    panelRect(c, x0, ky, x1 - x0, keyH, black ? c.P.panelLo : c.P.panel);
    if (pc == 0) hline(c, x0, x1, ky + keyH - 0.5f, c.P.gridStrong);
  }
  // the keys' names after every key is drawn (a row drawn later cut the bottom off the name above it): on
  // the white part of the key, right of a black key's tab, never over the black
  {  // the keyboard's outline: a 1 px edge round the keys, so the white keys never run into the panel or the grid
    const float kx0 = kCw + 2, kx1 = kRollX - 2, ky1 = std::min(y1, y0 + keyH * static_cast<float>(rows.size()));
    c.dl->AddRect(c.p(kx0, y0), c.p(kx1, ky1), c.P.boxEdge, 0.0f, 0, std::max(1.0f, c.s(1)));
  }
  // (two passes: the white ground behind every off-key black label first, then every label, so no ground
  // drawn for one key paints over the label of the key next to it)
  for (int pass = 0; pass < 2; ++pass)
  for (int k : rows) {
    const int pc = k % 12;
    if (pc != 0 && !c.u.clipFold) continue;
    static const char* const nn[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    char t[16];
    std::snprintf(t, sizeof t, "%s%d", nn[pc], k / 12 - 2);
    const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    const float ky = keyY(k), kx0 = kCw + 2, kx1 = kRollX - 2, bw = (kx1 - kx0) * 0.5f;
    if (ky + keyH > y1 + 0.5f) continue;  // a row the roll's end cuts: no label (the panel below covers it)
    // K-523: the label fits its own key: its glyphs inside the row and its width inside its ground (a
    // white key's label right of the black keys' reach, a black key's label light on the black key itself
    // when the key is tall enough, else its note name on the white part right of it)
    ImFont* f = c.a.fontBold ? c.a.fontBold : c.a.fontRegular;
    auto lineH = [&](float px) { return f ? f->CalcTextSizeA(font(c, px), 1e9f, 0, t).y / c.F.s : px; };
    auto fit = [&](float room) {
      float px = ty::kCap;
      while (px > 4.5f && (lineH(px) * 0.67f > keyH - 1.5f || textW(c, t, px, true) > room)) px -= 0.25f;
      return px;
    };
    bool onKey = black;
    float px = fit(black ? bw - 5 : kx1 - kx0 - bw - 4);
    if (black && lineH(px) * 0.67f + 2.0f + 3.0f / c.F.s > keyH - 1) {
      onKey = false;
      std::snprintf(t, sizeof t, "%s", nn[pc]);  // the white keys around it carry the octave
      px = fit(kx1 - kx0 - bw - 4);
    }
    const float rx = onKey ? kx0 + bw - 3 : kx1 - 3, ty0 = ky + keyH * 0.5f - lineH(px) * 0.515f;  // glyphs centred in the row
    if (pass == 0) {
      if (black && !onKey) {  // the seam stops under the label: it sits on white key ground
        const float tw = textW(c, t, px, true);
        panelRect(c, rx - tw - 1, ky + 1, kx1 - (rx - tw - 1), keyH - 2, c.P.keyWhite);
      }
      continue;
    }
    layoutKeyLabelBegin();
    textR(c, rx, ty0, t, onKey ? c.P.keyWhite : c.P.keyBlack, px, true);
    layoutKeyLabel(k);
  }
  for (int b = 1; b < static_cast<int>(len * 4); ++b) vline(c, beatX(b / 4.f), y0, y1, (b % 4) ? c.P.grid : c.P.gridStrong);
  // interaction
  ImGui::SetCursorScreenPos(c.p(x0, y0));
  ImGui::InvisibleButton("##roll", c.F.sz(x1 - x0, y1 - y0), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  ImGuiIO& io = ImGui::GetIO();
  const ImVec2 m = io.MousePos;
  const float mb = gl::clampSafe((m.x - c.p(x0, 0).x) / c.s(x1 - x0) * view, 0.f, len);
  const int mrow = gl::clampSafe(static_cast<int>(std::floor((m.y - c.p(0, y0).y) / c.s(keyH))), 0, static_cast<int>(rows.size()) - 1);
  const int mk = rows[static_cast<size_t>(mrow)];
  const float grid = io.KeyShift || snapOf(c) <= 0 ? 1.f / 64 : snapOf(c);
  int hit = -1;
  bool edge = false;
  for (size_t i = 0; i < cs.notes.size(); ++i) {
    const auto& n = cs.notes[i];
    if (n.key == mk && mb >= n.start && mb <= n.start + n.len) {
      hit = static_cast<int>(i);
      edge = c.s((x1 - x0) * (n.start + n.len - mb) / view) < c.s(5);
    }
  }
  static int drag = -1;
  static bool dragEdge = false;
  static float grabOff = 0;
  if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
    if (hit >= 0) {
      drag = hit, dragEdge = edge, grabOff = mb - cs.notes[static_cast<size_t>(hit)].start;
      c.u.clipSel = hit;
    } else {
      ClipNote n;
      n.start = std::floor(mb / grid) * grid;
      n.len = c.u.clipLastLen > 0 ? c.u.clipLastLen : 0.25f;
      n.key = mk;
      n.vel = 0.8f;
      cs.notes.push_back(n);
      drag = static_cast<int>(cs.notes.size()) - 1, dragEdge = true, grabOff = 0;
      c.u.clipSel = drag;
      commit(c, "Add note", 8500);
    }
    if (c.u.clipAudition && !c.u.clipRec) previewKey(c, mk, true), c.u.heldKey = mk;
  }
  if (ImGui::IsItemDeactivated() && c.u.heldKey >= 0) previewKey(c, c.u.heldKey, false), c.u.heldKey = -1;
  if (ImGui::IsItemActive() && drag >= 0 && drag < static_cast<int>(cs.notes.size()) && ImGui::IsMouseDragging(0, 1)) {
    ClipNote& n = cs.notes[static_cast<size_t>(drag)];
    if (dragEdge) n.len = std::max(grid, std::round((mb - n.start) / grid) * grid), c.u.clipLastLen = n.len;
    else n.start = gl::clampSafe(std::round((mb - grabOff) / grid) * grid, 0.f, len - grid), n.key = mk;
    commit(c, "Edit note", 8501);
  }
  if (ImGui::IsItemDeactivated()) drag = -1;
  if (ImGui::IsItemHovered() && (ImGui::IsMouseClicked(1) || ImGui::IsMouseDoubleClicked(0)) && hit >= 0) {
    cs.notes.erase(cs.notes.begin() + hit);
    c.u.clipSel = -1, drag = -1;
    commit(c, "Remove note");
  }
  if (ImGui::IsItemHovered() && io.MouseWheel != 0 && !c.u.clipFold) top = gl::clampSafe(top + static_cast<int>(io.MouseWheel * 3), visible - 1, 127);
  if (ImGui::IsWindowFocused() && c.u.clipSel >= 0 && c.u.clipSel < static_cast<int>(cs.notes.size()) && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
    cs.notes.erase(cs.notes.begin() + c.u.clipSel);
    c.u.clipSel = -1;
    commit(c, "Remove note");
  }
  // notes
  c.dl->PushClipRect(c.p(x0, y0), c.p(x1, y1), true);
  for (size_t i = 0; i < cs.notes.size(); ++i) {
    const auto& n = cs.notes[i];
    const float ny = keyY(n.key);
    if (ny < y0 - keyH || ny > y1) continue;
    const bool sel = static_cast<int>(i) == c.u.clipSel;
    const ImVec2 a = c.p(beatX(n.start) + 0.5f, ny + 0.5f), b = c.p(beatX(n.start + n.len) - 0.5f, ny + keyH - 0.5f);
    c.dl->AddRectFilled(a, b, theme::withAlpha(n.mute ? c.P.textFaint : c.P.accent, 0.45f + 0.55f * n.vel), c.s(2));
    c.dl->AddRect(a, b, sel ? c.P.text : theme::withAlpha(c.P.frame, 0.6f), c.s(2));
  }
  if (c.hasLive && c.live.clipPos >= 0) vline(c, beatX(static_cast<float>(c.live.clipPos)), y0, y1, c.P.mod);
  c.dl->PopClipRect();
  if (ImGui::IsItemHovered())
    c.a.setHint("Click: add a note \xC2\xB7 drag: move (the right edge: length) \xC2\xB7 right-click / double-click: remove \xC2\xB7 Shift: fine grid \xC2\xB7 wheel: scroll");
  // velocity / automation lanes
  const float ly = y1 + 22, lh = kLaneH - 4;
  {
    std::vector<std::string> names = {"Velocity"};
    for (const auto& l : cs.lanes) names.push_back(l.target >= 0 ? paramShortName(l.target) : "?");
    float tx = kRollX;
    int& lane = c.u.clipLane;
    lane = gl::clampSafe(lane, 0, static_cast<int>(names.size()) - 1);
    panelRect(c, kCw, y1 + 2, kRollR - kCw, 20, c.P.head);
    for (size_t i = 0; i < names.size(); ++i) {
      ImGui::PushID(static_cast<int>(i) + 8600);
      const float tw = std::max(60.f, textW(c, names[i].c_str(), 10.5f, true) + 18);
      if (button(c, "lane", tx, y1 + 3, tw, 18, names[i].c_str(), lane == static_cast<int>(i), 8.5f)) lane = static_cast<int>(i);
      if (i > 0 && ImGui::IsItemHovered() && ImGui::IsMouseClicked(1)) {
        cs.lanes.erase(cs.lanes.begin() + static_cast<long>(i - 1));
        lane = 0;
        commit(c, "Remove lane");
        ImGui::PopID();
        break;
      }
      if (i > 0 && ImGui::IsItemHovered()) c.a.setHint("Right-click: remove this lane");
      tx += tw + 2;
      ImGui::PopID();
    }
    // add a lane: a plus drawn at the size of the tab text (the icon label came out a 3 px speck)
    if (button(c, "addlane", tx, y1 + 3, 22, 18, "", false, 10)) ImGui::OpenPopup("##addlane");
    {
      const bool ah = ImGui::IsItemHovered();
      if (ah) c.a.setHint("Add a lane: draw how a control moves through the phrase");
      ::gl::ui::drawIconBox(c.dl, ::gl::ui::Icon::Plus, c.p(tx + 11, y1 + 12), c.s(16), ah ? c.P.text : c.P.label);  // K-600
    }
    if (ImGui::BeginPopup("##addlane")) {
      int out = -2;
      if (destMenuItems(c, out) && out >= 0 && cs.lanes.size() < 32) {
        cs.lanes.push_back({out, {{0.f, static_cast<float>(pdesc(out) ? pdesc(out)->toNormalized(val(c, out)) : 0.5)}}});
        c.u.clipLane = static_cast<int>(cs.lanes.size());
        commit(c, "Add lane");
      }
      ImGui::EndPopup();
    }
    displayWellPublic(c, x0, ly, x1 - x0, lh);
    for (int b = 1; b < static_cast<int>(len * 4); ++b) vline(c, beatX(b / 4.f), ly, ly + lh, (b % 4) ? c.P.grid : c.P.gridStrong);
    ImGui::SetCursorScreenPos(c.p(x0, ly));
    ImGui::InvisibleButton("##lane", c.F.sz(x1 - x0, lh), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const float lv = std::clamp(1.f - (m.y - c.p(0, ly).y) / c.s(lh), 0.f, 1.f);
    const float lb = gl::clampSafe((m.x - c.p(x0, 0).x) / c.s(x1 - x0) * view, 0.f, len);
    if (lane == 0) {
      // velocity bars: drag over the notes to set them
      for (const auto& n : cs.notes) {
        const float bx = beatX(n.start);
        c.dl->AddRectFilled(c.p(bx, ly + lh - n.vel * (lh - 4)), c.p(bx + 3, ly + lh), c.P.accent);
      }
      if (ImGui::IsItemActive())
        for (auto& n : cs.notes)
          if (std::fabs(c.s((x1 - x0) * (n.start - lb) / view)) < c.s(4)) n.vel = std::max(0.02f, lv), commit(c, "Note velocity", 8502);
      if (ImGui::IsItemHovered()) c.a.setHint("Drag over the bars: note velocities");
    } else {
      ClipLane& L = cs.lanes[static_cast<size_t>(lane - 1)];
      std::vector<ImVec2> pts;
      for (const auto& [b, v] : L.pts) pts.push_back(c.p(beatX(b), ly + lh - v * (lh - 4) - 2));
      if (!L.pts.empty()) {
        pts.insert(pts.begin(), c.p(x0, ly + lh - L.pts.front().second * (lh - 4) - 2));
        pts.push_back(c.p(x1, ly + lh - L.pts.back().second * (lh - 4) - 2));
      }
      if (pts.size() >= 2) c.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), c.P.mod, 0, std::max(1.4f, c.s(1.6f)));
      static int ldrag = -1;
      int lhit = -1;
      for (size_t i = 0; i < L.pts.size(); ++i) {
        const ImVec2 q = c.p(beatX(L.pts[i].first), ly + lh - L.pts[i].second * (lh - 4) - 2);
        c.dl->AddCircleFilled(q, c.s(3), c.P.mod);
        if (std::hypot(q.x - m.x, q.y - m.y) < c.s(6)) lhit = static_cast<int>(i);
      }
      if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
        if (lhit >= 0) {
          ldrag = lhit;
        } else {
          L.pts.push_back({std::round(lb / grid) * grid, lv});
          std::sort(L.pts.begin(), L.pts.end());
          for (size_t i = 0; i < L.pts.size(); ++i)
            if (std::fabs(L.pts[i].first - std::round(lb / grid) * grid) < 1e-5f) ldrag = static_cast<int>(i);
          commit(c, "Add lane point", 8503);
        }
      }
      if (ImGui::IsItemActive() && ldrag >= 0 && ldrag < static_cast<int>(L.pts.size())) {
        L.pts[static_cast<size_t>(ldrag)] = {std::round(lb / grid) * grid, lv};
        const auto keep = L.pts[static_cast<size_t>(ldrag)];
        std::sort(L.pts.begin(), L.pts.end());
        for (size_t i = 0; i < L.pts.size(); ++i)
          if (L.pts[i] == keep) ldrag = static_cast<int>(i);
        commit(c, "Edit lane", 8504);
      }
      if (ImGui::IsItemDeactivated()) ldrag = -1;
      if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(1) && lhit >= 0) {
        L.pts.erase(L.pts.begin() + lhit);
        commit(c, "Remove lane point");
      }
      if (ImGui::IsItemHovered()) c.a.setHint(keycaps::fill(i18n::N_("Automation of %s: click to add a point, drag to move, right-click to remove"), {paramLongName(L.target)}));
    }
  }
}
}  // namespace

void clipEditor(Ctx& c) {
  layoutAlign(true);  // K-523: the page's rows, columns and boxes are checked for alignment
  panelRect(c, 0, kPageY, kW, kStripY - kPageY, c.P.panel);
  ClipSlot& cs = c.m.clip[static_cast<size_t>(std::clamp(c.u.clipSlot, 0, kClipSlots - 1))];
  const ClipSlot before = cs;
  clipSettings(c, cs);
  clipRecordBlock(c);
  clipRecordPoll(c, cs);
  pianoRoll(c, cs);
  if (c.u.clipEditAll) {
    // settings (not the notes) copied to every clip
    auto same = [](const ClipSlot& a, const ClipSlot& b) {
      return a.span == b.span && a.transpose == b.transpose && a.mode == b.mode && a.modeTime == b.modeTime && a.rate == b.rate && a.bpm == b.bpm &&
             a.trip == b.trip && a.dot == b.dot && a.launchQuant == b.launchQuant && a.retrig == b.retrig && a.veloTrig == b.veloTrig &&
             a.noteGate == b.noteGate && a.lengthBeats == b.lengthBeats;
    };
    if (!same(before, cs)) {
      for (auto& o : c.m.clip) {
        o.span = cs.span, o.transpose = cs.transpose, o.mode = cs.mode, o.modeTime = cs.modeTime, o.rate = cs.rate, o.bpm = cs.bpm;
        o.trip = cs.trip, o.dot = cs.dot, o.launchQuant = cs.launchQuant, o.retrig = cs.retrig, o.veloTrig = cs.veloTrig, o.noteGate = cs.noteGate;
        o.lengthBeats = cs.lengthBeats;
      }
      commit(c, "Edit all phrases");
    }
  }
  // the phrase list (right)
  frameBox(c, kRollR, kPageY, kW - kRollR, kStripY - kPageY, c.P.panelLo);
  text(c, kRollR + 12, kPageY + 10, "Phrases", c.P.text, 11.5f, true);
  if (button(c, "closeclip", kW - 70, kPageY + 6, 60, 22, C_("go back", "Back"), false, 10.5f)) closeOverlay(c.u);
  // as wide as its word and its [Off | On] pair (sized for the word alone, the word was cut to "Pl")
  chip(c, G_ClipOn, kRollR + 12, kPageY + 36, chipW(c, i18n::N_("Playing"), 22, ty::kCap), 22, i18n::N_("Playing"), ty::kCap);
  slotList(c, true, kRollR + 8, kPageY + 66, kW - kRollR - 16, kStripY - kPageY - 74);
  layoutAlign(false);
}

}  // namespace gl::packs::plasma::ui
