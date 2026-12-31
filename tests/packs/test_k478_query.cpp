// Gridline — K-478 L3: the library's search keys. Every key that existed before K-478 gives the same
// results on a fixed fixture (the golden lists below were produced by the search code before K-478,
// commit b5fdaa2, over tests/packs/k478_query_fixture.h), through matches() and Index::search. Then the
// new keys: tone:, shot:, root:, loud: and fits: (scored against the song context, best first), what
// plugins do with them, and odd values (ignored, never a crash).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/BrowserIndex.h"
#include "core/HarmonySpan.h"
#include "core/LibraryFit.h"
#include "core/PluginInfo.h"
#include "core/SoundFacts.h"
#include "k478_query_fixture.h"

using namespace gl;
using namespace gl::browse;

namespace {

struct Golden {
  const char* query;
  const char* ids;  // fixture indices, ascending
};
const Golden kGolden[] = {
      {R"()", "0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,38,39"},
      {R"(kick)", "0,1,31"},
      {R"(Kick hard)", "0"},
      {R"(type:audio)", "0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,38,39"},
      {R"(type:midi)", "35"},
      {R"(type:project)", "36"},
      {R"(type:preset)", ""},
      {R"(tag:starred)", "1,7,15"},
      {R"(#starred)", "1,7,15"},
      {R"(tag:dark)", "11"},
      {R"(tag:loop)", "6,7,8,30,39"},
      {R"(tag:kick)", "0,1,31"},
      {R"(tag:loop,drums)", "6,7,8,30"},
      {R"(bpm:120)", "6,27,39"},
      {R"(bpm:120-130)", "6,9,27,30,38,39"},
      {R"(bpm:>130)", "7,16"},
      {R"(bpm:<100)", "8,12,13,18"},
      {R"(key:Am)", "9,38"},
      {R"(key:a)", "9,27,38"},
      {R"(key:C)", "10,12,28"},
      {R"(key:f#m)", "11"},
      {R"(key:Ebmin)", "13"},
      {R"(scale:minor)", "9,11,13,15,18,28,38"},
      {R"(scale:major)", "10,12,14,16,17,27,29"},
      {R"(len:<1)", "0,1,2,3,4,5,22,24,29,31"},
      {R"(len:>5)", "6,7,8,9,12,13,15,16,18,19,27,28,30,34,39"},
      {R"(len:2-9)", "6,7,9,11,14,15,16,19,20,21,23,26,27,30,32,38,39"},
      {R"(sound:kick)", "0,1"},
      {R"(sound:bass)", "9,10,11,38"},
      {R"(sound:drums,perc)", "6,7,8,22,23,24"},
      {R"(sound:hat)", "4,5,39"},
      {R"(beats:16)", "6,7,8,9,12,13,16,18,27,30,39"},
      {R"(beats:8-32)", "6,7,8,9,12,13,16,18,23,27,30,38,39"},
      {R"(beats:>20)", ""},
      {R"(pack two bass)", "9,10,11,38"},
      {R"(bass key:am)", "9,38"},
      {R"(type:audio bpm:120)", "6,27,39"},
      {R"(loop sound:drums)", "6,7,8"},
      {R"("pack one" snare)", "2,3"},
      {R"(riser)", "19"},
      {R"(vocal scale:minor)", "18"},
      {R"(fx len:>3)", "19,21,34"},
      {R"(808)", "10"},
      {R"(chord)", "12"},
      {R"(piano)", "12"},
      {R"(untitled)", "32,33"},
      {R"(#mine)", "3"},
      {R"(tag:cinematic)", "20"},
      {R"(dnb)", "7"},
};

std::string idsOf(const std::vector<FileMeta>& fx, const Query& q) {
  std::string s;
  for (size_t i = 0; i < fx.size(); ++i)
    if (listable(fx[i].kind) && matches(fx[i], q)) s += (s.empty() ? "" : ",") + std::to_string(i);
  return s;
}

std::string idsOfSearch(const Index& ix, const std::vector<FileMeta>& fx, const Query& q) {
  std::set<size_t> got;
  for (const FileMeta& m : ix.search(q, 1000))
    for (size_t i = 0; i < fx.size(); ++i)
      if (fx[i].path == m.path) got.insert(i);
  std::string s;
  for (size_t i : got) s += (s.empty() ? "" : ",") + std::to_string(i);
  return s;
}

// The fixture with K-478's facts on some of its sounds (the old keys must not care).
std::vector<FileMeta> withFacts() {
  std::vector<FileMeta> v = k478q::fixture();
  auto set = [&](size_t i, float tone, sound::Shot shot, int root, uint16_t pcMask, float lufs, const char* type) {
    FileMeta& m = v[i];
    m.factsVersion = sound::kFactsVersion;
    m.tone = tone;
    m.shot = shot;
    m.root = root;
    m.pcMask = pcMask;
    m.lufs = lufs;
    m.type = type;
    m.typeConf = 0.9f;
  };
  using S = sound::Shot;
  set(0, 0.10f, S::OneShot, -1, 0, -9.0f, "kick");         // kick_hard_01
  set(1, 0.20f, S::OneShot, -1, 0, -12.0f, "kick");        // kick_soft_02
  set(4, 0.90f, S::OneShot, -1, 0, -18.0f, "hat");         // hh_closed
  set(6, 0.55f, S::Loop, -1, 0, -10.0f, "drums");          // drum_loop_120bpm
  set(9, 0.25f, S::Loop, -1, sound::scaleMask(9, true), -11.0f, "bass");     // bass_Am_128
  set(10, 0.05f, S::OneShot, 36, 1u << 0, -8.0f, "808");   // sub_808_C: C2
  set(12, 0.50f, S::Loop, -1, sound::scaleMask(0, false), -16.0f, "chords");  // piano_chords_Cmaj_100
  set(13, 0.40f, S::Loop, -1, sound::scaleMask(3, true), -15.0f, "chords");   // rhodes_Ebmin_85
  set(17, 0.60f, S::OneShot, 58, 1u << 10, -14.0f, "vocal");  // vocal_chop_Bb: Bb3
  set(19, 0.80f, S::Long, -1, 0, -20.0f, "riser");         // riser_long
  set(29, 0.70f, S::OneShot, 53, 1u << 5, -13.0f, "lead"); // brass_stab_F: F3
  set(34, 0.30f, S::Long, -1, 0, -30.0f, "fx");            // Field Recording Rain
  return v;
}

}  // namespace

