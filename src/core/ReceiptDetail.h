// Gridline - K-321g (0.8.0): how a use of a sample is transformed (pitch, speed, reversed share,
// chops, effects on the way) and how recognisable it may still be. The score is 100 minus a fixed,
// visible table of deductions (below); it never changes what the licence needs, and the receipt
// says so. Published facts only: the numbers are Gridline's own rule of thumb, shown with reasons.
#pragma once
#include <string>
#include <vector>
#include "TrackReceipt.h"

namespace gl::receipt {

// The deduction table (points off 100). Kept here, in one place, so the window and the docs can show it.
struct Deduction {
  const char* what;
  int points;
};
// Pitch |st| >= 7: 25, >= 3: 15. Speed outside 0.8..1.25: 15. Reversed over half: 20. Reads shorter
// than 0.25 s on average: 20, shorter than 1 s: 10. Each distortion, filter or pitch effect: 10 (30 at most).
const std::vector<Deduction>& deductionTable();

// The effect category of a built-in effect type ("eq", "filter", "dynamics", "distortion",
// "modulation", "delay", "reverb", "pitch", "other"); "" for a type Gridline does not know (an
// installed plugin: the caller names it by its plugin name).
std::string effectCategory(const std::string& type);

// Scores `d` (recognisable 0..100 and the reasons) from its pitch, speed, reversed share, reads and
// effects. Nothing known (no plays measured) leaves it unscored (-1).
void score(Use::Detail& d, double playSeconds);

// "high" (70 and up), "medium" (40..69), "low" (under 40); "" when unscored.
const char* level(int recognisable);

// Adds `b` (played for `playB` seconds, `playsB` plays) into `a` (played `playA`, `playsA`): sums the
// chops, takes the min / max of pitch and speed, weights the reversed share by play time, joins the
// effects (each once) and works out the average read again. The score is not merged (score() again).
void mergeDetail(Use::Detail& a, double playA, int64_t playsA, const Use::Detail& b, double playB, int64_t playsB);

// Song seconds where two or more different files sound at once, from the uses' timed reads.
double overlapSeconds(const std::vector<const Use*>& uses);

}  // namespace gl::receipt
