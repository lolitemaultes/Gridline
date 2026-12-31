// Gridline - K-861: the help search reads the topics' texts where they lie. It gives the hits, the scores and the order the
// search gave that cut every text into words first; that one stands here as the reference (as it was up to 0.8.0).
//   gridline_tests_k861_help_search
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <new>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "Check.h"
#include "core/GsfHelp.h"
#include "core/I18n.h"

namespace {
std::atomic<long> gAllocs{0};
}
void* operator new(std::size_t n) {
  gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace gl::gsf::help;

namespace reference {
namespace {

// Lower case: ASCII, and the capitals of Latin-1 in UTF-8 (U+00C0..U+00DE but the multiplication sign: C3 80..9E
// become C3 A0..BE), so "Übersicht" and "übersicht" are one word.
std::string lower(std::string s) {
  for (size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) s[i] = static_cast<char>(std::tolower(c));
    else if (c == 0xC3 && i + 1 < s.size()) {
      const unsigned char d = static_cast<unsigned char>(s[i + 1]);
      if (d >= 0x80 && d <= 0x9E && d != 0x97) s[i + 1] = static_cast<char>(d + 0x20);
      ++i;
    }
  }
  return s;
}

// The words of a text, lower case ("Mixer track: drag" -> mixer, track, drag); camelCase ids split too.
std::vector<std::string> words(const std::string& text) {
  std::vector<std::string> out;
  std::string cur;
  for (size_t i = 0; i <= text.size(); ++i) {
    const unsigned char c = i < text.size() ? static_cast<unsigned char>(text[i]) : ' ';
    const bool part = std::isalnum(c) || c >= 0x80;
    if (part && std::isupper(c) && !cur.empty() && std::islower(static_cast<unsigned char>(cur.back()))) out.push_back(lower(cur)), cur.clear();
    if (part) cur += static_cast<char>(c);
    else if (!cur.empty()) out.push_back(lower(cur)), cur.clear();
  }
  return out;
}

// 2: a word equals `q`; 1: a word starts with it; 0: none
int wordMatch(const std::vector<std::string>& ws, const std::string& q) {
  int best = 0;
  for (const std::string& w : ws) {
    if (w == q) return 2;
    if (w.compare(0, q.size(), q) == 0) best = 1;
  }
  return best;
}

}  // namespace

std::vector<Hit> search(const TopicSet& set, const std::string& query, size_t max, const Translate& tr) {
  std::vector<std::string> plain, tags, cmds, paths;
  {
    std::istringstream in(query);
    for (std::string tok; in >> tok;) {
      if (tok.size() > 1 && tok[0] == '#') tags.push_back(lower(tok.substr(1)));
      else if (tok.size() > 1 && tok[0] == '>') cmds.push_back(lower(tok.substr(1)));
      else if (tok.find('/') != std::string::npos) paths.push_back(tok);
      else for (const std::string& w : words(tok)) plain.push_back(w);
    }
  }
  std::vector<Hit> out;
  if (plain.empty() && tags.empty() && cmds.empty() && paths.empty()) return out;
  std::unordered_map<const Topic*, std::string> sortTitle;  // the title shown: translated when `tr` gives one
  for (const std::string& id : set.ids()) {
    const Topic& t = *set.find(id);
    bool ok = true;
    for (const std::string& g : tags) ok = ok && std::find(t.tags.begin(), t.tags.end(), g) != t.tags.end();
    for (const std::string& p : paths) ok = ok && t.id.compare(0, p.size(), p) == 0;
    int score = 0;
    for (const std::string& c : cmds) {
      const bool isCmd = t.id.compare(0, 4, "cmd:") == 0;
      const std::string cid = isCmd ? lower(t.id.substr(4)) : std::string();
      const bool hit = isCmd && (cid.compare(0, c.size(), c) == 0 || cid.find("." + c) != std::string::npos || wordMatch(words(t.title), c));
      ok = ok && hit;
      score += 50;
    }
    if (!ok) continue;
    std::vector<std::string> title = words(t.title), summary = words(t.summary), body = words(t.body);
    std::vector<std::string> keys;
    for (const std::string& k : t.keywords)
      for (const std::string& w : words(k)) keys.push_back(w);
    std::string trTitle;
    if (tr) {  // the interface language's texts, keyed as help.pot keys them (the keyword line joined by ", ")
      auto add = [](std::vector<std::string>& into, const std::string& text) {
        for (const std::string& w : words(text)) into.push_back(w);
      };
      if (!t.title.empty()) trTitle = tr(t.id, t.title), add(title, trTitle);
      if (!t.summary.empty()) add(summary, tr(t.id, t.summary));
      if (!t.keywords.empty()) {
        std::string line;
        for (const std::string& k : t.keywords) line += (line.empty() ? "" : ", ") + k;
        add(keys, tr(t.id, line));
      }
      for (const std::string& p : t.paragraphs()) add(body, tr(t.id, p));
    }
    for (const std::string& q : plain) {
      int s = 0;
      if (lower(t.title) == q || (!trTitle.empty() && lower(trTitle) == q)) s = 100;
      else if (const int m = wordMatch(title, q)) s = m == 2 ? 60 : 40;
      else if (const int m2 = wordMatch(keys, q)) s = m2 == 2 ? 35 : 25;
      else if (const int m3 = wordMatch(summary, q)) s = m3 == 2 ? 15 : 10;
      else if (wordMatch(body, q)) s = 4;
      if (s == 0) {
        ok = false;
        break;
      }
      score += s;
    }
    if (!ok) continue;
    if (t.kind == "window") score += 8;  // a window before the controls in it, other things equal
    if (plain.empty()) score += 1;
    out.push_back({&t, score});
    sortTitle.emplace(&t, lower(trTitle.empty() ? t.title : trTitle));
  }
  std::stable_sort(out.begin(), out.end(), [&sortTitle](const Hit& a, const Hit& b) {
    if (a.score != b.score) return a.score > b.score;
    return sortTitle.at(a.topic) < sortTitle.at(b.topic);
  });
  if (out.size() > max) out.resize(max);
  return out;
}
}  // namespace reference

