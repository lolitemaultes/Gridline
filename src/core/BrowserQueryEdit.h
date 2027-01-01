// Gridline — K-478 L3: the browser's search text, edited one key at a time. The filter chips write the
// search syntax (core/BrowserIndex.h parseQuery) and read it back, so the search field stays the single
// source of truth: typing "key:am" lights the Key chip, clearing the chip removes the token.
#pragma once
#include <string>
#include <vector>

namespace gl::browserq {

// The query's tokens as typed (space separated; a double-quoted part keeps its spaces and its quotes).
std::vector<std::string> tokens(const std::string& q);

// The canonical key of a token ("bpm" for bpm:/tempo:, "len" for len:/length:/dur:, ...), lower case;
// empty when the token has no key.
std::string keyOf(const std::string& token);

// The value of the first token whose key is `key` (any of its spellings); empty when there is none.
std::string value(const std::string& q, const std::string& key);

// `q` with `key` set to `v`: the first token of that key becomes "key:v" in its place (added at the end
// when there is none) and any other token of that key goes; an empty `v` removes them all. The other
// tokens keep their text and order; spaces are normalised to one.
std::string set(const std::string& q, const std::string& key, const std::string& v);

// Comma lists (sound:kick,snare; shot:oneshot,loop): whether `item` is in the value, and the value with
// `item` added or taken away.
bool listHas(const std::string& v, const std::string& item);
std::string listToggle(const std::string& v, const std::string& item);

}  // namespace gl::browserq
