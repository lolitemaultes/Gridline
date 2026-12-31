// Gridline — "modulation" pack: Key Remap editor (gl.keymap), round 22 option B "Input to output", 600 x 474.
//   Where each key lands: the input octave (C4..B4) over the output keys with the scale lit; a line from each
//          input key to where the engine sends it (KeyMapper::process: key + offset + shift + 12 x octave, then the
//          snap search: Nearest looks up first at each distance, Up only up, Down only down); a muted key has a
//          cross. Click an input key to pick it (its offset stepper and Mute below, with where it lands), drag a
//          line's end along the output keys to move it, scroll on a key to step its offset, double-click resets it.
//   Key, scale and shift: Root, Scale, Output (mapped only / + original), Snap, Shift, Octave, and Key from
//          (K-477 H4: its own key, the song's key or the chord lane's tones, with what the song has now).
// The picked key is per-person view state.
#include <algorithm>
#include <cmath>
#include <map>
#include "../../core/Harmony.h"
#include "../../core/SongTools.h"
#include "modulation_ui.h"
#include "notefx_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation {

namespace {

constexpr float kH = 474.0f;
constexpr const char* kType = "gl.keymap";

struct Mapping {
  int root = 0, snap = 0, shift = 0;
  unsigned mask = 0xFFF;
  int ofs[12] = {};
  bool inScale(int p) const { return (mask >> (((p - root) % 12 + 12) % 12)) & 1u; }
  // Where key p lands (the engine's order), -1 when muted; `snapped` tells whether the snap moved it.
  int land(int p, bool* snapped = nullptr) const {
    const int o = ofs[((p % 12) + 12) % 12];
    if (o <= -13) return -1;
    int q = p + o + shift;
    if (snapped) *snapped = false;
    if (snap > 0 && !inScale(q)) {
      int best = q;
      for (int d = 1; d < 12; ++d) {
        if ((snap == 1 || snap == 2) && inScale(q + d)) {
          best = q + d;
          break;
        }
        if ((snap == 1 || snap == 3) && inScale(q - d)) {
          best = q - d;
          break;
        }
      }
      if (snapped) *snapped = best != q;
      q = best;
    }
    return q;
  }
};

int& picked(uint64_t key) {
  static std::map<uint64_t, int> m;
  return m.try_emplace(key, -1).first->second;
}

}  // namespace

