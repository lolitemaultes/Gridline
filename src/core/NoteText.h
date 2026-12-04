// Gridline — c080 notes: "note text", the small markdown dialect of the Notes plugin pages and
// the project / track notes. Plain text is always valid note text; the marks only add looks.
//
//   # Heading   ## Subheading   - bullet / * bullet   1. numbered   [ ] task / [x] task / [] task
//   --- divider   (lists and tasks indent by 2 spaces per level, up to 3)
//   **bold**  *italic*  ~~strike~~  `code`  ==highlight==  =={green}highlight==
//   [label](https://…)  bare https://… links   [Lead Vox](gl:ch/42) references (gl: targets)
//   \* \[ \= …  escape any ASCII punctuation
//   U+2060 / U+2063 (invisible): "a mark opens here" / "a mark closes here"; the serializer writes
//   them only where plain delimiters would be ambiguous, so any marks on any text round-trip exactly.
//
// A line whose whole body is one code span is a code line. The parser keeps, for every visible
// character (a "cell"), the source bytes it came from, so the editor edits the source directly and
// storage, undo and collab only ever see text. Pure: no ImGui, no Song.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gl::notetext {

enum class Kind : uint8_t { Para, H1, H2, Bullet, Number, Task, Divider, CodeLine };
enum Mark : uint8_t { kBold = 1, kItalic = 2, kStrike = 4, kCode = 8, kHighlight = 16 };
// Highlight colours by theme-role name (amber = draw, green = play, blue = slice, pink = mute).
enum class Hl : uint8_t { None, Amber, Green, Blue, Pink };
const char* hlName(Hl h);
Hl hlFromName(std::string_view s);

// What a reference points at (the part of a gl: target before the first '/').
enum class RefKind : uint8_t {
  Url,         // http(s)://, mailto:
  File,        // gl:file/<path>   a file on disk (sample, preset, project, any file)
  Folder,      // gl:folder/<path>
  Channel,     // gl:ch/<id>
  Pattern,     // gl:pat/<id>
  Mixer,       // gl:mix/<id>
  Marker,      // gl:marker/<id>
  Time,        // gl:t/<ticks>
  Track,       // gl:track/<id>       playlist track
  Clip,        // gl:clip/<id>
  Automation,  // gl:auto/<id>
  Slot,        // gl:slot/<owner id>/<slot>   a plugin in a slot (mixer insert or channel)
  Plugin,      // gl:plugin/<type>    a plugin type (from the browser / picker)
  Lfo,         // gl:lfo/<id>
  Room,        // gl:room/<index>     stage room
  Workspace,   // gl:ws/<index>
  Region,      // gl:region/<pattern id>/<channel id>/<t0>/<t1>   notes in a pattern
  Param,       // gl:param/<owner id>/<slot>/<param>
  Scene,       // gl:scene/<scene id>       a Clips scene (SceneInfo::id)
  Cell,        // gl:cell/<track id>/<scene id>   an empty Clips slot
  PItem,       // gl:pitem/<owner id>/<slot>/<what>/<n>   an item inside a plugin (source, part, effect, slice)
  View,        // gl:view/<pane id>          a layout pane
  Chord,       // gl:chord/<id>               a chord of the chord lane (core/Harmony.h)
  Unknown,     // any other gl: target (kept, drawn as a plain chip)
};
RefKind refKindOf(std::string_view target);
// The "gl:<kind>/" prefix of a kind (empty for Url).
const char* refScheme(RefKind k);
// Percent-encodes what would end a target: space, ( ) [ ] % and control bytes.
std::string encodeTarget(std::string_view s);
std::string decodeTarget(std::string_view s);
// Split of a gl: target body ("42", "17/3"…) into its '/' parts (decoded).
std::vector<std::string> targetParts(std::string_view target);

struct Ref {
  std::string target;  // full target ("gl:ch/42", "https://…")
  std::string label;   // the visible text when written
  RefKind kind = RefKind::Url;
  bool atomic = false;  // gl: references are one cell (a chip); links are editable text
};

struct Cell {
  uint32_t s0 = 0, s1 = 0;  // source bytes of this visible character (absolute in the page)
  uint32_t cp = 0;          // code point (0 for an atomic reference)
  uint8_t marks = 0;
  Hl hl = Hl::None;
  int16_t ref = -1;  // index into Doc::refs
};

struct Line {
  Kind kind = Kind::Para;
  uint8_t indent = 0;
  bool checked = false;
  int number = 0;           // as written (Number); displayNumber() gives the shown one
  uint32_t s0 = 0, s1 = 0;  // the line's source (without the '\n')
  uint32_t b0 = 0;          // first byte after the prefix
  std::vector<Cell> cells;
};

