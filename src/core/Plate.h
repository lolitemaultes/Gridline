// Gridline — K-560: where everything of a written page stands, in staff spaces (no drawing code).
//
// A page (Engrave.h) in, for each bar and staff its heads, stems, beams, ties, rests and tuplets with their places out.
// x runs from the bar's left bar line, y from the staff's top line down (its lines are 0, 1, 2, 3 and 4); the window
// and the printed page only scale it. All staves share one place for a moment of the bar.
#pragma once
#include <cstddef>
#include <utility>
#include <vector>
#include "Engrave.h"

namespace gl::notation {

// Measures the drawings are made to, in staff spaces.
constexpr float kHeadHalf = 0.59f, kWholeHalf = 0.845f;  // half a head's width; a whole note's
constexpr float kStemOut = 0.52f;                       // the stem beside the head's middle
// Where a stem meets a head that is not round: how far beside its middle, and how far under it (at the end of a cross's
// arm, at a triangle's corner). A stem of several heads keeps kStemOut when one of them is round or a cross.
constexpr float stemOut(DrumHead h) { return h == DrumHead::RingedCross || h == DrumHead::Diamond ? 0.46f : kStemOut; }
constexpr float stemFrom(DrumHead h, bool up) { return h == DrumHead::Cross ? (up ? -0.30f : 0.30f) : h == DrumHead::Triangle ? 0.46f : 0.0f; }
constexpr float kBeamThick = 0.50f, kBeamStep = 0.76f;  // a beam, and from one to the next
constexpr float kAsideOut = 1.20f;                      // a head on the stem's other side
constexpr float kTextApart = 0.7f, kTextClear = 0.4f;   // a text from the next one on its line, and from a bar line

struct HeadMark {
  size_t note = 0;  // its place in the list
  int step = 34;    // as written (an octave line taken into account)
  Tick start = 0;
  float x = 0, y = 0;
  Value value = Value::Quarter;
  int voice = 0;
  int dots = 0;
  float dotX = 0, dotY = 0;
  int accidental = kNoAccidental;
  float accidentalX = 0;
  DrumHead shape = DrumHead::Round;
};
struct StemMark {
  float x = 0, y0 = 0, y1 = 0;  // y0 at the head it starts from, y1 its tip
  bool up = true;
  int flags = 0;                // drawn at the tip (0 under a beam)
  size_t head = 0, heads = 0;   // its heads: `heads` of them from `head` on
};
// A beam's stroke: its outer edge from (x0, y0) to (x1, y1), its thickness towards the heads.
struct BeamMark {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  bool up = true;               // stems up: the heads are below it
  size_t stem = 0, stems = 0;   // the stems of its group
  bool stub = false;            // half a beam, of the one stem `own`
  size_t own = 0;
};
struct RestMark {
  Tick start = 0;
  Value value = Value::Quarter;
  float x = 0, y = 2;           // y: where the middle line would be for it
  int dots = 0, voice = 0;
};
struct TieMark {
  float x0 = 0, x1 = 0, y = 0;  // from head to head (x1 past the bar's width: in the next bar)
  bool up = false;              // curved up
  bool over = false;            // ends in the next bar
  size_t note = 0;
};
struct TupletMark {
  float x0 = 0, x1 = 0, y = 0;  // y: its number's middle (tupletY: for a text of a given size)
  float edge = 0, slope = 0;    // what the number stands past, at its middle, and how that leans: its beam's outer line
  int number = 3;
  bool bracket = false, up = true;
  struct Box { float x0, y0, x1, y1; };
  std::vector<Box> past;        // the signs around it, which it stays clear of (over its own beam: the other voice's)
};
struct PlateStaff {
  std::vector<HeadMark> heads;
  std::vector<StemMark> stems;
  std::vector<BeamMark> beams;
  std::vector<RestMark> rests;
  std::vector<TieMark> ties;
  std::vector<TupletMark> tuplets;
  int octave = 0;               // as PageBar's
  float top = 0, bottom = 4;    // how far it reaches
};
struct PlateBar {
  Tick start = 0, length = 0;
  float x = 0, width = 0;       // from the first bar's bar line
  float lead = 0;               // the room at its start for a new key or metre (PageRoom)
  std::vector<std::pair<Tick, float>> places;  // the bar's moments (ticks from the pattern's start) and their heads' x
  std::vector<std::pair<Tick, float>> lines;   // the same moments: where the play line stands, before all their signs
  std::vector<PlateStaff> staves;
};
struct Plate {
  std::vector<PlateBar> bars;
  std::vector<size_t> rows;     // the first bar of each row; one row when the page is not wrapped. x runs on over all of them
  size_t rowOf(size_t bar) const;
  size_t rowEnd(size_t row) const { return row + 1 < rows.size() ? rows[row + 1] : bars.size(); }  // the bar after its last
  float rowX(size_t row) const { return row < rows.size() && rows[row] < bars.size() ? bars[rows[row]].x : 0.0f; }
  float rowWidth(size_t row) const;
  float width() const { return bars.empty() ? 0.0f : bars.back().x + bars.back().width; }
  // The bar a tick or a place is in (the last one past the end).
  size_t barAt(Tick t) const;
  size_t barAtX(float x) const;
  // A moment's place (heads' middle; between two moments in proportion) and back.
  float xOf(double tick) const;
  double tickAt(float x) const;
  // The same for the play line.
  float lineOf(double tick) const { return along(tick, &PlateBar::lines); }
  double tickAtLine(float x) const { return back(x, &PlateBar::lines); }

 private:
  using Places = std::vector<std::pair<Tick, float>> PlateBar::*;
  float along(double tick, Places which) const;
  double back(float x, Places which) const;
};

Plate plate(const Page& page, int ppq);
// The same in rows, as a page is written: `first` is how much music the first row holds, `width` the others (in staff
// spaces). Each row takes the bars that fit and is spread to its full width, the last one only when it is nearly full. A
// bar wider than a row stands in one of its own and reaches past it: widestBar says how much room there has to be.
Plate plateRows(const Page& page, int ppq, float first, float width);
// The same in two steps, for trying several widths: where the rows begin and how wide their bars are, from the plate in one row.
struct Rows {
  std::vector<size_t> first{0};
  std::vector<float> widths;  // each bar's
};
Rows rowsOf(const Plate& natural, float first, float width);
Plate plateRows(const Page& page, int ppq, const Rows& rows);
float widestBar(const Plate& p);

// Text has a least size on the screen, so zoomed out it is large beside the staff. How far it reaches then, in staff
// spaces: half a digit's width, half a number's and half an octave sign's height, and the least room around them.
struct MarkText {
  float digit = 0.45f, number = 0.53f, octave = 0.4f, gap = 0.25f;
};
// Where the middle of a mark of that size goes: a tuplet's number clear of its beam over its whole width, all of its mark clear
// of the signs around it, an octave line: octaveLine.
float tupletY(const TupletMark& t, const MarkText& text);
// The octave line a bar stands under, with all the bars under it from `from` to before `to` (a row's): one level line,
// clear of what they hold and of the numbers it stands past. y is its middle, in staff spaces from the staff's top line.
constexpr float kOctaveOff = 1.1f;  // past what it stands over
struct OctaveLine {
  size_t first = 0, last = 0;
  int octaves = 1;  // as PageBar's
  float y = 0;
};
OctaveLine octaveLine(const Plate& p, size_t st, size_t bar, size_t from, size_t to, const MarkText& text);

}  // namespace gl::notation
