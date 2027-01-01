// Gridline - 0.8.0: what a song uses that 0.7.9 and older do not know. They drop such a part without a word (and lose it on
// their next save), so a song with one is saved in a project format they refuse by name (projectSchemaFor, core/Project.h).
// Only parts that change the sound or are the user's own work count; what nobody would miss does not (record setups, a
// marker's length and number, record groups).
#pragma once
#include "Song.h"

namespace gl {

// Format 11 is needed (0.7.9 reads up to 10).
bool needsFormat11(const Song& s);

}  // namespace gl
