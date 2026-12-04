// Gridline — c080 notes: note text parser, serializer and edits (src/core/NoteText.h).
// Old notes stay byte-identical; every edit keeps the text; random rich lines round-trip.
#include <cstdio>
#include <random>
#include <string>
#include <vector>
#include "../../src/core/NoteText.h"
#include "../../src/core/Project.h"
#include "../../src/core/Song.h"
#include "../../src/core/TrackModes.h"
#include "../../src/core/flp/FlpFx2.h"
#include "../Check.h"

using namespace gl::notetext;

namespace {

std::string vis(const Doc& d, int line) { return plainLine(d, line); }
std::string vis(const std::string& s, int line = 0) { return vis(parse(s), line); }
Kind kindOf(const std::string& s, int line = 0) { return parse(s).lines[static_cast<size_t>(line)].kind; }
uint8_t marksAt(const std::string& s, int line, int cell) { return parse(s).lines[static_cast<size_t>(line)].cells[static_cast<size_t>(cell)].marks; }

void testBlocks() {
  // today's View mode syntax keeps its meaning
  expect(kindOf("# Mix") == Kind::H1 && vis("# Mix") == "Mix", "# heading");
  expect(kindOf("## Sub") == Kind::H2 && vis("## Sub") == "Sub", "## subheading");
  expect(kindOf("- item") == Kind::Bullet && kindOf("* item") == Kind::Bullet, "- and * bullets");
  expect(kindOf("[ ] todo") == Kind::Task && !parse("[ ] todo").lines[0].checked, "[ ] task");
  expect(kindOf("[x] done") == Kind::Task && parse("[x] done").lines[0].checked, "[x] ticked task");
  expect(kindOf("[X] done") == Kind::Task && parse("[X] done").lines[0].checked, "[X] ticked task");
  expect(kindOf("[] todo") == Kind::Task, "[] task");
  expect(kindOf("- [ ] gfm") == Kind::Task && vis("- [ ] gfm") == "gfm", "- [ ] task");
  expect(kindOf("---") == Kind::Divider, "--- divider");
  expect(kindOf("--- x") == Kind::Para, "--- with text is text");
  expect(kindOf("12. step") == Kind::Number && parse("12. step").lines[0].number == 12, "numbered");
  expect(kindOf("1234. x") == Kind::Para, "four digits are not a number");
  expect(kindOf("    - deep") == Kind::Bullet && parse("    - deep").lines[0].indent == 2, "indented bullet");
  expect(kindOf("#nospace") == Kind::Para && vis("#nospace") == "#nospace", "#tag is text");
  expect(kindOf("`code line`") == Kind::CodeLine && vis("`code line`") == "code line", "code line");
  expect(kindOf("`a` and `b`") == Kind::Para, "two spans are not a code line");
  expect(kindOf("  indented text") == Kind::Para && vis("  indented text") == "  indented text", "leading spaces of text stay");
  const Doc d = parse("1. a\n2. b\n  - x\n3. c\n\n1. new");
  expect(displayNumber(d, 0) == 1 && displayNumber(d, 1) == 2 && displayNumber(d, 3) == 3 && displayNumber(d, 5) == 1, "numbers count on");
  const Doc d2 = parse("1. a\n1. b\n1. c");
  expect(displayNumber(d2, 2) == 3, "1. 1. 1. shows 1 2 3");
}

// Everyday formatting writes plain markdown (no separator characters).
void testCleanWrite() {
  auto line = [](std::initializer_list<std::pair<const char*, uint8_t>> runs) {
    RLine l;
    for (const auto& r : runs) {
      const std::string t = r.first;
      for (size_t i = 0; i < t.size();) {
        size_t n = 1;
        while (i + n < t.size() && (static_cast<unsigned char>(t[i + n]) & 0xC0) == 0x80) ++n;
        RCell c;
        c.text = t.substr(i, n);
        c.marks = r.second;
        if (c.marks & kHighlight) c.hl = Hl::Amber;
        l.cells.push_back(c);
        i += n;
      }
    }
    return serializeLine(l, {});
  };
  expect(line({{"a ", 0}, {"bold", kBold}, {" and ", 0}, {"it", kItalic}}) == "a **bold** and *it*", "bold and italic write plainly");
  expect(line({{"x ", 0}, {"both", kBold | kItalic}, {" y", 0}}) == "x ***both*** y", "bold italic writes plainly");
  expect(line({{"see ", 0}, {"this", kHighlight}, {", ", 0}, {"old", kStrike}}) == "see ==this==, ~~old~~", "highlight and strike write plainly");
  expect(line({{"run ", 0}, {"make", kCode}, {" now", 0}}) == "run `make` now", "code writes plainly");
  expect(line({{"a ", 0}, {"b ", kBold}, {"c", kBold | kItalic}, {" d", kBold}}) == "a **b *c* d**", "nested marks write plainly");
  // a mark that ends where the same character's mark starts: one invisible separator
  const std::string adj = line({{"ab", kBold}, {"cd", kItalic}});
  expect(parse(adj).lines[0].cells.size() == 4 && plainLine(parse(adj), 0) == "abcd", "adjacent marks of one character keep apart");
}

void testInline() {
  expect(vis("a **b** c") == "a b c" && marksAt("a **b** c", 0, 2) == kBold, "bold");
  expect(vis("*it*") == "it" && marksAt("*it*", 0, 0) == kItalic, "italic");
  expect(vis("~~gone~~") == "gone" && marksAt("~~gone~~", 0, 0) == kStrike, "strike");
  expect(vis("`x*y*`") == "x*y*" && marksAt("`x*y*`", 0, 1) == kCode, "code keeps its text");
  expect(vis("***both***") == "both" && marksAt("***both***", 0, 0) == (kBold | kItalic), "bold italic");
  expect(vis("**a *b* c**") == "a b c" && marksAt("**a *b* c**", 0, 2) == (kBold | kItalic), "nested");
  {
    const Doc d = parse("==hi==");
    expect(vis(d, 0) == "hi" && d.lines[0].cells[0].hl == Hl::Amber, "highlight defaults to amber");
    const Doc g = parse("=={green}hi==");
    expect(vis(g, 0) == "hi" && g.lines[0].cells[0].hl == Hl::Green, "green highlight");
    expect(vis("=={teal}x==") == "{teal}x", "unknown colour stays text");
  }
  expect(vis("5 * 3 * 2") == "5 * 3 * 2", "spaced stars are text");
  expect(vis("a = b == c") == "a = b == c", "spaced equals are text");
  expect(vis("my_file_name.wav") == "my_file_name.wav", "underscores are text");
  expect(vis("\\*not\\*") == "*not*", "escapes");
  expect(vis("C:\\path\\x") == "C:\\path\\x", "backslash before a letter stays");
  expect(vis("**open") == "**open", "unclosed stays text");
  {
    const Doc d = parse("see [site](https://example.com) now");
    expect(vis(d, 0) == "see site now" && d.refs.size() == 1 && d.refs[0].kind == RefKind::Url && !d.refs[0].atomic, "link");
    const Doc a = parse("go https://example.com/x.");
    expect(a.refs.size() == 1 && a.refs[0].target == "https://example.com/x" && vis(a, 0) == "go https://example.com/x.", "autolink without the dot");
    const Doc r = parse("on [Lead Vox](gl:ch/42) now");
    expect(r.refs.size() == 1 && r.refs[0].atomic && r.refs[0].kind == RefKind::Channel && r.lines[0].cells.size() == 8, "reference is one cell");
    expect(vis(r, 0) == "on Lead Vox now", "reference shows its label");
    expect(vis("[x](javascript:alert)") == "[x](javascript:alert)", "other schemes stay text");
    const Doc e = parse("[a \\] b](gl:pat/3)");
    expect(e.refs.size() == 1 && e.refs[0].label == "a ] b", "escaped bracket in a label");
  }
  {
    auto p = targetParts("gl:slot/12/3");
    expect(p.size() == 2 && p[0] == "12" && p[1] == "3", "target parts");
    const std::string path = "/Users/me/My Samples/kick (1).wav";
    const std::string t = std::string(refScheme(RefKind::File)) + encodeTarget(path);
    const Doc d = parse(refMarkup(Ref{t, "kick (1).wav", RefKind::File, true}));
    expect(d.refs.size() == 1 && targetParts(d.refs[0].target)[0] == path, "file path round-trips through a target");
  }
}

// Old notes: whatever they hold, typing one character at the start leaves the rest byte-identical.
void testOldNotes() {
  std::string big;
  for (int i = 0; i < 500; ++i) big += "Grüße, Ünïcödé 漢字かな 🎹🎛 line\n";
  const Edit e = insertText(big, Pos{0, 0}, "X");
  expect(e.src == "X" + big, "typing at the start of 20 KB keeps the rest byte for byte");
  const std::string odd = "a **b\n# t\n- x\n[ ] y\n---\n`q\n==z\n[l](gl:ch/1\n\\";
  const Edit e2 = insertText(odd, Pos{3, 1}, "Q");
  std::string want = odd;
  want.insert(odd.find("[ ] y") + 5, "Q");
  expect(e2.src == want, "typing in odd text inserts only the character");
  const Doc d = parse(odd);
  expect(d.lines.size() == 9, "lines kept");
}

void testEdits() {
  {  // Enter continues lists
    Edit e = newline("- a", Pos{0, 1});
    expect(e.src == "- a\n- " && e.caret == (Pos{1, 0}), "Enter continues a bullet");
    e = newline("- ", Pos{0, 0});
    expect(e.src == "", "Enter on an empty item ends the list");
    e = newline("3. a", Pos{0, 1});
    expect(e.src == "3. a\n4. ", "Enter numbers on");
    e = newline("[x] a", Pos{0, 1});
    expect(e.src == "[x] a\n[ ] ", "Enter after a ticked task gives an open one");
    e = newline("# Head", Pos{0, 4});
    expect(e.src == "# Head\n", "Enter after a heading gives text");
    e = newline("**bold**", Pos{0, 2});
    expect(vis(e.src, 0) == "bo" && vis(e.src, 1) == "ld" && marksAt(e.src, 1, 0) == kBold, "Enter inside bold keeps both halves bold");
  }
  {  // backspace
    Edit e = backspace("- a", Pos{0, 0});
    expect(e.src == "a" && kindOf(e.src) == Kind::Para, "Backspace at a bullet's start makes text");
    e = backspace("- ", Pos{0, 0}, true);
    expect(vis(e.src) == "- " && kindOf(e.src) == Kind::Para, "Backspace after auto-format keeps the typed text");
    e = backspace("  - a", Pos{0, 0});
    expect(e.src == "- a", "Backspace outdents first");
    e = backspace("ab\ncd", Pos{1, 0});
    expect(e.src == "abcd" && e.caret == (Pos{0, 2}), "Backspace joins lines");
    e = backspace("a**b**", Pos{0, 2});
    expect(e.src == "a" , "deleting the only bold letter drops its marks");
    e = backspace("**ab**c", Pos{0, 3});
    expect(e.src == "**ab**", "deleting after bold keeps bold");
    e = backspace("a[X](gl:ch/1)b", Pos{0, 2});
    expect(e.src == "ab", "a chip deletes as one");
  }
  {  // erase across lines
    Edit e = erase("one\ntwo\nthree", Pos{0, 1}, Pos{2, 2});
    expect(e.src == "oree", "erase across lines");
  }
  {  // marks
    std::string s = setMark("make this bold", Pos{0, 5}, Pos{0, 9}, kBold, true);
    expect(s == "make **this** bold", "bold a word");
    s = setMark(s, Pos{0, 5}, Pos{0, 9}, kBold, false);
    expect(s == "make this bold", "unbold it");
    s = setMark("a b", Pos{0, 0}, Pos{0, 3}, kItalic, true);
    expect(s == "*a b*", "italic across a space");
    s = setHighlight("note", Pos{0, 0}, Pos{0, 4}, Hl::Green);
    expect(s == "=={green}note==", "green highlight");
    s = setHighlight(s, Pos{0, 0}, Pos{0, 4}, Hl::None);
    expect(s == "note", "highlight removed");
    s = setMark("x 5*3 y", Pos{0, 0}, Pos{0, 1}, kBold, true);
    expect(vis(s) == "x 5*3 y" && marksAt(s, 0, 0) == kBold, "literal star survives a format change");
    expect(hasMark(parse("**ab**"), Pos{0, 0}, Pos{0, 2}, kBold) && !hasMark(parse("**a**b"), Pos{0, 0}, Pos{0, 2}, kBold), "hasMark");
    s = clearFormatting("**a** ~~b~~", Pos{0, 0}, Pos{0, 3});
    expect(s == "a b", "clear formatting");
  }
  {  // kinds
    Edit e = setKind("text", 0, 0, Kind::Task);
    expect(e.src == "[ ] text", "turn into a task");
    e = setKind("a\nb", 0, 1, Kind::Number);
    expect(e.src == "1. a\n2. b", "turn into numbers");
    e = setKind("- x", 0, 0, Kind::Para);
    expect(e.src == "x", "turn into text");
    e = setKind("run me", 0, 0, Kind::CodeLine);
    expect(e.src == "`run me`" && kindOf(e.src) == Kind::CodeLine, "turn into a code line");
    e = setKind("`run me`", 0, 0, Kind::Para);
    expect(e.src == "run me", "code line back to text");
    e = setKind("# t", 0, 0, Kind::H2);
    expect(e.src == "## t", "heading to subheading");
    expect(toggleTask("[ ] a", 0) == "[x] a" && toggleTask("[x] a", 0) == "[ ] a" && toggleTask("[] a", 0) == "[x] a", "tick and untick");
    expect(toggleTask("text", 0) == "text", "ticking text does nothing");
    expect(indent("- a", 0, 0, 1).src == "  - a" && indent("      - a", 0, 0, 1).src == "      - a", "indent up to 3");
  }
  {  // references
    Ref r{"gl:pat/7", "Verse [A]", RefKind::Pattern, true};
    Edit e = insertRef("see  now", Pos{0, 4}, r);
    expect(e.src == "see [Verse \\[A\\]](gl:pat/7) now" && e.caret == (Pos{0, 5}), "insert a reference");
    expect(relabel(e.src, "gl:pat/7", "Chorus") == "see [Chorus](gl:pat/7) now", "rename follows");
    expect(unlinkRef(e.src, Pos{0, 4}).src == "see Verse \\[A\\] now", "turn a chip back into text");
    expect(copyPlain(e.src, Pos{0, 0}, Pos{0, 6}) == "see Verse [A] ", "plain copy shows the label");
    expect(copySource(e.src, Pos{0, 4}, Pos{0, 5}) == "[Verse \\[A\\]](gl:pat/7)", "copy keeps the reference");
  }
  {  // misc
    expect(moveLines("a\nb\nc", 2, 2, -1).src == "a\nc\nb", "move a line up");
    expect(pageTitle("intro\n# Mix notes") == "Mix notes" && pageTitle("\n  plain  ") == "plain", "page title");
    auto t = tasks("# x\n[ ] a\n[x] **b**");
    expect(t.size() == 2 && !t[0].checked && t[1].checked && t[1].text == "**b**", "tasks");
    const Doc d = parse("one two  three");
    expect(wordRight(d, Pos{0, 0}) == 3 && wordLeft(d, Pos{0, 7}) == 4, "word moves");
  }
}

void testMerge() {
  bool c = false;
  expect(merge3("a\nb\nc", "A\nb\nc", "a\nb\nC", &c) == "A\nb\nC" && !c, "both sides' changes merge");
  expect(merge3("a\nb", "a\nb\nmine", "a\nb", &c) == "a\nb\nmine" && !c, "one side");
  expect(merge3("a", "x", "y", &c) == "y\nx" && c, "same line: theirs then mine");
  expect(merge3("a\nb", "a\nb", "a\nb") == "a\nb", "nothing changed");
}

// Random rich lines: serialize, parse, compare.
void testRoundTripFuzz() {
  std::mt19937 rng(1234);
  const char* pieces[] = {"a", "b", " ", "*", "~", "=", "`", "[", "]", "(", ")", "\\", "#", "-", "1", ".", "h", "é", "漢", "🎹", "{", "}", "_", ":", "\xE2\x81\xA0", "\xE2\x81\xA3"};
  std::vector<Ref> refs = {{"gl:ch/1", "Kick", RefKind::Channel, true}, {"https://x.io/a", "site", RefKind::Url, false},
                           {"gl:t/960", "0:01.0", RefKind::Time, true}};
  int bad = 0, total = 0, lossy = 0;
  for (int it = 0; it < 20000; ++it) {
    RLine l;
    l.kind = static_cast<Kind>(rng() % 8);
    l.indent = static_cast<int>(rng() % 4);
    l.checked = rng() % 2;
    l.number = 1 + static_cast<int>(rng() % 20);
    const int n = static_cast<int>(rng() % 14);
    for (int k = 0; k < n; ++k) {
      RCell c;
      if (rng() % 12 == 0) {
        c.ref = static_cast<int>(rng() % refs.size());
        c.text = refs[static_cast<size_t>(c.ref)].atomic ? refs[static_cast<size_t>(c.ref)].label : "s";
      } else {
        c.text = pieces[rng() % (sizeof pieces / sizeof *pieces)];
      }
      if (rng() % 3 == 0) c.marks = static_cast<uint8_t>(rng() % 32);
      if (c.marks & kHighlight) c.hl = static_cast<Hl>(1 + rng() % 4);
      l.cells.push_back(c);
    }
    const std::string s = serializeLine(l, refs);
    ++total;
    const Doc d = parse(s);
    if (d.lines.size() != 1) {
      ++bad;
      continue;
    }
    if (!lineMatches(d, 0, l, refs)) {
      // the text must survive even when the marks could not be written
      std::string want, got = plainLine(d, 0);
      for (const auto& c : l.cells) want += c.text;
      if (l.kind == Kind::Divider) want.clear();
      if (want != got) {
        if (bad < 5) std::printf("# text lost: kind %d [%s] -> [%s]\n", static_cast<int>(l.kind), want.c_str(), s.c_str());
        ++bad;
      } else {
        if (lossy < 12) {
          std::string cs;
          for (const auto& c : l.cells) cs += "<" + c.text + ":" + std::to_string(c.marks) + (c.ref >= 0 ? "r" : "") + ">";
          std::printf("# lossy: kind %d %s -> [%s]\n", static_cast<int>(l.kind), cs.c_str(), s.c_str());
        }
        ++lossy;
      }
    }
  }
  std::printf("# round trip: %d lines, %d kept only their text, %d lost text\n", total, lossy, bad);
  expect(bad == 0, "random rich lines keep their text");
  expect(lossy == 0, "random rich lines keep every mark (none lost)");
}

// Random sources: parse never fails, cells stay in their line in order, and the serialized line
// of a parsed line parses to the same line.
void testSourceFuzz() {
  std::mt19937 rng(99);
  const char* pieces[] = {"a", " ", "*", "**", "~~", "==", "`", "[", "](", ")", "\\", "# ", "- ", "[ ] ", "1. ", "\n", "x", "é",
                          "https://q.io", "gl:ch/2", "{green}", "  "};
  int bad = 0;
  for (int it = 0; it < 4000; ++it) {
    std::string s;
    const int n = static_cast<int>(rng() % 20);
    for (int k = 0; k < n; ++k) s += pieces[rng() % (sizeof pieces / sizeof *pieces)];
    const Doc d = parse(s);
    for (size_t li = 0; li < d.lines.size(); ++li) {
      const Line& L = d.lines[li];
      uint32_t last = L.b0;
      for (const Cell& c : L.cells) {
        if (c.s0 < last || c.s1 > L.s1 || c.s1 <= c.s0) {
          if (bad < 5) std::printf("# cell order: line %zu (%u-%u b0 %u) cell %u-%u last %u in [%s]\n", li, L.s0, L.s1, L.b0, c.s0, c.s1, last, s.c_str());
          ++bad;
        }
        last = c.s1;
      }
      const RLine r = richLine(s, d, static_cast<int>(li));
      const std::string w = serializeLine(r, d.refs);
      const Doc d2 = parse(w);
      if (plainLine(d2, 0) != plainLine(d, static_cast<int>(li)) && L.kind != Kind::Divider) {
        if (bad < 5) std::printf("# reparse differs: [%s] -> [%s]\n", s.c_str(), w.c_str());
        ++bad;
      }
    }
    // random edits keep the doc parseable and the caret valid
    Pos p{static_cast<int>(rng() % d.lines.size()), 0};
    p.cell = static_cast<int>(rng() % (d.lines[static_cast<size_t>(p.line)].cells.size() + 1));
    Edit e = insertText(s, p, "Z");
    const Doc de = parse(e.src);
    if (e.src.size() != s.size() + 1) ++bad;
    e = backspace(e.src, e.caret);
    if (clampPos(parse(e.src), e.caret) != e.caret) {
      if (bad < 5) std::printf("# caret: [%s]\n", s.c_str());
      ++bad;
    }
    e = newline(s, p);
    (void)parse(e.src);
    (void)de;
  }
  expect(bad == 0, "random sources parse cleanly and reserialize to the same text");
}

}  // namespace

