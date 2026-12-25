// Gridline - what a project uses that an older Gridline would drop without a word. The file names it ("uses": a key and a
// name to show), only when it is there, so a project without any of it stays the same to the byte. A Gridline that meets a
// key it does not know says on opening which part saving would lose, and Save asks for a new name.
// A part new in a version gets one line in kParts (SongParts.cpp).
#pragma once
#include <string>
#include "Json.h"
#include "Song.h"

namespace gl::songparts {

void write(const Song& s, Json& j);  // "uses", with the unknown parts the song came with (a recovery copy still says them)
void read(const Json& j, Song& s);   // sets Song::unknownParts
std::string names(const Song& s);    // the unknown parts, "Words on notes, Something else"

}  // namespace gl::songparts