struct Doc {
  std::vector<Line> lines;
  std::vector<Ref> refs;
};

Doc parse(std::string_view src);

// ---- rich lines (what serialization writes) ----
struct RCell {
  std::string text;  // one code point (UTF-8), or the label of an atomic reference
  uint8_t marks = 0;
  Hl hl = Hl::None;
  int ref = -1;  // index into the refs passed alongside
  bool operator==(const RCell& o) const { return text == o.text && marks == o.marks && hl == o.hl && ref == o.ref; }
};
struct RLine {
  Kind kind = Kind::Para;
  int indent = 0;
  bool checked = false;
  int number = 1;
  std::vector<RCell> cells;
};
RLine richLine(std::string_view src, const Doc& d, int line);
// Writes a line; parse(result) gives `l` back (verified; falls back to fuller escaping, then to
// plain text, so the visible text always survives).
std::string serializeLine(const RLine& l, const std::vector<Ref>& refs);
// True when the parsed line `line` of `d` shows exactly `want` (kind, indent, tick, cells).
bool lineMatches(const Doc& d, int line, const RLine& want, const std::vector<Ref>& wantRefs);

// ---- positions and edits ----
struct Pos {
  int line = 0, cell = 0;
  bool operator==(const Pos& o) const { return line == o.line && cell == o.cell; }
  bool operator!=(const Pos& o) const { return !(*this == o); }
  bool operator<(const Pos& o) const { return line != o.line ? line < o.line : cell < o.cell; }
};
Pos clampPos(const Doc& d, Pos p);
uint32_t srcOf(const Doc& d, Pos p);  // where typing at p goes (left affinity; line start: right)
// The position whose source offset is `off` (nearest cell boundary at or before it).
Pos posOfSrc(const Doc& d, uint32_t off);

struct Edit {
  std::string src;
  Pos caret;
};
Edit insertText(std::string_view src, Pos at, std::string_view text);  // text may hold '\n' (paste)
// Enter: splits the line; a list item continues the list (an empty one ends it).
Edit newline(std::string_view src, Pos at);
Edit erase(std::string_view src, Pos a, Pos b);
// Backspace. At the start of a block's body: outdent, else turn it into text (`literal`: keep the
// prefix as typed text, used right after it was auto-formatted). At a line start: join lines.
Edit backspace(std::string_view src, Pos at, bool literal = false);
Edit deleteForward(std::string_view src, Pos at);
// Marks over [a, b): on / off. Highlight colour None removes highlight.
std::string setMark(std::string_view src, Pos a, Pos b, uint8_t mark, bool on);
std::string setHighlight(std::string_view src, Pos a, Pos b, Hl h);
std::string clearFormatting(std::string_view src, Pos a, Pos b);
// Every cell of [a, b) has `mark` (a caret alone: the cell before it).
bool hasMark(const Doc& d, Pos a, Pos b, uint8_t mark);
Edit setKind(std::string_view src, int l0, int l1, Kind k);
std::string toggleTask(std::string_view src, int line);
Edit indent(std::string_view src, int l0, int l1, int delta);
Edit insertRef(std::string_view src, Pos at, const Ref& r);
Edit moveLines(std::string_view src, int l0, int l1, int delta);  // Alt+Up/Down
// Replaces the reference cell at `p` (an atomic one) by its label as plain text.
Edit unlinkRef(std::string_view src, Pos p);
// Rewrites the label of every reference to `target` (rename following). Returns src unchanged when none differ.
std::string relabel(std::string_view src, std::string_view target, std::string_view label);

// Note text of [a, b) (marks kept; whole lines keep their prefix) / its plain text.
std::string copySource(std::string_view src, Pos a, Pos b);
std::string copyPlain(std::string_view src, Pos a, Pos b);
std::string plainLine(const Doc& d, int line);

// ---- helpers ----
std::string refMarkup(const Ref& r);  // "[label](target)"
int displayNumber(const Doc& d, int line);
std::string pageTitle(std::string_view src);  // the first heading, else the first non-empty line
struct Task {
  int line = 0;
  bool checked = false;
  std::string text;  // note text of the body
};
std::vector<Task> tasks(std::string_view src);
// Line-level three-way merge (collab): `base` → `mine` and `base` → `theirs`. Lines changed on one
// side are taken; lines changed on both keep theirs first, then mine. `conflict` set when that happened.
std::string merge3(std::string_view base, std::string_view mine, std::string_view theirs, bool* conflict = nullptr);
// Word boundaries for Alt/Ctrl+arrows and double-click (cell index in the line).
int wordLeft(const Doc& d, Pos p);
int wordRight(const Doc& d, Pos p);
bool isSpaceCp(uint32_t cp);
std::string utf8(uint32_t cp);

}  // namespace gl::notetext