namespace {
void check(bool ok, const std::string& what) { expect(ok, what.c_str()); }

long gQueries = 0, gHits = 0;
// The first query whose hits, scores or order differ ("" when none does).
std::string differs(const TopicSet& ts, const std::vector<std::string>& queries, const Translate& tr) {
  for (const std::string& q : queries)
    for (const size_t max : {size_t{200}, size_t{100000}}) {
      const std::vector<Hit> a = reference::search(ts, q, max, tr), b = search(ts, q, max, tr);
      bool same = a.size() == b.size();
      for (size_t i = 0; same && i < a.size(); ++i) same = a[i].topic == b[i].topic && a[i].score == b[i].score;
      if (!same) return "\"" + q + "\" (" + std::to_string(a.size()) + " and " + std::to_string(b.size()) + " hits)";
      ++gQueries, gHits += static_cast<long>(a.size());
      if (a.size() < 200) break;  // (all of them were compared)
    }
  return {};
}

std::vector<std::string> wordsOf(const TopicSet& ts, const Translate& tr, size_t most, std::mt19937& rnd) {
  std::set<std::string> all;
  for (const std::string& id : ts.ids()) {
    const Topic& t = *ts.find(id);
    for (const std::string& text : {t.title, t.summary, t.body, t.id, tr ? tr(t.id, t.title) : std::string(), tr ? tr(t.id, t.summary) : std::string()})
      for (const std::string& w : reference::words(text)) all.insert(w);
    for (const std::string& k : t.keywords) all.insert(k);
  }
  std::vector<std::string> v(all.begin(), all.end());
  std::shuffle(v.begin(), v.end(), rnd);
  if (v.size() > most) v.resize(most);
  return v;
}
}  // namespace

