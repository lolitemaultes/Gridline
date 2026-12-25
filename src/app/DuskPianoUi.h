// Gridline - a piano strip for the Dusk Grid editors (round 22: Keyboard Mod, Envelope Mod, Patch Player): keys
// lo..hi drawn in the theme's key colours on a design canvas, with each key's x for whatever sits over it (value
// bars, zone bars), the key under the pointer, and an optional way to play the channel while a key is held.
// Every colour comes from the theme (theme::pal().keyWhite / keyBlack, the caller's tints). UI thread only.
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include "App.h"
#include "DuskGridUi.h"

namespace gl::dusk::piano {

inline bool black(int k) {
  const int m = ((k % 12) + 12) % 12;
  return m == 1 || m == 3 || m == 6 || m == 8 || m == 10;
}
inline std::string noteName(int k) {
  static const char* n[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  return std::string(n[((k % 12) + 12) % 12]) + std::to_string(k / 12 - 1);
}

// The strip's geometry in design px: keys lo..hi across [x, x + w], h tall (black keys 62 % of it).
struct Keys {
  float x = 0, y = 0, w = 0, h = 0;
  int lo = 0, hi = 127;
  float ww = 1;  // white key width
  float blackW() const { return ww * 0.62f; }
  float blackH() const { return h * 0.62f; }
  int whitesBefore(int k) const {
    int n = 0;
    for (int m = lo; m < k; ++m) n += black(m) ? 0 : 1;
    return n;
  }
  // Left edge and width of key k.
  float keyX(int k) const { return black(k) ? x + static_cast<float>(whitesBefore(k)) * ww - blackW() * 0.5f : x + static_cast<float>(whitesBefore(k)) * ww; }
  float keyW(int k) const { return black(k) ? blackW() : ww; }
  float centre(int k) const { return keyX(k) + keyW(k) * 0.5f; }
  // The key at design point (px, py), black keys first (-1: none).
  int keyAt(float px, float py) const {
    if (px < x || px >= x + w || py < y || py >= y + h) return -1;
    if (py < y + blackH())
      for (int k = lo; k <= hi; ++k)
        if (black(k) && px >= keyX(k) && px < keyX(k) + blackW()) return k;
    for (int k = lo; k <= hi; ++k)
      if (!black(k) && px >= keyX(k) && px < keyX(k) + ww) return k;
    return -1;
  }
};

inline Keys layout(float x, float y, float w, float h, int lo, int hi) {
  Keys g;
  g.x = x, g.y = y, g.w = w, g.h = h, g.lo = lo, g.hi = hi;
  int whites = 0;
  for (int k = lo; k <= hi; ++k) whites += black(k) ? 0 : 1;
  g.ww = w / static_cast<float>(std::max(1, whites));
  return g;
}

// Draws the strip. `tint(k)` lights a key in that colour (0: plain), `dim(k)` greys a key out (outside a range);
// either may be empty. Octave labels (C1, C2, ...) on the C keys when `labels`. Returns the key under the pointer
// (-1 when the pointer is elsewhere); `id` makes it an item (press / drag); `*held` is then true while pressed.
inline int draw(const Canvas& cv, const Keys& g, const char* id, const std::function<ImU32(int)>& tint = {},
                const std::function<bool(int)>& dim = {}, bool labels = true, bool* held = nullptr) {
  const auto& P = theme::pal();
  const ImVec2 p0 = cv.p(g.x, g.y), p1 = cv.p(g.x + g.w, g.y + g.h);
  int over = -1;
  if (id) {
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
    if (held) *held = ImGui::IsItemActive();
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
      const ImVec2 m = ImGui::GetIO().MousePos;
      over = g.keyAt(g.x + (m.x - p0.x) / cv.s, g.y + (m.y - p0.y) / cv.s);
    }
  }
  cv.dl->AddRectFilled(ImVec2(p0.x - cv.d(1), p0.y - cv.d(1)), ImVec2(p1.x + cv.d(1), p1.y + cv.d(1)), cv.c.fieldBg, cv.d(3));
  const ImU32 dimWhite = theme::mix(P.keyWhite, P.surface800, 0.55f), dimBlack = theme::mix(P.keyBlack, P.surface700, 0.35f);
  for (int k = g.lo; k <= g.hi; ++k) {
    if (black(k)) continue;
    const ImU32 tc = tint ? tint(k) : 0;
    ImU32 c = dim && dim(k) ? dimWhite : P.keyWhite;
    if (tc) c = theme::mix(c, tc, 0.78f);
    const ImVec2 a0 = cv.p(g.keyX(k) + 0.5f, g.y), a1 = cv.p(g.keyX(k) + g.ww - 0.5f, g.y + g.h);
    cv.dl->AddRectFilled(a0, a1, c, cv.d(2), ImDrawFlags_RoundCornersBottom);
    if (!cv.c.dark) cv.dl->AddRect(a0, a1, P.line, cv.d(2), ImDrawFlags_RoundCornersBottom, 1.0f);
  }
  for (int k = g.lo; k <= g.hi; ++k) {
    if (!black(k)) continue;
    const ImU32 tc = tint ? tint(k) : 0;
    ImU32 c = dim && dim(k) ? dimBlack : P.keyBlack;
    if (tc) c = theme::mix(c, tc, 0.85f);
    cv.dl->AddRectFilled(cv.p(g.keyX(k), g.y), cv.p(g.keyX(k) + g.blackW(), g.y + g.blackH()), c, cv.d(1.5f), ImDrawFlags_RoundCornersBottom);
  }
  // K-539: the octave labels after every key (the next key no longer paints over a label's end), and only
  // where the label fits on its key ("C-1" on a narrow key ran onto the next one; it is left out there).
  for (int k = g.lo; k <= g.hi && labels && g.ww >= 9.0f; ++k) {
    if (black(k) || ((k % 12) + 12) % 12 != 0) continue;
    const std::string s = "C" + std::to_string(k / 12 - 1);
    const ImVec2 a0 = cv.p(g.keyX(k) + 0.5f, g.y), a1 = cv.p(g.keyX(k) + g.ww - 0.5f, g.y + g.h);
    float fs = 9.0f;  // (a step smaller on a narrow key, so the label stays on it: down to 7)
    for (; fs > 7.0f; fs -= 0.5f) {
      ImGui::PushFont(app().fontMono, cv.font(fs));
      const float tw = ui::TextSizeExact(s.c_str()).x;
      ImGui::PopFont();
      if (tw <= a1.x - a0.x - 1.0f) break;
    }
    ImGui::PushFont(app().fontMono, cv.font(fs));
    const ImVec2 ts = ui::TextSizeExact(s.c_str());
    if (ts.x <= a1.x - a0.x - 1.0f) {
      const ImU32 tc = tint ? tint(k) : 0;
      cv.dl->AddText(ImVec2(std::round((a0.x + a1.x - ts.x) * 0.5f), a1.y - cv.d(3) - ts.y), tc ? P.keyBlack : theme::mix(P.keyWhite, P.keyBlack, 0.55f), s.c_str());
    }
    ImGui::PopFont();
  }
  return over;
}

// Plays the channel while a key of the strip is held (a drag moves the note), with `*playing` the key sounding
// (-1: none). Mixer slots and note processors do not play.
inline void play(App& a, const PluginTarget& t, int over, bool held, int* playing) {
  if (!t.isChannel()) return;
  if (held && over >= 0 && over != *playing) {
    if (*playing >= 0) a.engine.noteOff(t.owner, *playing);
    a.engine.noteOn(t.owner, over, 0.8f);
    *playing = over;
  }
  if (!held && *playing >= 0) {
    a.engine.noteOff(t.owner, *playing);
    *playing = -1;
  }
}

}  // namespace gl::dusk::piano
