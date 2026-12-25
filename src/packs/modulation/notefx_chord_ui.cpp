// Gridline — "modulation" pack: Chord Generator editor (gl.chord), round 22 option B "Chord families and strum
// graph", 600 x 560.
//   Chord: the eighteen shapes in family rows (triads; sixths and sevenths; ninths; stacks), then "Lane chord"
//          (K-477 H4: the chord lane's chord, voiced from the key; previewed with the chord at the playhead);
//   Voicing: the keyboard (C3..B5) with the voiced notes lit for a played C4 and an interval tag over each
//            (chordVoicing: inversions, Drop 2 / Open / Wide, the bass octave), then Inversion, Voicing, Bass;
//   Strum and level: Strum, Vel spread, Transpose, the strum order, and a graph of when and how hard each
//            note starts (ChordGenerator::chord: note k starts k x strum later at 1 - spread x k / n of the
//            played velocity). The graph is a pad: drag sideways for Strum, up and down for Vel spread, the wheel
//            steps the order.
#include <algorithm>
#include <cmath>
#include "../../core/Harmony.h"
#include "modulation_dsp.h"
#include "modulation_ui.h"
#include "notefx_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation {

namespace {

constexpr float kH = 560.0f;
constexpr const char* kType = "gl.chord";

struct Family {
  const char* name;
  int idx[6];
  int n;
};
const Family kFamilies[4] = {{"Triads", {0, 1, 5, 6, 7, 8}, 6},
                             {"Sixths, sevenths", {9, 10, 2, 3, 4, 0}, 5},
                             {"Ninths", {11, 12, 13, 0, 0, 0}, 3},
                             {"Stacks", {14, 15, 16, 17, kChLaneChord, 0}, 5}};

// The interval's name from the root: by pitch class, a ninth or eleventh where the shape reaches past the octave.
std::string intervalTag(int v, const ChordShape& sh) {
  static const char* pc[12] = {"R", "b2", "2", "b3", "3", "4", "b5", "5", "#5", "6", "b7", "7"};
  const int c = ((v % 12) + 12) % 12;
  bool wide = false;
  for (int i = 0; i < sh.count; ++i) wide = wide || (sh.notes[i] >= 12 && sh.notes[i] % 12 == c);
  if (wide && c == 2) return "9";
  if (wide && c == 5) return "11";
  return pc[c];
}

}  // namespace

