#include "ScoreWords.h"
#include <algorithm>
#include <map>
#include "SingWords.h"

namespace gl::notation {

std::vector<WordPlace> wordPlaces(const Page& page, size_t first, size_t count, const std::vector<Note>& notes, size_t offset) {
  std::map<Tick, WordPlace> at;
  std::map<size_t, size_t> staff;  // of each note that has its place
  for (size_t st = first; st < first + count && st < page.staves.size(); ++st)
    for (const PageBar& bar : page.staves[st].bars)
      for (const PageEvent& e : bar.events)
        for (const PageHead& h : e.heads) {
          const size_t i = h.note - offset;
          if (h.note < offset || i >= notes.size() || h.tieFrom || notes[i].slide || staff.count(i)) continue;
          WordPlace& p = at[e.start];
          p.at = e.start, p.staves |= 1u << (st - first);
          p.notes.push_back(i);
          staff[i] = st - first;
        }
  std::vector<WordPlace> out;
  for (auto& [t, p] : at) {
    std::stable_sort(p.notes.begin(), p.notes.end(), [&](size_t a, size_t b) { return notes[a].pitch > notes[b].pitch; });
    for (size_t i : p.notes) p.on.push_back(staff[i]);
    p.muted = std::all_of(p.notes.begin(), p.notes.end(), [&](size_t i) { return notes[i].muted; });
    for (size_t i : p.notes)
      if (p.word.text.empty()) p.word = notes[i].word;
    out.push_back(std::move(p));
  }
  return out;
}

int wordPlaceNext(const std::vector<WordPlace>& places, Tick at, size_t staff, int by) {
  int found = -1;
  for (size_t i = 0; i < places.size(); ++i) {
    if (!(places[i].staves >> staff & 1u)) continue;
    if (by > 0 && places[i].at > at) return static_cast<int>(i);
    if (by < 0 && places[i].at < at) found = static_cast<int>(i);
  }
  return found;
}

std::vector<WordMark> wordMarks(const std::vector<WordPlace>& places) {
  std::vector<WordMark> out;
  for (size_t i = 0; i < places.size(); ++i) {
    const NoteWord& w = places[i].word;
    if (w.text.empty() || places[i].holds()) continue;
    WordMark m;
    m.place = i, m.text = w.text;
    if (w.goesOn) {
      m.after = WordMark::After::Hyphen;
      for (size_t k = i + 1; k < places.size() && m.to < 0; ++k)
        if (!places[k].word.text.empty() && !places[k].holds()) m.to = static_cast<int>(k);
    } else {
      size_t k = i;
      while (k + 1 < places.size() && places[k + 1].holds()) ++k;
      if (k > i) m.after = WordMark::After::Line, m.to = static_cast<int>(k);
    }
    out.push_back(std::move(m));
  }
  return out;
}

void setWord(std::vector<Note>& notes, const WordPlace& place, const std::string& text, bool goesOn) {
  for (size_t i : place.notes)
    if (i < notes.size()) {
      singing::setText(notes[i].word, text);
      notes[i].word.goesOn = goesOn && !notes[i].word.text.empty() && notes[i].word.text != singing::kHold;
    }
}

}  // namespace gl::notation
