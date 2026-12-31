// Gridline — "modulation" pack: Note Sequencer editor (gl.notesq), round 22 option B "Settings strip and one big
// lane", 600 x 470 (it also opens in its own window from the Note FX row, the same editor scaled to the window).
//   title band: wordmark, description, the playing step of the length;
//   settings strip: Rate, Length, Swing, Transpose, Velocity (step x played / step only), Pass held notes;
//   Steps: the step header (the steps in the length, the playing one lit), On (LEDs), Note (which held note:
//          1-6, lowest, highest, all, random), one large lane with Velocity / Gate / Octave tabs, Tie.
// The lane is drawn across with the pointer (one undo step per stroke), the wheel steps the bar under the
// pointer, a double-click resets it, right-click opens that step's parameter menu; the hover read-out names
// the step and its value. The lane shown is per-person view state.
#include <algorithm>
#include <cmath>
#include <map>
#include "modulation_ui.h"
#include "notefx_ui.h"

namespace gl::packs::modulation {

namespace {

constexpr float kH = 470.0f;
constexpr const char* kType = "gl.notesq";

int& laneShown(uint64_t key) {
  static std::map<uint64_t, int> m;
  return m[key];
}

std::string laneValue(int field, double v) {
  if (field == SqOctave) return nfx::fmt("%+.0f oct", std::round(v));
  return nfx::fmt("%.0f%%", v * 100.0);
}

// One large lane of step values (field `field` of every step).
void stepLane(App& a, const PluginTarget& t, const dusk::Canvas& cv, const EditTarget& e, int field, float x, float y, float w, float h, int pos,
              int len, ImU32 tint) {
  const Song& s = a.doc.song();
  const bool bip = field == SqOctave;
  const std::pair<ImVec2, ImVec2> wr_ = dusk::well(cv, x, y, w, h);
  const ImVec2 w0 = wr_.first, w1 = wr_.second;
  const float cw = w / kSeqSteps;
  const ParamId p0id = t.pid(seqParam(0, field));
  const auto d0 = describeParam(s, p0id);
  if (!d0) return;
  const double lo = d0->min, hi = d0->max;
  auto Y = [&](double v) { return y + 3.0f + (h - 6.0f) * static_cast<float>(1.0 - (v - lo) / (hi - lo)); };
  ImGui::PushID(field + 0x5100);
  ImGui::SetCursorScreenPos(w0);
  ImGui::InvisibleButton("##lane", ImVec2(w1.x - w0.x, w1.y - w0.y));
  if (a11ytree::collecting())  // K-475 A8c: the steps' values as a graph, named by what it shows
    a11ytree::node(a11y::Role::Image, std::string(i18n::tr("Step lane")) + ": " +
                                          i18n::tr(field == SqOctave ? "Octave" : field == SqGate ? "Gate" : "Velocity"));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  if (hov) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);  // the wheel steps the bar, the window stays put
  const ImGuiIO& io = ImGui::GetIO();
  const float mx = (io.MousePos.x - cv.o.x) / cv.s, my = (io.MousePos.y - cv.o.y) / cv.s;
  const int hs = std::clamp(static_cast<int>(std::floor((mx - x) / cw)), 0, kSeqSteps - 1);
  static int menuStep = 0, lastStep = -1;
  static double lastVal = 0;
  auto valueAt = [&](float py) {
    double v = lo + (hi - lo) * std::clamp(1.0 - (py - y - 3.0) / (h - 6.0), 0.0, 1.0);
    if (bip) v = std::round(v);
    return v;
  };
  static uint64_t stroke = 0;  // one undo step per stroke: the steps it sets go in as one state edit
  if (ImGui::IsItemActivated()) ++stroke;
  if (act && !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    const double v = valueAt(my);
    const int from = lastStep < 0 ? hs : lastStep;
    const int n = std::abs(hs - from);
    const PluginState* cur = t.state(s);
    PluginState st = cur ? *cur : PluginState{};
    bool any = false;
    for (int k = 0; k <= n && cur; ++k) {  // a fast stroke fills the steps it passed over
      const int step = from + (hs > from ? k : -k);
      const double vv = n == 0 || lastStep < 0 ? v : lastVal + (v - lastVal) * static_cast<double>(k) / n;
      const size_t pi = static_cast<size_t>(seqParam(step, field));
      if (const auto d = describeParam(s, t.pid(seqParam(step, field))); d && pi < st.params.size()) {
        const float nv = static_cast<float>(d->clamp(bip ? std::round(vv) : vv));
        if (st.params[pi] != nv) st.params[pi] = nv, any = true;
      }
    }
    if (any) setPluginState(a, t, st, "draw steps", 0x5E0A000000000000ull ^ (e.key * 31u) ^ stroke);
    lastStep = hs, lastVal = v;
  }
  if (ImGui::IsItemDeactivated()) {
    a.doc.endGesture();
    lastStep = -1;
  }
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    const ParamId pid = t.pid(seqParam(hs, field));
    if (const auto d = describeParam(s, pid)) {
      a.doc.endGesture();
      a.doc.setParam(pid, d->def, false);
    }
  }
  if (hov && !act && io.MouseWheel != 0.0f) {
    const ParamId pid = t.pid(seqParam(hs, field));
    const double step = bip ? 1.0 : (io.KeyShift ? 0.01 : 0.05);
    if (const auto d = describeParam(s, pid)) a.doc.setParam(pid, d->clamp(getParam(s, pid).value_or(d->def) + (io.MouseWheel > 0 ? step : -step)), false);
  }
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) menuStep = hs;
  pui::paramMenuItem(a, t.pid(seqParam(menuStep, field)));
  // bars
  const float zero = bip ? Y(0.0) : y + h - 3.0f;
  for (int st = 0; st < kSeqSteps; ++st) {
    const ParamId pid = t.pid(seqParam(st, field));
    const double v = getParam(a.doc.song(), pid).value_or(d0->def);
    const bool on = e.p(seqParam(st, SqOn), 1) >= 0.5f;
    float top = Y(v), base = zero;
    if (top > base) std::swap(top, base);
    if (base - top < 2.0f) top -= 1.0f, base += 1.0f;
    ImU32 col = st == pos ? tint : theme::withAlpha(tint, 0.62f);
    if (!on || st >= len) col = theme::withAlpha(cv.c.textFaint, 0.5f);
    const float bx = x + st * cw;
    cv.dl->AddRectFilled(cv.p(bx + 3.0f, top), cv.p(bx + cw - 3.0f, base), col, cv.d(2.0f));
    if (hov && st == hs) cv.dl->AddRect(cv.p(bx + 1.5f, y + 1.5f), cv.p(bx + cw - 1.5f, y + h - 1.5f), theme::withAlpha(cv.c.text, 0.5f), cv.d(3.0f), 0, 1.0f);
    pui::devItemHere(pid, cv.p(bx + 1.0f, y + 1.0f), cv.p(bx + cw - 1.0f, y + h - 1.0f));
  }
  if (bip) cv.dl->AddLine(cv.p(x + 2.0f, zero), cv.p(x + w - 2.0f, zero), cv.c.gridLine, 1.0f);
  if (hov || act) {
    const double v = getParam(a.doc.song(), t.pid(seqParam(hs, field))).value_or(0);
    nfx::readout(a, nfx::fmt("Step %.0f: ", hs + 1.0) + laneValue(field, v), "drag across to draw, scroll, double-click: reset", w0, w1);
  }
  ImGui::PopID();
  lg::geo("graph", "lane", x, y, w, h);
}

}  // namespace

