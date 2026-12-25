#include "Timecode.h"
#include <algorithm>
#include <cstdio>

namespace gl::tc {

const std::vector<Rate>& standardRates() {
  static const std::vector<Rate> r = {{24000, 1001, false}, {24, 1, false},    {25, 1, false},       {30000, 1001, true},
                                      {30000, 1001, false}, {30, 1, false},    {48, 1, false},       {50, 1, false},
                                      {60000, 1001, true},  {60000, 1001, false}, {60, 1, false},    {72, 1, false},
                                      {120, 1, false}};
  return r;
}

double fps(const Rate& r) { return static_cast<double>(r.num) / static_cast<double>(std::max<int64_t>(1, r.den)); }

int nominalFps(const Rate& r) {
  const int64_t den = std::max<int64_t>(1, r.den);
  return static_cast<int>(std::max<int64_t>(1, (r.num + den / 2) / den));  // rounded: 30 for 29.97
}

bool dropAllowed(const Rate& r) { return r.den == 1001 && (r.num == 30000 || r.num == 60000); }

int dropPerMinute(const Rate& r) { return r.drop && dropAllowed(r) ? nominalFps(r) / 15 : 0; }  // 2 at 30, 4 at 60

Label labelOf(const Rate& r, int64_t frame) {
  frame = std::max<int64_t>(0, frame);
  const int64_t fpsN = nominalFps(r), dropN = dropPerMinute(r);
  if (dropN > 0) {
    // Drop-frame labels skip frame numbers 0..dropN-1 at the start of every minute except every tenth minute.
    const int64_t perMin = fpsN * 60 - dropN, per10 = perMin * 10 + dropN;
    const int64_t d10 = frame / per10, m = frame % per10;
    frame += dropN * 9 * d10 + (m > dropN ? dropN * ((m - dropN) / perMin) : 0);
  }
  Label l;
  l.f = static_cast<int>(frame % fpsN);
  const int64_t secs = frame / fpsN;
  l.s = static_cast<int>(secs % 60);
  l.m = static_cast<int>((secs / 60) % 60);
  l.h = secs / 3600;
  return l;
}

int64_t frameOf(const Rate& r, const Label& l) {
  const int64_t fpsN = nominalFps(r), dropN = dropPerMinute(r);
  if (l.h < 0 || l.m < 0 || l.m > 59 || l.s < 0 || l.s > 59 || l.f < 0 || l.f >= fpsN) return -1;
  if (dropN > 0 && l.s == 0 && l.m % 10 != 0 && l.f < dropN) return -1;  // a skipped frame number
  const int64_t minutes = l.h * 60 + l.m;
  int64_t f = (minutes * 60 + l.s) * fpsN + l.f;
  if (dropN > 0) f -= dropN * (minutes - minutes / 10);
  return f;
}

std::string format(const Rate& r, int64_t frame) {
  const Label l = labelOf(r, frame);
  char buf[48];
  std::snprintf(buf, sizeof buf, "%02lld:%02d:%02d%c%02d", static_cast<long long>(l.h), l.m, l.s, dropPerMinute(r) > 0 ? ';' : ':', l.f);
  return buf;
}

bool parse(const Rate& r, const std::string& text, int64_t& frame) {
  // four groups of digits; the first three separated by ':', the last by ':' ';' '.' or ','
  int64_t v[4] = {0, 0, 0, 0};
  int group = 0, digits = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (c >= '0' && c <= '9') {
      if (digits >= 9) return false;
      v[group] = v[group] * 10 + (c - '0');
      ++digits;
    } else if ((c == ':' && group < 3) || ((c == ';' || c == '.' || c == ',') && group == 2)) {
      if (digits == 0) return false;
      ++group, digits = 0;
    } else {
      return false;
    }
  }
  if (group != 3 || digits == 0) return false;
  Label l;
  l.h = v[0];
  if (v[1] > 59 || v[2] > 59 || v[3] > 999) return false;
  l.m = static_cast<int>(v[1]), l.s = static_cast<int>(v[2]), l.f = static_cast<int>(v[3]);
  const int64_t f = frameOf(r, l);
  if (f < 0) return false;
  frame = f;
  return true;
}

int64_t frameAtSample(const Rate& r, int64_t sample, int64_t sampleRate) {
  const int64_t den = std::max<int64_t>(1, r.den) * std::max<int64_t>(1, sampleRate);
  const int64_t n = sample * r.num;  // 3 h at 192 kHz x 60000: ~1.2e14, far inside int64
  return n >= 0 ? n / den : -((-n + den - 1) / den);  // floor
}

int64_t sampleAtFrame(const Rate& r, int64_t frame, int64_t sampleRate) {
  const int64_t n = frame * std::max<int64_t>(1, sampleRate) * std::max<int64_t>(1, r.den);
  const int64_t d = std::max<int64_t>(1, r.num);
  return n >= 0 ? (n + d - 1) / d : -((-n) / d);  // ceil
}

}  // namespace gl::tc