void chordEditorB(EditTarget& e) {
  if (!e.st) return;
  App& a = *e.a;
  const PluginTarget t = nfx::target(e);
  const PluginState st = *e.st;
  const auto& shapes = chordShapes();
  const int cur = gl::clampSafe(e.ip(ChType), 0, kChLaneChord);
  const bool laneChord = cur == kChLaneChord;
  float iv[8];
  int n = chordVoicing(st, iv);
  // K-477 H4: "Lane chord" previews the lane's chord at the playhead (else the lane's first chord) from C4.
  const HarmonyChord* laneAt = nullptr;
  if (laneChord) {
    const Harmony& hh = a.doc.song().harmony;
    laneAt = harmony::chordAt(hh, static_cast<Tick>(a.engine.position()));
    if (!laneAt && !hh.chords.empty()) laneAt = &*std::min_element(hh.chords.begin(), hh.chords.end(), [](const HarmonyChord& x, const HarmonyChord& y) { return x.start < y.start; });
    if (laneAt) {
      const auto pc = harmony::pitchClasses(laneAt->spell);
      uint16_t mask = 0;
      for (int k = 0; k < 12; ++k)
        if (pc[static_cast<size_t>(k)]) mask = static_cast<uint16_t>(mask | (1u << k));
      const int bass = ((laneAt->spell.bass >= 0 ? laneAt->spell.bass : laneAt->spell.root) % 12 + 12) % 12;
      n = std::max(1, laneChordVoicing(st, 60, mask, bass, iv));
    }
  }
  const char* const curName = laneChord ? "Lane chord" : shapes[static_cast<size_t>(cur)].name;
  const int tr = e.ip(ChTranspose);
  ImGui::PushID(kType);
  dusk::Canvas cv = nfx::begin(e, kH);
  const ImU32 hot = cv.c.hot;
  nfx::titleBand(a, cv, kType, "one key plays a whole chord");
  const float x0 = nfx::kM, W = nfx::kIW, in = nfx::kPadIn;

  // ---- Chord families
  float y = nfx::kTop;
  {
    char note[64];
    if (laneChord)
      std::snprintf(note, sizeof note, "%s  \xC2\xB7  %s", i18n::tr(curName), i18n::tr(laneAt ? "from the song" : "the song has no chords"));
    else
      std::snprintf(note, sizeof note, "%s  \xC2\xB7  %s", i18n::tr(curName), i18n::plural(n, "%d note", "%d notes").c_str());
    nfx::card(cv, "chord", x0, y, W, 158, "Chord", note);
    const float lw = 118, gap = 4, bh = 24, bw = (W - 2 * in - lw - gap * 5) / 6.0f;
    ImGui::PushID(ChType + 104729);
    for (int r = 0; r < 4; ++r) {
      const float yy = y + 34 + r * (bh + 4);
      nfx::caption(cv, x0 + in, yy + 7, kFamilies[r].name);
      for (int j = 0; j < kFamilies[r].n; ++j) {
        const int i = kFamilies[r].idx[j];
        audit::nextGridCell();  // K-544: the chords are a grid of cells, not a button row
        lg::segment(a, t, cv, ChType, i, kChLaneChord + 1, cur, x0 + in + lw + j * (bw + gap), yy, bw, bh,
                    i == kChLaneChord ? "Lane chord" : shapes[static_cast<size_t>(i)].name, false, hot, "chord", lg::kFValue);
      }
    }
    ImGui::PopID();
  }

  // ---- Voicing: keyboard with interval tags, inversion, voicing, bass
  y += 158 + nfx::kG;
  {
    std::string names;
    for (int i = 0; i < n; ++i) names += (i ? "  " : "") + nfx::noteName(static_cast<int>(std::lround(60 + tr + iv[i])));
    nfx::card(cv, "voicing", x0, y, W, 162, "Voicing", names.c_str());
    const int lo = 48, hi = 83;
    const nfx::KeyGeom g = nfx::keyGeom(x0 + in, y + 56, W - 2 * in, 40, lo, hi);
    bool lit[128] = {};
    for (int i = 0; i < n; ++i) {
      const int k = static_cast<int>(std::lround(60 + tr + iv[i]));
      if (k >= 0 && k < 128) lit[k] = true;
      if (k < lo || k > hi) continue;
      const std::string tag =
          laneChord ? std::string(nfx::noteNameOf(k)) : intervalTag(static_cast<int>(std::lround(iv[i])), shapes[static_cast<size_t>(cur)]);
      const float tw = lg::textW(cv, app().fontMonoBold, 10.0f, tag.c_str()) + 10.0f, cx = g.cx(k);
      const ImVec2 t0 = cv.p(cx - tw * 0.5f, y + 34), t1 = cv.p(cx + tw * 0.5f, y + 50);
      gl::ui::face::tag(cv.dl, t0, t1, cv.d(3.0f));  // K-536: read-only, no lit rim
      ImGui::PushFont(app().fontMonoBold, cv.font(10.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), t0, t1, hot, tag.c_str());
      ImGui::PopFont();
    }
    nfx::drawKeys(cv, g, [&](int k) { return k >= 0 && k < 128 && lit[k] ? hot : 0; });
    lg::geo("graph", "keyboard", g.x, g.y, g.w, g.h);
    const float yy = y + 106;
    static const char* const kInv[4] = {"Root", "First", "Second", "Third"};
    static const char* const kSpr[4] = {"Close", "Drop 2", "Open", "Wide"};
    nfx::caption(cv, x0 + in, yy, "Inversion");
    lg::seg(a, t, cv, ChInversion, x0 + in, yy + 18, 200, nfx::kCtl, kInv, 4, false, hot, false, "inversion", lg::kFValue);
    nfx::caption(cv, x0 + 224, yy, "Voicing");
    lg::seg(a, t, cv, ChSpread, x0 + 224, yy + 18, 200, nfx::kCtl, kSpr, 4, false, hot, false, "voicing", lg::kFValue);
    nfx::caption(cv, x0 + 436, yy, "Bass");
    // (a switch's name starts 2 px in: this puts it under the title)
    lg::toggle(a, t, cv, ChBass, x0 + 434, yy + 18, W - in - 434, nfx::kCtl, "Octave below", hot);
  }

  // ---- Strum and level
  y += 162 + nfx::kG;
  {
    nfx::card(cv, "strum", x0, y, W, 152, "Strum and level");
    const float kw = 92;
    lg::knob(a, t, cv, ChStrum, x0 + in + kw * 0.5f, y + 34, 40, "Strum", kw, hot, [](double v) { return nfx::fmt("%.0f ms", v * 1000.0); });
    lg::knob(a, t, cv, ChVelSpread, x0 + in + kw * 1.5f, y + 34, 40, "Vel spread", kw, hot, [](double v) { return nfx::fmt("%.0f%%", v * 100.0); });
    lg::knob(a, t, cv, ChTranspose, x0 + in + kw * 2.5f, y + 34, 40, "Transpose", kw, hot, [](double v) { return nfx::fmt("%+.0f st", std::round(v)); });
    static const char* const kDir[3] = {"Up", "Down", "Random"};
    lg::seg(a, t, cv, ChStrumDir, x0 + in, y + 114, kw * 3, nfx::kCtl, kDir, 3, false, hot, false, "strumdir", lg::kFValue);
    // The graph: each note's start and level.
    const float gx = x0 + in + kw * 3 + 12, gy = y + 34, gw = x0 + W - in - gx, gh = 106;
    const std::pair<ImVec2, ImVec2> wr_ = dusk::well(cv, gx, gy, gw, gh);
  const ImVec2 w0 = wr_.first, w1 = wr_.second;
    const double strum = std::clamp(static_cast<double>(e.p(ChStrum)), 0.0, 0.25), vs = std::clamp(static_cast<double>(e.p(ChVelSpread)), 0.0, 1.0);
    const int dir = std::clamp(e.ip(ChStrumDir), 0, 2);
    const double total = std::max(0.2, std::ceil(strum * std::max(1, n - 1) * 1.15 / 0.1) * 0.1);
    const float px0 = w0.x + cv.d(8.0f), px1 = w1.x - cv.d(8.0f);
    for (int k = 0; k <= 4; ++k) {
      const double ms = total * 1000.0 * k / 4.0;
      const float xx = px0 + (px1 - px0) * static_cast<float>(k) / 4.0f;
      cv.dl->AddLine(ImVec2(xx, w0.y + 1.0f), ImVec2(xx, w1.y - cv.d(16.0f)), k % 2 == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
      if (k < 4) {
        const std::string l = nfx::fmt("%.0f ms", ms);
        lg::text(cv, app().fontMono, 9.5f, (xx - cv.o.x) / cv.s + 3.0f, gy + gh - 15.0f, cv.c.textFaint, l.c_str());
      }
    }
    const float rowh = (w1.y - w0.y - cv.d(22.0f)) / static_cast<float>(std::max(1, n));
    for (int k = 0; k < n; ++k) {
      const int i = dir == 1 ? n - 1 - k : k;  // the note that starts k-th (random: drawn in up order)
      const double d = strum * k, v = 1.0 - vs * k / std::max(1, n);
      const float xx = px0 + (px1 - px0) * static_cast<float>(d / total);
      const float yy = w0.y + cv.d(4.0f) + static_cast<float>(n - 1 - i) * rowh;
      cv.dl->AddRectFilled(ImVec2(xx, yy + 1.0f), ImVec2(px1, yy + rowh - 2.0f), theme::withAlpha(hot, 0.25f + 0.6f * static_cast<float>(v)), cv.d(2.0f));
      cv.dl->AddRectFilled(ImVec2(xx, yy + 1.0f), ImVec2(xx + cv.d(3.0f), yy + rowh - 2.0f), hot, cv.d(1.0f));
    }
    lg::geo("graph", "strum", gx, gy, gw, gh);
    auto readout = [&]() {
      const double s = getParam(a.doc.song(), t.pid(ChStrum)).value_or(0), v = getParam(a.doc.song(), t.pid(ChVelSpread)).value_or(0);
      const int d = std::clamp(static_cast<int>(std::lround(getParam(a.doc.song(), t.pid(ChStrumDir)).value_or(0))), 0, 2);
      return nfx::fmt("Strum %.0f ms", s * 1000.0) + nfx::fmt("  \xC2\xB7  Vel spread %.0f%%", v * 100.0) + "  \xC2\xB7  " + i18n::tr(kDir[d]) +
             (d == 2 ? std::string(i18n::tr(" (order varies per chord)")) : std::string());
    };
    dusk::graphPad(a, t, "##strum", w0, w1, ChStrum, ChVelSpread, ChStrumDir, false, readout, "chord.strum", true);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
