// Gridline — K-102: the song's harmony (Song::harmony): a key track and a chord track for the whole
// song, read by every tool that follows the song's chords (ARA plug-ins' musical context, Scribe's
// chord-following snap, the piano roll's chord and scale tones, Autox's key, Fit to song).
//
// Model: id-keyed items (ids from Song::allocateId, so collaborators never hand out the same one) with
// plain fields, so collaboration merges them item by item, last writer wins per field. Saved as the
// project's "harmony" object ({"v": 1, "keys": [...], "chords": [...]}) only when it has an item, so
// projects without one save byte-identical to before. The chord track shows in the playlist only once
// a chord exists (user decision 2026-11-29).
//
// Time is song ticks (Song::ppq). A chord sounds from `start` for `length`; chords may overlap in the
// data (two people placing chords at once): readers resolve that by letting the later start win
// (resolvedChords). Edits made through the functions below trim their neighbours instead.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "ChordSymbol.h"
#include "Types.h"

namespace gl {

struct Json;
struct Song;
struct MidiFileData;
namespace chord {
struct Chord;
struct ChordProgression;
}  // namespace chord

inline constexpr int kHarmonyVersion = 1;
inline constexpr size_t kMaxHarmonyItems = 20000;

// A key change: the song is in this key from `pos` on (until the next one).
struct HarmonyKey {
  ObjectId id = kNoId;
  Tick pos = 0;
  int root = 0;   // pitch class 0..11
  int scale = 1;  // tools::scales() index (1 = major)
  bool operator==(const HarmonyKey& o) const { return id == o.id && pos == o.pos && root == o.root && scale == o.scale; }
  bool operator!=(const HarmonyKey& o) const { return !(*this == o); }
};

// One chord of the chord track.
struct HarmonyChord {
  ObjectId id = kNoId;
  Tick start = 0;
  Tick length = 0;          // > 0
  harmony::ChordSpell spell;  // root, quality, extensions, bass
  std::string symbol() const { return harmony::format(spell); }
  Tick end() const { return start + length; }
  bool operator==(const HarmonyChord& o) const { return id == o.id && start == o.start && length == o.length && spell == o.spell; }
  bool operator!=(const HarmonyChord& o) const { return !(*this == o); }
};

struct Harmony {
  std::vector<HarmonyKey> keys;      // sorted by pos (then id)
  std::vector<HarmonyChord> chords;  // sorted by start (then id)
  bool empty() const { return keys.empty() && chords.empty(); }
  // The chord lane is shown (playlist, every layout) only once the song has a chord.
  bool showsLane() const { return !chords.empty(); }
  bool operator==(const Harmony& o) const { return keys == o.keys && chords == o.chords; }
  bool operator!=(const Harmony& o) const { return !(*this == o); }
};

namespace harmony {

// ---- reading ----
// The chord sounding at tick `t` (the later start wins where chords overlap); nullptr = none.
const HarmonyChord* chordAt(const Harmony& h, Tick t);
// The chord track as non-overlapping spans in time order (overlaps resolved as chordAt does).
struct Span {
  Tick start = 0, end = 0;
  const HarmonyChord* chord = nullptr;
};
std::vector<Span> resolvedChords(const Harmony& h);
// The key change in effect at `t` (nullptr = none before it).
const HarmonyKey* keyAt(const Harmony& h, Tick t);
// The key's name ("A minor", "C major", "D Dorian"; uses the scale list's names).
std::string keyName(const HarmonyKey& k, bool flat = false);

// ---- editing (pure; ids from the song; the caller makes them one undo step: Document::editHarmony) ----
// Places a chord from `start` for `length`; chords it covers are trimmed or removed (a chord it lands
// inside is split around it). Returns the new chord's id.
ObjectId placeChord(Harmony& h, Song& idSource, Tick start, Tick length, const harmony::ChordSpell& spell);
bool removeChord(Harmony& h, ObjectId id);
// Changes one chord's spelling in place (start and length kept).
bool setChordSpell(Harmony& h, ObjectId id, const harmony::ChordSpell& spell);
// Moves / resizes a chord (neighbours trimmed as by placeChord).
bool moveChord(Harmony& h, ObjectId id, Tick start, Tick length);
// Sets the key from `pos` on (replaces a key change at the same position). Returns its id.
ObjectId setKey(Harmony& h, Song& idSource, Tick pos, int root, int scale);
bool removeKey(Harmony& h, ObjectId id);
// Types a progression into the lane: chords separated by spaces, commas, dashes or bars, each
// `each` ticks long from `start` ("C Am F G", "Dm7 | G7 | Cmaj7"). "-" / "%" repeat the previous chord.
// False (nothing changed) when a word is not a chord; `bad` receives it.
bool typeChords(Harmony& h, Song& idSource, Tick start, Tick each, const std::string& text, std::string* bad = nullptr);

// ---- K-477 H2: notes against the chord ----
// The role of `pitch` in the chord: "root", "3rd", "5th", "flat 5th", "7th", "9th", "sharp 11th", ...,
// "bass" for a slash bass that is not a chord tone; "" when the pitch is not in the chord.
std::string toneRole(const harmony::ChordSpell& c, int pitch);
// The chord voiced from a clicked key: its lowest note is the chord's bass (the slash bass, else the
// root) at or below `pitch`, then each tone above it once, ascending (MIDI range kept).
std::vector<int> voiceFrom(const harmony::ChordSpell& c, int pitch);

// Sorts, drops invalid items (no id, length <= 0, duplicate ids), clamps fields. Load and every edit.
void normalize(Harmony& h);
// Highest id used (for Song::nextId after a load).
ObjectId maxId(const Harmony& h);

// ---- the project file ----
// Null Json when the harmony is empty (the key is then not written at all).
Json toJson(const Harmony& h);
// Reads a "harmony" object of any version (unknown fields and newer versions' extra items are skipped).
void fromJson(const Json& j, Harmony& out);

// ---- MIDI (lead-sheet export) ----
// The chord track as a MIDI file: one track "Chords" (each chord voiced closely from `octave`, its
// bass an octave below), the chord symbols as marker events, key changes as markers ("Key: A minor"),
// with the song's tempo map and meter. Empty tracks when the song has no chord.
struct MidiOptions {
  int octave = 4;  // chord roots in octave 4 (C4 = 60)
  int velocity = 90;
  bool bass = true;
  bool symbols = true;
  bool keys = true;
};
MidiFileData chordTrackMidi(const Song& song, const MidiOptions& o = {});

// ---- the chord tool's progressions (core/ChordTools.h) ----
// Spelling of a chord-tool chord (root, quality, slash bass); flats when the key `key`/`scale` is
// written with flats.
harmony::ChordSpell spellOf(const chord::Chord& c, int key = 0, int scale = 1);
// The chord-tool chord nearest to a spelling (same pitch classes when the tool has that quality).
chord::Chord chordOf(const harmony::ChordSpell& s);
// True when the key is written with flats (F, Bb, Eb ... major; D, G, C ... minor).
bool keyUsesFlats(int key, int scale);
// Writes a progression into the lane from `start` (what was there is replaced). Returns the chords' ids.
// `notBefore`: what lies before it is cut off (a pattern whose clip starts inside it).
std::vector<ObjectId> placeProgression(Harmony& h, Song& idSource, const chord::ChordProgression& p, Tick start, Tick notBefore = 0);
// The lane's chords sounding in [from, to) as a progression in `key`/`scale` (lengths kept; a gap
// becomes part of the chord before it).
chord::ChordProgression progressionOf(const Harmony& h, Tick from, Tick to, int key, int scale);

}  // namespace harmony
}  // namespace gl
