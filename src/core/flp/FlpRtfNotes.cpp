// Gridline — c080: FL note pages (RTF) imported as note text with their formatting kept.
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

#include "../NoteText.h"
#include "FlpFx2.h"

namespace gl::flp::fx2 {

namespace {

namespace nt = gl::notetext;

void putUtf8(std::string& s, uint32_t cp) {
  if (cp < 0x80) {
    s += static_cast<char>(cp);
  } else if (cp < 0x800) {
    s += static_cast<char>(0xC0 | (cp >> 6));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    s += static_cast<char>(0xE0 | (cp >> 12));
    s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    s += static_cast<char>(0xF0 | (cp >> 18));
    s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

struct GroupState {
  bool skip = false;
  uint8_t marks = 0;
  nt::Hl hl = nt::Hl::None;
};

}  // namespace

std::string rtfToNoteText(const std::string& rtf) {
  if (rtf.rfind("{\\rtf", 0) != 0) return rtf;
  std::vector<nt::RLine> lines(1);
  std::vector<GroupState> st{GroupState{}};
  bool formatted = false;
  auto put = [&](uint32_t cp) {
    if (st.back().skip) return;
    nt::RCell c;
    putUtf8(c.text, cp);
    c.marks = st.back().marks;
    c.hl = st.back().hl;
    if (c.hl != nt::Hl::None) c.marks |= nt::kHighlight;
    if (c.marks || c.hl != nt::Hl::None) formatted = true;
    lines.back().cells.push_back(std::move(c));
  };
  auto mark = [&](uint8_t m, bool on) { st.back().marks = on ? static_cast<uint8_t>(st.back().marks | m) : static_cast<uint8_t>(st.back().marks & ~m); };
  size_t i = 0;
  const size_t n = rtf.size();
  while (i < n) {
    const char ch = rtf[i];
    if (ch == '{') {
      st.push_back(st.back());
      ++i;
      if (i + 1 < n && rtf[i] == '\\' && rtf[i + 1] == '*') st.back().skip = true;
      continue;
    }
    if (ch == '}') {
      if (st.size() > 1) st.pop_back();
      ++i;
      continue;
    }
    if (ch == '\\') {
      ++i;
      if (i >= n) break;
      const char c2 = rtf[i];
      if (c2 == '\\' || c2 == '{' || c2 == '}') {
        put(static_cast<unsigned char>(c2));
        ++i;
        continue;
      }
      if (c2 == '\'') {  // \'hh (Latin-1)
        if (i + 2 < n && std::isxdigit(static_cast<unsigned char>(rtf[i + 1])) && std::isxdigit(static_cast<unsigned char>(rtf[i + 2])))
          put(static_cast<uint32_t>(std::strtol(rtf.substr(i + 1, 2).c_str(), nullptr, 16)));
        i += 3;
        continue;
      }
      std::string word, num;
      while (i < n && std::isalpha(static_cast<unsigned char>(rtf[i]))) word += rtf[i++];
      if (i < n && (rtf[i] == '-' || std::isdigit(static_cast<unsigned char>(rtf[i])))) {
        num += rtf[i++];
        while (i < n && std::isdigit(static_cast<unsigned char>(rtf[i]))) num += rtf[i++];
      }
      if (i < n && rtf[i] == ' ') ++i;  // delimiter
      const bool on = num.empty() || std::atoi(num.c_str()) != 0;
      if (word == "fonttbl" || word == "colortbl" || word == "stylesheet" || word == "info" || word == "pict") st.back().skip = true;
      else if (st.back().skip) continue;
      else if (word == "par" || word == "line") lines.emplace_back();
      else if (word == "tab") put('\t');
      else if (word == "b") mark(nt::kBold, on);
      else if (word == "i") mark(nt::kItalic, on);
      else if (word == "strike" || word == "striked") mark(nt::kStrike, on);
      else if (word == "highlight") st.back().hl = on ? nt::Hl::Amber : nt::Hl::None;
      else if (word == "plain") st.back().marks = 0, st.back().hl = nt::Hl::None;
      else if (word == "u" && !num.empty()) {
        long cp = std::strtol(num.c_str(), nullptr, 10);
        if (cp < 0) cp += 65536;
        put(static_cast<uint32_t>(cp));
        if (i < n && rtf[i] == '?') ++i;  // ANSI fallback character
      }
      continue;
    }
    if (ch == '\r' || ch == '\n') {
      ++i;
      continue;
    }
    put(static_cast<unsigned char>(ch));
    ++i;
  }
  if (!formatted) return rtfToText(rtf);  // plain pages import exactly as before
  // trailing blanks and empty lines go, as normalizeLines does for plain pages
  for (nt::RLine& l : lines)
    while (!l.cells.empty() && (l.cells.back().text == " " || l.cells.back().text == "\t")) l.cells.pop_back();
  while (lines.size() > 1 && lines.back().cells.empty()) lines.pop_back();
  std::string out;
  for (size_t k = 0; k < lines.size(); ++k) {
    if (k) out += '\n';
    out += nt::serializeLine(lines[k], {});
  }
  return out;
}

}  // namespace gl::flp::fx2
