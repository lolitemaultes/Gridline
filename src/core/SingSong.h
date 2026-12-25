// Gridline - K-603: the words of a pattern's notes made ready for the instrument that sings them (the program build, UI thread).
#pragma once
#include <memory>
#include <vector>
#include "SingVoice.h"
#include "Song.h"

namespace gl::singing {

// One entry for each note of the pattern's channel, in the order of its notes; empty when the channel's instrument does not sing
// (a hibernating channel's may: it is not loaded, so its notes keep the words they have).
std::vector<std::shared_ptr<const SungNote>> songOf(const Song& song, const Pattern& p, const Channel& c);

}  // namespace gl::singing
