// Gridline — K-560: the Score's music signs behind one small interface: the window asks for a sign at a place, in staff
// spaces, and does not know where its outline comes from. The outlines here are a stand-in (our own drawings, the
// approved mockup's): used while the music font is not in assets/fonts, and for a sign that a font lacks.
#pragma once
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../core/Plate.h"

namespace gl::scoreglyphs {

enum class Sign {
  TrebleClef,  // at: its middle, on the G line
  BassClef,    // at: its middle, on the F line
  Head, HeadHalf, HeadWhole,                              // at: the middle
  DoubleFlat, Flat, Natural, Sharp, DoubleSharp,          // at: the middle, on its head's line or space
  RestWhole, RestHalf, RestQuarter, RestEighth, RestSixteenth, RestThirtySecond,  // at: the staff's middle line
  MiddleClef,  // at: its middle, on the C line (alto, tenor)
  DrumClef,    // at: its middle, on the staff's middle line
  HeadCross, HeadCrossHalf, HeadRinged, HeadRingedHalf, HeadTriangle, HeadTriangleHalf, HeadDiamond, HeadDiamondHalf,  // (the drum staff)
  FlagUp, FlagDown,  // at: the stem's tip (one flag; the next ones stand kFlagStep towards the head)
};
constexpr float kFlagStep = 0.80f;

// The music font (an OpenType file with the signs at their SMuFL code points), added to the font atlas once at the start.
// False (and nothing changes) when the file is not there or not a font.
bool loadFont(const std::string& path);
bool standIn();                // no music font: every sign is a stand-in
unsigned codePoint(Sign s);    // where a music font keeps it
bool fromFont(Sign s);         // drawn with the font
void draw(ImDrawList* dl, Sign s, ImVec2 at, float sp, ImU32 col);
// All of a stem's flags, from its tip.
void flags(ImDrawList* dl, bool up, int count, ImVec2 tip, float sp, ImU32 col);

// A metre's figure (4, 12 ..) two staff spaces high, its middle at `at`; in staff spaces, how wide it is. `text` draws it
// while there is no music font.
void digits(ImDrawList* dl, int number, ImVec2 at, float sp, ImU32 col, ImFont* text);
float digitsWidth(int number);

Sign headOf(notation::Value v, notation::DrumHead shape = notation::DrumHead::Round);
Sign restOf(notation::Value v);
Sign accidentalOf(int accidental);  // -2 .. 2

// Shapes that belong to the page, not to a font.
void tie(ImDrawList* dl, float x0, float x1, float y, bool up, float sp, ImU32 col);
void brace(ImDrawList* dl, float x, float y0, float y1, float sp, ImU32 col);  // x: its right side

}  // namespace gl::scoreglyphs
