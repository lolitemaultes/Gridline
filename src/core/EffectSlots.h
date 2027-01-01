// Gridline - K-525: the length of a mixer track's effect slot list (GitHub #101, #93 item 4).
//
// A track has kDefaultEffectSlots (10) slots, as FL, and grows on demand up to kMaxEffectSlots (50).
// The list always runs to its last effect and never holds fewer than 10 (normalize): that is the form
// the document keeps, the file stores (a track with at most 10 effects saves exactly as before), the
// engine builds and a collaboration syncs. How the free rows past the last effect are shown is the
// interface's business. Pure functions; the audio thread never sees a list change size (the program is
// rebuilt on the UI thread).
#pragma once
#include <string>
#include "Song.h"

namespace gl::fxslots {

// Index of the last slot holding an effect (-1 = none).
int lastFilled(const MixerTrack& m);
// Slots a track keeps (and the file stores): up to its last effect, never fewer than 10.
int keptCount(const MixerTrack& m);
// The list runs to its last effect, at least 10 and at most 50 slots (effects past 50 are dropped).
void normalize(MixerTrack& m);
// Makes `slot` an index of the list (grows it with free slots); false when slot is outside 0..49.
bool reach(MixerTrack& m, int slot);
// A valid slot index (0..49) of any track.
inline bool validSlot(int slot) { return slot >= 0 && slot < kMaxEffectSlots; }
// The first free slot, or with `grow` the slot after the list when it is full and below 50 (-1 = none).
int firstFree(const MixerTrack& m, bool grow);
// The slot an effect added at the end of the effect list goes to: just past the last effect (the list
// grows up to 50), else the first gap when the last effect is in slot 50 (-1 = all 50 taken).
int endSlot(const MixerTrack& m);
// Effects past slot 10 on any track (an older Gridline opens only the first 10 of each track: the app
// says so once when such a project is saved).
bool usesMoreThanDefault(const Song& s);

}  // namespace gl::fxslots
