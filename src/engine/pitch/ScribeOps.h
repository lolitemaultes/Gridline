// Gridline - Scribe edit ops (K-84 phase 6): what the note editor, the MCP tools and the Lua API do to
// a Scribe model (ScribeModel.h), one function per gesture of MODEL.md section 4.
//
// Every op is pure (model in, model out), works on note ids (never indices: a collaborator's edit may
// reorder the notes between two frames) and writes only the fields its gesture owns, so two people
// editing different notes, or different fields of one note, merge field by field in a collaborative
// project. Locked notes are never changed. The caller wraps one op in one undo step (drags pass
// link::ops::mergeKey so the whole drag folds into one step). Plain C++; never on the audio thread.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "ScribeModel.h"

namespace gl::pitch::scribe::edit {

// Shortest note a split or a stretch leaves (seconds).
inline constexpr double kMinNoteSeconds = 0.020;

// ---- snapping ----
enum class Snap : int { Off = 0, Scale, Semitone, Chord, Count };
const char* snapName(Snap s);  // "off", "scale", "semitone", "chord"
bool parseSnap(const std::string& s, Snap& out);
// The pitch classes of the chord sounding at a note (12 flags; all false = no chord there).
using ChordAt = std::function<std::array<bool, 12>(const NoteEdit&)>;
// `midi` snapped: Off and a Chord snap with no chord at the note keep it (a Chord snap without a chord
// falls back to the scale); Scale to the model's scale; Semitone to the nearest semitone of the
// reference tuning; Chord to the nearest tone of the chord sounding at the note.
double snapPitch(const Model& m, const NoteEdit& n, double midi, Snap s, const ChordAt& chordAt = {});

// ---- pitch ----
// Sets the target centre of the notes `ids` to `p` (each), clamped 0..127.
int setPitch(Model& m, const std::vector<std::string>& ids, double p);
// Moves each note of `ids` from `from[i]` (its pitch when the drag began; empty: its pitch now) by
// `semis`, then snaps it. With `relative`, a Semitone snap moves in whole semitones from where the
// note was (its own cents kept: a note sung 13 ct sharp stays 13 ct sharp of its new semitone);
// Scale and Chord snaps always land exactly. Returns the notes changed.
int dragPitch(Model& m, const std::vector<std::string>& ids, const std::vector<float>& from, double semis, Snap s, const ChordAt& chordAt = {}, bool relative = false);
// Puts each note's centre exactly on the snap target (Off and Semitone: the nearest semitone of the
// reference tuning; Scale; Chord). The double-click of the editor. Returns the notes changed.
int centre(Model& m, const std::vector<std::string>& ids, Snap s, const ChordAt& chordAt = {});
// "Correct to scale": each note's centre moves `amount` (0..1) of the way from its pitch to the
// nearest scale (or chord) pitch; at 1 it lands exactly. Off / Semitone snaps use the semitone grid.
int correctToScale(Model& m, const std::vector<std::string>& ids, double amount, Snap s = Snap::Scale, const ChordAt& chordAt = {});
// The Correct panel's pitch page: centres move `centre` (0..1) of the way to their snap target,
// `drift` (0..1) of each note's slow wander around its centre is taken out (the drift keep becomes at
// most 1 - drift; the vibrato is left alone), and with `skipEdited` notes already changed by hand
// (see handEdited) are left as they are. Deleted and noise notes are skipped. Returns the notes changed.
struct CorrectOpts {
  double centre = 1, drift = 0;
  Snap snap = Snap::Scale;
  bool skipEdited = false;
};
int correct(Model& m, const std::vector<std::string>& ids, const CorrectOpts& o, const ChordAt& chordAt = {});
// True when a note's pitch, drift, vibrato, timing or curve differs from what was detected.
bool handEdited(const NoteEdit& n);

// ---- per-note controls ----
enum class Field : int { Drift = 0, Vibrato, GlideIn, GlideOut, Level, Formant, VibRate, Tremolo, FadeIn, FadeOut, Consonants, Breath, Count };
const char* fieldKey(Field f);    // the model's short key: "dr", "vb", "gi", "go", "gn", "f", "vr", "tr", "fi", "fo", "cs", "br"
const char* fieldName(Field f);   // "drift", "vibrato", "transition_in", ..., "consonants", "breath" (MCP / Lua names)
bool parseField(const std::string& name, Field& out);  // a name or a short key
float fieldDefault(Field f);
void fieldRange(Field f, float& lo, float& hi);
float fieldValue(const NoteEdit& n, Field f);
// Sets one field of the notes `ids` (clamped to its range). Returns the notes changed.
int setField(Model& m, const std::vector<std::string>& ids, Field f, float v);

// ---- timing ----
// Moves the notes `ids` in time by `samples` (both output edges), never past an unselected neighbour
// nor the start or end of the take. Returns the distance moved (samples; 0 when blocked).
int64_t moveTime(Model& m, const std::vector<std::string>& ids, int64_t samples);
// Moves one edge of a note (0 start, 1 end) by `samples`: the note is stretched or squeezed (output
// length kept between a quarter and four times its sung length, at least kMinNoteSeconds), never
// past a neighbour. Returns the distance moved.
int64_t stretch(Model& m, const std::string& id, int edge, int64_t samples);

// Quantize: each note's output start moves `strength` (0..1) of the way to `grid(start)` (the nearest
// grid point, source samples). A note whose end touched the next note keeps touching it with
// `keepJoined` (its end follows that note's new start), otherwise it keeps its length. Never past a
// locked or unselected neighbour, the take's edges, the stretch limits (a quarter to four times the
// sung length) or the 4 s offset limit. Returns the notes changed.
int quantize(Model& m, const std::vector<std::string>& ids, const std::function<double(double)>& grid, double strength, bool keepJoined);
// Moves the border between two touching notes `a` and `b` (a.t1 == b.t0) to source sample `at`
// (each keeps at least kMinNoteSeconds); drawn offsets follow their time. False when not touching,
// locked or out of range.
bool moveBorder(Model& m, const std::string& a, const std::string& b, int64_t at);
// The transition between `a` and the next note `b`: both sides set to `seconds` (0 = automatic).
int setTransition(Model& m, const std::string& a, const std::string& b, float seconds);

// ---- level ----
// Evens out loudness: each note's level (its measured level `levelOf(note)` plus its own gain) moves
// `amount` (0..1) of the way to the mean of the notes. Returns the notes changed.
int evenLevels(Model& m, const std::vector<std::string>& ids, double amount, const std::function<double(const NoteEdit&)>& levelOf);
// A note's measured level (dB, power mean of the analysis' frame levels over its source span; -120
// when the span has no frames).
double noteLevelDb(const MelodicAnalysis& a, const NoteEdit& n);

// ---- humanize ----
// Small random offsets for a more natural (or doubled) take: centre up to +-`cents`, timing up to
// +-`ms` (whole note moved, never past a neighbour). Deterministic per note id and `seed`, so every
// peer computes the same edit. Returns the notes changed.
int humanize(Model& m, const std::vector<std::string>& ids, double cents, double ms, uint64_t seed);

// ---- segmentation ----
// A new id for a note made by `site` (MODEL.md 3.1: "<site base36>.<counter base36>", the counter one
// past the highest this site used in the model).
std::string mintId(const Model& m, uint64_t site);
// Splits note `id` at source sample `at` (MODEL.md section 4): the note keeps [t0, at) with its end
// offset interpolated, a new note `newId` takes [at, t1) with every other field copied. False (no
// change) when the note is locked, a part would be under kMinNoteSeconds, or the model is full.
bool split(Model& m, const std::string& id, int64_t at, const std::string& newId);
// Joins note `a` with the next note `b` (b must follow a with no note between): a takes b's end and
// end offset, its detected centre becomes the length-weighted mean, a's edit fields win; b goes.
bool join(Model& m, const std::string& a, const std::string& b);
// The note after `id` in time (empty: none).
std::string nextNote(const Model& m, const std::string& id);

// ---- delete and restore ----
// "Delete" silences (on = 0; the note stays for good, so undo, merges and "Show deleted" are trivial);
// "Restore" sets on = 1. Returns the notes changed.
int setOn(Model& m, const std::vector<std::string>& ids, bool on);

// ---- reset ----
// Every edit field of the notes back to its default (p = orig, offsets 0, curve gone). on / noise kept.
int reset(Model& m, const std::vector<std::string>& ids);
// Back to the detected values for one aspect: Pitch (centre, drift, vibrato, transitions, drawn
// curve), Timing (offsets), Level (gain, fades, tremolo, consonants, breath), Formant; All = reset.
enum class Aspect : int { Pitch = 0, Timing, Level, Formant, All, Count };
const char* aspectName(Aspect a);  // "pitch", "timing", "level", "formant", "all"
bool parseAspect(const std::string& s, Aspect& out);
int resetAspect(Model& m, const std::vector<std::string>& ids, Aspect a);

// ---- copy and paste edits ----
// The shaping of a note (drift, vibrato and its shape, synthetic vibrato, tremolo, formant, level,
// fades, transitions, consonants, breath), never its pitch or time, to paste onto other notes.
struct EditSet {
  float drift = 1, vib = 1, vibStart = 1, vibEnd = 1, vibRate = 0, vibDepth = 0, vibOnset = 0, trem = 0, formant = 0, gainDb = 0;
  float fadeIn = 0, fadeOut = 0, glideIn = 0, glideOut = 0, consDb = 0, breathDb = 0;
};
EditSet copyEdits(const NoteEdit& n);
int pasteEdits(Model& m, const std::vector<std::string>& ids, const EditSet& e);
Json editSetToJson(const EditSet& e);
bool editSetFromJson(const Json& j, EditSet& e);

// ---- selection helpers ----
// The notes at the same semitone as `id` (its target centre rounded), every note after / before it
// in time, and the notes whose centre is more than `cents` off the snap target. Deleted notes skipped.
std::vector<std::string> samePitch(const Model& m, const std::string& id);
std::vector<std::string> notesAfter(const Model& m, const std::string& id);
std::vector<std::string> notesBefore(const Model& m, const std::string& id);
std::vector<std::string> offPitch(const Model& m, double cents, Snap s, const ChordAt& chordAt = {});

// ---- consonants and breaths ----
// The note a consonant or breath span belongs to (the note it leads into; a span nearer the end of
// the note before it is that note's final consonant); empty when none. As the renderer reads it.
std::string spanOwner(const Model& m, const ConsonantSpan& cs);

// ---- tuning ----
// (The singer's own A4: singerA4() in ScribeModel.h; a fresh model starts on it.)
// Sets the reference A4 (Hz, 400..480) every snap uses. Returns true when it changed.
bool setReference(Model& m, double hz);

// ---- scale ----
// The scale every snap uses: root pitch class and a 12-bit mask (bit 0 = the root); minor marks the
// minor family for the key name.
void setScale(Model& m, int key, bool minor, uint16_t mask);
// The masks of the scales the editor offers (major, natural minor, ...): name, mask, minor.
struct ScaleDef {
  const char* name;
  uint16_t mask;
  bool minor;
};
const std::vector<ScaleDef>& scales();
int scaleIndex(uint16_t mask);  // -1: custom

// ---- reading ----
// The notes of `ids` that exist (in model order); all notes when ids is empty.
std::vector<std::string> existing(const Model& m, const std::vector<std::string>& ids);
// The note under source sample `s` (the one whose output span holds it; empty: none). Deleted notes
// count only when `withDeleted`.
std::string noteAtSource(const Model& m, double s, bool withDeleted);
// Output span of a note in source samples (its edges with their offsets).
inline double outStart(const NoteEdit& n) { return static_cast<double>(n.t0 + n.o0); }
inline double outEnd(const NoteEdit& n) { return static_cast<double>(n.t1 + n.o1); }
// Name of a MIDI pitch with its cents from the semitone: "E4 -14 ct".
std::string pitchName(double midi, bool cents = true);

}  // namespace gl::pitch::scribe::edit
