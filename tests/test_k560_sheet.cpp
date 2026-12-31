// Gridline — K-560: sheet music (core/SheetSong.h, SheetPaper.h).
//  1. the arrangement as written music: clips, repeats, transposes, muted things, the pattern while nothing is arranged;
//  2. every note on the paper once, whatever the song's length, and nothing over the margins;
//  3. metres and keys that change, bars cut short, notes tied over the change;
//  4. a part for a transposing instrument: notes, key and chord names move, the song does not;
//  5. what stands on the page: title, composer, tempo, chords, words, bar numbers, each left out on request;
//  6. systems do not touch, pages are numbered;
//  7. the PDF file and the picture.
// With GRIDLINE_SHEET_OUT=<folder> the papers are written there to be looked at.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Project.h"
#include "core/ScorePart.h"
#include "core/SheetPaper.h"
#include "core/SmoothScore.h"

using namespace gl;

namespace {
constexpr Tick kQ = 96, kBar = 384;
std::string gDir;
sheet::Fonts gFonts;

struct Maker {
  Song s;
  ObjectId next = 9000;
  Maker() {
    s = Song{};
    s.ppq = 96, s.tempo = 124;
    s.channels.clear(), s.patterns.clear(), s.playlist.clear();
  }
  ObjectId channel(const char* name) {
    Channel c;
    c.id = next++, c.name = name;
    s.channels.push_back(c);
    return c.id;
  }
  ObjectId pattern(std::map<ObjectId, std::vector<Note>> notes) {
    Pattern p;
    p.id = next++, p.name = "P";
    p.notes = std::move(notes);
    s.patterns.push_back(p);
    return p.id;
  }
  Clip& clip(ObjectId pattern, Tick start, Tick length = 0) {
    Clip c;
    c.id = next++, c.kind = ClipKind::Pattern, c.pattern = pattern, c.start = start, c.length = length, c.loop = true;
    s.playlist.push_back(c);
    return s.playlist.back();
  }
  void chord(Tick start, Tick length, const char* name) {
    HarmonyChord c;
    c.id = next++, c.start = start, c.length = length;
    harmony::parse(name, c.spell);
    s.harmony.chords.push_back(c);
  }
  void key(Tick pos, int root, int scale) {
    HarmonyKey k;
    k.id = next++, k.pos = pos, k.root = root, k.scale = scale;
    s.harmony.keys.push_back(k);
  }
  void meter(Tick pos, int num, int den) {
    Marker m;
    m.id = next++, m.pos = pos, m.timeSigNum = num, m.timeSigDen = den;
    s.markers.push_back(m);
  }
};
Note N(Tick a, Tick len, int p) { return Note(a, len, p, 100); }
Note W(Tick a, Tick len, int p, const char* word, bool goesOn = false) {
  Note n = N(a, len, p);
  n.word.text = word, n.word.goesOn = goesOn;
  return n;
}

void keep(const char* name, const sheet::Paper& p) {
  const char* const dir = std::getenv("GRIDLINE_SHEET_OUT");
  if (!dir || !*dir) return;
  std::ofstream(std::string(dir) + "/" + name + ".pdf", std::ios::binary) << sheet::pdf(p, name);
}

size_t count(const sheet::Paper& p, sheet::Text::Kind k) {
  size_t n = 0;
  for (const auto& pg : p.pages) n += static_cast<size_t>(std::count_if(pg.texts.begin(), pg.texts.end(), [&](const auto& t) { return t.kind == k; }));
  return n;
}
std::vector<std::string> texts(const sheet::Paper& p, sheet::Text::Kind k) {
  std::vector<std::string> out;
  for (const auto& pg : p.pages)
    for (const auto& t : pg.texts)
      if (t.kind == k) out.push_back(t.text);
  return out;
}
// Everything painted stays inside the margins.
bool inside(const sheet::Paper& p) {
  bool ok = true;
  auto in = [&](outline::Box b, float size, float x, float y, const char* what) {
    const float x0 = b.x0 * size + x, x1 = b.x1 * size + x, y0 = b.y0 * size + y, y1 = b.y1 * size + y;
    if (x0 >= sheet::kMargin - 0.6f && x1 <= p.width - sheet::kMargin + 0.6f && y0 >= sheet::kMargin - 0.6f && y1 <= p.height - sheet::kMargin + 4.0f) return;
    if (ok) std::printf("# %s at %.1f %.1f .. %.1f %.1f\n", what, static_cast<double>(x0), static_cast<double>(y0), static_cast<double>(x1), static_cast<double>(y1));
    ok = false;
  };
  for (const auto& pg : p.pages) {
    for (const auto& s : pg.shapes) in(outline::boxOf(s.path), 1.0f, 0, 0, "shape");
    for (const auto& g : pg.glyphs) in(g.font->box(g.glyph), g.size, g.x, g.y, "letter");
  }
  return ok;
}
// How far the leftmost of the staves' lines is from the margin.
float indent(const sheet::Paper& p) {
  float x = p.width;
  for (const auto& pg : p.pages)
    for (const auto& s : pg.shapes)
      if (const outline::Box b = outline::boxOf(s.path); b.x1 - b.x0 > p.width * 0.5f) x = std::min(x, b.x0);
  return x - sheet::kMargin;
}
// Each note has a head, and no head is written twice.
bool eachOnce(const sheet::Sheet& k, const sheet::Paper& p) {
  std::set<size_t> notes;
  std::set<std::pair<size_t, Tick>> heads;
  size_t drawn = 0, all = 0;
  for (const auto& pg : p.pages)
    for (const auto& h : pg.heads) notes.insert(h.note), heads.insert({h.note, h.start}), ++drawn;
  for (const auto& part : k.parts) {
    all += part.notes.size();
    for (size_t i = 0; i < part.notes.size(); ++i)
      if (!notes.count(part.offset + i)) return false;
  }
  return drawn == heads.size() && notes.size() == all;
}
bool apart(const sheet::Paper& p) {
  for (const auto& pg : p.pages)
    for (size_t i = 1; i < pg.systems.size(); ++i)
      if (pg.systems[i].top < pg.systems[i - 1].bottom + p.space) return false;
  return true;
}

void testArrangement() {
  Maker m;
  const ObjectId a = m.channel("Piano"), b = m.channel("Drums"), c = m.channel("Silent");
  const ObjectId p = m.pattern({{a, {N(0, kQ, 60), N(kQ, kQ, 64)}}, {c, {}}});
  m.clip(p, 0, kBar), m.clip(p, kBar, kBar).playTranspose = 2, m.clip(p, 2 * kBar, 2 * kBar);
  auto notes = sheet::arrangedNotes(m.s, a, 0);
  expect(notes.size() == 8 && notes[2].pitch == 62 && notes[2].start == kBar && notes[6].start == 3 * kBar, "1: the notes of every clip, transposed and repeated as it plays them");
  m.s.playlist[1].muted = true;
  expect(sheet::arrangedNotes(m.s, a, 0).size() == 6, "1: a muted clip is not written");
  m.s.patterns[0].notes[a][0].muted = true;
  expect(sheet::arrangedNotes(m.s, a, 0).size() == 3, "1: nor a muted note");
  m.s.patterns[0].notes[a][0].muted = false;
  const auto k = sheet::write(m.s, {});
  expect(k.parts.size() == 1 && k.parts[0].name == "Piano" && k.length == 4 * kBar, "1: channels without notes are left out; whole bars, up to the last note");
  expect(sheet::channelsWithNotes(m.s, kNoId) == std::vector<ObjectId>{a}, "1: and not offered as a part");
  m.s.playlist.clear();
  expect(sheet::write(m.s, {}).empty(), "1: nothing arranged and no pattern: nothing to write");
  sheet::Choice one;
  one.pattern = p;
  expect(sheet::write(m.s, one).parts.size() == 1 && sheet::write(m.s, one).length == kBar, "1: nothing arranged: the pattern, without an empty bar after it");
  m.s.patterns[0].notes[b] = {N(0, kQ, 36)};
  expect(sheet::write(m.s, one).parts.size() == 2, "1: with all its channels");
}

void testNotes() {
  std::mt19937 rng(560);
  bool once = true, in = true, clear = true, numbered = true;
  for (const int bars : {1, 2, 5, 16, 40, 111, 400})
    for (const bool letter : {false, true}) {
      Maker m;
      const ObjectId a = m.channel("Lead");
      std::vector<Note> n;
      for (Tick t = 0; t < bars * kBar;) {
        const Tick len = (1 + static_cast<Tick>(rng() % 8)) * 24;
        const int voices = 1 + static_cast<int>(rng() % 3);
        for (int v = 0; v < voices; ++v) n.push_back(N(t, std::min(len * (1 + v % 2), bars * kBar - t), 40 + static_cast<int>(rng() % 14) + 15 * v));
        t += len;
      }
      const Tick all = bars * kBar;
      m.clip(m.pattern({{a, n}}), 0, all);
      sheet::Look look;
      if (letter) look.width = sheet::kLetterWide, look.height = sheet::kLetterHigh;
      look.title = "A song", look.composer = "Somebody";
      const auto k = sheet::write(m.s, {});
      const auto p = sheet::paper(k, look, gFonts);
      const bool o = eachOnce(k, p), i = inside(p), ap = apart(p);
      if (!o || !i || !ap) std::printf("# %d bars %d: once %d inside %d apart %d pages %zu\n", bars, letter ? 1 : 0, o ? 1 : 0, i ? 1 : 0, ap ? 1 : 0, p.pages.size());
      once = once && o, in = in && i, clear = clear && ap;
      numbered = numbered && count(p, sheet::Text::Kind::PageNumber) == p.pages.size();
      size_t at = 0;
      for (const auto& pg : p.pages)
        for (const auto& sys : pg.systems) numbered = numbered && sys.firstBar == at && sys.endBar > at, at = sys.endBar;
      numbered = numbered && at == static_cast<size_t>(k.length / kBar);
      if (bars == 40 && !letter) keep("forty", p);
      if (bars == 400) expect(p.pages.size() > 10, "2: 400 bars take many pages");
      if (bars == 1) expect(p.pages.size() == 1, "2: one bar takes one");
    }
  expect(once, "2: every note is on the paper once");
  expect(in, "2: nothing crosses a margin");
  expect(clear, "6: systems do not touch");
  expect(numbered, "6: every bar stands in one system, every page has its number");
}

void testChanges() {
  Maker m;
  const ObjectId a = m.channel("Piano");
  const int major = 1;
  m.key(0, 7, major), m.key(2 * kBar, 10, major), m.key(4 * kBar, 0, major);
  m.meter(kBar, 3, 4);                         // bar 2 in 3/4
  m.meter(kBar + 2 * 288 + 192, 4, 4);         // after two bars of it and two beats: a bar cut short
  std::vector<Note> n;
  for (Tick t = 0; t < 2048; t += kQ) n.push_back(N(t, kQ, 60 + static_cast<int>(t / kQ) % 12));
  n.push_back(N(kBar - kQ, 2 * kQ, 48));       // over the change to 3/4
  n.push_back(N(kBar + 288 + 10, 80, 84));     // played a little late
  m.clip(m.pattern({{a, n}}), 0, 2200);
  const auto k = sheet::write(m.s, {});
  std::vector<std::string> seen;
  for (const auto& x : k.sections) seen.push_back(std::to_string(x.start) + ":" + std::to_string(x.meter.num) + "/" + std::to_string(x.meter.den) + ":" + std::to_string(x.fifths[0]));
  for (const auto& x : seen) std::printf("# %s\n", x.c_str());
  expect(k.sections.size() >= 4 && k.sections[0].meter.num == 4 && k.sections[1].meter.num == 3 && k.sections[1].start == kBar, "3: a new metre from its bar");
  bool cut = false;
  for (const auto& x : k.sections) cut = cut || (x.start == kBar + 576 && x.length == 192 && x.meter.num == 2 && x.meter.den == 4);
  expect(cut, "3: a bar cut short by a change is written in its own metre, 2/4");
  bool follow = true;
  Tick at = 0;
  for (const auto& b : k.page.staves[0].bars) follow = follow && b.start == at && b.length > 0, at += b.length;
  expect(follow && at == k.length, "3: the bars follow each other over the changes");
  bool from = false, to = false;
  for (const auto& st : k.page.staves)
    for (const auto& b : st.bars)
      for (const auto& e : b.events)
        for (const auto& h : e.heads)
          if (h.pitch == 48) from = from || (h.tieFrom && b.start == kBar), to = to || (h.tieTo && b.start == 0);
  expect(from && to, "3: a note over the change is tied over it");
  const auto p = sheet::paper(k, {}, gFonts);
  expect(eachOnce(k, p) && inside(p) && apart(p), "3: every note once, inside the margins");
  keep("changes", p);
  std::set<int> keys;
  for (const auto& x : k.sections) keys.insert(x.fifths[0]);
  expect(keys == std::set<int>({1, -2, 0}), "3: every key of the song");
  // The first head of a bar with a change stands past its signs: none are written over each other.
  bool past = true;
  for (const auto& pg : p.pages)
    for (const auto& g : pg.glyphs) {
      if (g.font != &gFonts.music || g.size < 4.0f * p.space - 0.01f) continue;
      const auto b = g.font->box(g.glyph);
      for (const auto& h : pg.heads)
        if (std::fabs(h.y - g.y) < 0.2f && std::fabs(g.x + (b.x0 + b.x1) * 0.5f * g.size - h.x) > 0.05f)
          past = past && (g.x + b.x1 * g.size < h.x - 0.4f * p.space || g.x + b.x0 * g.size > h.x + 0.4f * p.space);
    }
  expect(past, "3: no head stands on a sign of the change");

  Maker t;  // played just before and after the change
  const ObjectId c = t.channel("Piano");
  t.meter(kBar, 3, 4);
  t.clip(t.pattern({{c, {N(0, kBar + 5, 60), N(kBar - 6, 100, 67)}}}), 0, 2 * kBar);
  const auto loose = sheet::write(t.s, {});
  size_t heads = 0;
  for (const auto& st : loose.page.staves)
    for (const auto& b : st.bars)
      for (const auto& e : b.events) heads += e.heads.size();
  expect(heads == 2, "3: played loosely around the change nothing is tied over it");
}

Maker golden() {
  Maker m;
  const ObjectId lead = m.channel("Clarinet"), left = m.channel("Piano");
  m.key(0, 7, 1);
  std::vector<Note> n, l;
  const char* const line[] = {"In", "the", "light", "we", "stand", "we", "go", "on", "to", "meet", "the", "gol", "den", "morn"};
  const int pitch[] = {67, 71, 74, 76, 74, 72, 71, 69, 71, 74, 72, 71, 69, 67};
  const Tick len[] = {96, 48, 48, 144, 48, 96, 96, 96, 96, 144, 48, 96, 96, 288};
  for (int v = 0; v < 4; ++v) {
    Tick t = v * 4 * kBar;
    for (size_t i = 0; i < 14; ++i) n.push_back(W(t, len[i], pitch[i], line[i], i == 11)), t += len[i];
    for (int b = 0; b < 4; ++b)
      for (const int p : {43, 50}) l.push_back(N((v * 4 + b) * kBar, 192, p)), l.push_back(N((v * 4 + b) * kBar + 192, 192, p + 3));
    m.chord(v * 4 * kBar, kBar, "G"), m.chord((v * 4 + 1) * kBar, 192, "C"), m.chord((v * 4 + 1) * kBar + 192, 192, "D"), m.chord((v * 4 + 2) * kBar, kBar, "F#m7b5"), m.chord((v * 4 + 3) * kBar, kBar, "Bb/D");
  }
  m.clip(m.pattern({{lead, n}, {left, l}}), 0, 16 * kBar);
  return m;
}

void testPart() {
  Maker m = golden();
  const Song before = m.s;
  sheet::Choice c;
  c.channel = m.s.channels[0].id;
  const auto sounds = sheet::write(m.s, c);
  c.written = 2;
  const auto k = sheet::write(m.s, c);
  expect(m.s.patterns == before.patterns && m.s.channels == before.channels, "4: the song stays as it is");
  expect(k.parts.size() == 1 && k.sections[0].fifths[0] == 3 && sounds.sections[0].fifths[0] == 1, "4: a clarinet's part of a song in G is written in A");
  bool up = true;
  for (size_t b = 0; b < k.page.staves[0].bars.size(); ++b)
    for (size_t e = 0; e < k.page.staves[0].bars[b].events.size(); ++e)
      for (size_t h = 0; h < k.page.staves[0].bars[b].events[e].heads.size(); ++h)
        up = up && k.page.staves[0].bars[b].events[e].heads[h].written.step == sounds.page.staves[0].bars[b].events[e].heads[h].written.step + 1;
  expect(up, "4: every note a step higher");
  sheet::Look look;
  look.title = "Golden morning", look.composer = "Your name", look.part = "Clarinet in B\xE2\x99\xAD";
  const auto p = sheet::paper(k, look, gFonts);
  keep("part", p);
  bool phrases = !p.pages[0].systems.empty();
  for (const auto& sys : p.pages[0].systems) phrases = phrases && sys.firstBar % 4 == 0 && sys.endBar == sys.firstBar + 4;
  expect(phrases, "4: its systems begin with the phrases, every four bars");
  const auto names = texts(p, sheet::Text::Kind::Chord);
  expect(names.size() == 20 && names[0] == "A" && names[1] == "D" && names[2] == "E" && names[3] == "G\xE2\x99\xAFm7\xE2\x99\xAD" "5", "4: the chords' names move with it, with real signs");
  {
    // A sharp or flat stands clear of the letters beside it, in every text (in ems of the text, from ink to ink).
    float least = 9, most = 0;
    int seen = 0;
    const auto& gs = p.pages[0].glyphs;
    const auto isSign = [](uint32_t c) { return c == 0x266D || c == 0x266F; };
    for (size_t i = 0; i < gs.size(); ++i)
      for (const size_t j : {i - 1, i + 1}) {
        if (!isSign(gs[i].code) || j >= gs.size() || isSign(gs[j].code) || std::fabs(gs[j].x - gs[i].x) > gs[j].size * 1.2f || std::fabs(gs[j].y - gs[i].y) > gs[j].size * 0.6f) continue;
        const auto &l = gs[std::min(i, j)], &q = gs[std::max(i, j)];
        const float gap = (q.x + q.font->box(q.glyph).x0 * q.size - l.x - l.font->box(l.glyph).x1 * l.size) / gs[j].size;
        ++seen, least = std::min(least, gap), most = std::max(most, gap);
      }
    char b[120];
    std::snprintf(b, sizeof b, "4: a sharp or flat stands clear of its letters (%d places, %.3f to %.3f em)", seen, static_cast<double>(least), static_cast<double>(most));
    expect(seen > 10 && least >= 0.06f && most < 0.2f, b);
  }
  expect(eachOnce(k, p) && inside(p), "4: every note once, inside the margins");
  expect(std::abs(indent(p)) < 0.5f, "4: the staves begin where the title's lines do");
}

// The whole song with a transposing part on top: its player reads the chords over it. Under a part at concert pitch, or
// drums, they stay as they sound.
void testChordsOver() {
  Maker m;
  const ObjectId top = m.channel("Clarinet"), low = m.channel("Piano");
  m.clip(m.pattern({{top, {N(0, 384, 67)}}, {low, {N(0, 384, 48)}}}), 0);
  m.chord(0, 384, "C7");
  auto first = [&] {
    const auto k = sheet::write(m.s, {});
    return k.chords.size() == 1 && !k.parts.empty() ? harmony::format(k.chords[0].spell) : std::string("-");
  };
  expect(first() == "C7", "4: a song at concert pitch: its chords as they sound");
  m.s.channels[1].scoreWritten = 2;
  expect(first() == "C7", "4: a clarinet's part further down does not move them");
  m.s.channels[0].scoreWritten = 2;
  expect(first() == "D7", "4: over a clarinet's staff they are a whole tone higher, as its notes are");
}

// On a page that is filled to its foot a staff's height stays free over the page's number, whatever hangs under the last
// staff: low notes, stems, words. Measured on the ink.
void testFoot() {
  float least = 1e9f;
  size_t seen = 0;
  for (const int parts : {1, 2, 5})
    for (const int low : {28, 41, 50})
      for (const bool words : {false, true}) {
        Maker m;
        std::map<ObjectId, std::vector<Note>> notes;
        for (int i = 0; i < parts; ++i) {
          auto& v = notes[m.channel("Bass")];
          for (int q = 0; q < 4 * 160; ++q) v.push_back(W(q * 96, 96, low + (q * 5 + i) % 7, words ? "gold" : ""));
        }
        m.clip(m.pattern(notes), 0);
        const auto p = sheet::paper(sheet::write(m.s, {}), {}, gFonts);
        for (size_t pg = 0; pg + 1 < p.pages.size(); ++pg, ++seen) {
          constexpr float kScale = 3;
          const auto c = sheet::picture(p, pg, kScale);
          auto ink = [&](int y) {
            for (int x = 0; x < c.width; ++x)
              if (c.px[static_cast<size_t>(y) * static_cast<size_t>(c.width) + static_cast<size_t>(x)] > 60) return true;
            return false;
          };
          int y = c.height - 1;
          while (y > 0 && !ink(y)) --y;  // the number's foot,
          while (y > 0 && ink(y)) --y;   // its head,
          const int head = y;
          while (y > 0 && !ink(y)) --y;  // and the music's
          least = std::min(least, static_cast<float>(head - y) / kScale / p.space);
        }
      }
  std::printf("# the least room over a page's number: %.2f staff spaces, on %zu pages\n", static_cast<double>(least), seen);
  expect(seen > 40 && least >= 4.0f, "2: a staff's height stays free over the page's number");
}

// What is written of each section, by going through every note for every section: what the search has to find.
void testSections() {
  std::mt19937 random(7);
  auto in = [&](int a, int b) { return a + static_cast<int>(random() % static_cast<unsigned>(b - a + 1)); };
  bool same = true;
  size_t sections = 0;
  for (int round = 0; round < 60; ++round) {
    Maker m;
    const Tick length = in(2, 14) * 384;
    std::map<ObjectId, std::vector<Note>> notes;
    for (int i = in(1, 3); i-- > 0;) {
      auto& v = notes[m.channel("Part")];
      for (int k = in(1, 60); k-- > 0;) v.push_back(N(in(0, static_cast<int>(length / 24) - 1) * 24 + (in(0, 2) ? 0 : in(0, 6)), in(0, 3) ? in(1, 16) * 24 : in(1, 900), in(36, 84)));
    }
    m.clip(m.pattern(notes), 0, length);
    for (int i = in(1, 6); i-- > 0;) m.meter(in(1, static_cast<int>(length / 96)) * 96, in(1, 7), in(0, 1) ? 4 : 8);
    const auto k = sheet::write(m.s, {});
    sections += k.sections.size();
    int finest = 2;
    for (const auto& p : k.parts) finest = std::max(finest, scorepart::finestOf(p.notes, k.ppq));
    const Tick unit = (static_cast<Tick>(k.ppq) >> finest) / 2;
    for (const auto& p : k.parts)
      for (const auto& x : k.sections) {
        std::set<size_t> want, has;
        for (size_t n = 0; n < p.notes.size(); ++n) {
          Tick on = p.notes[n].start, off = on + p.notes[n].length;
          for (const auto& y : k.sections) {
            if (y.start == 0) continue;
            if (on < y.start && y.start - on <= unit && off > y.start) on = y.start;
            if (off > y.start && off - y.start <= unit && on < y.start) off = y.start;
          }
          if (off > x.start && on < x.start + x.length) want.insert(n);
        }
        for (size_t st = p.first; st < p.first + p.count; ++st)
          for (const auto& bar : k.page.staves[st].bars)
            if (bar.start >= x.start && bar.start < x.start + x.length)
              for (const auto& e : bar.events)
                for (const auto& h : e.heads) has.insert(h.note - p.offset);
        for (const size_t n : has) same = same && want.count(n) > 0;  // (two notes of one pitch at one place are one head)
        for (const size_t n : want) {
          bool there = has.count(n) > 0;
          for (const size_t o : want) there = there || (o != n && has.count(o) > 0 && p.notes[o].pitch == p.notes[n].pitch);
          same = same && there;
        }
      }
  }
  expect(same && sections > 150, "8: every section has the notes that sound in it, and no others");
}

// Where one chord ends the next begins, and a key counts from its own bar on.
void testEdges() {
  Maker m;
  const ObjectId flute = m.channel("Flute");
  m.clip(m.pattern({{flute, {N(0, 384, 61), N(384, 384, 61)}}}), 0, 768);
  m.chord(0, 384, "C#"), m.chord(384, 384, "Db");
  auto k = sheet::write(m.s, {});
  std::string names;
  for (const auto& bar : k.page.staves[0].bars)
    for (const auto& e : bar.events)
      for (const auto& h : e.heads) names += h.accidental == notation::kNoAccidental ? '-' : h.accidental > 0 ? '#' : 'b';
  if (names != "#b") std::printf("  named %s\n", names.c_str());
  expect(names == "#b", "8: a note where a chord begins is named by that chord");
  Maker b;
  const ObjectId horn = b.channel("Clarinet");
  b.clip(b.pattern({{horn, {N(0, 384, 71), N(384, 384, 71)}}}), 0, 768);
  b.key(0, 0, 1), b.key(384, 11, 1);
  b.chord(0, 384, "B"), b.chord(384, 384, "B");
  sheet::Choice c;
  c.channel = horn, c.written = 2;
  k = sheet::write(b.s, c);
  const std::string chords = k.chords.size() == 2 ? harmony::format(k.chords[0].spell) + " " + harmony::format(k.chords[1].spell) : "";
  if (chords != "C# Db") std::printf("  written %s\n", chords.c_str());
  expect(k.sections.size() == 2 && chords == "C# Db", "8: a chord where a key begins is written in that key");
}

// A song with lanes of its own is copied and written out once a call, however many channels it has.
void testBurnt() {
  Maker m;
  std::map<ObjectId, std::vector<Note>> notes;
  std::vector<ObjectId> all;
  for (int i = 0; i < 5; ++i) all.push_back(m.channel("Part")), notes[all.back()] = {N(0, 96, 60 + i)};
  const ObjectId id = m.pattern(notes);
  m.clip(id, 0, 384);
  int was = sheet::songsBurnt();
  sheet::channelsWithNotes(m.s, id), sheet::write(m.s, {});
  expect(sheet::songsBurnt() == was, "8: a song without lanes of its own is not copied");
  Pattern& p = m.s.patterns.back();
  p.steps[all[0]] = std::vector<uint8_t>(12, 100), p.lanes[all[0]].grid = 12;
  was = sheet::songsBurnt();
  const auto with = sheet::channelsWithNotes(m.s, id);
  expect(with == all && sheet::songsBurnt() == was + 1, "8: five channels, their lanes written out once for the list");
  was = sheet::songsBurnt();
  const auto k = sheet::write(m.s, {});
  expect(k.parts.size() == 5 && k.parts[0].notes.size() > 1 && sheet::songsBurnt() == was + 1, "8: and once for the page");
}

// A long song, with a metre change in every bar and without: the pages for the window are made at each pause in the
// edits, so they must not take long.
void testLong() {
  for (const bool changes : {true, false}) {
    Maker m;
    std::vector<ObjectId> ch;
    for (int i = 0; i < 20; ++i) ch.push_back(m.channel("Part"));
    Tick at = 0;
    std::map<ObjectId, std::vector<Note>> notes;
    for (int b = 0; b < 300; ++b) {
      const int num = changes ? 3 + b % 2 : 4;
      if (changes) m.meter(at, num, 4);
      for (int i = 0; i < 20; ++i)
        for (int q = 0; q < 2 * num; ++q) notes[ch[static_cast<size_t>(i)]].push_back(N(at + q * 48, 48, 48 + (i * 5 + q + b) % 36));
      m.chord(at, num * 96, b % 2 ? "G7" : "C");
      at += num * 96;
    }
    m.clip(m.pattern(notes), 0, at);
    const auto t0 = std::chrono::steady_clock::now();
    const auto k = sheet::write(m.s, {});
    const auto t1 = std::chrono::steady_clock::now();
    const auto p = sheet::paper(k, {}, gFonts);
    const auto t2 = std::chrono::steady_clock::now();
    const auto some = sheet::channelsWithNotes(m.s, kNoId);
    const auto t3 = std::chrono::steady_clock::now();
    const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::printf("# 20 parts, 300 bars%s: %zu notes, %zu sections; written %.0f ms, on %zu pages %.0f ms, channels %.0f ms\n", changes ? ", a metre each" : "", k.parts.empty() ? size_t{0} : k.parts.size() * k.parts[0].notes.size(), k.sections.size(), ms(t0, t1),
                p.pages.size(), ms(t1, t2), ms(t2, t3));
    expect(k.parts.size() == 20 && some.size() == 20 && k.chords.size() == 300, changes ? "8: a long song that changes its metre in every bar" : "8: a long song in one metre");
  }
}

void testPage() {
  Maker m = golden();
  const auto k = sheet::write(m.s, {});
  sheet::Look look;
  look.title = "Golden morning", look.composer = "Your name";
  const auto p = sheet::paper(k, look, gFonts);
  keep("song", p);
  using K = sheet::Text::Kind;
  expect(texts(p, K::Title) == std::vector<std::string>{"Golden morning"} && texts(p, K::Composer) == std::vector<std::string>{"Your name"} && texts(p, K::Tempo) == std::vector<std::string>{"= 124"}, "5: title, composer and tempo");
  expect(texts(p, K::Name) == std::vector<std::string>({"Clarinet", "Piano"}), "5: several channels have their names");
  expect(count(p, K::Word) == 56 && count(p, K::Hyphen) == 4 && count(p, K::Chord) == 20, "5: every word, hyphen and chord");
  size_t systems = 0;
  bool phrases = true;
  for (const auto& pg : p.pages) {
    systems += pg.systems.size();
    for (const auto& sys : pg.systems) phrases = phrases && sys.firstBar % 4 == 0;
  }
  expect(phrases, "5: the whole song's systems begin with the phrases too");
  expect(count(p, K::BarNumber) == systems - 1, "5: a bar number at every system but the first");
  bool clear = true;  // no text runs into another one
  for (const auto& pg : p.pages)
    for (size_t i = 0; i < pg.texts.size(); ++i)
      for (size_t j = i + 1; j < pg.texts.size(); ++j) {
        const auto &a = pg.texts[i], &b = pg.texts[j];
        const bool hit = a.x < b.x + b.width && b.x < a.x + a.width && a.y - 0.72f * a.size < b.y + 0.1f * b.size && b.y - 0.72f * b.size < a.y + 0.1f * a.size;
        if (hit && clear) std::printf("# \"%s\" on \"%s\"\n", a.text.c_str(), b.text.c_str());
        clear = clear && !hit;
      }
  expect(clear, "5: no text runs into another");
  sheet::Look none;
  none.tempo = none.chords = none.words = none.barNumbers = false;
  const auto q = sheet::paper(k, none, gFonts);
  expect(count(q, K::Title) + count(q, K::Composer) + count(q, K::Tempo) + count(q, K::Word) + count(q, K::Hyphen) + count(q, K::Chord) + count(q, K::BarNumber) == 0, "5: each is left out on request");
  expect(eachOnce(k, p) && eachOnce(k, q) && inside(p) && inside(q) && apart(p) && apart(q), "5: every note once, inside the margins");
  sheet::Look odd = look;
  odd.title = "A very long title that no line of the paper is wide enough for, however small its margins are, and then some more of it";
  odd.composer = "Somebody with a very long name and everybody who worked with them on this song over the years", odd.part = "Clarinet, bass clarinet and tenor saxophone in B\xE2\x99\xAD";
  const auto r = sheet::paper(k, odd, gFonts);
  keep("long", r);
  expect(inside(r) && texts(r, K::Title).size() > 1, "5: a long title goes on in the next line");

  Maker many;  // a big score gets smaller, never cut
  std::map<ObjectId, std::vector<Note>> all;
  for (int i = 0; i < 24; ++i) {
    std::vector<Note> n;
    for (Tick t = 0; t < 8 * kBar; t += kQ) n.push_back(N(t, kQ, 36 + (i * 5 + static_cast<int>(t / kQ) * 7) % 50));
    all[many.channel(("Channel " + std::to_string(i + 1)).c_str())] = n;
  }
  many.clip(many.pattern(all), 0, 8 * kBar);
  const auto big = sheet::write(many.s, {});
  const auto pb = sheet::paper(big, look, gFonts);
  keep("many", pb);
  expect(big.parts.size() == 24 && eachOnce(big, pb) && inside(pb), "5: 24 channels: every note once, inside the margins");
}

void testFile() {
  Maker m = golden();
  const auto p = sheet::paper(sheet::write(m.s, {}), {}, gFonts);
  const std::string f = sheet::pdf(p, "Golden (morning)");
  expect(f.compare(0, 5, "%PDF-") == 0 && f.find("%%EOF") != std::string::npos && f.find("/Creator (Gridline)") != std::string::npos && f.find("Track Receipt") == std::string::npos, "7: a PDF file, by Gridline");
  // The table at its end names the places of its objects.
  const size_t start = f.rfind("startxref\n");
  size_t at = static_cast<size_t>(std::atol(f.c_str() + start + 10));
  expect(f.compare(at, 5, "xref\n") == 0, "7: its table is where it says");
  const int n = std::atoi(f.c_str() + at + 7);
  at = f.find("65535 f \n", at) + 9;
  bool ok = n > 7;
  for (int i = 1; i < n; ++i, at += 20) {
    const std::string head = std::to_string(i) + " 0 obj\n";
    ok = ok && f.compare(static_cast<size_t>(std::atol(f.c_str() + at)), head.size(), head) == 0;
  }
  expect(ok, "7: and every object where the table says");
  expect(f.size() < 200000, "7: letters and signs are in it once");
  const auto count = [&](const std::string& what) {
    size_t c = 0;
    for (size_t i = f.find(what); i != std::string::npos; i = f.find(what, i + 1)) ++c;
    return c;
  };
  expect(count("/Subtype /Type3") == 3 && count("+Bravura ") == 1 && count("+Inter-Regular ") == 1 && count("+Inter-Bold ") == 1, "7: the letters and signs it uses are in it as parts of their three fonts");
  expect(count("/ToUnicode") == 3 && count("Helvetica >>") == 0 && f.find("/F1 ") == std::string::npos, "7: with what each letter is, and no font that is not in it");
  expect(f.find("SIL Open Font License") != std::string::npos && f.find("Steinberg Media Technologies GmbH") != std::string::npos && f.find("The Inter Project Authors") != std::string::npos,
         "7: and the notice of their licence");
  {
    // A key of sharps, and a chord with a sharp in its name: one shape, and the chord is still found as F sharp.
    Maker k = golden();
    sheet::Choice ask;
    ask.channel = k.s.channels[0].id, ask.written = 2;
    const std::string g = sheet::pdf(sheet::paper(sheet::write(k.s, ask), {}, gFonts), "Part");
    expect(g.find("> <266F>") != std::string::npos && g.find("> <E262>") != std::string::npos, "7: a chord's sharp is a letter that can be searched, the key's a sign");
  }
  if (gFonts.more) return;
  sheet::Fonts other;  // letters of a font of this computer (its licence is not known) are drawn, not its font
  other.music.load(gDir + "/Bravura.otf"), other.regular.load(gDir + "/Inter-Regular.ttf"), other.bold.load(gDir + "/Inter-Bold.ttf"), other.more.load(gDir + "/JetBrainsMono-Regular.ttf");
  sheet::Look arrows;
  arrows.title = "A \xE2\x96\x88 B";  // (a block, which only the fourth font has)
  const auto q = sheet::paper(sheet::write(m.s, {}), arrows, other);
  const std::string g = sheet::pdf(q, "\xE6\x9C\x9D");
  expect(!other.regular.glyph(0x2588) && other.more.glyph(0x2588), "0: a letter that only the fourth font has");
  expect(g.find("/Subtype /Form") != std::string::npos && f.find("/Subtype /Form") == std::string::npos && g.find("JetBrains") == std::string::npos, "7: another font's letter is a drawing");
  expect(g.find("/Title <FEFF671D>") != std::string::npos, "7: a title in other letters is kept");
  const auto pic = sheet::picture(p, 0, 1.0f);
  size_t ink = 0;
  for (const uint8_t v : pic.px) ink += v > 40;
  expect(pic.width == 595 && pic.height == 842 && ink > 4000 && ink < pic.px.size() / 5, "7: a picture of the page");
  outline::Coverage box(10, 10);
  box.paint({{outline::Point::Kind::Move, 0, 0, 0, 0, 0, 0}, {outline::Point::Kind::Line, 2, 0, 0, 0, 0, 0}, {outline::Point::Kind::Line, 2, 1, 0, 0, 0, 0}, {outline::Point::Kind::Line, 0, 1, 0, 0, 0, 0}, {outline::Point::Kind::Line, 0, 0, 0, 0, 0, 0}}, 2.0f, 3.0f, 4.5f);
  auto px = [&](int x, int y) { return static_cast<int>(box.px[static_cast<size_t>(y * 10 + x)]); };
  expect(px(2, 5) == 0 && px(3, 5) > 250 && px(6, 5) > 250 && px(7, 5) == 0 && std::abs(px(4, 4) - 128) < 4 && std::abs(px(4, 6) - 128) < 4, "7: a box covers what it covers");
}

void testFonts(const std::string& dir) {
  outline::Font f;
  expect(!f.load(dir + "/NOTICE.md") && !f.load(dir + "/none.ttf") && f.glyph('A') == 0 && f.path(3).empty(), "7: a file that is no font is refused");
  std::ifstream in(dir + "/Bravura.otf", std::ios::binary);
  const std::string whole((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  bool ok = true;
  for (const size_t cut : {size_t{0}, size_t{4}, size_t{20}, size_t{300}, whole.size() / 2, whole.size() - 64}) ok = ok && !f.use(reinterpret_cast<const unsigned char*>(whole.data()), cut);
  expect(ok, "7: and one that is cut short");
  expect(sheet::paper(sheet::write(golden().s, {}), {}, sheet::Fonts{}).pages.size() == 1, "7: without fonts an empty page");
}

}  // namespace

int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : "assets/fonts";
  gDir = dir;
  expect(gFonts.music.load(dir + "/Bravura.otf") && gFonts.regular.load(dir + "/Inter-Regular.ttf") && gFonts.bold.load(dir + "/Inter-Bold.ttf"), "0: the fonts");
  testArrangement();
  testNotes();
  testChanges();
  testPart();
  testChordsOver();
  testFoot();
  testSections();
  testEdges();
  testBurnt();
  testLong();
  testPage();
  testFile();
  testFonts(dir);
  return finish();
}