int main() {
  // 1. The golden lists: every existing key, through matches() and Index::search, with and without facts.
  {
    const std::vector<FileMeta> plain = k478q::fixture();
    const std::vector<FileMeta> facts = withFacts();
    Index ix;
    for (const FileMeta& m : facts) ix.put(m);
    int bad = 0, n = 0;
    for (const Golden& g : kGolden) {
      ++n;
      const Query q = parseQuery(g.query);
      const std::string a = idsOf(plain, q), b = idsOf(facts, q), c = idsOfSearch(ix, facts, q);
      if (a != g.ids || b != g.ids || c != g.ids) {
        ++bad;
        std::printf("# golden \"%s\": want %s, plain %s, facts %s, search %s\n", g.query, g.ids, a.c_str(), b.c_str(), c.c_str());
      }
    }
    expect(n == static_cast<int>(k478q::oldQueries().size()), "golden: one list per fixture query");
    expect(bad == 0, "golden: every existing key gives the same results as before K-478 (matches and search)");
  }

  // 2. tone:
  {
    const std::vector<FileMeta> v = withFacts();
    expect(idsOf(v, parseQuery("tone:dark")) == "0,1,9,10,34", "tone: dark is below a third");
    expect(idsOf(v, parseQuery("tone:warm")) == "6,12,13,17", "tone: warm is the middle third");
    expect(idsOf(v, parseQuery("tone:mid")) == idsOf(v, parseQuery("tone:warm")), "tone: mid is warm");
    expect(idsOf(v, parseQuery("tone:bright")) == "4,19,29", "tone: bright is the top third");
    expect(idsOf(v, parseQuery("tone:dark..mid")) == "0,1,6,9,10,12,13,17,34", "tone: dark..mid spans both");
    expect(idsOf(v, parseQuery("tone:0.2..0.5")) == "1,9,12,13,34", "tone: numbers work");
    expect(idsOf(v, parseQuery("tone:bright..dark")) == idsOf(v, parseQuery("tone:dark..bright")), "tone: either order");
    expect(parseQuery("tone:loud").toneHi < 0 && parseQuery("tone:..").toneHi < 0, "tone: an unknown word is ignored");
    expect(idsOf(v, parseQuery("kick tone:dark")) == "0,1", "tone: combines with words");
  }

  // 3. shot: (and the fallback for entries not yet analysed for facts)
  {
    const std::vector<FileMeta> v = withFacts();
    const Query loops = parseQuery("shot:loop");
    expect(loops.shots.size() == 1 && loops.shots[0] == sound::Shot::Loop, "shot: parses loop");
    expect(parseQuery("shot:oneshot|loop|long").shots.size() == 3 && parseQuery("shot:one-shot,loops").shots.size() == 2, "shot: | and , lists");
    expect(parseQuery("shot:wobble").shots.empty(), "shot: an unknown word is ignored");
    const std::string l = idsOf(v, loops);
    // Analysed: 6, 9, 12, 13. Not analysed with a tempo or "loop": 7, 8, 16, 18, 23, 27, 30, 38, 39.
    expect(l == "6,7,8,9,12,13,16,18,23,27,30,38,39", ("shot: loops (facts, else tempo or name): " + l).c_str());
    const std::string lg = idsOf(v, parseQuery("shot:long"));
    expect(lg == "19,28,34", ("shot: long (facts, else over 8 s): " + lg).c_str());
    expect(idsOf(v, parseQuery("shot:oneshot kick")) == "0,1,31", "shot: one-shots combine with words");
    expect(idsOf(v, parseQuery("shot:oneshot type:midi")).empty(), "shot: a MIDI file is no one-shot");
  }

  // 4. root:
  {
    const std::vector<FileMeta> v = withFacts();
    int midi = 0, pc = 0;
    expect(parseNoteName("c4", midi, pc) && midi == 60 && pc == 0, "root: C4 is 60");
    expect(parseNoteName("F#2", midi, pc) && midi == 42 && pc == 6, "root: F#2 is 42");
    expect(parseNoteName("bb3", midi, pc) && midi == 58 && pc == 10, "root: Bb3 is 58");
    expect(parseNoteName("c-1", midi, pc) && midi == 0, "root: C-1 is 0");
    expect(parseNoteName("eb", midi, pc) && midi == -1 && pc == 3, "root: a bare name is a pitch class");
    expect(!parseNoteName("h2", midi, pc) && !parseNoteName("c99", midi, pc) && !parseNoteName("", midi, pc) && !parseNoteName("c4x", midi, pc) &&
               !parseNoteName("c-", midi, pc),
           "root: odd names are refused");
    expect(idsOf(v, parseQuery("root:c2..c3")) == "10", "root: c2..c3 holds the C2 808");
    expect(idsOf(v, parseQuery("root:c3..c4")) == "17,29", "root: c3..c4 holds Bb3 and F3");
    expect(idsOf(v, parseQuery("root:c4..c3")) == "17,29", "root: either order");
    expect(idsOf(v, parseQuery("root:f3")) == "29", "root: one note");
    expect(idsOf(v, parseQuery("root:bb")) == "17", "root: a pitch class in any octave");
    expect(parseQuery("root:x..y").rootHi < 0 && parseQuery("root:c..d").rootHi < 0, "root: a range needs octaves");
  }

  // 5. loud:
  {
    const std::vector<FileMeta> v = withFacts();
    expect(idsOf(v, parseQuery("loud:-14..-8")) == "0,1,6,9,10,17,29", "loud: -14..-8 LUFS");
    expect(idsOf(v, parseQuery("loud:-8..-14")) == idsOf(v, parseQuery("loud:-14..-8")), "loud: either order");
    expect(idsOf(v, parseQuery("loud:>-10")) == "0,6,10", "loud: -10 and louder");
    expect(idsOf(v, parseQuery("loud:<-19")) == "19,34", "loud: quieter than -19");
    expect(idsOf(v, parseQuery("loud:-12")) == "1", "loud: one value is +-0.5 LU");
    expect(!parseQuery("loud:abc").loudSet && !parseQuery("loud:-1..x").loudSet, "loud: odd values are ignored");
  }

  // 6. fits: (Index::search against the song context, best first)
  {
    expect(parseQuery("fits:song").fitsMin == fit::kKeep, "fits: song keeps 0.7 and up");
    expect(parseQuery("fits:>0.8").fitsMin == 0.8f && parseQuery("fits:0.5").fitsMin == 0.5f, "fits: numbers");
    expect(parseQuery("fits:maybe").fitsMin < 0 && parseQuery("fits:>").fitsMin < 0, "fits: odd values are ignored");
    expect(parseQuery("fits:song").fileFilters() && parseQuery("tone:dark").fileFilters() && parseQuery("shot:loop").fileFilters() &&
               parseQuery("root:c3").fileFilters() && parseQuery("loud:-10").fileFilters(),
           "fits: the new keys are file filters");
    const std::vector<FileMeta> v = withFacts();
    Index ix;
    for (const FileMeta& m : v) ix.put(m);
    const Query q = parseQuery("fits:song shot:loop");
    expect(ix.search(q).size() == ix.search(parseQuery("shot:loop")).size(), "fits: no song context yet, everything fits");
    fit::SongContext c;
    c.keyMask = sound::scaleMask(0, false);  // C major at 120
    c.bpm = 120;
    ix.setSongContext(c);
    expect(ix.songContext() == c, "fits: the context is kept");
    const std::vector<FileMeta> r = ix.search(q);
    std::vector<std::string> names;
    for (const FileMeta& m : r) names.push_back(m.path.substr(m.path.rfind('/') + 1));
    std::string joined;
    for (const auto& n : names) joined += n + " ";
    // In C at 120: drum_loop_120bpm and top_loop_120bpm_4bars (1), loop_acid_126 (0.96), the two A minor basses
    // at 128 (0.9), guitar_strum_A_120 (A major: +3 st, 0.88), shaker_16th_110 (0.81). Dropped: piano_chords_Cmaj_100
    // (in key, but 100 bpm), groove 90 and break_174 (out of tempo), rhodes_Ebmin_85, lead_saw_E_140, vox_phrase_95.
    bool sorted = true;
    float last = 2;
    for (const FileMeta& m : r) {
      const float s = fit::fit(fitSound(m), c).score;
      sorted = sorted && s <= last + 1e-6f && s >= fit::kKeep - 1e-6f;
      last = s;
    }
    expect(!r.empty() && sorted, ("fits: kept at 0.7 and up, best first: " + joined).c_str());
    expect(std::find(names.begin(), names.end(), "drum_loop_120bpm.wav") != names.end() &&
               std::find(names.begin(), names.end(), "piano_chords_Cmaj_100.wav") == names.end() &&
               std::find(names.begin(), names.end(), "groove 90 bpm.wav") == names.end(),
           ("fits: the 120 loop stays, the 100 and 90 ones go: " + joined).c_str());
    const std::string want = "drum_loop_120bpm.wav top_loop_120bpm_4bars.wav loop_acid_126.wav bass_Am_128.wav "
                             "bass_slide_Am_128_2bars.wav guitar_strum_A_120.wav shaker_16th_110.wav ";
    expect(joined == want, ("fits: the expected loops in order (equal scores by path): " + joined).c_str());
    const std::vector<FileMeta> strict = ix.search(parseQuery("fits:>0.99 shot:loop"));
    bool allOne = !strict.empty();
    for (const FileMeta& m : strict) allOne = allOne && fit::fit(fitSound(m), c).score >= 0.99f;
    expect(allOne, "fits: >0.99 keeps only the perfect fits");
    const uint64_t g = ix.generation();
    ix.setSongContext(c);
    expect(ix.generation() == g, "fits: the same context changes nothing");
    c.bpm = 100;
    ix.setSongContext(c);
    expect(ix.generation() != g, "fits: a new context bumps the generation (the list refreshes)");
    const std::vector<FileMeta> at100 = ix.search(q);
    expect(std::any_of(at100.begin(), at100.end(), [](const FileMeta& m) { return m.path.find("piano_chords_Cmaj_100") != std::string::npos; }),
           "fits: at 100 bpm the 100 loop fits");
  }

  // 7. Plugins: the new keys are file filters.
  {
    PluginInfo p;
    p.type = "gl.synth";
    p.name = "Synth";
    for (const char* t : {"tone:dark", "shot:loop", "root:c3", "loud:-10", "fits:song", "like:kick"})
      expect(!matchesPlugin(p, parseQuery(t)), (std::string("plugins: ") + t + " leaves plugins out").c_str());
  }

  // 7b. The quick way the score is worked out gives what the plain rule gives, to the bit.
  {
    int wrongMove = 0, wrongCost = 0;
    for (unsigned key = 0; key < 4096; key += key < 32 ? 1 : 61)
      for (unsigned pc = 0; pc < 4096; ++pc) {
        const uint16_t k = static_cast<uint16_t>(key), n = static_cast<uint16_t>(pc);
        int want = 0;
        bool can = fitsKey(k, n);
        for (int d = 1; d <= fit::kMaxTranspose && !can; ++d)
          for (int t : {-d, d})
            if (!can && fitsKey(k, fit::transposeMask(n, t))) can = true, want = t;
        int got = 99;
        if (fit::transposeToFit(k, n, got) != can || got != want) ++wrongMove;
      }
    for (int i = 0; i < 60000; ++i) {
      const double sound = 20.0 + i * 0.008, song = i % 2 ? 124.0 : 90.5;
      double best = song / sound;
      for (double r : {song / sound * 2.0, song / sound * 0.5})
        if (std::fabs(std::log(r)) < std::fabs(std::log(best))) best = r;
      const double none = std::log(1.0 + fit::kTempoFree), all = best >= 1 ? std::log(fit::kTempoFastEnd) : -std::log(fit::kTempoSlowEnd);
      const float want = static_cast<float>(std::min(1.0, std::max(0.0, (std::fabs(std::log(best)) - none) / (all - none))));
      double ratio = 0;
      const float got = fit::tempoCost(sound, song, &ratio);
      if (!(got >= want && got <= want) || !(ratio >= best && ratio <= best)) ++wrongCost;
    }
    expect(wrongMove == 0, "fits: the move is the smallest that fits, down first, for every set of notes");
    expect(wrongCost == 0, "fits: the tempo's cost and stretch are those of the nearest of plain, half and double time");
  }

  // 8. Speed: search with the new keys and the fit score over 80,000 entries.
  {
    std::vector<fit::Sound> sounds(80000);
    for (size_t i = 0; i < sounds.size(); ++i) {
      sounds[i].pcMask = static_cast<uint16_t>((i * 2654435761u) & 0x0FFF);
      sounds[i].loop = i % 3 == 0;
      sounds[i].bpm = 80 + static_cast<double>(i % 90);
    }
    fit::SongContext c;
    c.keyMask = sound::scaleMask(9, true);
    c.chordMask = 0x091;
    c.bpm = 124;
    double best = 1e9;
    float sink = 0;
    for (int rep = 0; rep < 3; ++rep) {
      const auto t0 = std::chrono::steady_clock::now();
      for (const fit::Sound& s : sounds) sink += fit::fit(s, c, false).score;
      best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    std::printf("# fit score over 80,000 sounds: %.2f ms (sum %.0f)\n", best, static_cast<double>(sink));
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    const double budget = 10.0;  // plan 3.5
#else
    const double budget = 200.0;  // unoptimised or sanitizer builds: only that it finishes
#endif
    expect(best < budget, "speed: the fit score over 80,000 sounds within budget (10 ms optimised, plan 3.5)");
  }

  return finish();
}
