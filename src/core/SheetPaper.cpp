// Gridline — K-560: written music on paper. See SheetPaper.h.
#include "SheetPaper.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <tuple>
#include "PdfWriter.h"
#include "Plate.h"
#include "ScorePart.h"

namespace gl::sheet {

namespace {

using namespace notation;
using outline::Font;
using outline::Path;
using outline::Point;

// In staff spaces.
constexpr float kChordFont = 2.1f, kWordFont = 1.85f, kNameFont = 1.9f, kNumberFont = 1.45f, kTupletFont = 1.55f, kOctaveFont = 1.75f;
constexpr float kChordOver = 4.4f, kChordClear = 1.0f;  // the chords' baseline over the staff, and over what stands there
constexpr float kWordHigh = 1.45f, kWordLow = 0.45f, kWordClear = 0.7f;  // a word's line over and under its baseline
constexpr float kStaffApart = 10.5f, kPartApart = 9.0f;  // from a staff's top line to the next one's, at least
constexpr float kStaffClear = 1.2f;                     // between what two staves hold
constexpr float kSystemClear = 4.2f;                    // and two systems
constexpr float kFootClear = 4.1f;                      // and the last one on a page and the page's number: a staff's height
constexpr float kNumberUp = 1.75f;                      // a bar number over the clef
constexpr float kKeyAt = 5.0f, kKeyStep = 1.05f;  // the key's first sign
constexpr float kStaffLine = 0.11f, kLedgerLine = 0.16f, kStemLine = 0.12f, kBarLine = 0.16f, kThick = 0.5f;
constexpr float kLargest = 4.75f;  // a staff space, in points: a staff 6.7 mm high

constexpr unsigned kClefSign[5] = {0xE050, 0xE062, 0xE05C, 0xE05C, 0xE069};  // Clef's
constexpr float kClefX[5] = {2.3f, 2.2f, 2.3f, 2.3f, 2.0f}, kClefY[5] = {3.0f, 1.0f, 2.0f, 1.0f, 2.0f};

unsigned headSign(Value v, DrumHead shape) {
  static constexpr unsigned kDrum[4][2] = {{0xE0A9, 0xE0A8}, {0xE0B3, 0xE0B2}, {0xE0BE, 0xE0BC}, {0xE0DB, 0xE0D9}};
  if (shape != DrumHead::Round) return kDrum[static_cast<size_t>(shape) - 1][v <= Value::Half ? 1 : 0];
  return v == Value::Whole ? 0xE0A2 : v == Value::Half ? 0xE0A3 : 0xE0A4;
}
unsigned accidentalSign(int a) {
  static constexpr unsigned kSigns[5] = {0xE264, 0xE260, 0xE261, 0xE262, 0xE263};
  return kSigns[static_cast<size_t>(std::clamp(a, -2, 2) + 2)];
}
float digitWide(char c) { return c == '1' ? 1.40f : 1.80f; }
float digitsWide(int n) {
  float w = 0;
  for (const char c : std::to_string(n)) w += digitWide(c);
  return w;
}
float meterWide(const Meter& m) { return std::max(digitsWide(m.num), digitsWide(m.den)); }

// A letter: from the text's own font, a sharp or flat from the music font when that has none, else from the one for the rest.
struct Letter {
  const Font* font;
  int glyph;
  float advance, scale, up;  // in ems; `scale`, `up`: a music sign is drawn beside letters of another size
  float in = 0;              // the room before it (the music font's signs have none of their own)
};
constexpr float kSignClear = 0.04f;
Letter letterOf(const Fonts& f, bool bold, uint32_t cp) {
  const Font& own = bold ? f.bold : f.regular;
  if (const int g = own.glyph(cp)) return {&own, g, own.advance(g), 1.0f, 0.0f};
  if (cp == 0x266D || cp == 0x266F || cp == 0x266E)
    if (const int g = f.music.glyph(cp == 0x266D ? 0xE260 : cp == 0x266F ? 0xE262 : 0xE261)) {  // (as high as a capital letter)
      const float size = cp == 0x266D ? 1.4f : 1.25f;
      return {&f.music, g, f.music.box(g).x1 * size + 0.03f + 2.0f * kSignClear, size, cp == 0x266D ? 0.2f : 0.37f, kSignClear};
    }
  if (f.more)
    if (const int g = f.more.glyph(cp)) return {&f.more, g, f.more.advance(g), 1.0f, 0.0f};
  const int g = own.glyph('?');
  return {&own, g, own.advance(g), 1.0f, 0.0f};
}
float textWide(const Fonts& f, bool bold, const std::string& text, float size) {
  float w = 0;
  const Letter* before = nullptr;
  Letter keep{};
  for (const uint32_t cp : outline::codePoints(text)) {
    const Letter l = letterOf(f, bold, cp);
    if (before && keep.font == l.font) w += l.font->kern(keep.glyph, l.glyph);
    w += l.advance, keep = l, before = &keep;
  }
  return w * size;
}
// Lines no wider than `width`; a word that is wider alone is broken.
std::vector<std::string> wrapped(const Fonts& f, bool bold, const std::string& text, float size, float width) {
  std::vector<std::string> out;
  std::string line, word;
  auto flush = [&] {
    if (word.empty()) return;
    if (!line.empty() && textWide(f, bold, line + " " + word, size) > width) out.push_back(std::exchange(line, {}));
    line += (line.empty() ? "" : " ") + word;
    word.clear();
    while (textWide(f, bold, line, size) > width) {
      size_t cut = line.size();
      auto back = [&] { do --cut; while (cut > 0 && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80); };
      do back(); while (cut > 0 && textWide(f, bold, line.substr(0, cut), size) > width);
      if (cut == 0) break;
      out.push_back(line.substr(0, cut));
      line = line.substr(cut);
    }
  };
  for (const char c : text) {
    if (c == ' ' || c == '\n' || c == '\t' || c == '\r') flush();
    else word += c;
  }
  flush();
  if (!line.empty()) out.push_back(line);
  return out;
}

struct Pen {
  const Fonts& f;
  PaperPage* page = nullptr;
  float sp = 1;