int main() {
  std::mt19937 rnd(861);
  TopicSet repo;
  repo.loadDir(std::string(GL_SOURCE_DIR) + "/help");
  check(repo.size() > 5000, "every help topic is read (" + std::to_string(repo.size()) + ")");
  const std::vector<std::string> typed = {
      "level", "gain", "volume", "fine steps", "save", "Save as", "export wav", "reverb tail", "mixer", "MIXER", "mix", "m", "a", "e", "the", "zzz", "", "   ", "#", ">", "/",
      "#mixer", "#mixer gain", "#Mixing", "#mixer >save", ">save", ">file.save", ">file", ">undo", "cmd:", "mixer/", "mixer/inspector/", "settings/ audio", "pianoRoll/ stamp",
      "#mixer mixer/ level", "keyboard shortcuts", "piano roll", "PianoRoll", "pianoRoll", "side-chain", "sidechain", "what's this", "a b c d", "level level", "Knob with a centre",
      "loop,", "(loop)", "**Shift**", "shift+", "48000", "3", "1/16", "\xc3\x9c" "bersicht", "\xc3\xbc" "bersicht", "\xc3", "\xc3\x9c", "lautst\xc3\xa4rke", "LAUTST\xc3\x84RKE", "spur", "\xe9\x9f\xb3"};
  {
    std::vector<std::string> q = typed;
    const std::vector<std::string> w = wordsOf(repo, {}, 120, rnd);
    q.insert(q.end(), w.begin(), w.end());
    for (size_t i = 0; i + 1 < w.size(); i += 4) q.push_back(w[i] + " " + w[i + 1].substr(0, 2)), q.push_back(w[i].substr(0, 1 + i % 4));
    const std::string d = differs(repo, q, {});
    check(d.empty(), "all topics, " + std::to_string(q.size()) + " searches: the same hits, scores and order " + d);
  }
  {  // the interface in German: titles, keywords, summaries and bodies in both languages
    std::ifstream in(std::string(GL_SOURCE_DIR) + "/assets/i18n/help/de.po", std::ios::binary);
    std::stringstream buf;
    buf << in.rdbuf();
    std::vector<std::pair<std::string, std::string>> po;
    gl::i18n::parsePo(buf.str(), po);
    const std::unordered_map<std::string, std::string> de(po.begin(), po.end());
    long used = 0;
    const Translate tr = [&](const std::string& id, const std::string& en) {
      const auto it = de.find(id + '\x04' + en);
      if (it == de.end() || it->second.empty()) return en;
      ++used;
      return it->second;
    };
    std::vector<std::string> q = typed;
    const std::vector<std::string> w = wordsOf(repo, tr, 48, rnd);
    q.insert(q.end(), w.begin(), w.end());
    for (size_t i = 0; i + 1 < w.size(); i += 6) q.push_back(w[i] + " " + w[i + 1].substr(0, 3));
    const std::string d = differs(repo, q, tr);
    check(used > 0 && d.empty(), "all topics with the German catalogue, " + std::to_string(q.size()) + " searches: the same hits, scores and order " + d);
  }
  {  // made-up texts: camel case, umlauts in either case, cut and stray bytes, words that begin alike
    const char* const bits[] = {"a", "b", "A", "B", "ab", "Ab", "aB", "3", " ", " ", ", ", "-", "/", ".", "\xc3\xa4", "\xc3\x84", "\xc3\x97", "\xc3", "\x84", "\xc3\xc3", "\xe9\x9f\xb3"};
    const auto text = [&](int n) {
      std::string s;
      for (int k = 0; k < n; ++k) s += bits[rnd() % (sizeof bits / sizeof *bits)];
      return s;
    };
    std::string d;
    int found = 0;
    for (int round = 0; round < 60 && d.empty(); ++round) {
      std::string file;
      for (int i = 0; i < 60; ++i)
        file += "--- topic\nid: " + std::string(i % 5 ? "x/" : "cmd:") + std::to_string(i) + (i % 3 ? ".aB" : ".b") + "\nkind: " + (i % 7 ? "control" : "window") + "\ntitle: b" + text(static_cast<int>(rnd() % 4)) +
                "\nsummary: a" + text(6) + "\nkeywords: [a" + text(2) + ", " + text(2) + "]\ntags: [a" + (i % 2 ? "" : ", b") + "]\n---\n" + text(9) + "\n\n" + text(5) + "\n\n";
      TopicSet ts;
      ts.parseText(file, "made up");
      found += static_cast<int>(ts.size());
      const Translate tr = [](const std::string& id, const std::string& en) { return (id.size() + en.size()) % 3 ? "\xc3\x84" + std::string(en.rbegin(), en.rend()) : en; };
      std::vector<std::string> q;
      for (int k = 0; k < 40; ++k) q.push_back((k % 9 ? "" : "#b ") + std::string(k % 11 ? "" : ">b ") + text(1 + k % 4));
      d = differs(ts, q, {});
      if (d.empty()) d = differs(ts, q, tr);
    }
    check(found > 3000 && d.empty(), "made-up topics (" + std::to_string(found) + "), 4800 searches: the same hits, scores and order " + d);
  }
  std::printf("# %ld searches compared, %ld hits\n", gQueries, gHits);
  check(gHits > 50000, "the searches had something to find");
  {  // the work: counted, not timed
    long worst = 0;
    std::string at;
    for (const char* q : {"level", "fine steps", "#mixer gain", "zzz", "control 9999", "the"}) {
      const long n0 = gAllocs.load();
      const std::vector<Hit> h = search(repo, q);
      const long n = gAllocs.load() - n0;
      if (n > worst) worst = n, at = q;
    }
    check(worst < 2 * static_cast<long>(repo.size()), "a search copies less than two texts a topic (the most: " + std::to_string(worst) + " allocations for \"" + at + "\", " + std::to_string(repo.size()) + " topics)");
  }
  return finish();
}
