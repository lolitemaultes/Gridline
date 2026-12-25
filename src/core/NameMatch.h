// Gridline - K-645: finding things by name, as someone types it: every word typed is in the name, in any
// order, whatever the letter case and accents ("snare" finds "Snäre 2"; a name a Mac wrote with separate
// accent marks is the same name). Tested in tests/test_clip_sources.cpp.
#pragma once
#include <string>

namespace gl::namematch {

// Small letters without accents: Latin, Greek and Cyrillic letters; everything else stays as it is.
std::string fold(const std::string& utf8);

// True when every word of `query` is in `name`; a query of spaces only is in every name.
bool hasWords(const std::string& name, const std::string& query);

}  // namespace gl::namematch
