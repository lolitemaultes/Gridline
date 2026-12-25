// Gridline - K-603: one singing line, for the audio thread: notes with their sounds go in, samples come out, a millisecond at a
// time. All memory is taken when it is made. A note that is known ahead starts its consonants before the beat, so that the vowel
// stands on it; a note played live starts them at once. What comes out does not depend on how the blocks are cut, and every
// phrase (what is sung between two rests) starts afresh, so it is the same to the bit wherever playback started.
#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include "SpeechSynthInside.h"
#include "SingWords.h"

namespace gl::singing {

// What a note sings, ready for the audio thread (copied, never freed there).
struct SungNote {
  static constexpr int kMax = 10;
  std::array<const speech::synth::inside::Phone*, kMax> onset{}, body{}, coda{};
  uint8_t onsets = 0, bodies = 0, codas = 0;
  bool holds = false;
};
SungNote prepared(const Sung& s);
SungNote plainNote();  // "ah"

// How it sings. Read at every note and, but for `robot`, while it sounds.
struct Manner {
  double size = 1, breathy = 0.12, rough = 0, strength = 0, robot = 0;
  double slide = 0.12;                                       // seconds from one note's pitch to the next
  double vibrato = 0.4, vibratoRate = 5.8, vibratoAfter = 0.28;  // semitones, Hz, seconds into a note
  double natural = 0.5;                                      // 0..1: what a person does without meaning to
  double breaths = 0.4;                                      // heard before a phrase
  enum Start { Soft, Hard, Breathy, Scooped };
  Start start = Soft;     // how the voice comes in after a rest
  double ring = 0.6;      // 0..1: how far the upper resonances are drawn together (carries over a band)
  double phrase = 0.5;    // 0..1: how much a phrase swells to its high notes and lets go at its end
  bool folds = true;      // the singer's own source; without it the speaking voice's plain pulse
};

class Singer {
 public:
  static constexpr double kAhead = 0.6;  // seconds: how early a coming note is wanted
  struct Coming {
    int64_t at = 0;    // sample its vowel stands on
    int64_t end = -1;  // sample it ends on; -1 = not known (played live)
    double pitch = 60;
    double loud = 1;      // the level
    double strength = 0;  // -1 soft .. 1 strong
    uint32_t id = 0;      // the note, once it has started
    uint32_t seen = 0;    // when it was last announced (the caller's count)
    int64_t told = -1;    // the end it was given; `end` is sooner where the next note starts before that
    SungNote sung;
  };
  explicit Singer(uint32_t seed = 1);
  void seed(uint32_t s) { seed_ = s; }
  void prepare(double sampleRate);
  void reset();
  void manner(const Manner& m) { m_ = m; }

  // `now`: the sample the next call of render() starts with. False: too many at once.
  bool add(const Coming& n, int64_t now);
  void end(uint32_t id, int64_t now);       // a live note ends, or a known one sooner than it was said to
  void stop(int64_t now);                   // all of them, and nothing that was coming
  void glide(uint32_t id, double pitch, double seconds, int64_t now);
  Coming* find(uint32_t id);
  Coming* unstarted(int64_t at, double pitch);  // the announced note that starts now
  const Coming* waiting(int64_t at, double pitch) const;  // it knows this one already
  // A coming note is announced again: true when it is here. What has changed is taken over as long as nothing of it is drawn.
  bool again(const Coming& n);
  // Coming notes not announced since `seen` are not coming any more (deleted, moved, or playback goes elsewhere).
  void forget(uint32_t seen, int64_t now);
  void cancelLate(int64_t now);                 // announced notes that never started are let go
  // The line's last note; null when nothing is coming or sounding.
  const Coming* lastNote() const { return count_ ? &notes_[static_cast<size_t>(count_ - 1)] : nullptr; }
  bool idle() const { return !on_ && count_ == 0 && taken_ >= have_; }
  bool leaving() const { return fade_ < 1; }  // it fades out within a moment and takes no note until then
  bool sounding() const { return on_; }
  double lastPitch() const { return lastPitch_; }
  int inner() const { return k_; }
  static double onsetSeconds(const SungNote& s);
  static double quickOnset(const SungNote& s);  // of a note nobody announced: how late its vowel comes

