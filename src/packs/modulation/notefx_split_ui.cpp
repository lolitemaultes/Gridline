// Gridline — "modulation" pack: Key Zones editor (gl.split), round 22 option B "Map and table", 600 x 392.
//   Map: the four zones as bars over the whole keyboard (0..127), the keys of the zones that are on lit in
//        their colour. A bar is a graph: press near a zone's end and drag sideways to move that end (up and
//        down picks the zone row), the wheel moves the nearer end, a double-click resets the zone's keys.
//   Zones: one row per zone: the switch (Zone N), low and high key, transpose, the velocity range as one bar
//        with two ends, and the channel it plays on; the overlap rule (all matching / first matching) in the
//        card's header.
// The highlighted zone is per-person view state.
#include <algorithm>
#include <cmath>
#include <map>
#include "modulation_ui.h"
#include "notefx_ui.h"

namespace gl::packs::modulation {

namespace {

constexpr float kH = 392.0f;
constexpr const char* kType = "gl.split";

ImU32 zoneColour(int z) {
  static const uint32_t kRoles[kSplitZones] = {theme::role::kDraw, theme::role::kGraph, theme::role::kSnap, theme::role::kMute};
  return theme::litRole(kRoles[std::clamp(z, 0, kSplitZones - 1)]);
}

int& zoneShown(uint64_t key) {
  static std::map<uint64_t, int> m;
  return m[key];
}

}  // namespace

void splitEditorB(EditTarget& e) {
  if (!e.st) return;
  App& a = *e.a;
  const PluginTarget t = nfx::target(e);
  int& sel = zoneShown(e.key);
  sel = std::clamp(sel, 0, kSplitZones - 1);
  bool on[kSplitZones];
  int lo[kSplitZones], hi[kSplitZones], nOn = 0;
  for (int z = 0; z < kSplitZones; ++z) {
    on[z] = e.p(splitParam(z, SpOn)) >= 0.5f;
    lo[z] = std::clamp(e.ip(splitParam(z, SpLow)), 0, 127);
    hi[z] = std::clamp(e.ip(splitParam(z, SpHigh), 127), 0, 127);
    nOn += on[z] ? 1 : 0;
  }
  ImGui::PushID(kType);
  dusk::Canvas cv = nfx::begin(e, kH);
  const ImU32 hot = cv.c.hot;
  nfx::titleBand(a, cv, kType, "splits the keyboard across zones and channels");
  const float x0 = nfx::kM, W = nfx::kIW, in = nfx::kPadIn;
  float y = nfx::kTop;

  // ---- Map
  {
    char note[40];
    std::snprintf(note, sizeof note, i18n::tr("%d of 4 zones on"), nOn);
    nfx::card(cv, "map", x0, y, W, 120, "Map", note);
    const float mx0 = x0 + in, mw = W - 2 * in, my0 = y + 34, mh = 30;
    const std::pair<ImVec2, ImVec2> wr_ = dusk::well(cv, mx0, my0, mw, mh);
  const ImVec2 w0 = wr_.first, w1 = wr_.second;
    const float rh = (mh - 6.0f) / kSplitZones;
    auto keyX = [&](double k) { return mx0 + 2.0f + static_cast<float>(k / 128.0) * (mw - 4.0f); };
    for (int z = 0; z < kSplitZones; ++z) {
      if (!on[z]) continue;
      const float yy = my0 + 3.0f + z * rh;
      cv.dl->AddRectFilled(cv.p(keyX(std::min(lo[z], hi[z])), yy + 1.0f), cv.p(keyX(std::max(lo[z], hi[z]) + 1), yy + rh - 1.0f),
                           theme::withAlpha(zoneColour(z), z == sel ? 0.9f : 0.5f), cv.d(2.0f));
    }
    const nfx::KeyGeom g = nfx::keyGeom(mx0, y + 68, mw, 34, 0, 127);
    nfx::drawKeys(cv, g, [&](int k) -> ImU32 {
      for (int z = 0; z < kSplitZones; ++z)
        if (on[z] && k >= std::min(lo[z], hi[z]) && k <= std::max(lo[z], hi[z])) return theme::withAlpha(zoneColour(z), 0.75f);
      return 0;
    });
    lg::geo("graph", "map", mx0, my0, mw, mh);
    lg::geo("graph", "keyboard", g.x, g.y, g.w, g.h);
    // the map as a graph
    ImGui::SetCursorScreenPos(w0);
    ImGui::InvisibleButton("##map", ImVec2(w1.x - w0.x, w1.y - w0.y));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    const ImGuiIO& io = ImGui::GetIO();
    const float px = (io.MousePos.x - cv.o.x) / cv.s, py = (io.MousePos.y - cv.o.y) / cv.s;
    const int key = std::clamp(static_cast<int>(std::floor((px - mx0 - 2.0f) / (mw - 4.0f) * 128.0f)), 0, 127);
    const int row = std::clamp(static_cast<int>(std::floor((py - my0 - 3.0f) / rh)), 0, kSplitZones - 1);
    static int grabEnd = 0;  // 0 low, 1 high
    auto nearerEnd = [&](int z) { return std::abs(key - lo[z]) <= std::abs(key - hi[z]) ? 0 : 1; };
    if (ImGui::IsItemActivated()) sel = row, grabEnd = nearerEnd(row);
    if (act) {
      if (row != sel && !io.KeyShift) sel = row, grabEnd = nearerEnd(row);
      const ParamId pid = t.pid(splitParam(sel, grabEnd ? SpHigh : SpLow));
      if (getParam(a.doc.song(), pid).value_or(-1) != key) a.doc.setParam(pid, key, true);
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (hov && !act && io.MouseWheel != 0.0f) {
      const int end = nearerEnd(row);
      const ParamId pid = t.pid(splitParam(row, end ? SpHigh : SpLow));
      a.doc.setParam(pid, std::clamp((end ? hi[row] : lo[row]) + (io.MouseWheel > 0 ? 1 : -1), 0, 127), false);
    }
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      a.doc.endGesture();
      a.doc.beginGroup("reset zone keys");  // both ends, one undo step
      for (int f : {SpLow, SpHigh})
        if (const auto d = describeParam(a.doc.song(), t.pid(splitParam(row, f)))) a.doc.setParam(t.pid(splitParam(row, f)), d->def, false);
      a.doc.endGroup();
    }
    static int menuParam = 0;
    if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) menuParam = splitParam(row, nearerEnd(row) ? SpHigh : SpLow);
    pui::paramMenuItem(a, t.pid(menuParam));
    for (int z = 0; z < kSplitZones; ++z) {
      const float yy = my0 + 3.0f + z * rh;
      pui::devItemHere(t.pid(splitParam(z, SpLow)), cv.p(mx0, yy), cv.p(mx0 + mw, yy + rh));
    }
    if (hov || act) {
      const int z = act ? sel : row;
      const std::string r = nfx::fmt(i18n::tr("Zone %.0f: "), z + 1.0) + nfx::noteName(lo[z]) + " - " + nfx::noteName(hi[z]) + "  \xC2\xB7  " +
                            i18n::tr("pointer") + " " + nfx::noteName(key);
      nfx::readout(a, r, "drag a zone's end, scroll, double-click: reset");
    }
  }

