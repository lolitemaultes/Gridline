// Gridline — K-358 R3: record setups ("recsets", apart from K-524's record setup questions): a named snapshot of how
// the mixer's tracks record (Song::recordSetups), recalled in one undo step. Saved in the project; per computer in a
// collaboration (collab/LocalState), since the arms and inputs it holds are each person's own.
#pragma once
#include <string>
#include <vector>
#include "Song.h"

namespace gl {
class Document;

namespace recsets {

// The setup of the song as it is now: every track (not the master) that is armed or has an input.
RecSet capture(const Song& s, const std::string& name);
// A free name: "Setup 1", "Setup 2", ...
std::string newName(const Song& s);
// Saves the current setup under `name` (an existing setup of that name is replaced). One undo step. Returns its index.
int save(Document& d, const std::string& name);
bool rename(Document& d, int index, const std::string& name);
bool remove(Document& d, int index);

// Recall: the setup's tracks take its arm, input, monitoring, record point, trim and polarity; tracks not in it are
// disarmed. A record-safe track is never armed and a track that no longer exists is skipped (both listed). One undo
// step ("recall record setup").
struct RecallResult {
  bool found = false;
  bool changed = false;
  std::vector<ObjectId> skippedSafe;  // record safe: left off
  int missing = 0;                    // tracks of the setup no longer in the mixer
};
RecallResult recall(Document& d, int index);

}  // namespace recsets
}  // namespace gl