  // Adds `n` output samples' worth (n * inner() values) from sample `now`.
  void render(double* out, int n, int64_t now);

 private:
  using Phone = speech::synth::inside::Phone;
  using Segment = speech::synth::inside::Segment;
  using Part = speech::synth::inside::Part;
  // Points over time in a fixed ring; those that were passed make room.
  struct Line {
    static constexpr uint32_t kSize = 128;
    std::array<std::pair<double, double>, kSize> pts;
    uint32_t from = 0, to = 0;  // to - from: how many
    void clear() { from = to = 0; }
    std::pair<double, double>& p(uint32_t i) { return pts[i % kSize]; }
    void put(double t, double v) {
      if (to != from) t = std::max(t, p(to - 1).first);
      if (to - from == kSize) p(to - 1) = {t, v};
      else p(to++) = {t, v};
    }
    double last() { return to == from ? 0 : p(to - 1).second; }
    double read(double t) {
      if (to == from) return 0;
      while (from + 1 < to && p(from + 1).first <= t) ++from;
      const auto a = p(from);
      if (from + 1 >= to || t <= a.first) return a.second;
      const auto b = p(from + 1);
      const double x = (t - a.first) / (b.first - a.first);
      return a.second + (b.second - a.second) * (0.5 - 0.5 * std::cos(speech::synth::inside::kPi * x));
    }
  };

  double timeOf(int64_t sample) const { return static_cast<double>(sample - start_) / sr_; }
  void begin(int64_t at);
  void plan(double t);
  void closeVowel(double t, double ve, const Phone* next);
  void putWhole(const Phone* p, double t0, double t1, const Phone* next);
  void openNote(int i, double vowelAt);
  double pitchAt(double t);
  double swellAt(int cur, double t) const;
  void vowelLine(const Phone* p, double t0, double t1, Part part);
  double evenness(double t, double hz, double size, double folds, double cluster, double wide);
  double glideTime(int i) const;
  double notePitch(int i, double t) const;
  void block();
  int64_t phraseStart(const Coming& n, int64_t now) const;
  void drop(int n);
  void fit();

  uint32_t seed_ = 1;
  double sr_ = 44100;
  int k_ = 2, step_ = 44;     // inner samples for one output sample; output samples in a block
  Manner m_;
  std::array<Coming, 24> notes_;
  struct Bend {
    double from = 0, t0 = 0, dur = 0;
    bool on = false;
  };
  std::array<Bend, 24> bends_;
  int count_ = 0;

  bool on_ = false;           // a phrase is being sung
  int64_t start_ = 0;         // its first sample
  int64_t blocks_ = 0;
  bool open_ = false;         // a vowel is held (its beginning is drawn, its end is not)
  bool closed_ = false;       // the phrase's last sound is drawn
  double doneAt_ = 0;
  Segment held_, before_;     // the held vowel, and the sound before it
  bool hasBefore_ = false;
  int word_ = 0;              // the note whose vowel is held (its end is that of the holds that follow it)
  SungNote sung_;             // what is still to come of it (its coda)
  const SungNote ah_ = plainNote();
  const Phone* s_ = nullptr;  // S: no breath after a P T K that follows it
  const Phone* lastVowel_ = nullptr;
  double lastPitch_ = 60, base_ = 60;
  int64_t lastEnd_ = INT64_MIN / 2;
  speech::synth::inside::LinesOf<Line> lines_;
  Line inhale_, vow1_, vow2_, vow3_;  // (the vowels alone: the consonants between two take the level of both)
  speech::synth::inside::Drawer<Line> draw_{lines_, {}, 1, {500, 1500, 2500}, 0};
  speech::synth::inside::Throat throat_;
  double effort_ = 0, folds_ = 1, shake_ = 0, vibPhase_ = 0, vibRate_ = 1, drift_ = 0, driftTo_ = 0, swell_ = 0, swellTo_ = 0, breathyNow_ = 0.1, sizeNow_ = 1;
  std::minstd_rand rng_;
  std::array<double, 2048> buf_{};
  double level_ = 0, gain_ = 0, fade_ = 1;
  int have_ = 0, taken_ = 0;  // inner samples in buf_
};

}  // namespace gl::singing