  void sign(unsigned cp, float x, float y, bool middle = true, float spaces = 0) const {
    const int g = f.music.glyph(cp);
    if (g == 0) return;
    const float size = 4.0f * (spaces > 0 ? spaces : sp);  // (SMuFL: an em is four staff spaces)
    if (middle) {
      const outline::Box b = f.music.box(g);
      x -= (b.x0 + b.x1) * 0.5f * size;
    }
    page->glyphs.push_back({&f.music, g, x, y, size, cp});
  }
  void digits(int n, float x, float y) const {
    x -= digitsWide(n) * 0.5f * sp;
    for (const char c : std::to_string(n)) sign(0xE080u + static_cast<unsigned>(c - '0'), x + digitWide(c) * 0.5f * sp, y), x += digitWide(c) * sp;
  }
  float text(Text::Kind kind, const std::string& t, float x, float y, float size, bool bold) const {
    Text at;
    at.kind = kind, at.text = t, at.x = x, at.y = y, at.size = size;
    const Font* before = nullptr;
    int last = 0;
    for (const uint32_t cp : outline::codePoints(t)) {
      const Letter l = letterOf(f, bold, cp);
      if (before == l.font) x += l.font->kern(last, l.glyph) * size;
      if (!l.font->path(l.glyph).empty()) page->glyphs.push_back({l.font, l.glyph, x + l.in * size, y - l.up * size, size * l.scale, cp});
      x += l.advance * size, before = l.font, last = l.glyph;
    }
    at.width = x - at.x;
    page->texts.push_back(at);
    return at.width;
  }
  void quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3) const {
    Shape s;
    s.path = {{Point::Kind::Move, x0, y0, 0, 0, 0, 0}, {Point::Kind::Line, x1, y1, 0, 0, 0, 0}, {Point::Kind::Line, x2, y2, 0, 0, 0, 0}, {Point::Kind::Line, x3, y3, 0, 0, 0, 0}, {Point::Kind::Line, x0, y0, 0, 0, 0, 0}};
    page->shapes.push_back(std::move(s));
  }
  void box(float x0, float y0, float x1, float y1) const { quad(x0, y0, x1, y0, x1, y1, x0, y1); }
  void level(float x0, float x1, float y, float width) const { box(x0, y - width * 0.5f, x1, y + width * 0.5f); }
  void upright(float x, float y0, float y1, float width) const { box(x - width * 0.5f, std::min(y0, y1), x + width * 0.5f, std::max(y0, y1)); }
  void dot(float x, float y, float r) const {
    const float k = 0.5523f * r;
    Shape s;
    s.path = {{Point::Kind::Move, x, y - r, 0, 0, 0, 0},
              {Point::Kind::Cubic, x + r, y, x + k, y - r, x + r, y - k},
              {Point::Kind::Cubic, x, y + r, x + r, y + k, x + k, y + r},
              {Point::Kind::Cubic, x - r, y, x - k, y + r, x - r, y + k},
              {Point::Kind::Cubic, x, y - r, x - r, y - k, x - k, y - r}};
    page->shapes.push_back(std::move(s));
  }
  void tie(float x0, float x1, float y, bool up) const {
    const float d = up ? -1.0f : 1.0f, m = (x0 + x1) * 0.5f, bend = std::min(1.15f, 0.45f + (x1 - x0) / sp * 0.04f) * sp * d, thick = 0.2f * sp * d;
    y += d * 0.60f * sp;
    auto curve = [&](float from, float cy, float to) {
      return Point{Point::Kind::Cubic, to, y, from + (m - from) * 2.0f / 3.0f, y + (cy - y) * 2.0f / 3.0f, to + (m - to) * 2.0f / 3.0f, y + (cy - y) * 2.0f / 3.0f};
    };
    Shape s;
    s.path = {{Point::Kind::Move, x0, y, 0, 0, 0, 0}, curve(x0, y + 2.0f * bend + thick, x1), curve(x1, y + 2.0f * bend - thick, x0)};
    page->shapes.push_back(std::move(s));
  }
  void brace(float x, float y0, float y1) const {
    const float u = sp / 8.0f, m = (y0 + y1) * 0.5f, e = std::min(34.0f * u, (m - y0) * 0.5f);
    for (const float end : {y0, y1}) {  // each half on its own, the same shape
      const float d = end < m ? e : -e;
      Shape s;
      s.path = {{Point::Kind::Move, x, end, 0, 0, 0, 0}, {Point::Kind::Cubic, x - 10 * u, m, x - 13 * u, end + d, x + 3 * u, m - d}, {Point::Kind::Cubic, x, end, x + 9 * u, m - d * 0.9f, x - 7 * u, end + d}};
      page->shapes.push_back(std::move(s));
    }
  }
};

MarkText markText() { return {0.31f * kTupletFont, 0.364f * kTupletFont, 0.364f * kOctaveFont, 0.3f}; }

// One bar of one staff, its bar line at `x`, its top line at `y`.
void drawBar(const Pen& pen, const PlateStaff& st, float x, float y) {
  const float sp = pen.sp;
  auto X = [&](float v) { return x + v * sp; };
  auto Y = [&](float v) { return y + v * sp; };
  // The short lines off the staff, one for all the heads of a moment.
  for (size_t k = 0; k < st.heads.size();) {
    std::map<int, std::pair<float, float>> lines;
    const Tick start = st.heads[k].start;
    const size_t first = k;
    auto grow = [&](int l, const HeadMark& h) {
      const float half = (h.value == Value::Whole ? kWholeHalf : kHeadHalf) + 0.42f;
      auto& w = lines.emplace(l, std::make_pair(h.x - half, h.x + half)).first->second;
      w.first = std::min(w.first, h.x - half), w.second = std::max(w.second, h.x + half);
    };
    for (; k < st.heads.size() && st.heads[k].start == start; ++k) {
      const HeadMark& h = st.heads[k];
      for (int l = -1; static_cast<float>(l) >= h.y - 0.01f; --l) grow(l, h);
      for (int l = 5; static_cast<float>(l) <= h.y + 0.01f; ++l) grow(l, h);
    }
    for (size_t j = first; j < k; ++j)  // (a line starts right of the accidental it would run into)
      if (const HeadMark& h = st.heads[j]; h.accidental != kNoAccidental)
        for (auto& [l, w] : lines)
          if (std::fabs(h.y - static_cast<float>(l)) < 1.6f && h.accidentalX < w.first + 0.5f) w.first = std::max(w.first, h.accidentalX + 0.62f);
    for (const auto& [l, w] : lines) pen.level(X(w.first), X(w.second), Y(static_cast<float>(l)), kLedgerLine * sp);
  }
  for (const HeadMark& h : st.heads) {
    pen.page->heads.push_back({h.note, h.start, X(h.x), Y(h.y)});
    pen.sign(headSign(h.value, h.shape), X(h.x), Y(h.y));
    if (h.accidental != kNoAccidental) pen.sign(accidentalSign(h.accidental), X(h.accidentalX), Y(h.y));
    for (int d = 0; d < h.dots; ++d) pen.dot(X(h.dotX + 0.5f * static_cast<float>(d)), Y(h.dotY), 0.2f * sp);
  }
  for (const StemMark& m : st.stems) {
    pen.upright(X(m.x), Y(m.y0 - (m.up ? 0.1f : -0.1f)), Y(m.y1), kStemLine * sp);
    if (m.flags > 0) pen.sign((m.up ? 0xE240u : 0xE241u) + 2u * static_cast<unsigned>(m.flags - 1), X(m.x - kStemLine * 0.5f), Y(m.y1), false);
  }
  for (const BeamMark& m : st.beams) {
    const float t = (m.up ? 1.0f : -1.0f) * kBeamThick, x0 = X(m.x0 - kStemLine * 0.5f), x1 = X(m.x1 + kStemLine * 0.5f);
    pen.quad(x0, Y(m.y0), x1, Y(m.y1), x1, Y(m.y1 + t), x0, Y(m.y0 + t));
  }
  for (const RestMark& r : st.rests) {
    const float from = r.value == Value::Whole ? r.y - 1.0f : r.y;  // a whole or half rest off the staff keeps a line
    if (r.value <= Value::Half && (from < 0.0f || from > 4.0f)) pen.level(X(r.x - 1.05f), X(r.x + 1.05f), Y(from), kLedgerLine * sp);
    pen.sign(0xE4E3u + static_cast<unsigned>(r.value), X(r.x), Y(from));
    for (int d = 0; d < r.dots; ++d) pen.dot(X(r.x + 1.0f + 0.5f * static_cast<float>(d)), Y(r.y - 0.5f), 0.2f * sp);
  }
  for (const TieMark& t : st.ties) pen.tie(X(t.x0), X(t.x1), Y(t.y), t.up);
  for (const TupletMark& t : st.tuplets) {
    const std::string num = std::to_string(t.number);
    const float size = kTupletFont * sp, wide = textWide(pen.f, true, num, size), m = X((t.x0 + t.x1) * 0.5f), mid = Y(tupletY(t, markText()));
    pen.text(Text::Kind::Tuplet, num, m - wide * 0.5f, mid + 0.364f * size, size, true);
    if (!t.bracket) continue;
    const float d = (t.up ? 0.6f : -0.6f) * sp, gap = wide * 0.5f + 0.35f * sp, line = kStemLine * sp;
    pen.upright(X(t.x0) + line * 0.5f, mid - (d > 0 ? line : -line) * 0.5f, mid + d, line);
    pen.upright(X(t.x1) - line * 0.5f, mid - (d > 0 ? line : -line) * 0.5f, mid + d, line);
    if (m - gap > X(t.x0)) pen.level(X(t.x0), m - gap, mid, line);
    if (m + gap < X(t.x1)) pen.level(m + gap, X(t.x1), mid, line);
  }
}

int signsOf(const Section& s) {
  int n = 0;
  for (const int f : s.fifths) n = std::max(n, std::abs(f));
  return n;
}
// The signs a new key begins with: those it takes back when it has none itself.
int takenBack(int was, int now) { return now == 0 ? std::abs(was) : 0; }

struct SystemPlan {
  size_t first = 0, end = 0;
  std::vector<float> at, words;  // each staff's top line and each part's words' baseline, from the first staff's top line
  float top = 0, bottom = 4, chordAt = 0;
  bool rests = false;            // nobody plays in its last bar
};

}  // namespace

