// Gridline - K-603: see SingSong.h.
#include "SingSong.h"
#include <algorithm>

namespace gl::singing {

std::vector<std::shared_ptr<const SungNote>> songOf(const Song& song, const Pattern& p, const Channel& c) {
  std::vector<std::shared_ptr<const SungNote>> out;
  const auto it = p.notes.find(c.id);
  if (it == p.notes.end()) return out;
  const std::vector<Note>& notes = it->second;
  // A hibernating channel plays as an empty sampler (freeze::playView), but a note of it can wait for the instrument to load
  // and is given to that one: it takes its word along. Any other instrument leaves the word alone.
  const bool waits = c.hibernate && c.plugin.type == "gl.sampler" && std::any_of(notes.begin(), notes.end(), [](const Note& n) { return !n.word.empty(); });
  if (c.plugin.type != kVoiceType && !waits) return out;
  out.resize(notes.size());
  std::vector<size_t> order;
  for (size_t i = 0; i < notes.size(); ++i)
    if (!notes[i].muted && !notes[i].slide) order.push_back(i);
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return notes[a].start != notes[b].start ? notes[a].start < notes[b].start : notes[a].pitch > notes[b].pitch;
  });
  // Notes that start together sing one syllable, the highest one's that has one: the words go from one start to the next.
  std::vector<NoteWord> words;
  std::vector<size_t> first;  // into `order`
  for (size_t k = 0; k < order.size(); ++k) {
    const Note& n = notes[order[k]];
    if (k == 0 || n.start != notes[order[k - 1]].start) words.push_back(n.word), first.push_back(k);
    else if (words.back().empty()) words.back() = n.word;
  }
  const std::vector<Sung> sung = pronounce(words, song.ownWords);
  for (size_t w = 0; w < words.size(); ++w) {
    const auto same = std::make_shared<const SungNote>(prepared(sung[w]));
    for (size_t k = first[w]; k < (w + 1 < first.size() ? first[w + 1] : order.size()); ++k) {
      const NoteWord& own = notes[order[k]].word;
      out[order[k]] = own.empty() || own == words[w] ? same : std::make_shared<const SungNote>(prepared(pronounce({own}, song.ownWords)[0]));
    }
  }
  return out;
}

}  // namespace gl::singing