// c080 (e): markers, playlist tracks and Clips scenes keep their note reference ids through a save
// and a load; projects without them load with none; new reference kinds parse.
void testNoteIds() {
  using namespace gl;
  Song s;
  Marker m;
  m.pos = 960;
  m.name = "Drop";
  m.id = 7001;
  s.markers.push_back(m);
  s.tracks[2].name = "Leads";
  s.tracks[2].id = 7002;
  s.live.scenes.resize(3);
  s.live.scenes[1].id = 7003;
  s.nextId = std::max<ObjectId>(s.nextId, 7004);
  const std::string text = projectToText(s);
  Song back;
  std::string err;
  expect(loadProjectText(text, "", back, &err), ("project with note ids loads (" + err + ")").c_str());
  expect(back.markers.size() == 1 && back.markers[0].id == 7001, "marker keeps its note id");
  expect(back.tracks.size() > 2 && back.tracks[2].id == 7002 && back.tracks[0].id == kNoId, "playlist track keeps its note id, others have none");
  expect(back.live.scenes.size() > 1 && back.live.scenes[1].id == 7003, "scene keeps its note id");
  expect(!(back.live.scenes[1].empty()), "a scene with only a note id is kept");
  Song plain;
  Marker pm;
  pm.pos = 0;
  pm.name = "A";
  plain.markers.push_back(pm);
  Song plainBack;
  expect(loadProjectText(projectToText(plain), "", plainBack, &err) && plainBack.markers.size() == 1 && plainBack.markers[0].id == kNoId,
         "an old marker loads with no note id");
  expect(projectToText(plain).find("noteId") == std::string::npos, "nothing extra is written without note ids");
  // a track reset to its defaults (Clips placing a channel on a free track, Reset empty tracks) keeps its id
  {
    Song r;
    r.tracks[3].name = "Pads";
    r.tracks[3].id = 7101;
    r.tracks[3].color = 0x102030;
    trackmodes::resetTrack(r.tracks[3]);
    int found = -1;
    for (size_t i = 0; i < r.tracks.size(); ++i)
      if (r.tracks[i].id == 7101) found = static_cast<int>(i);
    expect(found == 3 && r.tracks[3].name.empty() && r.tracks[3].color == PlaylistTrack{}.color, "a reset track keeps its note id and loses the rest");
  }
  // duplicating a scene or a track does not copy its id
  Song d = back;
  trackmodes::duplicateScene(d, 1, trackmodes::sceneTicksOf(d));
  int withId = 0;
  for (const SceneInfo& sc : d.live.scenes) withId += sc.id == 7003;
  expect(withId == 1, "a duplicated scene does not copy the note id");
  namespace nt = gl::notetext;
  expect(nt::refKindOf("gl:scene/5") == nt::RefKind::Scene && nt::refKindOf("gl:cell/1/2") == nt::RefKind::Cell && nt::refKindOf("gl:pitem/3/0/src/1") == nt::RefKind::PItem &&
             nt::refKindOf("gl:view/mixer") == nt::RefKind::View,
         "new reference kinds parse");
  const nt::Doc doc = nt::parse("see [Leads](gl:track/7002) and [Scene 2](gl:scene/7003)");
  expect(doc.refs.size() == 2 && doc.refs[0].atomic && doc.refs[1].kind == nt::RefKind::Scene, "track and scene references are chips");
}

