// Gridline - Autox editor view pieces that need no window: the shared narrow piano's key geometry
// (packs/piano_keys.h, used by Autox's note lanes and Scribe's keys), the cents strip's readings (no
// placeholder marks while silent), and the Needle view: its saved choice (AxView), the dial's cents to
// angle mapping, the horizontal piano's keys and what it reads while nobody sings.
#include <cmath>
#include <cstring>
#include <string>
#include "../../src/core/PluginInfo.h"
#include "../../src/packs/autox/autox.h"
#include "../../src/packs/piano_keys.h"
#include "../Check.h"

namespace ax = gl::packs::autox;
namespace vk = gl::packs::vkeys;

namespace {

// 10 px a semitone, pitch up the screen, MIDI 60 centred at y 500.
double yOf(double v) { return 500.0 - (v - 60.0) * 10.0; }

void testKeyGeometry() {
  int blacks = 0;
  for (int pc = 0; pc < 12; ++pc) blacks += vk::isBlack(pc) ? 1 : 0;
  expect(blacks == 5, "keys: five black keys an octave");
  expect(!vk::isBlack(0) && vk::isBlack(1) && !vk::isBlack(4) && !vk::isBlack(5) && vk::isBlack(10) && !vk::isBlack(11), "keys: C, E, F, B white; C#, A# black");
  expect(vk::pcOf(-1) == 11 && vk::pcOf(61) == 1, "keys: pitch classes wrap");
  // white keys tile the octave C4..B4 with no gaps and no overlaps
  float prevTop = 0;
  bool tiles = true, firstTop = true;
  int whites = 0;
  for (int m = 60; m <= 71; ++m) {
    if (vk::isBlack(vk::pcOf(m))) continue;
    float t = 0, b = 0;
    vk::whiteSpan(m, true, yOf, t, b);
    if (!(t < b)) tiles = false;
    if (!firstTop && std::fabs(b - prevTop) > 1e-4f) tiles = false;  // this key's bottom meets the one below's top
    prevTop = t, firstTop = false, ++whites;
  }
  expect(whites == 7, "keys: seven white keys an octave");
  expect(tiles, "keys: white keys tile the octave without gaps or overlaps");
  float c0 = 0, c1 = 0, b0 = 0, b1 = 0;
  vk::whiteSpan(60, true, yOf, c0, c1);
  expect(std::fabs((c1 - c0) - 15.0f) < 1e-4f, "keys: C reaches halfway into C#'s row (1.5 rows)");
  vk::whiteSpan(64, true, yOf, c0, c1);
  expect(std::fabs((c1 - c0) - 15.0f) < 1e-4f, "keys: E reaches halfway into D#'s row (1.5 rows)");
  vk::whiteSpan(62, true, yOf, c0, c1);
  expect(std::fabs((c1 - c0) - 20.0f) < 1e-4f, "keys: D spans two rows (between two black keys)");
  // black keys: inside their own row, over the white keys around them, shorter than the piano is wide
  bool inside = true;
  for (int m = 60; m <= 71; ++m) {
    if (!vk::isBlack(vk::pcOf(m))) continue;
    vk::blackSpan(m, yOf, b0, b1);
    float w0 = 0, w1 = 0, u0 = 0, u1 = 0;
    vk::whiteSpan(m + 1, true, yOf, w0, w1);  // the white key above
    vk::whiteSpan(m - 1, true, yOf, u0, u1);  // and below
    if (!(b0 > static_cast<float>(yOf(m + 0.5)) && b1 < static_cast<float>(yOf(m - 0.5)))) inside = false;
    if (!(w1 > b0 && u0 < b1)) inside = false;  // both whites reach under the black key
  }
  expect(inside, "keys: black keys sit in their row, over both white neighbours");
  const float bw = vk::blackWidth(100, 150);
  expect(bw > 20 && bw < 40 && bw == std::round(bw), "keys: black keys shorter than the piano is wide, whole pixels");
  // plain rows (piano off): every key is exactly its row
  vk::whiteSpan(61, false, yOf, c0, c1);
  expect(std::fabs((c1 - c0) - 10.0f) < 1e-4f, "keys: plain rows are one row each");
}

bool hasDashMarks(const char* s) { return std::strstr(s, "--") != nullptr || std::strstr(s, "\xE2\x80\x93") != nullptr; }

void testMeterReadings() {
  ax::MeterReading r = ax::meterReading(false, -1, 0);
  expect(r.kind == ax::MkSilent && r.note < 0, "meter: silent has no note");
  char b[8] = "x";
  ax::noteLabel(r.note, b, static_cast<int>(sizeof b));
  expect(b[0] == 0, "meter: no note shows nothing (no placeholder marks)");
  r = ax::meterReading(true, -1, 0);
  expect(r.kind == ax::MkSilent, "meter: voiced without a pitch is silent");
  r = ax::meterReading(true, 57, 57.23f);
  expect(r.kind == ax::MkTuned && r.note == 57 && std::fabs(r.cents - 23.0f) < 0.01f, "meter: tuned reads the note and +23 ct");
  ax::noteLabel(r.note, b, static_cast<int>(sizeof b));
  expect(std::string(b) == "A3", "meter: A3 named");
  r = ax::meterReading(true, -1, 61.4f);
  expect(r.kind == ax::MkPassed && r.note == 61, "meter: passed reads the sung note");
  r = ax::meterReading(true, 60, 62.0f);
  expect(r.cents == 50.0f, "meter: cents clamp at +50");
  bool clean = true;
  for (int m = -1; m <= 127; ++m) {
    ax::noteLabel(m, b, static_cast<int>(sizeof b));
    if (hasDashMarks(b) || (m >= 0 && b[0] == 0)) clean = false;
  }
  expect(clean, "meter: no note label is a dash mark, every note has a name");
  ax::noteLabel(61, b, 3);
  expect(std::strlen(b) <= 2, "meter: labels respect the buffer");
}

void testViewParam() {
  const gl::PluginInfo* in = gl::findPlugin(ax::kType);
  expect(in && in->params.size() == static_cast<size_t>(ax::AxCount), "view: Autox is in the catalogue with every parameter");
  if (!in) return;
  const gl::ParamDesc& d = in->params[ax::AxView];
  expect(d.kind == gl::ParamKind::Choice && d.choices.size() == 2 && d.choices[0] == "Graph" && d.choices[1] == "Needle",
         "view: a choice of Graph and Needle");
  expect(d.def == ax::AvGraph, "view: Graph is the default");
  expect(ax::AxView == 61 && ax::AxKeyFrom == ax::AxView + 1 && ax::AxKeyFrom == ax::AxCount - 1, "view: appended (older states are shorter; K-477 H5 Key from after it)");
  gl::PluginState fresh = gl::defaultPluginState(ax::kType);
  expect(fresh.params.size() > static_cast<size_t>(ax::AxView) && fresh.params[ax::AxView] == 0, "view: a new instance opens in Graph");
  // a state saved before the view existed (it ends at Harmony humanize) opens in Graph, its values kept
  gl::PluginState old;
  old.type = ax::kType;
  old.params.assign(static_cast<size_t>(ax::AxView), 0.0f);
  old.params[ax::AxKey] = 9, old.params[ax::AxHarmHumanize] = 0.7f;
  gl::normalizePluginState(old);
  expect(old.params.size() == static_cast<size_t>(ax::AxCount) && old.params[ax::AxView] == ax::AvGraph && old.params[ax::AxKey] == 9 &&
             std::fabs(old.params[ax::AxHarmHumanize] - 0.7f) < 1e-6f,
         "view: an older state opens in Graph and keeps its values");
  gl::PluginState saved = fresh;
  saved.params[ax::AxView] = ax::AvNeedle;
  gl::normalizePluginState(saved);
  expect(saved.params[ax::AxView] == ax::AvNeedle, "view: a saved Needle choice is kept");
  expect(d.clamp(7) == 1 && d.clamp(-3) == 0, "view: out-of-range values clamp to a view");
  bool presetsLeaveIt = true;  // presets never name the view
  for (const auto& p : in->presets)
    for (const auto& kv : p.values) presetsLeaveIt = presetsLeaveIt && kv.first != ax::AxView;
  expect(presetsLeaveIt, "view: no factory preset sets the view");
}

void testNeedleAngle() {
  const float pi = 3.14159265f;
  expect(std::fabs(ax::needleAngle(0) - 1.5f * pi) < 1e-5f, "needle: 0 ct points straight up");
  expect(std::fabs(ax::needleAngle(-50) - ax::kNeedleA0) < 1e-5f && std::fabs(ax::needleAngle(50) - ax::kNeedleA1) < 1e-5f, "needle: -50 / +50 ct at the dial's ends");
  expect(ax::needleAngle(-200) == ax::needleAngle(-50) && ax::needleAngle(300) == ax::needleAngle(50), "needle: past the ends clamps to them");
  expect(std::fabs(ax::needleAngle(std::nanf("")) - 1.5f * pi) < 1e-5f, "needle: no number points to the centre");
  bool rising = true;
  for (int c = -50; c < 50; ++c) rising = rising && ax::needleAngle(static_cast<float>(c + 1)) > ax::needleAngle(static_cast<float>(c));
  expect(rising, "needle: sharper turns clockwise (flat left, sharp right)");
  expect(std::fabs((ax::needleAngle(25) - ax::needleAngle(0)) - (ax::needleAngle(0) - ax::needleAngle(-25))) < 1e-5f, "needle: linear, symmetric about 0");
  const float zone = ax::needleAngle(ax::kInTuneCents) - ax::needleAngle(-ax::kInTuneCents);
  expect(zone > 0 && std::fabs(zone - (ax::kNeedleA1 - ax::kNeedleA0) * 0.1f) < 1e-5f, "needle: the in-tune zone is +-5 ct (a tenth of the dial)");
}

void testNeedlePiano() {
  // the piano in the stage at 100 %: 628 wide, 84 tall
  const float x0 = 30, y0 = 412, w = 628, h = 84;
  for (int voice = 0; voice < ax::VcCount; ++voice) {
    const int lo = ax::needleLowNote(voice), hi = lo + 12 * ax::kNeedleOctaves - 1;
    expect(vk::pcOf(lo) == 0 && vk::pcOf(hi) == 11, "needle piano: from a C to a B");
    const vk::HLayout L = vk::hLayout(x0, y0, x0 + w, y0 + h, lo, hi);
    expect(vk::whiteKeysIn(lo, hi) == 21 && std::fabs(L.wk * 21 - w) < 1e-3f, "needle piano: 21 white keys share the width");
    bool faces = true, hitsOwn = true, disjoint = true, inside = true;
    for (int m = lo; m <= hi; ++m) {
      const vk::HRect f = vk::hKeyRect(L, m);
      const float cx = (f.x0 + f.x1) * 0.5f;
      if (vk::isBlack(vk::pcOf(m))) {
        faces = faces && f.x1 - f.x0 < L.wk && f.y1 < y0 + h;
        hitsOwn = hitsOwn && vk::hKeyAt(L, cx, y0 + 4) == m && vk::hKeyAt(L, cx, f.y1 - 1) == m;  // top and tip of the black key
      } else {
        hitsOwn = hitsOwn && vk::hKeyAt(L, cx, y0 + h - 2) == m;  // the bottom of the white key, under the black keys
      }
      vk::HRect hr[2];
      const int n = vk::hHitRects(L, m, hr);
      for (int i = 0; i < n; ++i) {
        inside = inside && hr[i].x0 >= x0 - 1e-3f && hr[i].x1 <= x0 + w + 1e-3f && hr[i].y0 >= y0 && hr[i].y1 <= y0 + h;
        // every point well inside a hit area is that key, and that key alone
        const float px = (hr[i].x0 + hr[i].x1) * 0.5f, py = (hr[i].y0 + hr[i].y1) * 0.5f;
        hitsOwn = hitsOwn && vk::hKeyAt(L, px, py) == m;
        for (int o = lo; o <= hi; ++o) {
          if (o == m) continue;
          vk::HRect oh[2];
          const int on = vk::hHitRects(L, o, oh);
          for (int j = 0; j < on; ++j)
            if (hr[i].x0 < oh[j].x1 - 1e-3f && oh[j].x0 < hr[i].x1 - 1e-3f && hr[i].y0 < oh[j].y1 - 1e-3f && oh[j].y0 < hr[i].y1 - 1e-3f) disjoint = false;
        }
      }
    }
    expect(faces, "needle piano: black keys narrower than a white key, shorter than the piano");
    expect(hitsOwn, "needle piano: each key's face hits that key, in all three octaves");
    expect(disjoint, "needle piano: no two keys' hit areas overlap");
    expect(inside, "needle piano: hit areas stay inside the piano");
    // a grid of points across the whole piano: each is exactly one key, and in that key's hit areas
    bool covered = true;
    int seen[128] = {};
    for (float py = y0 + 0.5f; py < y0 + h; py += 3)
      for (float px = x0 + 0.5f; px < x0 + w; px += 2) {
        const int m = vk::hKeyAt(L, px, py);
        if (m < lo || m > hi) {
          covered = false;
          continue;
        }
        ++seen[m];
        vk::HRect hr[2];
        const int n = vk::hHitRects(L, m, hr);
        bool in = false;
        for (int i = 0; i < n; ++i) in = in || hr[i].contains(px, py);
        covered = covered && in;
      }
    bool every = true;
    for (int m = lo; m <= hi; ++m) every = every && seen[m] > 0;
    expect(covered, "needle piano: every point of the piano is a key, inside that key's hit area");
    expect(every, "needle piano: all 36 keys can be reached");
    expect(vk::hKeyAt(L, x0 - 1, y0 + 10) < 0 && vk::hKeyAt(L, x0 + w + 1, y0 + 10) < 0 && vk::hKeyAt(L, x0 + 10, y0 + h + 1) < 0,
           "needle piano: outside is no key");
    // the octaves line up: C, the next C and the one after sit 7 white keys apart
    const float c0 = vk::hKeyRect(L, lo).x0, c1 = vk::hKeyRect(L, lo + 12).x0, c2 = vk::hKeyRect(L, lo + 24).x0;
    expect(std::fabs((c1 - c0) - 7 * L.wk) < 1e-3f && std::fabs((c2 - c1) - 7 * L.wk) < 1e-3f, "needle piano: three equal octaves");
  }
  expect(ax::needleLowNote(ax::VcAltoTenor) == 48 && ax::needleLowNote(ax::VcSoprano) == 60 && ax::needleLowNote(ax::VcBass) == 36,
         "needle piano: C3 for alto / tenor, C4 for soprano, C2 for bass");
  expect(ax::needleLowNote(-4) == 60 && ax::needleLowNote(99) == 48, "needle piano: out-of-range voices clamp");
}

void testNeedleText() {
  ax::NeedleText t = ax::needleText(ax::meterReading(false, -1, 0));
  expect(t.kind == ax::MkSilent && t.status && std::string(t.status) == "no voice", "needle text: silent reads \"no voice\"");
  expect(t.note[0] == 0 && t.cents[0] == 0, "needle text: silent shows no note and no cents (no placeholder marks)");
  t = ax::needleText(ax::meterReading(true, 57, 57.23f));
  expect(t.kind == ax::MkTuned && std::string(t.note) == "A3" && std::string(t.cents) == "+23 ct" && t.status == nullptr,
         "needle text: tuned reads A3, +23 ct");
  t = ax::needleText(ax::meterReading(true, 60, 59.6f));
  expect(std::string(t.cents) == "-40 ct", "needle text: flat reads -40 ct");
  t = ax::needleText(ax::meterReading(true, 60, 60.02f));
  expect(std::string(t.cents) == "+2 ct", "needle text: in tune reads +2 ct");
  t = ax::needleText(ax::meterReading(true, -1, 61.1f));
  expect(t.kind == ax::MkPassed && std::string(t.note) == "C#4" && t.status && std::string(t.status) == "passed through",
         "needle text: passed through names the sung note");
  t = ax::needleText(ax::meterReading(true, 60, 70.0f));
  expect(std::string(t.cents) == "+50 ct", "needle text: cents clamp at +50");
  bool clean = true;
  for (int c = -60; c <= 60; ++c) {
    t = ax::needleText(ax::meterReading(true, 60, 60.0f + static_cast<float>(c) / 100.0f));
    clean = clean && !hasDashMarks(t.cents) && std::strlen(t.cents) >= 4;
  }
  expect(clean, "needle text: every reading is a signed number of cents");
}

}  // namespace

int main() {
  testKeyGeometry();
  testMeterReadings();
  testViewParam();
  testNeedleAngle();
  testNeedlePiano();
  testNeedleText();
  return finish();
}