  // ---- Zones table
  y += 120 + nfx::kG;
  {
    nfx::card(cv, "zones", x0, y, W, 194, "Zones");
    static const char* const kOverlap[2] = {"All matching", "First matching"};
    lg::seg(a, t, cv, SpMode, x0 + W - in - 260, y + 6, 260, 22, kOverlap, 2, false, hot, false, "overlap", lg::kFValue);
    const float colW[5] = {80, 118, 84, 100, 0};
    float xs[5], ws[5];
    float xx = x0 + in;
    const float rest = W - 2 * in - (80 + 118 + 84 + 100) - 8 * 4;
    static const char* const kCols[5] = {"Zone", "Keys", "Transpose", "Velocity", "Plays on"};
    for (int i = 0; i < 5; ++i) {
      ws[i] = colW[i] > 0 ? colW[i] : rest;
      xs[i] = xx;
      nfx::caption(cv, xx, y + 36, kCols[i]);
      xx += ws[i] + 8;
    }
    for (int z = 0; z < kSplitZones; ++z) {
      const float yy = y + 56 + z * 33;
      const ImU32 zc = zoneColour(z);
      if (z == sel) cv.dl->AddRectFilled(cv.p(x0 + 6, yy - 4), cv.p(x0 + W - 6, yy + 30), theme::withAlpha(cv.c.text, 0.04f), cv.d(4.0f));
      ImGui::PushID(z + 0x7300);
      // the zone switch
      {
        const int k = splitParam(z, SpOn);
        const ParamId pid = t.pid(k);
        const ImVec2 p0 = cv.p(xs[0], yy), p1 = cv.p(xs[0] + ws[0], yy + nfx::kCtl);
        ImGui::SetCursorScreenPos(p0);
        if (ImGui::InvisibleButton("##zon", ImVec2(p1.x - p0.x, p1.y - p0.y))) a.doc.setParam(pid, on[z] ? 0.0 : 1.0, false), sel = z;
        const bool hv = ImGui::IsItemHovered();
        pui::devItemHere(pid);
        pui::paramMenuItem(a, pid);
        if (hv) a.setHint(nfx::fmt(i18n::tr("Zone %.0f"), z + 1.0) + ": " + (on[z] ? i18n::tr("on (click to switch it off)") : i18n::tr("off (click to switch it on)")));
        lg::face(cv, p0, p1, z == sel, hv, zc);
        const ImVec2 lc(p0.x + cv.d(12.0f), (p0.y + p1.y) * 0.5f);
        if (on[z]) cv.dl->AddCircleFilled(lc, cv.d(3.4f), zc, 14);
        else {
          cv.dl->AddCircleFilled(lc, cv.d(3.2f), cv.c.fieldBg, 14);
          cv.dl->AddCircle(lc, cv.d(3.2f), cv.c.textFaint, 14, 1.0f);
        }
        const std::string nm = nfx::fmt(i18n::tr("Zone %.0f"), z + 1.0);
        ImGui::PushFont(z == sel ? app().fontBold : nullptr, cv.font(lg::kFBody));
        cv.dl->AddText(ImVec2(p0.x + cv.d(22.0f), theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), p0.y, p1.y - p0.y)), z == sel ? zc : cv.c.textDim,
                       nm.c_str());
        ImGui::PopFont();
        lg::geo("btn", "zone", xs[0], yy, ws[0], nfx::kCtl);
      }
      const ImU32 tc = on[z] ? 0 : cv.c.textFaint;
      const float kw = ws[1] / 2 - 3;
      auto noteFmt = [](double v) { return nfx::noteName(std::clamp(static_cast<int>(std::lround(v)), 0, 127)); };
      if (nfx::valueField(a, t, cv, splitParam(z, SpLow), xs[1], yy, kw, nfx::kCtl, noteFmt, tc, "lowkey")) sel = z;
      if (nfx::valueField(a, t, cv, splitParam(z, SpHigh), xs[1] + kw + 6, yy, kw, nfx::kCtl, noteFmt, tc, "highkey")) sel = z;
      nfx::stepper(a, t, cv, splitParam(z, SpTranspose), xs[2], yy, ws[2], nfx::kCtl, [](double v) { return nfx::fmt("%+.0f", std::round(v)); }, "transpose");
      nfx::rangeBar(a, t, cv, splitParam(z, SpVelLow), splitParam(z, SpVelHigh), xs[3], yy, ws[3], nfx::kCtl, zc,
                    [](double l, double h) { return nfx::fmt("%.0f", l * 100.0) + nfx::fmt("-%.0f%%", h * 100.0); }, !on[z], "velocity");
      nfx::targetField(e, cv, z, xs[4], yy, ws[4], nfx::kCtl, "This channel", !on[z]);
      ImGui::PopID();
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
