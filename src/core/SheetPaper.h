// Gridline — K-560: written music on paper: systems and pages, and everything on them as filled outlines in points from
// the page's top left corner. The PDF file and the window's preview are both painted from it, so they are the same.
#pragma once
#include <string>
#include <vector>
#include "OutlineFont.h"
#include "SheetSong.h"

namespace gl::sheet {

struct Fonts {
  outline::Font music;         // the signs, at their SMuFL code points
  outline::Font regular, bold;
  outline::Font more;          // for letters those lack; may be empty
  bool ok() const { return music && regular && bold; }
};

struct Look {
  float width = 595.28f, height = 841.89f;  // A4
  std::string title, composer, part;  // `part`: whose it is, at the top left
  bool tempo = true, chords = true, words = true, barNumbers = true;
};
constexpr float kLetterWide = 612.0f, kLetterHigh = 792.0f;
constexpr float kMargin = 45.0f;

struct Glyph {
  const outline::Font* font = nullptr;
  int glyph = 0;
  float x = 0, y = 0, size = 0;
  uint32_t code = 0;  // the letter it is
};
struct Shape {
  outline::Path path;
};
// What was written where, for the tests and for a reader of the window.
struct Text {
  enum class Kind : uint8_t { Title, Composer, Part, Tempo, Chord, Word, Hyphen, BarNumber, Name, Tuplet, Octave, PageNumber } kind = Kind::Title;
  std::string text;
  float x = 0, y = 0, size = 0, width = 0;  // y: its baseline
};
struct HeadAt {
  size_t note = 0;  // the sheet's number of it
  Tick start = 0;
  float x = 0, y = 0;
};
struct System {
  size_t firstBar = 0, endBar = 0;
  float top = 0, bottom = 0;  // how far it reaches
  std::vector<float> staves;  // each one's top line
};
struct PaperPage {
  std::vector<Glyph> glyphs;
  std::vector<Shape> shapes;
  std::vector<Text> texts;
  std::vector<HeadAt> heads;
  std::vector<System> systems;
};
struct Paper {
  float width = 0, height = 0;
  float space = 0;  // a staff space, in points
  std::vector<PaperPage> pages;
  const outline::Font* music = nullptr;  // `fonts` as they were given
  const outline::Font* regular = nullptr;
  const outline::Font* bold = nullptr;
};

// The sheet keeps its page; its texts and the rooms for new keys and metres are worked out here. `fonts` must outlive the paper.
Paper paper(const Sheet& sheet, const Look& look, const Fonts& fonts);

// The PDF file. The used letters of Gridline's own fonts are in it as parts of their fonts, with the notice of their licence
// (the SIL Open Font License, which allows that); those of `Fonts::more`, a font of this computer, as drawings.
std::string pdf(const Paper& p, const std::string& title);
// A page as a grey picture, `scale` pixels a point: 0 the paper, 255 the ink.
outline::Coverage picture(const Paper& p, size_t page, float scale);

}  // namespace gl::sheet