void keymapEditorB(EditTarget& e) {
  if (!e.st) return;
  App& a = *e.a;
  const PluginTarget t = nfx::target(e);
  const auto& sc = scales();
  Mapping mp;
  mp.root = std::clamp(e.ip(KmRoot), 0, 11);
  const int scaleIdx = gl::clampSafe(e.ip(KmScale), 0, static_cast<int>(sc.size()) - 1);
  mp.mask = sc[static_cast<size_t>(scaleIdx)].mask;
  mp.snap = std::clamp(e.ip(KmSnap), 0, 3);
  mp.shift = e.ip(KmTranspose) + 12 * e.ip(KmOctave);
  // K-477 H4: Key from the song: the map shows the song's key (or chord) at the playhead, as the engine plays it
  // there (the chord's tones, else the key; a song source snaps to the nearest when Snap is Off).
  const int src = std::clamp(e.ip(KmSource), 0, 2);
  std::string follows;
  bool fromChord = false;
  if (src != KsOwn) {
    const Song& song = a.doc.song();
    const Tick at = static_cast<Tick>(a.engine.position());
    if (const HarmonyChord* c = src == KsChordTones ? harmony::chordAt(song.harmony, at) : nullptr) {
      const auto pc = harmony::pitchClasses(c->spell);
      unsigned m = 0;
      for (int k = 0; k < 12; ++k)
        if (pc[static_cast<size_t>(k)]) m |= 1u << k;
      mp.root = 0, mp.mask = m, fromChord = true;
      follows = harmony::format(c->spell);
    } else if (const ops::KeyAt k = ops::keyAt(song, at); k.found()) {
      mp.root = std::clamp(k.root, 0, 11);
      mp.mask = sc[static_cast<size_t>(gl::clampSafe(k.scale, 0, static_cast<int>(sc.size()) - 1))].mask;
      follows = ops::keyName(k.root, k.scale);
    }
    if (!follows.empty() && mp.snap == 0) mp.snap = 1;
  }
  for (int k = 0; k < 12; ++k) mp.ofs[k] = e.ip(KmMap + k);
  int& pick = picked(e.key);
  if (pick < 0 || pick > 11) {  // first look: the first key that does something, else C
    pick = 0;
    for (int k = 0; k < 12; ++k)
      if (mp.ofs[k] != 0) {
        pick = k;
        break;
      }
  }
  ImGui::PushID(kType);
  dusk::Canvas cv = nfx::begin(e, kH);
  const ImU32 hot = cv.c.hot;
  nfx::titleBand(a, cv, kType, "moves or mutes each key, snaps to a scale");
  const float x0 = nfx::kM, W = nfx::kIW, in = nfx::kPadIn;
  float y = nfx::kTop;

  // ---- Where each key lands
  {
    std::string note = std::string(nfx::noteNameOf(mp.root)) + " " + i18n::tr(sc[static_cast<size_t>(scaleIdx)].name);
    if (mp.mask == 0xFFF) note = i18n::tr("no scale (chromatic)");
    if (!follows.empty()) note = std::string(i18n::tr(fromChord ? "the chord's tones:" : "the song's key:")) + " " + follows;
    nfx::card(cv, "lands", x0, y, W, 238, "Where each key lands", note.c_str());
    const float capW = nfx::captionColumn(cv, {"In", "Out"}, 40), kx = x0 + in + capW, kw = W - 2 * in - capW;
    int qlo = 55, qhi = 74;
    for (int p = 60; p < 72; ++p)
      if (const int q = mp.land(p); q >= 0) qlo = std::min(qlo, q - 2), qhi = std::max(qhi, q + 2);
    qlo = std::max(0, qlo), qhi = std::min(127, qhi);
    while (nfx::isBlack(qlo)) --qlo;
    while (nfx::isBlack(qhi)) ++qhi;
    const nfx::KeyGeom gin = nfx::keyGeom(kx, y + 34, kw, 40, 55, 74), gout = nfx::keyGeom(kx, y + 152, kw, 40, qlo, qhi);
    nfx::caption(cv, x0 + in, y + 48, "In");
    nfx::caption(cv, x0 + in, y + 166, "Out");
    const int pickedKey = 60 + pick;
    nfx::drawKeys(cv, gin, [&](int k) { return k >= 60 && k < 72 ? (k == pickedKey ? hot : theme::withAlpha(hot, 0.55f)) : 0; }, 0.45f, pickedKey);
    nfx::drawKeys(cv, gout, [&](int k) { return mp.mask != 0xFFF && mp.inScale(k) ? theme::withAlpha(hot, 0.45f) : 0; });
    lg::geo("graph", "inkeys", gin.x, gin.y, gin.w, gin.h);
    lg::geo("graph", "outkeys", gout.x, gout.y, gout.w, gout.h);
    // the lines
    for (int p = 60; p < 72; ++p) {
      const ImVec2 a0 = cv.p(gin.cx(p), y + 78);
      const int q = mp.land(p);
      if (q < 0) {
        ui::drawIconBox(cv.dl, ui::Icon::Close, ImVec2(a0.x, a0.y + cv.d(10.0f)), cv.d(16.0f), cv.c.danger);  // K-600
        continue;
      }
      const ImVec2 a1 = cv.p(gout.cx(q), y + 148);
      const bool sel = p == pickedKey;
      const ImU32 col = sel ? hot : theme::withAlpha(cv.c.text, 0.45f);
      ImVec2 pts[21];
      for (int i = 0; i <= 20; ++i) {
        const float u = static_cast<float>(i) / 20.0f, sm = u * u * (3 - 2 * u);
        pts[i] = ImVec2(a0.x + (a1.x - a0.x) * sm, a0.y + (a1.y - a0.y) * u);
      }
      cv.dl->AddPolyline(pts, 21, col, 0, cv.d(sel ? 1.8f : 1.2f));
      cv.dl->AddCircleFilled(a1, cv.d(2.4f), col, 10);
    }
    // input keys: click picks, the wheel steps the offset, a double-click resets it, right-click opens its menu
    const ImGuiIO& io = ImGui::GetIO();
    const float mx = (io.MousePos.x - cv.o.x) / cv.s, my = (io.MousePos.y - cv.o.y) / cv.s;
    static int menuKey = 0;
    {
      ImGui::SetCursorScreenPos(cv.p(gin.x, gin.y));
      ImGui::InvisibleButton("##inkeys", cv.sz(gin.w, gin.h));
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Input keys"));  // K-475 A8c
      const bool hov = ImGui::IsItemHovered();
      if (hov && !ui::wheelPaneScrolls()) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);  // the wheel steps the key, the panel stays
      const int k = gin.keyAt(mx, my);
      const int pc = k >= 60 && k < 72 ? k - 60 : -1;
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && pc >= 0) pick = pc;
      if (hov && pc >= 0) {
        const ParamId pid = t.pid(KmMap + pc);
        if (io.MouseWheel != 0.0f)
          if (const auto d = describeParam(a.doc.song(), pid))
            a.doc.setParam(pid, d->clamp(std::round(getParam(a.doc.song(), pid).value_or(0)) + (io.MouseWheel > 0 ? 1 : -1)), false);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) a.doc.setParam(pid, 0.0, false);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) menuKey = pc;
        bool snapped = false;
        const int q = mp.land(60 + pc, &snapped);
        const std::string r = std::string(nfx::noteNameOf(pc)) + ": " +
                              (q < 0 ? std::string(i18n::tr("muted")) : nfx::fmt("%+.0f st", mp.ofs[pc]) + ", " + i18n::tr("lands on") + " " +
                                                                         nfx::noteName(q) + (snapped ? i18n::tr(" (snapped)") : ""));
        nfx::readout(a, r, "click: pick, scroll: offset, double-click: reset", cv.p(gin.x, gin.y), cv.p(gin.x + gin.w, gin.y + gin.h));
      }
      pui::paramMenuItem(a, t.pid(KmMap + menuKey));
      for (int pc2 = 0; pc2 < 12; ++pc2) {
        float kx0, ky0, kx1, ky1;
        gin.rect(60 + pc2, kx0, ky0, kx1, ky1);
        pui::devItemHere(t.pid(KmMap + pc2), cv.p(kx0, ky0), cv.p(kx1, ky1));
      }
    }
    // output keys: a drag from the picked key's line end moves it to the key under the pointer
    {
      ImGui::SetCursorScreenPos(cv.p(gout.x, y + 136));
      ImGui::InvisibleButton("##outkeys", cv.sz(gout.w, gout.y + gout.h - (y + 136)));
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Output keys"));  // K-475 A8c
      const bool act = ImGui::IsItemActive(), hov = ImGui::IsItemHovered();
      if (ImGui::IsItemActivated()) {  // grab the nearest line end
        float best = 1e9f;
        for (int p = 60; p < 72; ++p)
          if (const int q = mp.land(p); q >= 0) {
            const float dx = std::fabs(gout.cx(q) - mx);
            if (dx < best) best = dx, pick = p - 60;
          }
      }
      if (act) {
        const int k = gout.keyAt(mx, gl::clampSafe(my, gout.y + 1.0f, gout.y + gout.h - 1.0f));
        if (k >= 0) {
          const int p = 60 + pick;
          const int ofs = std::clamp(k - p - mp.shift, -12, 12);
          const ParamId pid = t.pid(KmMap + pick);
          if (getParam(a.doc.song(), pid).value_or(0) != ofs) a.doc.setParam(pid, ofs, true);
        }
      }
      if (ImGui::IsItemDeactivated()) a.doc.endGesture();
      if (hov && !act) {
        const int k = gout.keyAt(mx, gl::clampSafe(my, gout.y + 1.0f, gout.y + gout.h - 1.0f));
        if (k >= 0) nfx::readout(a, nfx::noteName(k) + (mp.mask != 0xFFF && mp.inScale(k) ? i18n::tr(" (in the scale)") : ""), "drag a line's end to move that key", cv.p(gout.x, y + 136), cv.p(gout.x + gout.w, gout.y + gout.h));
      }
    }
    // the picked key's offset, mute and landing
    const float fy = y + 200;
    {
      const std::string cap = std::string(i18n::tr("Key")) + " " + nfx::noteNameOf(pick);
      nfx::rowText(cv, app().fontBold, lg::kFCap, x0 + in, fy, 24, cv.c.textDim, lg::upper(cap.c_str()).c_str());
      nfx::stepper(a, t, cv, KmMap + pick, x0 + in + 64, fy, 120, 24, [](double v) { return v <= -13 ? std::string("muted") : nfx::fmt("%+.0f st", std::round(v)); },
                   "offset");
      const ParamId pid = t.pid(KmMap + pick);
      const bool muted = mp.ofs[pick] <= -13;
      static std::map<uint64_t, int> before;  // the offset a key had before it was muted (this session)
      ImGui::PushID(pick + 0x6100);
      // K-542: Mute is an [Off | On] pair in the danger colour beside its name (it was a face with a red dot)
      dusk::OnOffOpts oo;
      oo.accent = cv.c.danger, oo.fontPt = lg::kFBody, oo.markDev = false;
      const int side = dusk::onOffDraw(cv, "##mute", x0 + in + 194, fy, 116, 24, "Mute", muted, oo, [&](int) {
        pui::paramMenuItem(a, pid);
        if (ImGui::IsItemHovered()) a.setHint(cap + ": " + (muted ? i18n::tr("muted (click Off to play it again)") : i18n::tr("plays (click On to mute it)")));
      });
      if (side == 0 && muted) a.doc.setParam(pid, before.count(e.key * 16 + static_cast<uint64_t>(pick)) ? before[e.key * 16 + static_cast<uint64_t>(pick)] : 0, false);
      if (side == 1 && !muted) before[e.key * 16 + static_cast<uint64_t>(pick)] = mp.ofs[pick], a.doc.setParam(pid, -13.0, false);
      ImGui::PopID();
      lg::geo("btn", "mute", x0 + in + 194, fy, 116, 24);
      bool snapped = false;
      const int q = mp.land(60 + pick, &snapped);
      const std::string r = q < 0 ? std::string(i18n::tr("muted: plays nothing"))
                                  : std::string(i18n::tr("lands on")) + " " + nfx::noteName(q) + (snapped ? i18n::tr(" (snapped)") : "");
      nfx::rowTextRight(cv, app().fontMono, 10.5f, x0 + W - in, fy, 24, q < 0 ? cv.c.danger : hot, r.c_str());
    }
  }

  // ---- Key, scale and shift
  y += 238 + nfx::kG;
  {
    nfx::card(cv, "keyscale", x0, y, W, 158, "Key  \xC2\xB7  Scale  \xC2\xB7  Shift");
    const float cw = (W - 2 * in - 3 * 10) / 4.0f;
    float xs[4];
    for (int i = 0; i < 4; ++i) xs[i] = x0 + in + i * (cw + 10);
    nfx::caption(cv, xs[0], y + 34, "Root");
    lg::combo(a, t, cv, KmRoot, xs[0], y + 52, cw, nfx::kCtl, nullptr);
    nfx::caption(cv, xs[1], y + 34, "Scale");
    lg::combo(a, t, cv, KmScale, xs[1], y + 52, cw * 2 + 10, nfx::kCtl, nullptr);
    nfx::caption(cv, xs[3], y + 34, "Output");
    lg::combo(a, t, cv, KmMulti, xs[3], y + 52, cw, nfx::kCtl, nullptr);
    static const char* const kSnap[4] = {"Off", "Nearest", "Up", "Down"};
    lg::seg(a, t, cv, KmSnap, xs[0], y + 86, cw * 2 + 10, nfx::kCtl, kSnap, 4, false, hot, false, "snap", lg::kFValue);
    nfx::stepper(a, t, cv, KmTranspose, xs[2], y + 86, cw, nfx::kCtl, [](double v) { return nfx::fmt("Shift %+.0f st", std::round(v)); }, "shift", false, lg::kFValue);
    nfx::stepper(a, t, cv, KmOctave, xs[3], y + 86, cw, nfx::kCtl, [](double v) { return nfx::fmt("Octave %+.0f", std::round(v)); }, "octave", false, lg::kFValue);
    // K-477 H4: Key from, and what it follows here (the song's key or chord at the playhead, when it has them).
    static const char* const kFrom[3] = {"Own key", "Song key", "Chord tones"};
    lg::seg(a, t, cv, KmSource, xs[0], y + 120, cw * 2 + 10, nfx::kCtl, kFrom, 3, false, hot, false, "keyfrom", lg::kFValue);
    std::string says;
    if (src == KsOwn) says = i18n::tr("plays its own Root and Scale");
    else if (follows.empty()) says = i18n::tr("the song has no key here: plays its own");
    else says = std::string(i18n::tr(fromChord ? "snaps to the chord here:" : "snaps to the song's key here:")) + " " + follows;
    nfx::rowTextRight(cv, app().fontMono, 10.5f, x0 + W - in, y + 120, nfx::kCtl, src == KsOwn ? cv.c.textDim : hot, says.c_str(), lg::kFValue);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
