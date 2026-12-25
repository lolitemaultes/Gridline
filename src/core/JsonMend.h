// Gridline: K-781, reading files an earlier Gridline (up to 0.7.9) damaged itself.
//
// jsonStringify once wrote the names of fields as they were, without escaping them (texts were always escaped). A name
// that is a file's path (what Track Receipt knows about a file in a project; the Browser's index) with a quote mark or
// a backslash in it made the whole file unreadable. Everything is still in such a file: only its names want escaping.
#pragma once
#include <string>
#include "Json.h"

namespace gl {

// `text` as jsonStringify would write it now: the names escaped, every other byte as it was. false (`out` empty) when
// anything else is wrong: every line has to be one the old writer could have written, with one way only to read it.
bool jsonMendNames(const std::string& text, std::string& out);

// jsonParse, and only when that refuses the text, once more with its names mended. `mended` (may be null): the text that
// was read when it is not `src`, else empty. Refused both ways: false, and errPos is where jsonParse gave up on `src`.
// Never writes a file; a mended one leaves a line in the log (`what`: "project").
bool jsonParseOrMend(const std::string& src, Json& out, const char* what, size_t* errPos = nullptr, std::string* mended = nullptr);

// How often mending was tried since the start (tests: a text jsonParse reads never comes here).
long jsonMendTries();

}  // namespace gl
