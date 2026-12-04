// Gridline — "modulation" pack: Arpeggiator editor (gl.arp), round 22 option B "Pattern roll", 600 x 496.
//   title band: wordmark, description, the live step;
//   Pattern: the seven directions as buttons with a drawn glyph each;
//   Plays: Range (1-4 octaves), Latch, and a roll of the next sixteen steps worked out with the engine's own
//          indexing (Arpeggiator::step: up-down period 2L - 2, octave = index / notes, steps k = n / repeats,
//          length = step x gate, odd steps late by swing x half a step, velocity per mode) for an example chord
//          (C4 E4 G4); the roll is a pad: drag sideways for Gate, up and down for Swing, the wheel steps Range;
//   Timing: Rate, Gate, Repeats, Swing, Transpose;  Velocity: As played / Fixed / Accent first and Fixed.
#include <algorithm>
#include <cmath>
#include "modulation_ui.h"
#include "notefx_ui.h"

namespace gl::packs::modulation {

namespace {

constexpr float kH = 496.0f;
constexpr const char* kType = "gl.arp";
const char* const kDirs[7] = {"Up", "Down", "Up-down", "Down-up", "Random", "As played", "Chord"};

void dirGlyph(const dusk::Canvas& cv, float cx, float cy, int k, ImU32 col) {
  ImDrawList* dl = cv.dl;
  const float th = cv.d(1.6f);
  auto P = [&](float dx, float dy) { return cv.p(cx + dx, cy + dy); };
  switch (k) {
    case 0:
      dl->AddLine(P(-7, 5), P(7, -5), col, th);
      dl->AddTriangleFilled(P(7, -5), P(1, -5), P(6, 0), col);
      break;
    case 1:
      dl->AddLine(P(-7, -5), P(7, 5), col, th);
      dl->AddTriangleFilled(P(7, 5), P(1, 5), P(6, 0), col);
      break;
    case 2: {
      const ImVec2 pts[3] = {P(-8, 5), P(0, -5), P(8, 5)};
      dl->AddPolyline(pts, 3, col, 0, th);
      break;
    }
    case 3: {
      const ImVec2 pts[3] = {P(-8, -5), P(0, 5), P(8, -5)};
      dl->AddPolyline(pts, 3, col, 0, th);
      break;
    }
    case 4:
      for (const auto& d : {ImVec2(-6, 3), ImVec2(-2, -4), ImVec2(2, 2), ImVec2(6, -2)}) dl->AddCircleFilled(P(d.x, d.y), cv.d(1.8f), col, 10);
      break;
    case 5: {
      const ImVec2 pts[4] = {P(-8, 2), P(-3, -4), P(2, 4), P(8, -2)};
      dl->AddPolyline(pts, 4, col, 0, th);
      break;
    }
    default:
      for (float dy : {-5.0f, 0.0f, 5.0f}) dl->AddRectFilled(P(-5, dy - 1.5f), P(5, dy + 1.5f), col, cv.d(1.0f));
      break;
  }
}

// Same xorshift as the engine's Rng (a fresh processor's random direction).
struct Xs {
  uint32_t s = 0x9E3779B9u;
  double next() {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<double>(s) / 4294967296.0;
  }
};

// The next `steps` steps of the arpeggio over `held` (pitches, played velocities) as the engine plays them:
// roll notes in step units, with the pattern index of each (for the live highlight).
std::vector<std::pair<nfx::RollNote, int>> pattern(const PluginState& s, const std::vector<std::pair<float, float>>& held, int steps, ImU32 col) {
  auto pv = [&](int k, float d) { return static_cast<size_t>(k) < s.params.size() ? s.params[static_cast<size_t>(k)] : d; };
  auto iv = [&](int k, int d) { return static_cast<int>(std::lround(pv(k, static_cast<float>(d)))); };
  const int dir = iv(ArDirection, 0);
  const int range = std::clamp(iv(ArRange, 0) + 1, 1, 4);
  const int repeats = std::clamp(iv(ArRepeat, 1), 1, 8);
  const double gate = std::clamp(static_cast<double>(pv(ArGate, 0.5f)), 0.05, 1.0);
  const float tr = static_cast<float>(iv(ArTranspose, 0));
  const double swing = std::clamp(static_cast<double>(pv(ArSwing, 0)), 0.0, 1.0) * 0.5;
  const int velMode = iv(ArVelMode, 0);
  std::vector<std::pair<float, float>> notes = held;
  if (dir != AdOrder) std::stable_sort(notes.begin(), notes.end(), [](auto& a, auto& b) { return a.first < b.first; });
  const int cnt = static_cast<int>(notes.size());
  std::vector<std::pair<nfx::RollNote, int>> out;
  if (cnt == 0) return out;
  auto vel = [&](float v, int64_t k) {
    if (velMode == 1) return pv(ArVelocity, 0.8f);
    if (velMode == 2) return k % std::max(1, cnt * range) == 0 ? std::min(1.0f, v * 1.25f) : v * 0.8f;
    return v;
  };
  Xs rng;
  int64_t lastRandom = 0;
  const int L = cnt * range;
  for (int st = 0; st < steps; ++st) {
    const int64_t k = st / repeats;
    const double start = st + (st % 2 == 1 ? swing : 0.0);
    if (dir == AdChord) {
      for (int oct = 0; oct < range; ++oct)
        for (int i = 0; i < cnt; ++i) {
          const float v = vel(notes[static_cast<size_t>(i)].second, k);
          if (v > 0) out.push_back({{start, gate, static_cast<int>(std::lround(notes[static_cast<size_t>(i)].first + 12.0f * oct + tr)), v, col},
                                    static_cast<int>(k % 16)});
        }
      continue;
    }
    int64_t idx;
    switch (dir) {
      case AdDown: idx = L - 1 - k % L; break;
      case AdUpDown: {
        const int64_t period = L > 1 ? 2 * L - 2 : 1, p = k % period;
        idx = p < L ? p : period - p;
        break;
      }
      case AdDownUp: {
        const int64_t period = L > 1 ? 2 * L - 2 : 1, p = k % period;
        idx = p < L ? L - 1 - p : p - (L - 1);
        break;
      }
      case AdRandom:
        if (st % repeats == 0) lastRandom = static_cast<int64_t>(rng.next() * L) % L;
        idx = lastRandom;
        break;
      default: idx = k % L; break;
    }
    const auto& n = notes[static_cast<size_t>(idx % cnt)];
    const float v = vel(n.second, k);
    if (v > 0) out.push_back({{start, gate, static_cast<int>(std::lround(n.first + 12.0f * static_cast<float>(idx / cnt) + tr)), v, col}, static_cast<int>(idx)});
  }
  return out;
}

}  // namespace

void arpEditorB(EditTarget& e) {
  if (!e.st) return;
  App& a = *e.a;
  const PluginTarget t = nfx::target(e);
  const PluginState st = *e.st;
  const int pos = nfx::position(e);
  const int dir = std::clamp(e.ip(ArDirection), 0, 6), rng = std::clamp(e.ip(ArRange), 0, 3);
  ImGui::PushID(kType);
  dusk::Canvas cv = nfx::begin(e, kH);
  const ImU32 hot = cv.c.hot;
  {
    char live[24];
    std::snprintf(live, sizeof live, pos >= 0 ? "step %d" : "idle", pos + 1);
    nfx::titleBand(a, cv, kType, "plays held notes one at a time", live, pos >= 0);
  }
  const float x0 = nfx::kM, W = nfx::kIW, in = nfx::kPadIn;

  // ---- Pattern
  float y = nfx::kTop;
  static const char* const kRanges[4] = {"1 octave", "2 octaves", "3 octaves", "4 octaves"};
  {
    const std::string note = std::string(i18n::tr(kDirs[dir])) + "  \xC2\xB7  " + i18n::tr(kRanges[rng]);
    nfx::card(cv, "pattern", x0, y, W, 88, "Pattern", note.c_str());
    const float gap = 4.0f, bw = (W - 2 * in - gap * 6) / 7.0f;
    const ParamId pid = t.pid(ArDirection);
    const auto desc = describeParam(a.doc.song(), pid);
    for (int i = 0; i < 7 && desc; ++i) {
      const float bx = x0 + in + i * (bw + gap), by = y + 34;
      const ImVec2 p0 = cv.p(bx, by), p1 = cv.p(bx + bw, by + 40);
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(p0);
      if (ImGui::InvisibleButton("##dir", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != dir) a.doc.setParam(pid, i, false);
      const bool hov = ImGui::IsItemHovered();
      if (i == 0) pui::devItemHere(pid);
      pui::paramMenuItem(a, pid, *desc);
      if (hov) a.setHint(desc->name + ": " + i18n::tr(kDirs[i]));
      lg::face(cv, p0, p1, i == dir, hov, hot);
      const ImU32 col = i == dir ? hot : hov ? cv.c.text : cv.c.textDim;
      dirGlyph(cv, bx + bw * 0.5f, by + 12, i, col);
      ImGui::PushFont(i == dir ? app().fontBold : nullptr, cv.font(10.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), cv.p(bx, by + 22), cv.p(bx + bw, by + 37), col, i18n::tr(kDirs[i]));
      ImGui::PopFont();
      ImGui::PopID();
      lg::geo("btn", "direction", bx, by, bw, 40);
    }
  }

  // ---- Plays: range, latch, the pattern roll
  y += 88 + nfx::kG;
  {
    nfx::card(cv, "plays", x0, y, W, 186, "Plays", i18n::tr("example: C4 E4 G4"));
    static const char* const kOct[4] = {"1 oct", "2 oct", "3 oct", "4 oct"};
    lg::seg(a, t, cv, ArRange, x0 + in, y + 34, 340, 24, kOct, 4, false, hot, false, "range");
    lg::toggle(a, t, cv, ArLatch, x0 + W - in - 110, y + 34, 110, 24, "Latch", hot);
    const std::vector<std::pair<float, float>> held = {{60.0f, 0.8f}, {64.0f, 0.8f}, {67.0f, 0.8f}};
    const auto pat = pattern(st, held, 16, hot);
    int lo = 127, hi = 0;
    std::vector<nfx::RollNote> notes;
    for (const auto& [n, idx] : pat) {
      lo = std::min(lo, n.pitch), hi = std::max(hi, n.pitch);
      nfx::RollNote r = n;
      if (pos >= 0 && idx == pos) r.col = cv.c.textHi;  // the step playing now
      notes.push_back(r);
    }
    if (notes.empty()) lo = 58, hi = 70;
    lo = std::max(0, lo - 1), hi = std::min(127, std::max(hi + 1, lo + 12));
    const float rx = x0 + in, ry = y + 66, rw = W - 2 * in, rh = 108;
    nfx::roll(cv, rx, ry, rw, rh, lo, hi, 16.0, notes, -1, 4, 1.0);
    lg::geo("graph", "roll", rx, ry, rw, rh);
    auto readout = [&]() {
      const Song& s = a.doc.song();
      auto f = [&](int k) {
        const auto d = describeParam(s, t.pid(k));
        const auto v = getParam(s, t.pid(k));
        return d && v ? d->format(*v) : std::string();
      };
      return std::string(i18n::tr("Gate")) + " " + f(ArGate) + "  \xC2\xB7  " + i18n::tr("Swing") + " " + f(ArSwing) + "  \xC2\xB7  " +
             i18n::tr("Range") + " " + f(ArRange);
    };
    dusk::graphPad(a, t, "##arproll", cv.p(rx, ry), cv.p(rx + rw, ry + rh), ArGate, ArSwing, ArRange, false, readout, "arp.roll", true);
  }

  // ---- Timing
  y += 186 + nfx::kG;
  const float tw = 362.0f;
  {
    nfx::card(cv, "timing", x0, y, tw, 134, "Timing");
    const float cx0 = x0 + 6, cw = (tw - 12) / 5.0f, ky = y + 40;
    nfx::caption(cv, cx0 + 6, ky, "Rate");
    lg::combo(a, t, cv, ArRate, cx0 + 6, ky + 18, cw - 12, nfx::kCtl, nullptr);
    auto pct = [](double v) { return nfx::fmt("%.0f%%", v * 100.0); };
    lg::knob(a, t, cv, ArGate, cx0 + cw * 1.5f, ky, 40, "Gate", cw - 4, hot, pct);
    lg::knob(a, t, cv, ArRepeat, cx0 + cw * 2.5f, ky, 40, "Repeats", cw - 4, hot, [](double v) { return nfx::fmt("%.0f", std::round(v)); });
    lg::knob(a, t, cv, ArSwing, cx0 + cw * 3.5f, ky, 40, "Swing", cw - 4, hot, pct);
    lg::knob(a, t, cv, ArTranspose, cx0 + cw * 4.5f, ky, 40, "Transpose", cw - 4, hot, [](double v) { return nfx::fmt("%+.0f st", std::round(v)); });
  }
  // ---- Velocity
  {
    const float vx = x0 + tw + nfx::kG, vw = W - tw - nfx::kG;
    static const char* const kVel[3] = {"As played", "Fixed", "Accent first"};
    const int vm = std::clamp(e.ip(ArVelMode), 0, 2);
    nfx::card(cv, "velocity", vx, y, vw, 134, "Velocity", i18n::tr(kVel[vm]));
    const float bx = vx + in, by = y + 40, bw = vw - 2 * in - 84;
    ImGui::PushID(ArVelMode + 104729);
    for (int i = 0; i < 3; ++i) lg::segment(a, t, cv, ArVelMode, i, 3, vm, bx, by + i * 26, bw, 22, kVel[i], false, hot, "velmode");
    ImGui::PopID();
    lg::knob(a, t, cv, ArVelocity, bx + bw + 42, by, 40, "Fixed", 76, vm == 1 ? hot : cv.c.textFaint,
             [](double v) { return nfx::fmt("%.0f%%", v * 100.0); });
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
