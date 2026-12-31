// Gridline - Scribe edits as commands (K-84 phase 6): what the MCP tool "scribe_notes" and the Lua
// module project.scribe do to a linked audio clip's notes or a gl.scribe channel's notes, through the
// edit ops of ScribeOps.h, each call one undo step on the Document (so it syncs in a collaborative
// project like any edit made in the note canvas).
//
// Arguments (a JSON object):
//   clip     the audio clip's id (its notes linked with "Edit notes")      | one of the two
//   channel  the channel rack number of a Scribe instrument (1 = first)    |
//   op       list | set_pitch | move_pitch | centre | correct | quantize | even_levels | humanize | set | transition |
//            border | split | join | copy_edits | delete | restore | reset | set_scale | set_reference
//            K-470 K6: analyse (mode melody | chords: the sound read again in that mode; its notes go, one undo step) |
//            update_engine (the first call starts "Update the note engine", later calls say how far it is, the call that
//            finds it done applies it, one undo step) | status (read only: phase, percent, mode, versions, chords hint)
//   notes    note numbers (1 = first, in time order) or note ids; empty or missing = every note
//            (split, join, transition and border take the first one)
//   value    set_pitch: MIDI pitch; set: the field's value
//   semitones  move_pitch: how far (snapped when snap is given)
//   snap     off | scale | semitone | chord (move_pitch, centre, correct; correct defaults to scale,
//            centre to semitone)
//   amount   correct: how far centres move, 0..1 (default 1); even_levels: 0..1 (default 0.5)
//   drift    correct: how much of each note's slow wander is taken out, 0..1 (default 0)
//   skip_edited  correct: leave notes already changed by hand (default false)
//   grid     quantize (clips): bar | beat | 1/8 | 1/16 | 1/8t | 1/16t (default 1/8)
//   strength quantize: 0..1 (default 1);  keep_joined: quantize, notes that touched keep touching (default true)
//   cents, ms, seed  humanize: the most a centre and a note's time move (default 10, 10), the random seed
//   seconds  transition: the glide between the note and the next one (0 = automatic)
//   time     border: where the border with the next (touching) note goes, seconds of the source
//   from     copy_edits: the note whose shaping (drift, vibrato, level, formant, fades, transitions,
//            consonants, breath) is copied onto the notes
//   aspect   reset: pitch | timing | level | formant | all (default all)
//   hz       set_reference: the A4 every snap uses, 400..480
//   field    set: drift | vibrato | transition_in | transition_out | level | formant | vibrato_rate | tremolo | fade_in |
//            fade_out | consonants | breath
//   at       split: where, 0..1 of the note (default 0.5)
//   key      set_scale: 0..11 or a note name ("C", "F#", "Bb")
//   scale    set_scale: major | minor | harmonic minor | melodic minor | dorian | phrygian | lydian | mixolydian |
//            major pentatonic | minor pentatonic | blues | chromatic
// The result (data) lists the notes after the call: number, id, on, pitch, orig, start / end seconds
// (of the source audio), drift, vibrato, level, formant (K-470 K6, when the analysis is held: confidence, doubt, and in
// chords and parts voice and doubled); the key and scale; mode (melody | chords), analyser, renderer, engine_outdated.
#pragma once
#include <string>
#include "../../core/Json.h"

namespace gl {
class Document;
}

namespace gl::pitch::scribe::cmd {

struct Result {
  bool ok = false;
  std::string error;
  Json data;
  std::string summary;
};
Result run(Document& d, const Json& args);

}  // namespace gl::pitch::scribe::cmd
