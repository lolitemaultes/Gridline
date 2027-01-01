// Gridline — K-480 surround: the project's layout and each track's place (Song::surround,
// MixerTrack::az / spread / sub / sbus). Edits are undo steps with plain labels; angles are degrees
// round the listener (0 front, + right). The engine side (beds, panner) is engine/ work (S2).
#pragma once
#include <string>
#include "Song.h"

namespace gl {
class Document;

namespace surround {

inline constexpr float kSpreadStereo = 0.35f;  // a stereo track's default spread (MixerTrack::spread)
inline constexpr float kSeedDegPerPan = 30.0f;  // turning on: az = pan x 30 degrees (the front speaker pair)
inline constexpr float kLfeMin = 40.0f, kLfeMax = 200.0f;  // SurroundSettings::lfeLowpass (Hz)

// Saved names of the layouts ("off", "5.1", "7.1"); an unknown name is off.
const char* layoutKey(SurroundLayout l);
SurroundLayout layoutOfKey(const std::string& key);

// Angles. wrapDeg: into [-180, 180). arcDelta: the signed shorter way from `from` to `to` (170 -> -170
// is +20). arcLerp: `x` (0..1) of the way along it, wrapped.
double wrapDeg(double a);
double arcDelta(double from, double to);
double arcLerp(double from, double to, double x);
// Plain words for a direction: "in front", "40° right", "110° left", "behind" (English; the
// caller translates).
std::string directionWords(double az);
// K-480 S5: the short code of a direction (the Tracker Mix page's pan cell): "C", "R110", "L30", "180".
std::string angleCode(double az);

// Gives every insert track with no place yet one from its pan (az = pan x 30 degrees; a mono
// track, stereo separation -1, gets no spread; a room's own track goes behind, placeSpaceTrack). The master
// is never placed. Returns how many.
int seedFromPan(Song& s);
// A room's own track (its reverb, core/StageRoomOps.h isSpaceTrack) is seeded behind the listener at full
// spread instead, so the room's tail surrounds you (its pan and distance are never written).
inline constexpr float kSpaceAz = 180.0f, kSpaceSpread = 1.0f;
void placeSpaceTrack(MixerTrack& m);

// The edits (each one undo step; false and no step when nothing changes):
// "Surround: 5.1" / "Surround: 7.1" (seeds places from pan) / "Surround off" (pans play again).
bool setLayout(Document& d, SurroundLayout layout);
// "Place Vocals 40° right, near": the track's angle and distance (MixerTrack::depth).
bool place(Document& d, ObjectId track, double az, double depth);
// "Make Drums a surround bus" / "Make Drums a stereo track".
bool setSurroundBus(Document& d, ObjectId track, bool on);
// "Sub send: Bass".
bool setSubSend(Document& d, ObjectId track, double level);
// Q6: "Fold s51.wav to stereo" / "Play s51.wav as its front pair": whether this project plays a 5.1 / 7.1 file
// folded (SurroundSettings::foldFiles). The default, never changed on load, is the front pair.
bool setFileFolded(Document& d, const std::string& path, bool on);

}  // namespace surround
}  // namespace gl
