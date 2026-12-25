// Gridline — K-560: sheet music: the song, or one part of it, as pages of written music, saved as a PDF file
// (File > Export > Sheet music). What stands on a page is worked out in core/SheetSong.h and core/SheetPaper.h.
#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace gl {
class App;
}

namespace gl::sheetmusicui {

void open(App& a);
void draw(App& a);
size_t pages();  // those the open window has made

// Where the fonts are: Gridline's own folder of them, and a font of the computer (in memory, or none) for letters those
// lack. They are read when the window opens. Without a folder set, the window reads those in App::assetsDir.
void setFonts(const std::string& folder, const unsigned char* more, size_t moreSize);

// The computer's country ("US"): Letter paper where that is used, else A4, until one is chosen.
void setCountry(const std::string& code);

// Dev commands ("parts score sheet ..."): open, close, part <channel>, written <semitones>, page <n>, title <text>,
// save <file>, state. Returns true if handled.
bool devCommand(App& a, const std::vector<std::string>& args);

}  // namespace gl::sheetmusicui
