// Gridline - K-321i (0.8.0): recognise licensed samples by sound. Local only: nothing here (or in
// what it links) reaches the network (a test checks the symbols).
//
// The method (published, clean room): a log-frequency spectrogram (36 bins per octave, 110 Hz up),
// its spectral peaks, and triplets of peaks hashed on their frequency differences in log bins and
// the ratio of their time gaps, so a hash does not change when a sample is pitched or played at
// another speed. A query's triplets vote for (file, time scale, pitch shift, offset); the best vote
// is verified by correlating the two spectrograms along it (frame by frame; under other sounds, on
// the licensed frame's louder bins), and the matched stretch is the longest run where that agrees
// over half a second; at least 1.5 s. A match is only ever proposed; the user applies it.
//
// The index of the licensed folder lives in <config>/fingerprints/<sha256>.fp (one per file,
// versioned), built in the background and kept by path, size and time.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace gl::fp {

inline constexpr int kBinsPerOctave = 36;
inline constexpr int kBins = kBinsPerOctave * 5;  // 110 Hz .. 3520 Hz
inline constexpr double kMinScore = 0.80;         // a match below this is not proposed
inline constexpr double kMinSeconds = 1.5;        // nor one shorter than this (in the queried sound)

struct Landmark {
  uint32_t hash = 0;
  int32_t t = 0;  // frame of the first peak
  int16_t f = 0;  // its log bin
  int16_t dt = 0; // frames to the third peak (the time scale)
};

// The fingerprint of one sound.
struct Print {
  double frameSeconds = 0;     // seconds per frame
  int frames = 0;
  std::vector<uint8_t> spec;   // frames x kBins, dB in half steps from -100 (0 = silence)
  std::vector<Landmark> marks;
  double seconds() const { return frames * frameSeconds; }
};

// Fingerprints mono samples at `rate` (any rate: reduced to about 11 kHz first).
Print analyse(const float* mono, size_t n, double rate);
// A file through the sample cache (both channels mixed); empty when it does not decode.
Print analyseFile(const std::string& path);

struct Match {
  int file = -1;             // index into the index's files
  double refA = 0, refB = 0; // the part of the licensed file (seconds)
  double queryA = 0, queryB = 0;  // the part of the queried sound it matches
  double semitones = 0;      // the query's pitch against the licensed file
  double scale = 1;          // licensed seconds per query second (2: played twice as fast)
  double score = 0;          // 0..1 (the spectrogram correlation along the match)
  int votes = 0;
};

struct Entry {
  std::string path, name, sha256;
  int64_t size = 0, mtime = 0;
  Print print;
};

class Index {
 public:
  void add(Entry e);  // (replaces an entry of the same sha256)
  const std::vector<Entry>& files() const { return files_; }
  // The best match of `q` in each licensed file, at least `minScore`, best first.
  std::vector<Match> query(const Print& q, double minScore = kMinScore) const;
  size_t bytes() const;

 private:
  struct Posting {
    int file;
    int32_t t;
    int16_t f, dt;
  };
  std::vector<Entry> files_;
  std::map<uint32_t, std::vector<Posting>> postings_;
};

// One file's fingerprint on disk (versioned); false when missing, unreadable or another version.
bool savePrint(const std::string& path, const Entry& e);
bool loadPrint(const std::string& path, Entry& e);

// Builds the index of `folder` (audio files, recursively) in `dir`: files whose path, size and time
// are unchanged reuse their .fp; the others are analysed. Cancellable; progress 0..1.
Index buildIndex(const std::string& folder, const std::string& dir, const std::atomic<bool>* cancel = nullptr,
                 const std::function<void(double)>& progress = {});
// The index as last built (the .fp files of `dir`), without looking at the folder.
Index loadIndex(const std::string& dir);

}  // namespace gl::fp