// c080 (f): FL note pages (RTF) keep their formatting; plain pages import exactly as before.
void testRtfImport() {
  namespace fx2 = gl::flp::fx2;
  namespace nt = gl::notetext;
  const std::string plain = "{\\rtf1\\ansi{\\fonttbl{\\f0 Arial;}}\\pard Mix the **kick**\\par # not a heading\\par}";
  expect(fx2::rtfToNoteText(plain) == fx2::rtfToText(plain), "a plain RTF page imports as before");
  const std::string rich =
      "{\\rtf1\\ansi{\\fonttbl{\\f0 Arial;}}\\pard Verse is \\b loud\\b0  and \\i thin\\i0 , \\strike old\\strike0  \\highlight1 ask\\highlight0\\par next}";
  const std::string got = fx2::rtfToNoteText(rich);
  const nt::Doc d = nt::parse(got);
  expect(d.lines.size() == 2, ("two lines (" + got + ")").c_str());
  auto marksOf = [&](const std::string& word) {
    const std::string plainLine = nt::plainLine(d, 0);
    const size_t at = plainLine.find(word);
    if (at == std::string::npos) return -1;
    size_t cell = 0, b = 0;
    while (b < at) b += (static_cast<unsigned char>(plainLine[b]) & 0xC0) == 0xC0 ? 2 : 1, ++cell;
    const nt::Cell& c = d.lines[0].cells[cell];
    return static_cast<int>(c.marks & ~nt::kHighlight) | (c.hl != nt::Hl::None ? 64 : 0);
  };
  expect(nt::plainLine(d, 0) == "Verse is loud and thin, old ask", ("the text is kept (" + nt::plainLine(d, 0) + ")").c_str());
  expect(marksOf("loud") == nt::kBold && marksOf("thin") == nt::kItalic && marksOf("old") == nt::kStrike && marksOf("ask") == 64,
         ("bold, italic, strike and highlight are kept (" + got + ")").c_str());
  const std::string withSyntax = "{\\rtf1\\ansi\\pard \\b # x\\b0  **y**\\par}";
  const nt::Doc d2 = nt::parse(fx2::rtfToNoteText(withSyntax));
  expect(d2.lines.size() == 1 && d2.lines[0].kind == nt::Kind::Para && nt::plainLine(d2, 0) == "# x **y**", "markup typed in FL stays text");
}

int main() {
  testNoteIds();
  testRtfImport();
  testBlocks();
  testInline();
  testOldNotes();
  testEdits();
  testMerge();
  testCleanWrite();
  testRoundTripFuzz();
  testSourceFuzz();
  return finish();
}
