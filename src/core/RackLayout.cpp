// Gridline — J-84: channel rack row layout. See RackLayout.h.
#include "RackLayout.h"
#include "ClampSafe.h"

#include <algorithm>
#include <cmath>

namespace gl::racklayout {

namespace {
float widthOf(int steps, float stepW, int group) {
  if (steps <= 0) return 0;
  return static_cast<float>(steps) * stepW + static_cast<float>(steps - 1) * kStepGap +
         static_cast<float>((steps - 1) / std::max(1, group)) * kGroupGap;
}
}  // namespace

int stepGroup(int stepsPerBar, int meterNum, int meterDen) {
  if (stepsPerBar <= 0 || meterNum <= 0 || meterDen <= 0) return 4;
  // Compound meters (6/8, 9/8, 12/8, 6/16 ...) count dotted beats of three.
  const bool compound = (meterDen == 8 || meterDen == 16) && meterNum >= 6 && meterNum % 3 == 0;
  const int beats = compound ? meterNum / 3 : meterNum;
  if (stepsPerBar % beats != 0) return 4;
  const int g = stepsPerBar / beats;
  return g >= 2 && g <= 8 ? g : 4;
}

float contentWidth(int steps, float stepW, int group) { return widthOf(steps, stepW, std::clamp(group, 1, 16)); }

float Layout::stepPos(int k) const {
  return static_cast<float>(k) * (stepW + kStepGap) + static_cast<float>(k / std::max(1, group)) * kGroupGap;
}

int Layout::stepAt(float x) const {
  if (x < 0 || x >= contentW) return -1;
  // Steps are evenly spaced within their groups: find the group, then the step.
  const int gs = std::max(1, group);
  const float groupW = static_cast<float>(gs) * (stepW + kStepGap) + kGroupGap;
  const int g = static_cast<int>(x / groupW);
  const float in = x - static_cast<float>(g) * groupW;
  const int k = g * gs + std::min(gs - 1, static_cast<int>(in / (stepW + kStepGap)));
  return k < steps ? k : -1;
}

Layout compute(const Input& in) {
  Layout l;
  l.steps = std::max(1, in.steps);
  l.group = std::clamp(in.group, 1, 16);
  const int n = l.steps;
  const float laneW = std::max(0.0f, in.laneW);
  // GitHub #93 item 5: the left section at the rack's size: each control grows, and so do the gaps
  // between them (2 / 2 / 3 / 4 px at size 0); the steps' widths grow with them.
  const float sc = std::max(1.0f, in.scale);
  auto px = [sc](float v) { return std::round(v * sc); };
  l.scale = sc;
  l.xLeft = px(kXLeft), l.phonesW = px(kPhonesW), l.knobW = px(kKnobW), l.mixW = px(kMixW), l.selLampW = px(kSelLampW);
  l.xPan = l.xLeft + l.phonesW + px(kXPan - kXLeft - kPhonesW);
  l.xVol = l.xPan + l.knobW + px(kXVol - kXPan - kKnobW);
  l.xMix = l.xVol + l.knobW + px(kXMix - kXVol - kKnobW);
  l.nameX = l.xMix + l.mixW + px(kNameX - kXMix - kMixW);
  const float stepComfort = px(kStepComfort), stepMinS = px(kStepMin), stepTight = px(kStepTight), minView = 2 * (stepMinS + kStepGap);
  const float room = std::max(0.0f, in.avail - l.nameX - kNameGap - l.selLampW - (laneW > 0 ? laneW + 2 : 0.0f));  // name + step viewport (the lamp cell sits between)
  // The name yields to the first bars of the pattern: a 16-step pattern at a
  // comfortable step size, up to 32 steps at the smallest size. Longer
  // patterns scroll instead of squeezing the names further.
  const float want = std::max(widthOf(std::min(n, 16), stepComfort, l.group), widthOf(std::min(n, 32), stepMinS, l.group));
  // Patterns of up to 32 steps can fit without scrolling: there the name may
  // give way down to kNameSqueeze (no scroller that moves a few pixels);
  // longer patterns scroll anyway and keep kNameMin.
  const float baseMin = n <= 32 ? kNameSqueeze : kNameMin;
  // K-295: the names stay readable: the button keeps what the widest name needs (up to
  // kNameRead); a pattern of up to 32 steps then tightens its steps to kStepTight, and past
  // that the steps scroll. (The name never narrows as the rack widens, so a rack a few pixels
  // short of the tight steps scrolls those few pixels.)
  const float nameMin = std::max(baseMin, std::min(std::ceil(in.nameNeed), kNameRead));
  const float baseName = gl::clampSafe(room - want, baseMin, kNameMax);
  float nameW = gl::clampSafe(room - want, nameMin, kNameMax);
  if (in.nameUser > 0) {
    nameW = clampNameW(in.nameUser);  // GitHub #93 item 5: the width the user dragged
  } else if (sc > 1.0f) {  // a bigger rack never squeezes its names: Normal's width, scaled (the steps scroll instead)
    Input normal = in;
    normal.scale = 1.0f;
    nameW = std::max(nameW, std::floor(compute(normal).nameW * sc));
  }
  if (room - nameW < minView) nameW = std::max(kNameFloor, room - minView);  // tiny rack: keep a few steps visible
  l.nameW = std::floor(nameW);
  l.nameShrunk = l.nameW < kNameMax;
  const float viewMax = std::max(minView, room - l.nameW);
  const float gaps = static_cast<float>(n - 1) * kStepGap + static_cast<float>((n - 1) / l.group) * kGroupGap;
  // K-295: names held open by their need squeeze a pattern of up to 32 steps a pixel tighter
  // before it scrolls.
  const float stepMin = n <= 32 && l.nameW > std::floor(baseName) ? stepTight : stepMinS;
  const float stepMax = std::floor(in.stepMax * sc);
  l.stepW = gl::clampSafe(std::floor((viewMax - gaps) / static_cast<float>(n)), stepMin, std::max(stepMin, stepMax));
  l.contentW = widthOf(n, l.stepW, l.group);
  l.viewW = std::min(l.contentW, viewMax);
  l.scrollMax = std::max(0.0f, l.contentW - l.viewW);
  // K-127: name button, the lamp cell, then the steps.
  l.lampX = l.nameX + l.nameW + kLampGap;
  l.laneW = laneW;
  l.laneX = l.lampX + l.selLampW + (laneW > 0 ? 2.0f : 0.0f);
  l.stepsX = l.laneX + (laneW > 0 ? laneW : 0.0f) + (kNameGap - kLampGap);
  l.rowW = l.stepsX + l.viewW;
  return l;
}

float sizeScale(int size) {
  static const float k[kSizes] = {1.0f, 32.0f / 26.0f, 40.0f / 26.0f};
  return k[std::clamp(size, 0, kSizes - 1)];
}

float rowHeight(int size, float baseRowH) { return std::round(baseRowH * sizeScale(size)); }

float clampNameW(float w) { return std::clamp(std::round(w), kNameUserMin, kNameUserMax); }

float clampScroll(const Layout& l, float scroll) { return gl::clampSafe(scroll, 0.0f, l.scrollMax); }

float revealStep(const Layout& l, float scroll, int k) {
  if (k < 0 || k >= l.steps || !l.scrolls()) return clampScroll(l, scroll);
  const float x0 = l.stepPos(k), x1 = x0 + l.stepW;
  if (x0 < scroll) scroll = x0;
  else if (x1 > scroll + l.viewW) scroll = x1 - l.viewW;
  return clampScroll(l, scroll);
}

bool thumb(const Layout& l, float scroll, float trackW, float* x0, float* w) {
  if (!l.scrolls() || trackW <= 0 || l.contentW <= 0) return false;
  const float tw = std::max(std::min(trackW, 16.0f), trackW * l.viewW / l.contentW);
  const float t = std::clamp(scroll / l.scrollMax, 0.0f, 1.0f);
  *w = tw;
  *x0 = (trackW - tw) * t;
  return true;
}

float scrollForTrack(const Layout& l, float trackX, float trackW) {
  float x0 = 0, tw = 0;
  if (!thumb(l, 0, trackW, &x0, &tw) || trackW <= tw) return 0;
  return clampScroll(l, (trackX - tw * 0.5f) / (trackW - tw) * l.scrollMax);
}

}  // namespace gl::racklayout
