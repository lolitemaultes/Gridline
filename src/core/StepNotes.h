// Gridline — K-22: channel rack steps in the piano roll.
//
// A pattern keeps a channel's rack steps (Pattern::steps / stepProps) apart from its piano roll
// notes. The piano roll shows both: the steps as step notes (Note::step, one step long, every
// step parameter carried over). Viewing changes nothing. The first edit made in the piano roll
// moves the channel's steps into its notes, in the same undo step as the edit, and the rack then
// shows the channel's note preview. Step notes play exactly as the steps did (engine/Program.cpp).
#pragma once
#include <cstddef>
#include <set>
#include <string>
#include <vector>
#include "Document.h"
#include "NoteTools.h"

namespace gl::stepnotes {

// The channel's steps that play (inside the pattern's length) as step notes.
std::vector<Note> fromSteps(const Song& s, const Pattern& p, ObjectId channel);
// True when the channel has a step that plays.
bool hasSteps(const Song& s, const Pattern& p, ObjectId channel);
// What the piano roll shows and edits for the channel: its notes and its step notes, sorted as
// Document::setNotes sorts them (at one start and pitch a step comes first, as it plays first).
//
// K-560: a selection of the piano roll (App::piano.selected) holds places in this list, never in
// Pattern::notes (the two differ as soon as the channel has steps). Whatever reads or sets that selection
// goes through view(), place() and places().
std::vector<Note> view(const Song& s, const Pattern& p, ObjectId channel);
std::vector<Note> view(const Song& s, ObjectId pattern, ObjectId channel);  // empty when the pattern is gone
// The same note as the selection means it: its start, pitch and length.
bool sameNote(const Note& a, const Note& b);
// The place of a note in the list, by its start, pitch and length (npos: not there).
inline constexpr size_t npos = static_cast<size_t>(-1);
size_t place(const std::vector<Note>& list, const Note& n);
// The places of `wanted` in the list, each note found once.
std::set<size_t> places(const std::vector<Note>& list, const std::vector<Note>& wanted);
// The places of the notes that `pick(note)` takes.
template <typename Pick>
std::set<size_t> placesWhere(const std::vector<Note>& list, Pick pick) {
  std::set<size_t> out;
  for (size_t i = 0; i < list.size(); ++i)
    if (pick(list[i])) out.insert(i);
  return out;
}
// Moves the channel's steps into its notes in a song being edited, so Pattern::notes is the list itself.
void bake(Song& s, ObjectId pattern, ObjectId channel);
// Writes the piano roll's list for the channel. While the channel still has steps and `notes`
// differs from view(), one edit writes the notes and removes the steps (one undo step; `mergeKey`
// folds a drag's frames into it, as Document::setNotes does). An unchanged list writes nothing.
bool write(Document& d, ObjectId pattern, ObjectId channel, std::vector<Note> notes, const std::string& label,
           uint64_t mergeKey = 0);
// How many times write() or restore() ran: a list that changed without them was changed from elsewhere (the
// rack, a collaborator, a script), so a selection has to follow its notes to their new places (UI thread).
uint64_t edits();
// True when the note plays as a rack step in pattern `p` (a step note one step long).
bool playsAsStep(const Song& s, const Pattern& p, const Note& n);

// A channel's content in a pattern, for tools that cancel back to where they started.
struct Snapshot {
  ObjectId pattern = kNoId, channel = kNoId;
  std::vector<Note> notes;
  tools::StepRow row;
  tools::StepPropRow props;
  bool hadRow = false, hadProps = false;
};
Snapshot capture(const Song& s, ObjectId pattern, ObjectId channel);
// Puts the snapshot's notes and steps back (one edit, merged under `mergeKey`).
bool restore(Document& d, const Snapshot& snap, const std::string& label, uint64_t mergeKey = 0);

}  // namespace gl::stepnotes
