// Gridline - K-487: the word lists of the Speech tests (tests/fixtures/k487_*.tsv) and how far a way of saying them is off.
#pragma once
#include <algorithm>
#include <cctype>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace k487 {

inline std::vector<std::string> split(const std::string& s, char by) {
  std::vector<std::string> o;
  std::stringstream ss(s);
  std::string x;
  while (std::getline(ss, x, by))
    if (!x.empty()) o.push_back(x);
  return o;
}
inline size_t distance(const std::vector<std::string>& a, const std::vector<std::string>& b) {
  std::vector<size_t> d(b.size() + 1);
  for (size_t j = 0; j <= b.size(); ++j) d[j] = j;
  for (size_t i = 1; i <= a.size(); ++i) {
    size_t diag = d[0];
    d[0] = i;
    for (size_t j = 1; j <= b.size(); ++j) {
      const size_t up = d[j];
      d[j] = std::min({d[j] + 1, d[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0u : 1u)});
      diag = up;
    }
  }
  return d[b.size()];
}

struct Score {
  size_t words = 0, right = 0;
  double wrong = 100;  // % of the sounds
};
// `say`: the sounds of a word. The best of a word's ways counts.
inline Score score(const char* file, const std::function<std::vector<std::string>(const std::string&)>& say) {
  std::ifstream f(file);
  std::string line;
  Score s;
  size_t sounds = 0, wrong = 0;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#') continue;
    const auto cols = split(line, '\t');
    if (cols.size() != 2) continue;
    const std::vector<std::string> got = say(cols[0]);
    size_t best = 99, len = 0;
    for (const std::string& way : split(cols[1], '/')) {
      const auto want = split(way, ' ');
      if (const size_t d = distance(want, got); d < best) best = d, len = want.size();
    }
    ++s.words, s.right += best == 0, sounds += len, wrong += best;
  }
  if (sounds) s.wrong = 100.0 * static_cast<double>(wrong) / static_cast<double>(sounds);
  return s;
}

}  // namespace k487