void seqEditorB(EditTarget& e) {
  if (!e.st) return;
  App& a = *e.a;
  const PluginTarget t = nfx::target(e);
  const int pos = nfx::position(e);
  const int len = std::clamp(e.ip(SqLength, 16), 1, kSeqSteps);
  ImGui::PushID(kType);
  const float extra = noteFxPopoutExtraH();  // cleanup-079: the lane stretches in the pop-out window
  dusk::Canvas cv = nfx::begin(e, kH + extra);
  const ImU32 hot = cv.c.hot, tint = theme::litRole(theme::role::kSnap);
  {
    char live[32];
    if (pos >= 0) std::snprintf(live, sizeof live, "step %d / %d", pos + 1, len);
    else std::snprintf(live, sizeof live, "idle  \xC2\xB7  %d steps", len);
    nfx::titleBand(a, cv, kType, "steps through the held notes", live, pos >= 0);
  }
  const float x0 = nfx::kM, W = nfx::kIW, in = nfx::kPadIn;

  // ---- Settings strip
  float y = nfx::kTop;
  {
    lg::card(cv, "settings", x0, y, W, 76);
    // widths sum to the strip (498 = 572 - 24 - 5 x 10); Velocity gets the room its choice names need
    const float ws[6] = {76, 80, 80, 80, 112, 70};
    float xs[6];
    xs[0] = x0 + in;
    for (int i = 1; i < 6; ++i) xs[i] = xs[i - 1] + ws[i - 1] + 10;
    const char* caps[6] = {"Rate", "Length", "Swing", "Transpose", "Velocity", "Held notes"};
    for (int i = 0; i < 6; ++i) nfx::caption(cv, xs[i], y + 12, caps[i]);
    const float cy = y + 32;
    lg::combo(a, t, cv, SqRate, xs[0], cy, ws[0], nfx::kCtl, nullptr);
    nfx::stepper(a, t, cv, SqLength, xs[1], cy, ws[1], nfx::kCtl, [](double v) { return nfx::fmt("%.0f", std::round(v)); }, "length");
    lg::valueBar(a, t, cv, SqSwing, xs[2], cy, ws[2], nfx::kCtl, "", hot, [](double v) { return nfx::fmt("%.0f%%", v * 100.0); });
    nfx::stepper(a, t, cv, SqTranspose, xs[3], cy, ws[3], nfx::kCtl, [](double v) { return nfx::fmt("%+.0f st", std::round(v)); }, "transpose");
    lg::combo(a, t, cv, SqVelMode, xs[4], cy, ws[4], nfx::kCtl, nullptr);
    if (ImGui::IsItemHovered())
      a.setHint(i18n::tr("Velocity: Step x played scales each step's velocity by how hard the key is played; Step only plays the step velocity"));
    // K-544 (batch 5): the pair alone under its caption (its name "Pass" had no room beside it and showed as "...")
    lg::toggle(a, t, cv, SqThru, xs[5], cy, ws[5], nfx::kCtl, "On", hot);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Pass held notes: the keys you hold sound as well as the steps"));
  }

  // ---- Steps
  y += 76 + nfx::kG;
  {
    char note[32];
    std::snprintf(note, sizeof note, "%s %d", i18n::tr("length"), len);
    nfx::card(cv, "steps", x0, y, W, 316 + extra, "Steps", note);
    const float gx = x0 + in + 52, gw = W - 2 * in - 52, cw = gw / kSeqSteps;
    auto label = [&](float yy, const char* s) { nfx::caption(cv, x0 + in, yy + 6, s); };
    // header: the steps in the length, the playing one lit; numbers every four
    for (int s = 0; s < kSeqSteps; ++s) {
      const float bx = gx + s * cw;
      const ImU32 col = s == pos ? hot : s < len ? theme::mix(cv.c.wellBg, cv.c.text, 0.16f) : cv.c.wellBg;
      cv.dl->AddRectFilled(cv.p(bx + 2, y + 34 + 9), cv.p(bx + cw - 2, y + 34 + 13), col, cv.d(2.0f));
      if (s % 4 == 0) lg::text(cv, app().fontMono, 9.5f, bx + 3, y + 31, cv.c.textFaint, std::to_string(s + 1).c_str());
    }
    // On
    label(y + 52, "On");
    for (int s = 0; s < kSeqSteps; ++s) {
      const int k = seqParam(s, SqOn);
      const ParamId pid = t.pid(k);
      const auto d = describeParam(a.doc.song(), pid);
      if (!d) continue;
      const bool on = e.p(k, 1) >= 0.5f;
      const float bx = gx + s * cw + 1.5f, by = y + 52, bw = cw - 3, bh = 22;
      ImGui::PushID(k);
      const ImVec2 p0 = cv.p(bx, by), p1 = cv.p(bx + bw, by + bh);
      ImGui::SetCursorScreenPos(p0);
      audit::nextGridCell();  // K-544: a step is a grid cell, not a button in a row
      if (ImGui::InvisibleButton("##on", ImVec2(p1.x - p0.x, p1.y - p0.y))) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
      const bool hv = ImGui::IsItemHovered();
      pui::devItemHere(pid);
      pui::paramMenuItem(a, pid, *d);
      if (hv) a.setHint(std::string(i18n::trParam(d->name)) + ": " + (on ? i18n::tr("on") : i18n::tr("off")) + i18n::tr("   (click to switch)"));
      // K-542 (batch 5): each step's switch is the shared on/off face alone (the tint when on, the plain face when off;
      // it was an LED dot, then a dash that read as "off")
      ui::face::toggle(cv.dl, p0, p1, cv.d(3.0f), on, hv, ImGui::IsItemActive(), false, cv.c.led, "seq::on");
      ImGui::PopID();
      lg::geo("btn", "on", bx, by, bw, bh);
    }
    // Note: click steps forward (Shift: back), the wheel steps, right-click opens the menu
    label(y + 80, "Note");
    static const char* sel[10] = {"1", "2", "3", "4", "5", "6", "Lo", "Hi", "All", "Rnd"};
    for (int s = 0; s < kSeqSteps; ++s) {
      const int k = seqParam(s, SqNote);
      const ParamId pid = t.pid(k);
      const auto d = describeParam(a.doc.song(), pid);
      if (!d) continue;
      const int v = std::clamp(e.ip(k), 0, 9);
      const bool on = e.p(seqParam(s, SqOn), 1) >= 0.5f;
      const float bx = gx + s * cw + 1.5f, by = y + 80, bw = cw - 3, bh = 22;
      ImGui::PushID(k);
      const ImVec2 p0 = cv.p(bx, by), p1 = cv.p(bx + bw, by + bh);
      ImGui::SetCursorScreenPos(p0);
      audit::nextGridCell();  // K-544: a step is a grid cell, not a button in a row
      if (ImGui::InvisibleButton("##note", ImVec2(p1.x - p0.x, p1.y - p0.y)))
        a.doc.setParam(pid, (v + (ImGui::GetIO().KeyShift ? 9 : 1)) % 10, false);
      const bool hv = ImGui::IsItemHovered();
      if (hv) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
      if (hv && ImGui::GetIO().MouseWheel != 0.0f) a.doc.setParam(pid, std::clamp(v + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), 0, 9), false);
      pui::devItemHere(pid);
      pui::paramMenuItem(a, pid, *d);
      if (hv) a.setHint(std::string(i18n::trParam(d->name)) + ": " + i18n::tr(d->choices[static_cast<size_t>(v)].c_str()) + i18n::tr("   (click: next, Shift+click: previous, scroll)"));
      cv.dl->AddRectFilled(p0, p1, theme::withAlpha(tint, on ? 0.28f : 0.08f), cv.d(4.0f));
      cv.dl->AddRect(p0, p1, theme::withAlpha(tint, hv ? 0.9f : 0.5f), cv.d(4.0f), 0, 1.0f);
      ImGui::PushFont(app().fontMonoBold, cv.font(10.5f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.5f), p0, p1, on ? cv.c.textHi : cv.c.textFaint, sel[v]);
      ImGui::PopFont();
      ImGui::PopID();
      lg::geo("btn", "note", bx, by, bw, bh);
    }
    // Lane tabs and the lane
    int& shown = laneShown(e.key);
    shown = std::clamp(shown, 0, 2);
    static const char* const kTabs[3] = {"Velocity", "Gate", "Octave"};
    static const int kField[3] = {SqVelocity, SqGate, SqOctave};
    // K-542 (batch 5): one choice of three is one track (they were lit buttons 4 px apart)
    const ImVec2 ta = cv.p(gx, y + 114), tb = cv.p(gx + 270.0f, y + 138);
    dusk::segTrack(cv, ta, tb);
    for (int i = 0; i < 3; ++i) {
      ImGui::PushID(i + 0x5300);
      const ImVec2 p0 = cv.p(gx + 90.0f * static_cast<float>(i), y + 114), p1 = cv.p(gx + 90.0f * static_cast<float>(i + 1), y + 138);
      ImGui::SetCursorScreenPos(p0);
      if (ImGui::InvisibleButton(kTabs[i], ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)))) shown = i;
      const bool hv = ImGui::IsItemHovered();
      if (hv) a.setHint(i18n::tr("Lane shown under the notes"));
      dusk::segInTrack(cv, ta, tb, 3, i, shown == i, hv, ImGui::IsItemActive(), false, hot, i18n::tr(kTabs[i]), lg::kFBody, "seq::lane");
      lg::geo("btn", kTabs[i], gx + 90.0f * static_cast<float>(i), y + 114, 90.0f, 24);
      if (a11ytree::collecting()) {  // K-475 A8c: the lane tabs, the shown one selected
        a11ytree::node(a11y::Role::Tab, i18n::tr(kTabs[i]));
        if (shown == i) a11ytree::states(a11y::state::Selected);
      }
      ImGui::PopID();
    }
    {
      const int st = pos >= 0 ? pos : 0;
      const std::string r = nfx::fmt("step %.0f: ", st + 1.0) + laneValue(kField[shown], e.p(seqParam(st, kField[shown]), 0));
      nfx::rowTextRight(cv, app().fontMono, 10.5f, x0 + W - in, y + 114, 24, cv.c.textDim, r.c_str());
    }
    stepLane(a, t, cv, e, kField[shown], gx, y + 146, gw, 116 + extra, pos, len, tint);
    // Tie
    label(y + 270 + extra, "Tie");
    for (int s = 0; s < kSeqSteps; ++s) {
      const int k = seqParam(s, SqTie);
      const ParamId pid = t.pid(k);
      const auto d = describeParam(a.doc.song(), pid);
      if (!d) continue;
      const bool tie = e.p(k) >= 0.5f;
      const float bx = gx + s * cw + 1.5f, by = y + 270 + extra, bw = cw - 3, bh = 22;
      ImGui::PushID(k);
      const ImVec2 p0 = cv.p(bx, by), p1 = cv.p(bx + bw, by + bh);
      ImGui::SetCursorScreenPos(p0);
      audit::nextGridCell();  // K-544: a step is a grid cell, not a button in a row
      if (ImGui::InvisibleButton("##tie", ImVec2(p1.x - p0.x, p1.y - p0.y))) a.doc.setParam(pid, tie ? 0.0 : 1.0, false);
      const bool hv = ImGui::IsItemHovered();
      pui::devItemHere(pid);
      pui::paramMenuItem(a, pid, *d);
      if (hv) a.setHint(std::string(i18n::trParam(d->name)) + ": " + (tie ? i18n::tr("on") : i18n::tr("off")) + i18n::tr("   (a tie holds the note before through this step)"));
      lg::face(cv, p0, p1, tie, hv, hot);
      if (tie) lg::faceLabel(cv, p0, p1, true, hv, hot, i18n::tr("Tie"), 10.0f);
      ImGui::PopID();
      lg::geo("btn", "tie", bx, by, bw, bh);
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
