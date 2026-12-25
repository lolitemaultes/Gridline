// Gridline - K-321h (0.8.0): Heard, the maths. What of a song's reads is heard in the mix is found by
// difference: the mix (A) and the mix with the song's files silenced (B) are compared in 10 ms
// windows; a window is heard where the RMS of A - B reaches the floor (default -60 dBFS). Heard
// windows map back to the seconds of the file read in them through the render's segment log, so
// what is heard is always part of what is read, and a reverb tail after a read adds nothing.
// The renders are engine/TrackReceiptHeard.h's; this file is pure.
#pragma once
#include <string>
#include <vector>
#include "TrackReceipt.h"

namespace gl::receipt {

inline constexpr double kHeardWindow = 0.010;   // seconds per window
inline constexpr double kHeardFloorDb = -60.0;  // default floor (dBFS)
inline constexpr double kNullMarginDb = 6.0;    // a mix that does not null raises the floor to its level + this

// The floor the project asks for (Saved::heardFloor, "-60", "-50 dB"; "" = -60), within -90..-20.
double heardFloorDb(const Saved& s);

// The RMS in dBFS of a - b over each window of `win` seconds (both channels together); buffers of
// `channels` planes of `frames` each (AudioBuffer's layout); the shorter length counts, the rest of
// the longer one compared with silence. -200 for a window of exact silence.
std::vector<float> diffWindowsDb(const std::vector<float>& a, size_t aFrames, const std::vector<float>& b, size_t bFrames, size_t channels, int rate,
                                 double win = kHeardWindow);
// Windows at or over the floor.
std::vector<char> heardWindows(const std::vector<float>& db, double floorDb);
// The loudest window (the null level of two renders that should be the same); -200 when none.
float loudestDb(const std::vector<float>& db);

// The seconds of the file heard: of each segment (song seconds a..b reading the file from srcA to
// srcB), the parts inside heard windows, mapped linearly onto the file. Merged.
Ranges heardSource(const std::vector<Use::Timed>& segments, const std::vector<char>& heard, double win = kHeardWindow);

// The measurement with what is heard in place of what is read, for every use whose heard part is
// known (the others keep what is read: Heard never counts less than it knows).
Measurement heardOnly(const Measurement& m);

// After build(): each timeline's heard part from the report of heardOnly(m) (the same song and
// part), and the songs whose licence is based on what is heard (SongFields::basis "heard") take
// their seconds, tier and share from it. Songs not measured for Heard are left as they are.
void applyHeard(Report& read, const Report& heard, const Measurement& m);

}  // namespace gl::receipt
