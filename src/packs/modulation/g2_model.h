// Gridline: "modulation" pack: the pure logic behind the round 22 G2 editors (controllers and routing), kept free
// of drawing so the tests can check it against the engines: the Mixer Send's pan law in both numberings, the pads'
// axis mapping, and the Control Deck's control list in PluginState::data (one "kind label" line per control, a
// trailing "#fl <hex>" line kept for an imported surface), as the inspector edits it.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "../../engine/Dsp.h"
#include "modulation.h"
#include "modulation_dsp.h"

namespace gl::packs::modulation::g2 {

inline constexpr int kBusCount = 8;  // gl.bussend / gl.busreturn "Bus" choices

// What the Mixer Send adds to the target from each input side (level 1): left input to the left (ll) and right
// (lr) of the target, right input to the right (rr) and left (rl). Track numbering: the balance law (centre =
// unity, the far side fades); route numbering: the route pan matrix (the far side folds in at half weight).
struct SendGains {
  double ll = 1, lr = 0, rr = 1, rl = 0;
};
inline SendGains sendGains(bool routeNumbering, double pan) {
  SendGains g;
  if (routeNumbering) {
    const float p = std::clamp(static_cast<float>(pan), -1.f, 1.f);
    float ll = 1, lr = 0, rr = 1, rl = 0;
    if (p >= 0) ll = 1 - p, lr = 0.5f * p, rr = 1 - 0.5f * p;
    else rr = 1 + p, rl = -0.5f * p, ll = 1 + 0.5f * p;
    g.ll = ll, g.lr = lr, g.rr = rr, g.rl = rl;
  } else {
    double l = 1, r = 1;
    dsp::panGains(static_cast<float>(pan), l, r);
    g.ll = static_cast<float>(l), g.rr = static_cast<float>(r);
  }
  return g;
}

// A pad axis: the hand position 0..1 bent by the tension, then spread between min and max (the engine's mapping).
inline double padOut(double v, double lo, double hi, double tension) { return lo + (hi - lo) * tensionCurve(v, tension); }

// ---- Control Deck controls (PluginState::data)
struct DeckItem {
  int kind = SkKnob;
  std::string label;
};
// The controls the deck shows: the data's lines, padded to whole rows of eight (16 at least, 64 at most), the
// missing ones at the deck's defaults (eight knobs, four sliders, two buttons, an X / Y pad).
inline std::vector<DeckItem> deckItems(const std::string& data) {
  const int lines = surfaceControlCount(data);
  const int count = std::clamp(((lines + 7) / 8) * 8, kSurfaceControls, kSurfaceMax);
  std::vector<DeckItem> v(static_cast<size_t>(count));
  for (int k = 0; k < count; ++k) {
    v[static_cast<size_t>(k)].kind = k < 8 ? SkKnob : (k < 12 ? SkSlider : (k < 14 ? SkButton : (k == 14 ? SkPadX : (k == 15 ? SkPadY : SkKnob))));
    v[static_cast<size_t>(k)].label = k == 14 ? "Pad" : "Control " + std::to_string(k + 1);
  }
  size_t p = 0;
  for (int k = 0; k < count && p < data.size(); ++k) {
    const size_t e = data.find('\n', p);
    const std::string line = data.substr(p, e == std::string::npos ? std::string::npos : e - p);
    p = e == std::string::npos ? data.size() : e + 1;
    if (!line.empty() && line[0] == '#') {  // kept FL surface (export)
      --k;
      continue;
    }
    if (line.empty()) continue;
    v[static_cast<size_t>(k)].kind = std::clamp(line[0] - '0', 0, 5);
    v[static_cast<size_t>(k)].label = line.size() > 2 ? line.substr(2) : "";
  }
  return v;
}
inline int deckCount(const std::string& data) { return static_cast<int>(deckItems(data).size()); }
// The data for `items`, keeping an imported surface's "#fl" line of `old` at the end.
inline std::string deckFormat(const std::vector<DeckItem>& items, const std::string& old) {
  std::string s;
  for (const auto& it : items) s += std::to_string(it.kind) + " " + it.label + "\n";
  const size_t fl = old.find("#fl ");
  if (fl != std::string::npos && (fl == 0 || old[fl - 1] == '\n')) s += old.substr(fl);
  return s;
}
inline std::string deckSetKind(const std::string& data, int k, int kind) {
  auto v = deckItems(data);
  if (k < 0 || k >= static_cast<int>(v.size())) return data;
  v[static_cast<size_t>(k)].kind = std::clamp(kind, 0, 5);
  return deckFormat(v, data);
}
inline std::string deckSetLabel(const std::string& data, int k, const std::string& label) {
  auto v = deckItems(data);
  if (k < 0 || k >= static_cast<int>(v.size())) return data;
  std::string l = label;
  l.erase(std::remove(l.begin(), l.end(), '\n'), l.end());
  v[static_cast<size_t>(k)].label = l;
  return deckFormat(v, data);
}
// Add 8: a row of eight knobs ("Control n"), up to 64 controls; Remove 8: the last row, down to 16.
inline std::string deckAddRow(const std::string& data) {
  auto v = deckItems(data);
  if (static_cast<int>(v.size()) + 8 > kSurfaceMax) return data;
  for (int i = 0; i < 8; ++i) v.push_back({SkKnob, "Control " + std::to_string(v.size() + 1)});
  return deckFormat(v, data);
}
inline std::string deckRemoveRow(const std::string& data) {
  auto v = deckItems(data);
  if (static_cast<int>(v.size()) - 8 < kSurfaceControls) return data;
  v.resize(v.size() - 8);
  return deckFormat(v, data);
}

// ---- routing: the Path cards' geometry (design px), shared by the editors and the tests. Cable labels sit centred
// on their cable segment with at least kClear px to every box (node, pill, button row); Bus Return is Bus Send
// mirrored about the card's centre line.
struct Rect {
  float x = 0, y = 0, w = 0, h = 0;
  float r() const { return x + w; }
  float b() const { return y + h; }
};
inline constexpr float kClear = 8.0f;
// The gap between two rectangles (0 when they touch or overlap): the larger of the horizontal and vertical gaps.
inline float rectGap(const Rect& a, const Rect& b) {
  const float dx = std::max(0.0f, std::max(a.x - b.r(), b.x - a.r()));
  const float dy = std::max(0.0f, std::max(a.y - b.b(), b.y - a.b()));
  return std::max(dx, dy);
}

inline constexpr float kNodeW = 112.0f, kNodeH = 28.0f, kPillW = 66.0f, kRowPitch = 36.0f;
struct BusPathGeo {
  float midY = 0;                   // the cable through the pill
  Rect own, pill;                   // this track's node, the bus pill
  std::vector<Rect> partners;       // up to four partner rows
  Rect label;                       // the level label over this track's cable (between its node and the pill)
  Rect ownNote, partnerNote, more;  // under this track's node; under a single partner; under the last partner row
  float ownEdge = 0, pillEdge = 0;  // this track's cable runs from ownEdge to pillEdge
};
// The Path card's height for `shown` partner rows (two rows fit the base height).
inline float busPathHeight(int shown) { return 132.0f + static_cast<float>(std::max(0, shown - 2)) * kRowPitch; }
// A bus Path card at (x, y, w, busPathHeight(shown)) for the label and note widths given (text height th). `ret`:
// Bus Return, the exact mirror of Bus Send (every box, so every text's alignment too).
inline BusPathGeo busPathGeo(bool ret, float x, float y, float w, int shown, float labelW, float ownNoteW, float partnerNoteW, float moreW,
                             float th = 13.0f) {
  const float in = 12.0f, h = busPathHeight(shown), left = x + in, right = x + w - in, cx = x + w * 0.5f;
  BusPathGeo g;
  g.midY = y + 28.0f + (h - 28.0f - 22.0f) * 0.5f;
  g.own = {left, g.midY - kNodeH * 0.5f, kNodeW, kNodeH};
  g.pill = {cx - kPillW * 0.5f, g.midY - kNodeH * 0.5f, kPillW, kNodeH};
  const int n = std::max(1, shown);
  for (int i = 0; i < shown; ++i)
    g.partners.push_back({right - kNodeW, g.midY - kNodeH * 0.5f + (static_cast<float>(i) - static_cast<float>(n - 1) * 0.5f) * kRowPitch, kNodeW, kNodeH});
  // the label: centred on the segment between the node and the pill, over the cable, kClear above both boxes
  const float segL = g.own.r(), segR = g.pill.x;
  g.label = {(segL + segR) * 0.5f - labelW * 0.5f, g.own.y - kClear - th, labelW, th};
  g.ownNote = {left, g.own.b() + kClear, ownNoteW, th};
  // the notes keep to the card's outer edges: this track's at its side, the partners' at theirs
  g.partnerNote = {right - partnerNoteW, g.midY + kNodeH * 0.5f + kClear, partnerNoteW, th};
  const float lastB = shown > 0 ? g.partners.back().b() : g.midY + kNodeH * 0.5f;
  g.more = {right - moreW, lastB + kClear, moreW, th};
  g.ownEdge = segL, g.pillEdge = segR;
  if (ret) {
    auto m = [&](Rect& r) { r.x = 2.0f * cx - r.x - r.w; };
    for (Rect* r : {&g.own, &g.pill, &g.label, &g.ownNote, &g.partnerNote, &g.more}) m(*r);
    for (Rect& r : g.partners) m(r);
    g.ownEdge = 2.0f * cx - segL, g.pillEdge = 2.0f * cx - segR;
  }
  return g;
}

struct SendPathGeo {
  Rect self, dry, target, buttons;  // this track, its output, the target picker, the numbering row
  float xm = 0;                     // where the cables turn
  float selfY = 0, dryY = 0, targetY = 0;
  Rect dryLabel, sendLabel;  // under the dry cable's last run; under the send cable
};
// The Mixer Send's Path card at (x, y, w, 150): the dry label centred on the dry cable's last run, the send label
// centred on the whole send cable, each under its cable and kClear clear of every box.
inline SendPathGeo sendPathGeo(float x, float y, float w, float dryW, float sendW, float th = 13.0f) {
  const float in = 12.0f, left = x + in, right = x + w - in, rw = 148.0f;
  SendPathGeo g;
  g.self = {left, y + 50.0f, kNodeW, kNodeH};
  g.dry = {right - rw, y + 30.0f, rw, kNodeH};
  g.target = {right - rw, y + 70.0f, rw, kNodeH};
  g.buttons = {left, y + 150.0f - in - 26.0f, w - 2 * in, 26.0f};
  g.selfY = g.self.y + kNodeH * 0.5f, g.dryY = g.dry.y + kNodeH * 0.5f, g.targetY = g.target.y + kNodeH * 0.5f;
  g.xm = std::round((g.self.r() + g.dry.x) * 0.5f);
  g.dryLabel = {(g.xm + g.dry.x) * 0.5f - dryW * 0.5f, g.dryY + 5.0f, dryW, th};
  g.sendLabel = {(g.self.r() + g.target.x) * 0.5f - sendW * 0.5f, g.targetY + 5.0f, sendW, th};
  return g;
}

}  // namespace gl::packs::modulation::g2