Paper paper(const Sheet& sheet, const Look& look, const Fonts& fonts) {
  Paper out;
  out.width = look.width, out.height = look.height;
  out.pages.emplace_back();
  if (sheet.empty() || !fonts.ok()) return out;
  out.music = &fonts.music, out.regular = &fonts.regular, out.bold = &fonts.bold;
  const float textW = look.width - 2.0f * kMargin;
  Pen pen{fonts, &out.pages[0], 1.0f};

  // The page's head.
  float headEnd = kMargin;
  constexpr float kTitle = 21.0f, kSmall = 10.0f, kTempo = 10.0f;
  for (const std::string& line : wrapped(fonts, true, look.title, kTitle, textW)) {
    headEnd += kTitle * 1.2f;
    pen.text(Text::Kind::Title, line, (look.width - textWide(fonts, true, line, kTitle)) * 0.5f, headEnd - kTitle * 0.25f, kTitle, true);
  }
  const auto left = wrapped(fonts, false, look.part, kSmall, textW), right = wrapped(fonts, false, look.composer, kSmall, textW);
  if (!left.empty() || !right.empty()) {
    if (headEnd > kMargin) headEnd += 12.0f;
    auto wide = [&](const std::vector<std::string>& lines) {
      float w = 0;
      for (const auto& l : lines) w = std::max(w, textWide(fonts, false, l, kSmall));
      return w;
    };
    const bool beside = wide(left) + wide(right) + 24.0f <= textW;
    float yl = headEnd, yr = headEnd;
    for (const auto& l : left) yl += kSmall * 1.35f, pen.text(Text::Kind::Part, l, kMargin, yl - 3.0f, kSmall, false);
    if (!beside) yr = yl;
    for (const auto& l : right) yr += kSmall * 1.35f, pen.text(Text::Kind::Composer, l, look.width - kMargin - textWide(fonts, false, l, kSmall), yr - 3.0f, kSmall, false);
    headEnd = std::max(yl, yr);
  }
  if (look.tempo && sheet.bpm > 0) {
    headEnd += headEnd > kMargin ? 14.0f : 0.0f;
    char num[32];
    std::snprintf(num, sizeof num, "%.2f", sheet.bpm);
    std::string bpm = num;
    while (bpm.back() == '0') bpm.pop_back();
    if (bpm.back() == '.') bpm.pop_back();
    headEnd += kTempo * 1.35f;
    const float small = 2.6f;  // a small quarter note
    const float hx = kMargin + kHeadHalf * small, hy = headEnd - 3.0f - 0.5f * small;
    pen.sign(0xE0A4, hx, hy, true, small);
    pen.upright(hx + kStemOut * small, hy, hy - 3.3f * small, 0.14f * small);
    pen.text(Text::Kind::Tempo, "= " + bpm, hx + 5.5f, headEnd - 3.0f, kTempo, true);
  }
  headEnd += headEnd > kMargin ? 12.0f : 0.0f;

  // The bars, with room for the texts and for what a bar begins with.
  Page page = sheet.page;
  const bool chords = look.chords && !sheet.chords.empty(), several = sheet.parts.size() > 1;
  std::vector<std::string> names;
  for (const Chord& c : sheet.chords) names.push_back(scorepart::withSigns(harmony::format(c.spell)));
  page.texts.clear(), page.rooms.clear();
  if (chords)
    for (size_t i = 0; i < names.size(); ++i) page.texts.push_back({sheet.chords[i].start, 0, kHeadHalf, textWide(fonts, true, names[i], kChordFont) - kHeadHalf});
  auto barEnd = [&](Tick t) {
    for (const PageBar& b : page.staves[0].bars)
      if (t < b.start + b.length) return b.start + b.length;
    return sheet.length;
  };
  std::vector<bool> words(sheet.parts.size(), false);
  auto halfWord = [&](const WordPlace& p) { return textWide(fonts, false, p.word.text, kWordFont) * 0.5f; };
  for (size_t i = 0; i < sheet.parts.size() && look.words; ++i) {
    const Part& part = sheet.parts[i];
    words[i] = !part.marks.empty();
    for (const WordMark& m : part.marks) {
      const WordPlace& p = part.places[m.place];
      const float half = halfWord(p);
      const bool hyphen = m.after == WordMark::After::Hyphen, over = hyphen && (m.to < 0 || part.places[static_cast<size_t>(m.to)].at >= barEnd(p.at));
      page.texts.push_back({p.at, 1 + static_cast<int>(i), half, half + (over ? 1.6f : hyphen ? 0.95f : 0.0f)});
    }
  }
  std::stable_sort(page.texts.begin(), page.texts.end(), [](const PageText& a, const PageText& b) { return a.at < b.at; });
  int most = 0;
  for (const Section& s : sheet.sections) most = std::max(most, signsOf(s));
  for (size_t i = 1; i < sheet.sections.size(); ++i) {
    const Section &s = sheet.sections[i], &was = sheet.sections[i - 1];
    if (!s.newKey && !s.newMeter) continue;
    float key = 0;
    if (s.newKey) {
      int n = 0;
      for (size_t p = 0; p < s.fifths.size(); ++p) n = std::max(n, std::abs(s.fifths[p]) + (s.fifths[p] != was.fifths[p] ? takenBack(was.fifths[p], s.fifths[p]) : 0));
      if (n > 0) key = 0.7f + static_cast<float>(n) * kKeyStep;
    }
    const float meter = s.newMeter ? 0.7f + meterWide(s.meter) : 0.0f;
    page.rooms.push_back({s.start, key + meter, meter});
  }

  // How large: the widest bar fits a row and the tallest system a page.
  const Meter& first = sheet.sections.front().meter;
  const bool braced = std::any_of(sheet.parts.begin(), sheet.parts.end(), [](const Part& p) { return p.count > 1; });
  const float inset = braced ? 1.9f : 0.0f;  // the staves' left end from the margin: a brace stands there
  const float headRest = kKeyAt + static_cast<float>(most) * kKeyStep - 0.3f, headLen = headRest + 0.3f + 0.36f + meterWide(first) + 0.4f;
  const Plate natural = plate(page, sheet.ppq);
  const float widest = widestBar(natural), foot = look.height - kMargin - 5.0f;  // (the page's number begins there)
  Plate rows;
  std::vector<SystemPlan> plans;
  const size_t staves = page.staves.size();
  auto plan = [&](float sp) {
    const float rowLen = textW / sp - inset;
    rows = plateRows(page, sheet.ppq, rowsOf(natural, rowLen - headLen, rowLen - headRest));
    plans.clear();
    for (size_t r = 0; r < rows.rows.size(); ++r) {
      SystemPlan w;
      w.first = rows.rows[r], w.end = rows.rowEnd(r);
      std::vector<float> top(staves, -1.6f), bottom(staves, 5.6f);  // (a clef's)
      for (size_t b = w.first; b < w.end; ++b)
        for (size_t st = 0; st < staves; ++st) {
          const PlateStaff& ps = rows.bars[b].staves[st];
          top[st] = std::min(top[st], ps.top), bottom[st] = std::max(bottom[st], ps.bottom);
          for (const HeadMark& h : ps.heads)
            if (h.accidental == -1 || h.accidental == -2) top[st] = std::min(top[st], h.y - 1.8f);  // (a flat is the tallest)
          if (ps.octave == 0) continue;
          const float y = octaveLine(rows, st, b, w.first, w.end, markText()).y;
          top[st] = std::min(top[st], y - 0.9f), bottom[st] = std::max(bottom[st], y + 0.9f);
        }
      w.at.assign(staves, 0.0f), w.words.assign(sheet.parts.size(), 0.0f);
      const bool named = several && r == 0;
      const float nameRoom = named ? kNameFont + 0.5f : 0.0f;
      for (size_t i = 0; i < sheet.parts.size(); ++i) {
        const Part& part = sheet.parts[i];
        for (size_t st = part.first; st < part.first + part.count; ++st) {
          if (st > 0) {
            const float apart = st == part.first ? kPartApart : kStaffApart;
            w.at[st] = std::max(w.at[st - 1] + apart, w.bottom + kStaffClear - top[st] + (st == part.first ? nameRoom : 0.0f));
          }
          w.bottom = w.at[st] + bottom[st];
          if (st != part.first || !words[i]) continue;
          w.words[i] = w.bottom + kWordClear + kWordHigh;
          w.bottom = w.words[i] + kWordLow;
        }
      }
      w.top = top[0];
      if (chords) w.chordAt = std::min(-kChordOver, top[0] - kChordClear), w.top = std::min(w.top, w.chordAt - 0.75f * kChordFont);
      if (look.barNumbers) w.top = std::min(w.top, -kNumberUp - 0.75f * kNumberFont);
      w.top -= nameRoom;
      w.rests = true;
      for (const PlateStaff& ps : rows.bars[w.end - 1].staves) w.rests = w.rests && ps.heads.empty();
      plans.push_back(std::move(w));
    }
  };
  float sp = std::min(several ? kLargest * 0.86f : kLargest, textW / (inset + headLen + widest + 0.02f));
  // A little larger or smaller where the rows then begin with the phrases, every four bars (every two in dense music).
  auto phrased = [&](float at) {
    const float rowLen = textW / at - inset;
    const std::vector<size_t> starts = rowsOf(natural, rowLen - headLen, rowLen - headRest).first;
    const size_t phrase = natural.bars.size() >= 3 * starts.size() ? 4 : 2;
    float good = 0;
    for (const size_t b : starts) good += b % phrase == 0 ? 1.0f : 0.0f;
    return starts.size() > 1 ? good / static_cast<float>(starts.size()) : 1.0f;
  };
  const float widestSp = std::min(kLargest, textW / (inset + headLen + widest + 0.02f));
  if (const float asIs = phrased(sp); asIs < 0.99f)
    for (const float by : {1.04f, 1.08f, 1.12f, 1.16f, 0.97f, 0.94f, 0.91f, 0.88f})
      if (sp * by <= widestSp && phrased(sp * by) > asIs + 0.3f) {
        sp *= by;
        break;
      }
  for (int i = 0; i < 12; ++i) {
    plan(sp);
    float tallest = 0;
    for (const SystemPlan& w : plans) tallest = std::max(tallest, w.bottom - w.top);
    tallest += kFootClear;
    if (tallest * sp <= foot - headEnd) break;
    sp = std::min(sp * 0.97f, (foot - headEnd) / tallest);
  }
  out.space = pen.sp = sp;
  const float pageEnd = foot - kFootClear * sp;

  // The systems on the pages; one more page is started early where the last bar on this one is a rest: time to turn it.
  struct On {
    size_t from, to;
  };
  std::vector<On> pages;
  auto heightOf = [&](const SystemPlan& w) { return (w.bottom - w.top) * sp; };
  const float clear = kSystemClear * sp;
  for (size_t i = 0; i < plans.size();) {
    const float room = pageEnd - (pages.empty() ? headEnd : kMargin);
    float used = 0;
    size_t to = i;
    while (to < plans.size() && (to == i || used + clear + heightOf(plans[to]) <= room + 0.01f)) used += (to > i ? clear : 0.0f) + heightOf(plans[to]), ++to;
    if (!several && to < plans.size() && to > i + 1 && !plans[to - 1].rests)
      for (size_t back = to - 1; back > i + 1 && (back - i) * 3 >= (to - i) * 2; --back)
        if (plans[back - 1].rests) {
          to = back;
          break;
        }
    pages.push_back({i, to});
    i = to;
  }

  const float x0 = kMargin + inset * sp, xEnd = look.width - kMargin;
  for (size_t pg = 0; pg < pages.size(); ++pg) {
    if (pg > 0) out.pages.emplace_back();
    pen.page = &out.pages[pg];
    const float start = pg == 0 ? headEnd : kMargin;
    float used = 0, gap = clear;
    for (size_t r = pages[pg].from; r < pages[pg].to; ++r) used += heightOf(plans[r]);
    // A page that another one follows is filled to its foot.
    if (const size_t n = pages[pg].to - pages[pg].from; pg + 1 < pages.size() && n > 1) gap = std::min((pageEnd - start - used) / static_cast<float>(n - 1), clear * 3.0f);
    float y = start;
    for (size_t r = pages[pg].from; r < pages[pg].to; ++r) {
      const SystemPlan& w = plans[r];
      const float top = y - w.top * sp;  // the first staff's top line
      y += heightOf(w) + gap;
      System sys;
      sys.firstBar = w.first, sys.endBar = w.end, sys.top = top + w.top * sp, sys.bottom = top + w.bottom * sp;
      auto staffY = [&](size_t st) { return top + w.at[st] * sp; };
      for (size_t st = 0; st < staves; ++st) sys.staves.push_back(staffY(st));
      pen.page->systems.push_back(sys);
      const float musicX = x0 + (r == 0 ? headLen : headRest) * sp - rows.rowX(r) * sp;
      const float musicEnd = std::min(xEnd, musicX + (rows.rowX(r) + rows.rowWidth(r)) * sp);
      const Tick rowStart = rows.bars[w.first].start, rowStop = rows.bars[w.end - 1].start + rows.bars[w.end - 1].length;
      const Section& in = sheet.sections[sheet.sectionAt(rowStart)];
      const float line = kStaffLine * sp;

      for (size_t i = 0; i < sheet.parts.size(); ++i) {
        const Part& part = sheet.parts[i];
        const float y0 = staffY(part.first) - line * 0.5f, y1 = staffY(part.first + part.count - 1) + 4.0f * sp + line * 0.5f;
        for (size_t st = part.first; st < part.first + part.count; ++st) {
          for (int l = 0; l < 5; ++l) pen.level(x0, musicEnd, staffY(st) + static_cast<float>(l) * sp, line);
          const Clef clef = page.staves[st].clef;
          const size_t c = static_cast<size_t>(clef);
          pen.sign(kClefSign[c], x0 + kClefX[c] * sp, staffY(st) + kClefY[c] * sp);
          auto key = [&](float x, int fifths, bool back) {  // its signs, or their naturals
            const auto steps = signatureSteps(clef, fifths);
            for (size_t k = 0; k < steps.size(); ++k)
              pen.sign(accidentalSign(back ? 0 : fifths > 0 ? 1 : -1), x + static_cast<float>(k) * kKeyStep * sp, staffY(st) + static_cast<float>(middleLine(clef) + 4 - steps[k]) * 0.5f * sp);
            return x + static_cast<float>(steps.size()) * kKeyStep * sp;
          };
          auto meter = [&](float x, const Meter& m) { pen.digits(m.num, x, staffY(st) + sp), pen.digits(m.den, x, staffY(st) + 3.0f * sp); };
          key(x0 + kKeyAt * sp, in.fifths[i], false);
          if (r == 0) meter(x0 + (headLen - 0.4f - meterWide(first) * 0.5f) * sp, first);
          for (size_t b = w.first; b < w.end; ++b) {
            const PlateBar& bar = rows.bars[b];
            const float bx = musicX + bar.x * sp;
            if (bar.lead > 0) {
              const size_t at = sheet.sectionAt(bar.start);
              const Section& s = sheet.sections[at];
              float kx = bx + (0.7f + 0.5f) * sp;
              if (s.newKey && b > w.first && s.fifths[i] != sheet.sections[at - 1].fifths[i]) {
                if (takenBack(sheet.sections[at - 1].fifths[i], s.fifths[i]) > 0) kx = key(kx, sheet.sections[at - 1].fifths[i], true);
                key(kx, s.fifths[i], false);
              }
              if (s.newMeter) meter(bx + (bar.lead - meterWide(s.meter) * 0.5f) * sp, s.meter);
            }
            drawBar(pen, bar.staves[st], bx, staffY(st));
            if (bar.staves[st].octave == 0) continue;
            const OctaveLine o = octaveLine(rows, st, b, w.first, w.end, markText());
            if (o.first != b) continue;
            const auto& heads = bar.staves[st].heads;
            const char* const text = o.octaves == 1 ? "8va" : o.octaves == 2 ? "15ma" : o.octaves == -1 ? "8vb" : "15mb";
            const float oy = staffY(st) + o.y * sp, size = kOctaveFont * sp, dash = kStemLine * sp;
            float ox = bx + (heads.empty() ? 0.4f : heads.front().x - kHeadHalf) * sp;
            ox += pen.text(Text::Kind::Octave, text, ox, oy + 0.364f * size, size, true) + 0.4f * sp;
            const float oe = musicX + (rows.bars[o.last].x + rows.bars[o.last].width - 0.5f) * sp;
            if (oe < ox + 0.4f * sp) continue;
            for (float d = ox; d < oe; d += 0.9f * sp) pen.level(d, std::min(d + 0.5f * sp, oe), oy, dash);
            pen.upright(oe, oy, oy + (o.octaves > 0 ? 0.8f : -0.8f) * sp, dash);
          }
        }
        for (size_t b = w.first; b < w.end; ++b) {
          const float bx = b + 1 == w.end ? musicEnd : musicX + (rows.bars[b].x + rows.bars[b].width) * sp;
          if (b + 1 == rows.bars.size()) {  // the end
            pen.box(bx - kThick * sp, y0, bx, y1);
            pen.box(bx - (kThick + 0.4f + kBarLine) * sp, y0, bx - (kThick + 0.4f) * sp, y1);
          } else {
            pen.box(bx - kBarLine * sp, y0, bx, y1);
          }
        }
        if (part.count > 1) pen.brace(x0 - 0.55f * sp, staffY(part.first), staffY(part.first + part.count - 1) + 4.0f * sp);
        if (several && r == 0) {
          const float over = i == 0 ? w.top + kNameFont * 0.8f : w.at[part.first] - 1.6f - 0.7f;
          const auto lines = wrapped(fonts, false, part.name, kNameFont * sp, xEnd - x0 - 0.6f * sp);
          if (!lines.empty()) pen.text(Text::Kind::Name, lines.front(), x0 + 0.6f * sp, top + over * sp, kNameFont * sp, false);
        }

        // The words, with what goes on after each.
        if (!words[i]) continue;
        const float base = top + w.words[i] * sp;
        auto xAt = [&](int place) { return musicX + rows.xOf(static_cast<double>(part.places[static_cast<size_t>(place)].at)) * sp; };
        for (const WordMark& m : part.marks) {
          const WordPlace& p = part.places[m.place];
          const Tick until = m.to >= 0 ? part.places[static_cast<size_t>(m.to)].at : p.at;
          if (p.at >= rowStop || until < rowStart) continue;
          const bool here = p.at >= rowStart, ends = until < rowStop;
          const float half = halfWord(p) * sp, lx = xAt(static_cast<int>(m.place)) - half;
          if (here) pen.text(Text::Kind::Word, m.text, lx, base, kWordFont * sp, false);
          if (m.after == WordMark::After::None) continue;
          const float from = here ? lx + 2.0f * half + 0.3f * sp : musicX + rows.rowX(r) * sp;
          if (m.after == WordMark::After::Line) {
            const float to = ends ? xAt(m.to) + kHeadHalf * sp : musicEnd - 0.4f * sp;
            if (to > from + 0.4f * sp) pen.level(from, to, base, 0.12f * sp);
            continue;
          }
          const float wide = 0.55f * sp, room = 12.0f * sp;
          const float to = m.to < 0 ? from + wide : ends ? xAt(m.to) - halfWord(part.places[static_cast<size_t>(m.to)]) * sp - 0.2f * sp : musicEnd - 0.2f * sp;
          if (to < from + wide * 0.8f) continue;
          const int n = std::max(1, static_cast<int>((to - from) / room));
          for (int h = 0; h < n; ++h) {
            const float c = from + (to - from) * (static_cast<float>(h) + 0.5f) / static_cast<float>(n);
            pen.level(c - wide * 0.5f, c + wide * 0.5f, base - 0.5f * sp, 0.14f * sp);
            pen.page->texts.push_back({Text::Kind::Hyphen, "-", c - wide * 0.5f, base, kWordFont * sp, wide});
          }
        }
      }
      // The line that joins all the staves at their left.
      pen.box(x0, staffY(0) - line * 0.5f, x0 + kBarLine * sp, staffY(staves - 1) + 4.0f * sp + line * 0.5f);
      if (look.barNumbers && r > 0) {
        const std::string n = std::to_string(w.first + 1);
        pen.text(Text::Kind::BarNumber, n, x0, staffY(0) - kNumberUp * sp, kNumberFont * sp, false);
      }
      if (chords)
        for (size_t c = 0; c < names.size(); ++c) {
          const Tick at = sheet.chords[c].start;
          if (at < rowStart || at >= rowStop) continue;
          pen.text(Text::Kind::Chord, names[c], musicX + (rows.xOf(static_cast<double>(at)) - kHeadHalf) * sp, top + w.chordAt * sp, kChordFont * sp, true);
        }
    }
    const std::string n = std::to_string(pg + 1);
    pen.text(Text::Kind::PageNumber, n, (look.width - textWide(fonts, false, n, 9.0f)) * 0.5f, look.height - kMargin + 2.0f, 9.0f, false);
  }
  return out;
}

namespace {
std::string number(float v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.0f", static_cast<double>(v));
  return std::string(b) == "-0" ? "0" : b;
}
}  // namespace

std::string pdf(const Paper& p, const std::string& title) {
  pdf::Doc doc(static_cast<double>(p.width), static_cast<double>(p.height));
  doc.setTitle(title);
  doc.setCreator("Gridline");
  constexpr float kEm = 2048.0f;
  doc.setFontNotice("Bravura: Copyright \xC2\xA9 Steinberg Media Technologies GmbH, with Reserved Font Name \"Bravura\". Inter: Copyright \xC2\xA9 The Inter Project Authors. "
                    "Both under the SIL Open Font License, Version 1.1.");
  std::map<const Font*, int> fonts;
  for (const auto& [font, name] : {std::pair<const Font*, const char*>{p.music, "Bravura"}, {p.regular, "Inter-Regular"}, {p.bold, "Inter-Bold"}})
    if (font) fonts[font] = doc.addFont(name, static_cast<double>(kEm));
  std::map<std::tuple<const Font*, int, uint32_t>, int> forms;  // each letter and sign once in the file (a sharp is both)
  for (const PaperPage& pg : p.pages) {
    doc.newPage();
    doc.fillColor({0.0, 0.0, 0.0});
    for (const Shape& s : pg.shapes) {
      for (const Point& q : s.path) {
        if (q.kind == Point::Kind::Move) doc.moveTo(static_cast<double>(q.x), static_cast<double>(q.y));
        else if (q.kind == Point::Kind::Line) doc.lineTo(static_cast<double>(q.x), static_cast<double>(q.y));
        else doc.curveTo(static_cast<double>(q.x1), static_cast<double>(q.y1), static_cast<double>(q.x2), static_cast<double>(q.y2), static_cast<double>(q.x), static_cast<double>(q.y));
      }
      doc.fillPath();
    }
    for (const Glyph& g : pg.glyphs) {
      const auto own = fonts.find(g.font);
      const auto [it, fresh] = forms.try_emplace({g.font, g.glyph, static_cast<uint32_t>(g.code)}, 0);
      if (fresh) {
        std::string body;
        for (const Point& q : g.font->path(g.glyph)) {
          if (q.kind == Point::Kind::Cubic) body += number(q.x1 * kEm) + " " + number(-q.y1 * kEm) + " " + number(q.x2 * kEm) + " " + number(-q.y2 * kEm) + " ";
          body += number(q.x * kEm) + " " + number(-q.y * kEm) + (q.kind == Point::Kind::Move ? " m\n" : q.kind == Point::Kind::Line ? " l\n" : " c\n");
        }
        const outline::Box b = g.font->box(g.glyph);
        const double x0 = std::floor(static_cast<double>(b.x0 * kEm)) - 1.0, y0 = std::floor(static_cast<double>(-b.y1 * kEm)) - 1.0;
        const double x1 = std::ceil(static_cast<double>(b.x1 * kEm)) + 1.0, y1 = std::ceil(static_cast<double>(-b.y0 * kEm)) + 1.0;
        it->second = own != fonts.end() ? doc.addLetter(own->second, body + "f\n", x0, y0, x1, y1, static_cast<double>(g.font->advance(g.glyph) * kEm), g.code) : doc.addForm(body + "f\n", x0, y0, x1, y1);
      }
      if (own != fonts.end()) doc.showLetter(own->second, it->second, static_cast<double>(g.x), static_cast<double>(g.y), static_cast<double>(g.size));
      else doc.useForm(it->second, static_cast<double>(g.x), static_cast<double>(g.y), static_cast<double>(g.size / kEm));
    }
  }
  return doc.finish();
}

outline::Coverage picture(const Paper& p, size_t page, float scale) {
  outline::Coverage out(std::max(1, static_cast<int>(std::lround(p.width * scale))), std::max(1, static_cast<int>(std::lround(p.height * scale))));
  if (page >= p.pages.size()) return out;
  for (const Shape& s : p.pages[page].shapes) out.paint(s.path, scale, 0.0f, 0.0f);
  for (const Glyph& g : p.pages[page].glyphs) out.paint(g.font->path(g.glyph), g.size * scale, g.x * scale, g.y * scale);
  return out;
}

}  // namespace gl::sheet
