// Gridline — browser content model (see BrowserIndex.h).
#include "BrowserIndex.h"
#include "ThreadJoin.h"
#include "ThreadName.h"
#include "FileOps.h"
#include "RemoteFs.h"
#include "Platform.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <fstream>
#include <sstream>
#include "../engine/LoopFile.h"
#include "../engine/Sample.h"
#include "ClampSafe.h"
#include "SoundAnalysis.h"
#include "Json.h"
#include "JsonMend.h"
#include "PluginBrand.h"
#include "Project.h"

namespace gl::browse {

namespace fs = std::filesystem;

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

namespace {

bool endsWith(const std::string& s, const std::string& suf) {
  return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

// Index keys: '/' separators everywhere (Windows paths arrive with either separator).
std::string keyOf(const std::string& path) {
#if defined(_WIN32)
  std::string k = path;
  for (char& c : k)
    if (c == '\\') c = '/';
  return k;
#else
  return path;
#endif
}

// String operations, not std::filesystem: names read from a cache file may not be valid UTF-8,
// which Windows' path conversion rejects with an exception.
std::string extOf(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  const size_t dot = path.rfind('.');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash) || dot == (slash == std::string::npos ? 0 : slash + 1)) return {};
  return lower(path.substr(dot));
}

// The last `n` components of a path, file name first (string operations, as above).
std::vector<std::string> tailParts(const std::string& path, size_t n) {
#ifdef _WIN32
  const char* seps = "/\\";
#else
  const char* seps = "/";
#endif
  std::vector<std::string> out;
  size_t end = path.size();
  while (out.size() < n && end > 0) {
    const size_t sep = path.find_last_of(seps, end - 1);
    const size_t begin = sep == std::string::npos ? 0 : sep + 1;
    if (end > begin) out.push_back(path.substr(begin, end - begin));
    if (sep == std::string::npos) break;
    end = sep;
  }
  return out;
}

// Splits on anything but letters, digits (and '#' when keepSharp).
std::vector<std::string> tokens(const std::string& s, bool keepSharp) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    unsigned char u = static_cast<unsigned char>(c);
    if (std::isalnum(u) || (keepSharp && c == '#')) {
      cur += c;
    } else if (!cur.empty()) {
      out.push_back(cur);
      cur.clear();
    }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

bool allDigits(const std::string& s) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
}

int pitchOfLetter(char c) {
  switch (std::toupper(static_cast<unsigned char>(c))) {
    case 'C': return 0;
    case 'D': return 2;
    case 'E': return 4;
    case 'F': return 5;
    case 'G': return 7;
    case 'A': return 9;
    case 'B': return 11;
    default: return -1;
  }
}

// "C#", "Bb", "Eb" + mode suffix. `mode` gets the suffix ("", "m", "min", …).
bool splitKeyToken(const std::string& t, int& pc, std::string& mode) {
  if (t.empty()) return false;
  pc = pitchOfLetter(t[0]);
  if (pc < 0) return false;
  size_t i = 1;
  if (i < t.size() && t[i] == '#') {
    pc = (pc + 1) % 12;
    ++i;
  } else if (i < t.size() && t[i] == 'b' && (i + 1 == t.size() || t[i + 1] == 'm' || t[i + 1] == 'M')) {
    // "Bb", "Ebm", "Abmaj" (a lower-case 'b' right after the letter is a flat)
    pc = (pc + 11) % 12;
    ++i;
  }
  mode = t.substr(i);
  return true;
}

double fileMtime(const fs::path& p) {
  std::error_code ec;
  auto t = fs::last_write_time(p, ec);
  if (ec) return 0;
  return static_cast<double>(platform::fileTimeSeconds(t));
}

}  // namespace

// ------------------------------------------------------------------- kinds

std::string patchItemPath(const std::string& file, int bank, int program) {
  return file + "#patch=" + std::to_string(bank) + ":" + std::to_string(program);
}

bool splitPatchItem(const std::string& item, std::string& file, int& bank, int& program) {
  const size_t h = item.rfind("#patch=");
  if (h == std::string::npos) return false;
  const std::string f = item.substr(0, h), e = extOf(f);
  if (e != ".sf2" && e != ".sf3") return false;
  int b = 0, p = 0;
  char tail = 0;
  if (std::sscanf(item.c_str() + h + 7, "%d:%d%c", &b, &p, &tail) != 2 || b < 0 || b > 128 || p < 0 || p > 127) return false;
  file = f, bank = b, program = p;
  return true;
}

bool playsOnPatchPlayer(const std::string& path) {
  std::string f;
  int b = 0, p = 0;
  const std::string e = extOf(path);
  return e == ".sf2" || e == ".sf3" || splitPatchItem(path, f, b, p);
}

bool hasListedAudio(const std::string& dir) {
  std::error_code ec;
  const fs::path root = fs::u8path(dir);
  if (!fs::is_directory(root, ec)) return false;
  for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    std::error_code e2;
    if (name.empty() || name[0] == '.') {  // hidden: not listed, nor anything inside it
      if (it->is_directory(e2)) it.disable_recursion_pending();
      continue;
    }
    if (!it->is_directory(e2) && kindOf(it->path().string()) == Kind::Audio) return true;
  }
  return false;
}

Kind kindOf(const std::string& path) {
  const std::string e = extOf(path);
  if (e.find("#patch=") != std::string::npos && playsOnPatchPlayer(path)) return Kind::Instrument;  // K-333: one patch of an SF2 file
  if (isAudioFile(path)) return Kind::Audio;
  if (e == ".mid" || e == ".midi") return Kind::Midi;
  if (e == ".flp") return Kind::Flp;
  if (e == ".zip") return Kind::Project;  // J-52: zipped project / FL Studio zipped loop package
  if (e == ".gridline" || e == ".gridlinez") return Kind::Project;  // K-121: a Gridline project / zipped project
  if (e == ".xm" || e == ".mod") return Kind::Project;  // K-76: tracker modules open as projects
  if (e == ".fst") return Kind::Fst;
  // Serum / Vital / Plasma presets open in Plasma; the plugin preset formats in their hosted plugin
  if (e == ".serumpreset" || e == ".plasmapreset" || e == ".fxp" || e == ".fxb" || e == ".vstpreset" || e == ".aupreset" || e == ".clap-preset" ||
      e == ".clappreset" || e == ".vital" || e == ".vitalbank")
    return Kind::Preset;
  if (e == ".fsc") return Kind::Score;
  if (e == ".sfz" || e == ".sf2" || e == ".sf3") return Kind::Instrument;  // K-144: multisample maps; K-333: SF2 files the Patch Player plays
  if (e == ".gllayer") return Kind::Layer;  // K-169: layer presets
  if (e == ".h2drumkit") return Kind::DrumKit;  // K-162: a packed drum kit
  if (e == ".xml" && lower(fs::path(path).filename().string()) == "drumkit.xml") return Kind::DrumKit;  // K-162: an unpacked kit
  if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".jpe" || e == ".bmp" || e == ".gif" || e == ".tga" || e == ".psd" || e == ".hdr")
    return Kind::Image;  // J-184: pictures Pixel Tone plays
  if (e == ".json") {
    const std::string l = lower(fs::path(path).generic_string());
    if (endsWith(l, ".gridline.json")) return Kind::Project;
    if (l.find("/presets/chains/") != std::string::npos) return Kind::Chain;
    if (l.find("/presets/automation/") != std::string::npos) return Kind::Shape;
    if (l.find("/presets/") != std::string::npos) return Kind::Preset;
  }
  return Kind::Other;
}

const char* kindName(Kind k) {
  switch (k) {
    case Kind::Audio: return "audio";
    case Kind::Midi: return "midi";
    case Kind::Project: return "project";
    case Kind::Flp: return "flp";
    case Kind::Fst: return "fst";
    case Kind::Preset: return "preset";
    case Kind::Chain: return "chain";
    case Kind::Shape: return "shape";
    case Kind::Score: return "score";
    case Kind::Folder: return "folder";
    case Kind::Image: return "image";
    case Kind::Instrument: return "instrument";
    case Kind::Layer: return "layer";
    case Kind::DrumKit: return "drum kit";
    case Kind::Other: break;
  }
  return "other";
}

bool kindFromName(const std::string& name, Kind& out) {
  static const std::map<std::string, Kind> names = {
      {"audio", Kind::Audio},   {"sample", Kind::Audio},  {"samples", Kind::Audio}, {"sound", Kind::Audio},
      {"wav", Kind::Audio},     {"flac", Kind::Audio},    {"mp3", Kind::Audio},     {"ogg", Kind::Audio},
      {"wv", Kind::Audio},      {"midi", Kind::Midi},     {"mid", Kind::Midi},      {"project", Kind::Project},
      {"projects", Kind::Project}, {"flp", Kind::Flp},    {"fst", Kind::Fst},       {"preset", Kind::Preset},
      {"presets", Kind::Preset}, {"chain", Kind::Chain},  {"chains", Kind::Chain},  {"shape", Kind::Shape},
      {"automation", Kind::Shape}, {"score", Kind::Score}, {"fsc", Kind::Score},
      {"image", Kind::Image},   {"images", Kind::Image},  {"picture", Kind::Image}, {"pictures", Kind::Image},
      {"png", Kind::Image},     {"jpg", Kind::Image},     {"jpeg", Kind::Image},
      {"instrument", Kind::Instrument}, {"instruments", Kind::Instrument}, {"sfz", Kind::Instrument},
      {"sf2", Kind::Instrument}, {"sf3", Kind::Instrument}, {"soundfont", Kind::Instrument}, {"multisample", Kind::Instrument},
      {"layer", Kind::Layer},   {"layers", Kind::Layer},
      {"kit", Kind::DrumKit},   {"kits", Kind::DrumKit},  {"drumkit", Kind::DrumKit}, {"drumkits", Kind::DrumKit},
      {"h2drumkit", Kind::DrumKit},
  };
  auto it = names.find(lower(name));
  if (it == names.end()) return false;
  out = it->second;
  return true;
}

// ----------------------------------------------------------- tempo and key

double bpmFromName(const std::string& name) {
  const std::string l = lower(fs::path(name).stem().string());
  const std::vector<std::string> t = tokens(l, false);
  auto inRange = [](double v) { return v >= 40 && v <= 300; };
  for (size_t i = 0; i < t.size(); ++i) {
    const std::string& s = t[i];
    // "120bpm"
    if (endsWith(s, "bpm") && s.size() > 3 && allDigits(s.substr(0, s.size() - 3))) {
      double v = platform::parseDouble(s.c_str());
      if (inRange(v)) return v;
    }
    // "bpm120"
    if (s.rfind("bpm", 0) == 0 && s.size() > 3 && allDigits(s.substr(3))) {
      double v = platform::parseDouble(s.c_str() + 3);
      if (inRange(v)) return v;
    }
    // "120 bpm" / "bpm 120"
    if (s == "bpm") {
      if (i > 0 && allDigits(t[i - 1]) && inRange(platform::parseDouble(t[i - 1].c_str()))) return platform::parseDouble(t[i - 1].c_str());
      if (i + 1 < t.size() && allDigits(t[i + 1]) && inRange(platform::parseDouble(t[i + 1].c_str()))) return platform::parseDouble(t[i + 1].c_str());
    }
  }
  // A bare number in loop names ("Funk loop 96", "groove_120").
  const bool loopish = l.find("loop") != std::string::npos || l.find("groove") != std::string::npos || l.find("beat") != std::string::npos;
  if (loopish)
    for (const auto& s : t)
      if (allDigits(s) && s.size() >= 2 && s.size() <= 3) {
        double v = platform::parseDouble(s.c_str());
        if (v >= 70 && v <= 180) return v;
      }
  return 0;
}

double warpTempo(const std::string& name, double seconds, double setTempo, double detected, double beat) {
  if (!(seconds > 0)) {
    return 0;
  }
  // Whole beats (within 1 % of a beat per bar, at least one bar) at `bpm`.
  auto wholeBeats = [&](double bpm) {
    const double beats = seconds * bpm / 60.0;
    return beats >= 3.98 && std::fabs(beats - std::round(beats)) <= 0.01 * std::max(1.0, beats / 4.0);
  };
  if (const double named = bpmFromName(name); named > 0) {
    return named;
  }
  {  // a bare number the length agrees with ("Long 120", "Pad_96")
    const std::string l = lower(fs::path(name).stem().string());
    for (const auto& s : tokens(l, false)) {
      if (allDigits(s) && s.size() >= 2 && s.size() <= 3) {
        const double v = platform::parseDouble(s.c_str());
        if (v >= 60 && v <= 200 && wholeBeats(v)) {
          return v;
        }
      }
    }
  }
  if (setTempo > 0) {  // whole bars of 4/4 at the Set's tempo
    // Checkpoint 59 (N58-02): only a loop's usual bar counts (1, 2, 4, 8 or 16: a 4-bar 120 loop is no
    // 3-bar loop of a 90 Set), and only when the kicks, if any are heard, keep the Set's tempo (or its
    // half or double); otherwise the readings below decide.
    const double bars = seconds * setTempo / 240.0;
    const double n = std::round(bars);
    const bool usual = n == 1 || n == 2 || n == 4 || n == 8 || n == 16;
    bool kicksAgree = !(beat > 0);
    for (double f : {0.5, 1.0, 2.0}) {
      if (beat > 0 && std::fabs(std::log2(setTempo / (beat * f))) <= std::log2(1.0 + kBeatAgree)) {
        kicksAgree = true;
      }
    }
    if (usual && kicksAgree && bars >= 0.98 && std::fabs(bars - n) <= 0.01 * std::max(1.0, n / 4.0)) {
      return setTempo;
    }
  }
  const double ref = setTempo > 0 ? setTempo : 120.0;
  // Checkpoint 58 (N57-02): the reading the kicks keep (`beat`, within kBeatAgree), 0 when none does.
  auto byBeat = [&](const std::vector<double>& c) {
    double best = 0, d = 0;
    for (double b : c) {
      const double e = beat > 0 ? std::fabs(std::log2(b / beat)) : 1e9;
      if (e <= std::log2(1.0 + kBeatAgree) && (best <= 0 || e < d)) {
        best = b, d = e;
      }
    }
    return best;
  };
  // Without it: one within kLengthOnlyStretch of the Set's, else one in the usual kAmbiguousLo..kAmbiguousHi,
  // then the one nearest the Set's tempo.
  auto byRule = [&](const std::vector<double>& c) {
    auto nearest = [&](const std::function<bool(double)>& ok) {
      double n = 0;
      for (double b : c) {
        if (ok(b) && (n <= 0 || std::fabs(b - ref) < std::fabs(n - ref))) {
          n = b;
        }
      }
      return n;
    };
    double best = 0;
    if (setTempo > 0) {
      best = nearest([&](double b) { return std::fabs(b / setTempo - 1.0) <= kLengthOnlyStretch; });
    }
    if (best <= 0) {
      best = nearest([](double b) { return b >= kAmbiguousLo && b <= kAmbiguousHi; });
    }
    if (best <= 0) {
      best = nearest([](double) { return true; });
    }
    return best;
  };
  // A tempo as it is stored (Clip::syncBpm): whole when within kWholeTempoSlack, else to 0.01.
  auto tidy = [](double b) {
    if (std::fabs(b - std::round(b)) <= kWholeTempoSlack) {
      return std::round(b);
    }
    return std::round(b * 100.0) / 100.0;
  };
  // The detector's reading, its half and its double.
  std::vector<double> heard;
  if (detected > 0) {
    for (double f : {0.5, 1.0, 2.0}) {
      if (detected * f >= 60.0 && detected * f <= 200.0) {
        heard.push_back(detected * f);
      }
    }
  }
  // Checkpoint 57 (N56-03): from the length alone, each whole-bar count (1, 2, 4, 8, 16 bars of 4/4) is
  // read at the tempo it implies, and a reading counts when that tempo is a plausible loop tempo
  // (kLengthOnlyMin..kLengthOnlyMax) that comes out whole (loops are made at whole tempos: 4 bars of
  // 10.67 s are 90.00), or when it is within kLengthOnlyStretch of the Set's (checkpoint 56). A held tone
  // of 3.3 s reads 72.73 or 145.45: neither whole nor near 120, so no tempo (it plays at its own speed, once).
  std::vector<double> bars;
  if (seconds >= 0.5 && seconds <= 64.0) {
    for (int n : {1, 2, 4, 8, 16}) {
      const double b = n * 4 * 60.0 / seconds;
      const bool whole = b >= kLengthOnlyMin && b <= kLengthOnlyMax && std::fabs(b - std::round(b)) <= kWholeTempoSlack;
      const bool near = setTempo > 0 && b >= 60.0 && b <= 200.0 && std::fabs(b / setTempo - 1.0) <= kLengthOnlyStretch;
      if (whole || near) {
        bars.push_back(b);
      }
    }
  }
  // Checkpoint 58 (N57-02): the kicks settle half or double, the detector's reading first, then the
  // length's (a detector that locked onto the hats is passed over); without them, the rule.
  if (const double b = byBeat(heard); b > 0) {
    return tidy(b);
  }
  if (const double b = byBeat(bars); b > 0) {
    return tidy(b);
  }
  if (!heard.empty()) {
    return tidy(byRule(heard));
  }
  if (!bars.empty()) {
    return tidy(byRule(bars));
  }
  return 0;
}

bool keyFromName(const std::string& name, int& pitchClass, bool& minor) {
  const std::string stem = fs::path(name).stem().string();
  const std::vector<std::string> t = tokens(stem, true);
  for (size_t i = 0; i < t.size(); ++i) {
    int pc;
    std::string mode;
    if (!splitKeyToken(t[i], pc, mode)) continue;
    const bool upperRoot = std::isupper(static_cast<unsigned char>(t[i][0])) != 0;
    const std::string lm = lower(mode);
    const bool accidental = t[i].size() > 1 && (t[i][1] == '#' || (t[i][1] == 'b' && t[i].size() - mode.size() == 2));
    std::string next = i + 1 < t.size() ? lower(t[i + 1]) : "";
    bool isMinor = false, ok = false;
    if (lm == "min" || lm == "minor") {
      isMinor = true, ok = true;
    } else if (lm == "maj" || lm == "major") {
      ok = true;
    } else if (mode == "m" && upperRoot) {  // "Am", "F#m"
      isMinor = true, ok = true;
    } else if (mode == "M" && upperRoot) {  // "CM"
      ok = true;
    } else if (mode.empty() && upperRoot) {
      if (next == "minor" || next == "min") {
        isMinor = true, ok = true;
      } else if (next == "major" || next == "maj") {
        ok = true;
      } else if (accidental) {  // "Bb", "F#"
        ok = true;
      }
    }
    if (!ok) continue;
    pitchClass = pc;
    minor = isMinor;
    return true;
  }
  return false;
}

std::string keyName(int pitchClass, bool minor) {
  static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  if (pitchClass < 0 || pitchClass > 11) return "";
  return std::string(names[pitchClass]) + (minor ? " minor" : " major");
}

bool parseKey(const std::string& text, int& pitchClass, int& minor) {
  std::string s;
  for (char c : text)
    if (c != ' ' && c != '_' && c != '-') s += c;
  if (s.empty()) return false;
  int pc = pitchOfLetter(s[0]);
  if (pc < 0) return false;
  size_t i = 1;
  if (i < s.size() && s[i] == '#') {
    pc = (pc + 1) % 12;
    ++i;
  } else if (i < s.size() && s[i] == 'b') {  // "bb", "eb", "Ebm": a 'b' after the root is a flat
    pc = (pc + 11) % 12;
    ++i;
  }
  const std::string rest = s.substr(std::min(i, s.size()));
  const std::string lr = lower(rest);
  if (rest.empty()) minor = -1;
  else if (rest == "m" || lr == "min" || lr == "minor") minor = 1;
  else if (rest == "M" || lr == "maj" || lr == "major") minor = 0;
  else return false;
  pitchClass = pc;
  return true;
}

double bpmFromLength(double seconds) {
  if (!(seconds >= 1.0) || seconds > 120) return 0;
  double best = 0, bestScore = 1e9;
  for (int bars : {1, 2, 4, 8, 16}) {
    const double bpm = 240.0 * bars / seconds;
    if (bpm < 70 || bpm > 180) continue;
    const double half = std::round(bpm * 2) / 2;
    if (std::fabs(bpm - half) > 0.02 * bpm / 100 + 0.015) continue;  // must land on a whole or half BPM
    const double score = std::fabs(half - 125.0) + (half != std::round(half) ? 30 : 0);
    if (score < bestScore) bestScore = score, best = half;
  }
  return best;
}

double wavAcidTempo(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  unsigned char h[12];
  if (!f.read(reinterpret_cast<char*>(h), 12) || std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 8, "WAVE", 4) != 0) return 0;
  auto le32 = [](const unsigned char* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
  };
  for (int guard = 0; guard < 64; ++guard) {
    unsigned char c[8];
    if (!f.read(reinterpret_cast<char*>(c), 8)) break;
    const uint32_t n = le32(c + 4);
    if (std::memcmp(c, "acid", 4) == 0 && n >= 24) {
      unsigned char a[24];
      if (!f.read(reinterpret_cast<char*>(a), 24)) break;
      uint32_t bits = le32(a + 20);
      float tempo;
      std::memcpy(&tempo, &bits, sizeof tempo);
      if (!std::isfinite(tempo) || tempo < 20 || tempo > 400) return 0;
      double t = tempo;
      while (t < 70) t *= 2;
      while (t > 180) t /= 2;
      return std::round(t * 100) / 100;
    }
    f.seekg(static_cast<std::streamoff>(n + (n & 1)), std::ios::cur);
    if (!f) break;
  }
  return 0;
}

double syncRatio(double sampleBpm, double songBpm) {
  if (!(sampleBpm > 0) || !(songBpm > 0)) return 1.0;
  double r = songBpm / sampleBpm;
  const double hi = std::sqrt(2.0);
  for (int i = 0; i < 8 && r > hi; ++i) r /= 2;
  for (int i = 0; i < 8 && r < 1 / hi; ++i) r *= 2;
  return r;
}

std::vector<std::string> autoTags(const std::string& path) {
  // Never destroyed (K-W): the index worker reads it, and it comes to exist after the worker's
  // owner, so a normal static would be gone while the worker is still being stopped.
  static const auto& vocab = *new std::vector<std::pair<const char*, const char*>>{
      {"kick", "kick"},   {"bd", "kick"},        {"snare", "snare"},  {"sd", "snare"},     {"rim", "snare"},
      {"hihat", "hat"},   {"hat", "hat"},        {"hh", "hat"},       {"clap", "clap"},    {"snap", "clap"},
      {"perc", "perc"},   {"shaker", "perc"},    {"conga", "perc"},   {"bongo", "perc"},   {"tom", "tom"},
      {"crash", "cymbal"}, {"ride", "cymbal"},   {"cymbal", "cymbal"}, {"808", "808"},     {"bass", "bass"},
      {"sub", "bass"},    {"vocal", "vocal"},    {"vox", "vocal"},    {"voice", "vocal"},  {"chant", "vocal"},
      {"fx", "fx"},       {"sfx", "fx"},         {"riser", "fx"},     {"impact", "fx"},    {"sweep", "fx"},
      {"noise", "fx"},    {"loop", "loop"},      {"loops", "loop"},   {"pad", "pad"},      {"lead", "lead"},
      {"pluck", "pluck"}, {"chord", "chord"},    {"synth", "synth"},  {"drum", "drums"},   {"drums", "drums"},
      {"piano", "keys"},  {"keys", "keys"},      {"rhodes", "keys"},  {"organ", "keys"},   {"guitar", "guitar"},
      {"string", "strings"}, {"strings", "strings"}, {"brass", "brass"}, {"horn", "brass"}, {"impulse", "ir"},
      {"impulses", "ir"}, {"reverb", "ir"},      {"oneshot", "oneshot"}, {"shot", "oneshot"}, {"break", "loop"},
  };
  const std::vector<std::string> parts = tailParts(path, 3);
  std::string hay;
  if (!parts.empty()) {
    const size_t dot = parts[0].rfind('.');
    hay = dot == std::string::npos || dot == 0 ? parts[0] : parts[0].substr(0, dot);
  }
  for (size_t i = 1; i < parts.size(); ++i) hay += " " + parts[i];
  std::vector<std::string> out;
  for (const std::string& t : tokens(lower(hay), false)) {
    for (const auto& [kw, tag] : vocab) {
      const std::string k = kw;
      // Short keywords must match the whole token; longer ones may prefix ("kicks", "snares").
      const bool hit = k.size() <= 3 ? t == k || (t.size() == k.size() + 1 && t.compare(0, k.size(), k) == 0 && t.back() == 's')
                                     : t.compare(0, k.size(), k) == 0;
      if (hit && std::find(out.begin(), out.end(), tag) == out.end()) out.push_back(tag);
    }
  }
  return out;
}

// ------------------------------------------------------------------- peaks

std::string encodePeaks(const std::vector<float>& peaks) {
  static const char* digits = "0123456789abcdefghijklmnopqrstuvwxyz";
  std::string s;
  s.reserve(peaks.size());
  for (float v : peaks) {
    float c = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
    s += digits[static_cast<int>(std::lround(c * 35.0f))];
  }
  return s;
}

std::vector<float> decodePeaks(const std::string& s) {
  std::vector<float> out;
  out.reserve(s.size());
  for (char c : s) {
    int q = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : 0;
    out.push_back(static_cast<float>(q) / 35.0f);
  }
  return out;
}

std::vector<float> computePeaks(const std::vector<float>& left, const std::vector<float>& right, int buckets) {
  std::vector<float> out(static_cast<size_t>(std::max(0, buckets)), 0.0f);
  const size_t n = left.size();
  if (n == 0 || buckets <= 0) return out;
  for (size_t i = 0; i < n; ++i) {
    size_t b = std::min(out.size() - 1, i * out.size() / n);
    float v = std::fabs(left[i]);
    if (i < right.size()) v = std::max(v, std::fabs(right[i]));
    if (std::isfinite(v)) out[b] = std::max(out[b], std::min(v, 1.0f));
  }
  return out;
}

// ------------------------------------------------------------------ search

bool parseNoteName(const std::string& textIn, int& midi, int& pc) {
  const std::string t = lower(textIn);
  midi = -1, pc = -1;
  if (t.empty()) return false;
  static const int base[7] = {9, 11, 0, 2, 4, 5, 7};  // a b c d e f g
  if (t[0] < 'a' || t[0] > 'g') return false;
  int p = base[t[0] - 'a'];
  size_t i = 1;
  if (i < t.size() && (t[i] == '#' || t[i] == 'b')) p += t[i] == '#' ? 1 : -1, ++i;
  p = (p + 12) % 12;
  if (i == t.size()) {
    pc = p;
    return true;
  }
  bool neg = false;
  if (t[i] == '-') neg = true, ++i;
  if (i == t.size() || i + 2 < t.size()) return false;
  int oct = 0;
  for (; i < t.size(); ++i) {
    if (!std::isdigit(static_cast<unsigned char>(t[i]))) return false;
    oct = oct * 10 + (t[i] - '0');
  }
  if (neg) oct = -oct;
  const int n = (oct + 1) * 12 + p;
  if (n < 0 || n > 127) return false;
  midi = n, pc = p;
  return true;
}

Query parseQuery(const std::string& text) {
  Query q;
  std::vector<std::string> parts;
  {
    std::string cur;
    bool quoted = false;
    for (char c : text) {
      if (c == '"') {
        quoted = !quoted;
      } else if (!quoted && std::isspace(static_cast<unsigned char>(c))) {
        if (!cur.empty()) parts.push_back(cur), cur.clear();
      } else {
        cur += c;
      }
    }
    if (!cur.empty()) parts.push_back(cur);
  }
  auto range = [](const std::string& v, double& lo, double& hi, double tol) {
    if (v.empty()) return false;
    if (v[0] == '>' || v[0] == '<') {
      size_t o = v.size() > 1 && v[1] == '=' ? 2 : 1;
      double x = platform::parseDouble(v.c_str() + o);
      if (!(x > 0) && v.substr(o) != "0") return false;
      if (v[0] == '>') lo = x, hi = 1e9;
      else lo = 0, hi = x;
      return true;
    }
    size_t dash = v.find('-', 1);
    if (dash != std::string::npos) {
      lo = platform::parseDouble(v.substr(0, dash).c_str());
      hi = platform::parseDouble(v.substr(dash + 1).c_str());
      if (lo > hi) std::swap(lo, hi);
      return hi > 0;
    }
    double x = platform::parseDouble(v.c_str());
    if (!(x > 0)) return false;
    lo = x - tol;
    hi = x + tol;
    return true;
  };
  for (const std::string& p : parts) {
    size_t colon = p.find(':');
    if (colon != std::string::npos && colon > 0 && colon + 1 < p.size()) {
      const std::string key = lower(p.substr(0, colon));
      const std::string val = p.substr(colon + 1);
      if (key == "type" || key == "kind" || key == "is") {
        std::stringstream ss(lower(val));
        for (std::string v; std::getline(ss, v, ',');) {
          if (v == "plugin" || v == "plugins" || v == "instrument" || v == "instruments" || v == "generator" || v == "synth" ||
              v == "effect" || v == "effects" || v == "fx" || v == "notefx") {
            q.pluginKinds.push_back(v);
            continue;
          }
          Kind k;
          if (kindFromName(v, k)) {
            q.kinds.insert(k);
            if (k == Kind::Project) q.kinds.insert(Kind::Flp);
            if (k == Kind::Preset) q.kinds.insert(Kind::Fst);
          }
        }
        continue;
      }
      if (key == "tag" || key == "tags" || key == "#") {
        std::stringstream ss(lower(val));
        for (std::string v; std::getline(ss, v, ',');)
          if (!v.empty()) q.tags.push_back(v);
        continue;
      }
      if (key == "bpm" || key == "tempo") {
        double lo = 0, hi = 0;
        if (range(val, lo, hi, 1.0)) q.bpmLo = lo, q.bpmHi = hi;
        continue;
      }
      if (key == "key") {
        int pc, mn;
        if (parseKey(val, pc, mn)) q.key = pc, q.minor = mn;
        continue;
      }
      if (key == "sound" || key == "sounds") {  // K-218
        std::stringstream ss(lower(val));
        for (std::string v; std::getline(ss, v, ',');)
          if (!v.empty()) q.sounds.push_back(v);
        continue;
      }
      if (key == "scale" || key == "mode") {
        const std::string v = lower(val);
        if (v == "major" || v == "maj") q.minor = 0;
        else if (v == "minor" || v == "min") q.minor = 1;
        continue;
      }
      if (key == "like") {  // K-478
        q.like = val;
        continue;
      }
      if (key == "tone") {  // K-478 L3: dark / warm (mid) / bright, or numbers, "a..b"
        auto bound = [](std::string v, bool hi, float& out) {
          if (v == "dark") out = hi ? kToneWarm : 0.0f;
          else if (v == "warm" || v == "mid") out = hi ? kToneBright : kToneWarm;
          else if (v == "bright") out = hi ? 1.0f : kToneBright;
          else {
            char* end = nullptr;
            const double x = platform::parseDouble(v.c_str(), &end);
            if (v.empty() || !end || *end || !std::isfinite(x)) return false;
            out = static_cast<float>(clampSafe(x, 0.0, 1.0));
          }
          return true;
        };
        const std::string v = lower(val);
        const size_t dots = v.find("..");
        const std::string a = dots == std::string::npos ? v : v.substr(0, dots), b = dots == std::string::npos ? v : v.substr(dots + 2);
        float aLo = 0, aHi = 0, bLo = 0, bHi = 0;  // each end's own span: "bright..dark" covers both
        if (bound(a, false, aLo) && bound(a, true, aHi) && bound(b, false, bLo) && bound(b, true, bHi))
          q.toneLo = std::min(aLo, bLo), q.toneHi = std::max(aHi, bHi);
        continue;
      }
      if (key == "shot") {  // K-478 L3: oneshot|loop|long (or commas)
        std::string v = lower(val);
        std::replace(v.begin(), v.end(), '|', ',');
        std::stringstream ss(v);
        for (std::string w; std::getline(ss, w, ',');) {
          sound::Shot sh;
          if (sound::shotFromName(w, sh) && sh != sound::Shot::Unknown && std::find(q.shots.begin(), q.shots.end(), sh) == q.shots.end())
            q.shots.push_back(sh);
        }
        continue;
      }
      if (key == "root") {  // K-478 L3: c2..c3, a3, or a (any octave)
        const size_t dots = val.find("..");
        int a = -1, b = -1, pa = -1, pb = -1;
        if (dots == std::string::npos) {
          if (parseNoteName(val, a, pa)) {
            if (a >= 0) q.rootLo = q.rootHi = a;
            else q.rootPc = pa;
          }
        } else if (parseNoteName(val.substr(0, dots), a, pa) && parseNoteName(val.substr(dots + 2), b, pb) && a >= 0 && b >= 0) {
          q.rootLo = std::min(a, b), q.rootHi = std::max(a, b);
        }
        continue;
      }
      if (key == "loud" || key == "lufs") {  // K-478 L3: -14..-8, >-10, <-20 (LUFS)
        auto num = [](const std::string& v, float& out) {
          char* end = nullptr;
          const double x = platform::parseDouble(v.c_str(), &end);
          if (v.empty() || !end || *end || !std::isfinite(x)) return false;
          out = static_cast<float>(x);
          return true;
        };
        const size_t dots = val.find("..");
        float lo = 0, hi = 0;
        bool ok = false;
        if (!val.empty() && (val[0] == '>' || val[0] == '<')) {
          float x = 0;
          ok = num(val.substr(val.size() > 1 && val[1] == '=' ? 2 : 1), x);
          lo = val[0] == '>' ? x : -200.0f;
          hi = val[0] == '>' ? 50.0f : x;
        } else if (dots != std::string::npos) {
          ok = num(val.substr(0, dots), lo) && num(val.substr(dots + 2), hi);
        } else if (num(val, lo)) {
          ok = true;
          hi = lo + 0.5f, lo -= 0.5f;
        }
        if (ok) {
          if (lo > hi) std::swap(lo, hi);
          q.loudLo = lo, q.loudHi = hi, q.loudSet = true;
        }
        continue;
      }
      if (key == "fits" || key == "fit") {  // K-478 L3: song (fit::kKeep), >0.8, 0.8
        const std::string v = lower(val);
        if (v == "song" || v == "yes" || v == "1") {
          q.fitsMin = fit::kKeep;
        } else {
          const size_t o = !v.empty() && v[0] == '>' ? (v.size() > 1 && v[1] == '=' ? 2 : 1) : 0;
          char* end = nullptr;
          const double x = platform::parseDouble(v.c_str() + o, &end);
          if (o < v.size() && end && !*end && std::isfinite(x)) q.fitsMin = static_cast<float>(clampSafe(x, 0.0, 1.0));
        }
        continue;
      }
      if (key == "beats") {
        double lo = 0, hi = 0;
        if (range(val, lo, hi, 0.5)) q.beatsLo = lo, q.beatsHi = hi;
        continue;
      }
      if (key == "len" || key == "length" || key == "dur") {
        double lo = 0, hi = 0;
        if (range(val, lo, hi, 0.25)) q.lenLo = lo, q.lenHi = hi;
        continue;
      }
    }
    if (!p.empty() && p[0] == '#' && p.size() > 1) {  // "#kick" = tag:kick
      q.tags.push_back(lower(p.substr(1)));
      continue;
    }
    q.words.push_back(lower(p));
  }
  return q;
}

namespace {
bool hasTag(const FileMeta& m, const std::string& tag, const std::vector<std::string>& autos) {
  for (const auto& t : m.tags)
    if (t == tag || t.rfind(tag, 0) == 0) return true;
  for (const auto& t : m.fileTags)
    if (t == tag || t.rfind(tag, 0) == 0) return true;
  if (!m.sound.empty() && (m.sound == tag || m.sound.rfind(tag, 0) == 0)) return true;
  for (const auto& t : autos)
    if (t == tag || t.rfind(tag, 0) == 0) return true;
  return false;
}
}  // namespace

bool matches(const FileMeta& m, const Query& q) {
  if (!q.pluginKinds.empty()) return false;
  if (!q.kinds.empty() && !q.kinds.count(m.kind)) return false;
  if (q.bpmHi > 0 && !(m.bpm > 0 && m.bpm >= q.bpmLo && m.bpm <= q.bpmHi)) return false;
  if (q.key >= 0 && !(m.key == q.key && (q.minor < 0 || m.minor == (q.minor == 1)))) return false;
  if (q.key < 0 && q.minor >= 0 && !(m.key >= 0 && m.minor == (q.minor == 1))) return false;
  if (q.beatsHi > 0 && !(m.beats() > 0 && m.beats() >= q.beatsLo && m.beats() <= q.beatsHi)) return false;
  if (!q.sounds.empty()) {
    bool any = false;
    for (const auto& snd : q.sounds) any = any || m.sound == snd || m.type == snd;  // K-478: the finer type too
    if (!any) {
      const std::vector<std::string> au = autoTags(m.path);  // a name that says it counts too
      for (const auto& snd : q.sounds) any = any || std::find(au.begin(), au.end(), snd) != au.end();
    }
    if (!any) return false;
  }
  if (q.lenHi > 0 && !(m.seconds > 0 && m.seconds >= q.lenLo && m.seconds <= q.lenHi)) return false;
  // K-478 L3: the facts. An entry not yet analysed for them fails tone:, root: and loud:; shot: falls
  // back on what the index knew before, as SoundFacts decides it (a tempo or a "loop" in the name: a
  // loop; else over 8 s: long; else a one-shot).
  if (q.toneHi >= 0 && !(m.tone >= 0 && m.tone >= q.toneLo - 1e-6f && m.tone <= q.toneHi + 1e-6f)) return false;
  if (q.rootHi >= 0 && !(m.root >= q.rootLo && m.root <= q.rootHi && m.root >= 0)) return false;
  if (q.rootPc >= 0 && !(m.root >= 0 && m.root % 12 == q.rootPc)) return false;
  if (q.loudSet && !(m.lufs > -143.0f && m.lufs >= q.loudLo && m.lufs <= q.loudHi)) return false;
  if (!q.shots.empty()) {
    sound::Shot sh = m.shot;
    if (sh == sound::Shot::Unknown && m.kind == Kind::Audio && m.seconds > 0) {
      const std::vector<std::string> au = autoTags(m.path);
      const bool saysLoop = std::find(au.begin(), au.end(), "loop") != au.end() ||
                            std::find(m.fileTags.begin(), m.fileTags.end(), "loop") != m.fileTags.end();
      sh = m.bpm > 0 || saysLoop ? sound::Shot::Loop : m.seconds > 8.0 ? sound::Shot::Long : sound::Shot::OneShot;
    }
    if (std::find(q.shots.begin(), q.shots.end(), sh) == q.shots.end()) return false;
  }
  std::vector<std::string> autos;
  if (!q.tags.empty() || !q.words.empty()) autos = autoTags(m.path);
  for (const auto& t : q.tags)
    if (!hasTag(m, t, autos)) return false;
  if (!q.words.empty()) {
    std::string hay;
    for (const std::string& part : tailParts(m.path, 3)) hay += (hay.empty() ? "" : " ") + lower(part);
    for (const auto& t : m.tags) hay += " " + t;
    for (const auto& t : m.fileTags) hay += " " + t;
    if (!m.sound.empty()) hay += " " + m.sound;
    for (const auto& t : autos) hay += " " + t;
    for (const auto& w : q.words)
      if (hay.find(w) == std::string::npos) return false;
  }
  return true;
}

bool matchesPlugin(const PluginInfo& p, const Query& q, bool favourite) {
  if (!q.kinds.empty() || q.bpmHi > 0 || q.key >= 0 || q.lenHi > 0) return false;
  if (q.toneHi >= 0 || !q.shots.empty() || q.rootHi >= 0 || q.rootPc >= 0 || q.loudSet || q.fitsMin >= 0 || !q.like.empty()) return false;  // K-478
  if (!q.pluginKinds.empty()) {
    bool ok = false;
    for (const auto& k : q.pluginKinds) {
      if (k == "plugin" || k == "plugins") ok = true;
      else if ((k == "instrument" || k == "instruments" || k == "generator" || k == "synth") && p.kind == PluginKind::Generator) ok = true;
      else if ((k == "effect" || k == "effects" || k == "fx") && p.kind == PluginKind::Effect) ok = true;
      else if (k == "notefx" && p.kind == PluginKind::NoteFx) ok = true;
    }
    if (!ok) return false;
  }
  const std::string cat = lower(p.category);
  for (const auto& t : q.tags) {
    const bool favTag = t == "fav" || t == "favourite" || t == "favorite" || t == "star" || t == "starred";
    if (favTag ? !favourite : cat.find(t) == std::string::npos) return false;
  }
  if (!q.words.empty()) {
    // J-94: former names and function words stay searchable (pluginKeywords).
    const std::string hay = lower(p.name) + " " + cat + " " + lower(p.type) + " " + pluginKeywords(p.type);
    for (const auto& w : q.words)
      if (hay.find(w) == std::string::npos) return false;
  }
  return true;
}

// ------------------------------------------------------------- preset tree

size_t PresetNode::count() const {
  size_t n = presets.size();
  for (const auto& f : folders) n += f.count();
  return n;
}

PresetNode buildPresetTree(const std::vector<PresetEntry>& entries) {
  PresetNode root;
  for (size_t i = 0; i < entries.size(); ++i) {
    PresetNode* node = &root;
    std::stringstream ss(entries[i].folder);
    for (std::string part; std::getline(ss, part, '/');) {
      if (part.empty()) continue;
      auto it = std::find_if(node->folders.begin(), node->folders.end(), [&](const PresetNode& n) { return n.name == part; });
      if (it == node->folders.end()) {
        node->folders.push_back(PresetNode{part, {}, {}});
        it = node->folders.end() - 1;
      }
      node = &*it;
    }
    node->presets.push_back(i);
  }
  // Sort folders and presets by name (case-insensitive), recursively.
  struct Sorter {
    const std::vector<PresetEntry>& e;
    void operator()(PresetNode& n) const {
      std::sort(n.folders.begin(), n.folders.end(), [](const PresetNode& a, const PresetNode& b) { return lower(a.name) < lower(b.name); });
      std::sort(n.presets.begin(), n.presets.end(), [this](size_t a, size_t b) { return lower(e[a].name) < lower(e[b].name); });
      for (auto& f : n.folders) (*this)(f);
    }
  };
  Sorter{entries}(root);
  return root;
}

std::vector<std::string> libraryTypes(const std::string& presetRoot) {
  std::vector<std::string> out;
  std::error_code ec;
  for (fs::directory_iterator it(presetRoot, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    if (!it->is_directory(e2)) continue;
    std::string n = it->path().filename().string();
    if (n.empty() || n[0] == '.' || n == "chains" || n == "automation" || n == "grooves") continue;
    out.push_back(presetTypeOfFolder(n));  // (an installed plugin's folder name holds its type as %XX)
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());  // (its older folder, named the type itself, too)
  return out;
}

// ------------------------------------------------------------- drop table

DropAction dropAction(const DropItem& item, DropTarget target, const std::string& targetType, bool targetUsesSample) {
  switch (item.kind) {
    case Kind::Audio:
      switch (target) {
        case DropTarget::Rack:
          if (targetType.empty()) return DropAction::NewSamplerChannel;
          // A row of an instrument that plays no sample (a synth, a pitch editor, a hosted plugin) keeps
          // it: the audio becomes a new Sampler channel right below that row.
          return targetUsesSample ? DropAction::ReplaceSample : DropAction::NewSamplerChannel;
        case DropTarget::Workspace: return DropAction::NewSamplerChannel;
        case DropTarget::Playlist: return DropAction::AudioClip;
        case DropTarget::Browser: return DropAction::None;
        case DropTarget::MixerTrack:
        case DropTarget::MixerSlot: return DropAction::ConvolverIR;
        case DropTarget::PluginWindow: return targetUsesSample ? DropAction::LoadSample : DropAction::None;
        case DropTarget::PianoRoll: return DropAction::None;
      }
      break;
    case Kind::Midi:
      switch (target) {
        case DropTarget::PianoRoll: return DropAction::ImportMidiNotes;
        case DropTarget::Playlist: return DropAction::MidiPatternClip;
        case DropTarget::Rack: return targetType.empty() ? DropAction::ImportMidiChannels : DropAction::ImportMidiNotes;  // J-97: a row takes the notes
        case DropTarget::Workspace: return DropAction::ImportMidiChannels;
        default: return DropAction::None;
      }
    case Kind::Project:
    case Kind::Flp:
      if (target == DropTarget::Rack || target == DropTarget::Playlist || target == DropTarget::Workspace)
        return DropAction::OpenProject;  // J-52: FL Studio projects open as projects
      return DropAction::None;
    case Kind::Preset:
      if (target == DropTarget::PluginWindow) return !targetType.empty() && targetType == item.pluginType ? DropAction::ApplyPreset : DropAction::None;
      if (item.pluginKind == PluginKind::Generator) {
        if (target == DropTarget::Rack && !targetType.empty()) return DropAction::ReplaceFromPreset;  // J-97: a channel row
        return target == DropTarget::Rack || target == DropTarget::Workspace ? DropAction::NewChannelFromPreset : DropAction::None;
      }
      if (item.pluginKind == PluginKind::Effect)
        return target == DropTarget::MixerTrack || target == DropTarget::MixerSlot ? DropAction::InsertEffectPreset : DropAction::None;
      return DropAction::None;
    case Kind::Chain:
      return target == DropTarget::MixerTrack || target == DropTarget::MixerSlot ? DropAction::ApplyChain : DropAction::None;
    case Kind::Folder:
      return target == DropTarget::Browser || target == DropTarget::Workspace ? DropAction::AddBrowserFolder : DropAction::None;
    case Kind::Layer:  // K-169: a layer preset makes a new layer with its children
      return target == DropTarget::Rack || target == DropTarget::Workspace ? DropAction::NewLayer : DropAction::None;
    case Kind::DrumKit:  // K-162: drum pad channels; onto a drum pad window it replaces that kit
      if (target == DropTarget::Rack || target == DropTarget::Workspace || target == DropTarget::Playlist) return DropAction::LoadDrumKit;
      return target == DropTarget::PluginWindow && targetType == "gl.pads" ? DropAction::LoadDrumKit : DropAction::None;
    case Kind::Image:  // J-184: a Pixel Tone window or channel row plays the picture
      return (target == DropTarget::PluginWindow || target == DropTarget::Rack) && targetType == "gl.pixeltone" ? DropAction::LoadPicture : DropAction::None;
    case Kind::Instrument:  // K-144: the Multisampler plays .sfz and .sf2 maps
      if (item.pluginType == kPatchPlayerItem) {  // K-333: SF2 files and their patches play on the Patch Player
        switch (target) {
          case DropTarget::Rack:
            if (targetType.empty()) return DropAction::NewPatchChannel;
            if (targetType == kPatchPlayerItem) return DropAction::LoadPatch;
            return DropAction::ReplaceWithPatchPlayer;
          case DropTarget::Workspace:
          case DropTarget::Playlist: return DropAction::NewPatchChannel;
          case DropTarget::PluginWindow:
            if (targetType == kPatchPlayerItem) return DropAction::LoadPatch;
            return targetType == "gl.multisampler" ? DropAction::LoadInstrumentMap : DropAction::None;  // as zones, as before
          default: return DropAction::None;
        }
      }
      switch (target) {
        case DropTarget::Rack:
          if (targetType.empty()) return DropAction::NewInstrumentChannel;
          return targetType == "gl.multisampler" ? DropAction::LoadInstrumentMap : DropAction::ReplaceWithInstrument;
        case DropTarget::Workspace:
        case DropTarget::Playlist: return DropAction::NewInstrumentChannel;
        case DropTarget::PluginWindow: return targetType == "gl.multisampler" ? DropAction::LoadInstrumentMap : DropAction::None;
        default: return DropAction::None;
      }
    default: break;
  }
  return DropAction::None;
}

const char* dropActionLabel(DropAction a) {
  switch (a) {
    case DropAction::None: return "";
    case DropAction::NewSamplerChannel: return "New sampler channel";
    case DropAction::AudioClip: return "Audio clip";
    case DropAction::LoadSample: return "Load sample";
    case DropAction::ConvolverIR: return "Convolver with this impulse";
    case DropAction::ApplyPreset: return "Load preset";
    case DropAction::NewChannelFromPreset: return "New channel from preset";
    case DropAction::InsertEffectPreset: return "Insert effect with preset";
    case DropAction::ApplyChain: return "Load effect chain";
    case DropAction::ImportMidiChannels: return "Import MIDI (new channels)";
    case DropAction::ImportMidiNotes: return "Import MIDI notes";
    case DropAction::OpenProject: return "Open project";
    case DropAction::ReplaceSample: return "Replace sample";
    case DropAction::MidiPatternClip: return "Import MIDI as a pattern clip";
    case DropAction::AddBrowserFolder: return "Add folder to the browser";
    case DropAction::ReplaceInstrument: return "Replace with a sampler";
    case DropAction::ReplaceFromPreset: return "Replace instrument from preset";
    case DropAction::LoadPicture: return "Load picture";
    case DropAction::NewInstrumentChannel: return "New Multisampler channel";
    case DropAction::LoadInstrumentMap: return "Load into the Multisampler";
    case DropAction::ReplaceWithInstrument: return "Replace with a Multisampler";
    case DropAction::NewLayer: return "New layer from preset";
    case DropAction::LoadDrumKit: return "Load drum kit";
    case DropAction::NewPatchChannel: return "New Patch Player channel";
    case DropAction::LoadPatch: return "Play this patch";
    case DropAction::ReplaceWithPatchPlayer: return "Replace with a Patch Player";
    case DropAction::NewScribeChannel: return "New Scribe";
  }
  return "";
}

// ----------------------------------------------------------------- indexer

// Bumped when the analysis changes (2: ACID tempo, 3: loop files' own tempo, key, tags and
// slices); older cached analyses are redone.
// 4: K-218, the sound kind, tempo and key heard in the audio. 5: K-478, the library's facts (type, one-shot
// or loop, root, ..., SoundFacts.h) and the likeness file. A version 4 cache still loads: its entries
// keep everything they had and get their facts in the background (stage B of run()).
constexpr double kCacheVersion = 5;
constexpr double kOldestKeptVersion = 4;
// K-478: an audio type the indexer is less sure of than this gives way to a clear kind word in the name.
constexpr double kNameWinsUnder = 0.6;

namespace {
// The facts fields of an entry (not its tempo, key or anything stage A found).
void copyFacts(const FileMeta& from, FileMeta& to) {
  to.factsVersion = from.factsVersion;
  to.type = from.type, to.typeConf = from.typeConf, to.shot = from.shot;
  to.root = from.root, to.pcMask = from.pcMask, to.beat0 = from.beat0, to.tone = from.tone;
  to.lufs = from.lufs, to.peakDb = from.peakDb, to.attackMs = from.attackMs, to.decayMs = from.decayMs;
  to.hasLike = from.hasLike, to.like = from.like;
}
uint64_t fnv1a(const std::string& s) {
  uint64_t h = 1469598103934665603ull;
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  return h;
}
std::string likenessPathOf(const std::string& cacheFile) {
  if (cacheFile.empty()) return {};
  return (fs::path(cacheFile).parent_path() / "browser-likeness.bin").string();
}
// browser-likeness.bin: "GLLIKE\0\0", u16 format (1), u16 dimensions (24), u32 count, then per entry
// u64 FNV-1a of its path, u64 size, i64 mtime, int8[24] (48 bytes). Little-endian.
constexpr char kLikeMagic[8] = {'G', 'L', 'L', 'I', 'K', 'E', 0, 0};
constexpr uint16_t kLikeFormat = 1;
constexpr size_t kLikeHeader = 16, kLikeRecord = 48;
void putLE(std::string& out, uint64_t v, int bytes) {
  for (int i = 0; i < bytes; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}
uint64_t getLE(const unsigned char* p, int bytes) {
  uint64_t v = 0;
  for (int i = 0; i < bytes; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
  return v;
}
}  // namespace

std::string Index::likenessFile() const {
  std::lock_guard<std::mutex> lk(mu_);
  return likenessPathOf(cacheFile_);
}

std::string Index::likenessBytes() const {
  std::string out(kLikeMagic, kLikeMagic + 8);
  putLE(out, kLikeFormat, 2);
  putLE(out, sound::kLikeDims, 2);
  const size_t countAt = out.size();
  putLE(out, 0, 4);
  uint32_t n = 0;
  for (const auto& [p, m] : entries_) {
    if (!m.hasLike || !m.analysed) continue;
    putLE(out, fnv1a(p), 8);
    putLE(out, m.size, 8);
    putLE(out, static_cast<uint64_t>(m.mtime), 8);
    for (int8_t v : m.like) out.push_back(static_cast<char>(v));
    ++n;
  }
  for (int i = 0; i < 4; ++i) out[countAt + static_cast<size_t>(i)] = static_cast<char>((n >> (8 * i)) & 0xff);
  return out;
}

void Index::applyLikeness(const std::string& data) {
  const auto* b = reinterpret_cast<const unsigned char*>(data.data());
  // A damaged or foreign file is ignored: the entries without a vector get one again (stage B).
  if (data.size() < kLikeHeader || std::memcmp(b, kLikeMagic, 8) != 0 || getLE(b + 8, 2) != kLikeFormat ||
      getLE(b + 10, 2) != static_cast<uint64_t>(sound::kLikeDims))
    return;
  const uint64_t n = getLE(b + 12, 4);
  if (data.size() != kLikeHeader + n * kLikeRecord) return;
  std::map<uint64_t, const unsigned char*> byHash;
  for (uint64_t i = 0; i < n; ++i) {
    const unsigned char* r = b + kLikeHeader + i * kLikeRecord;
    byHash[getLE(r, 8)] = r;
  }
  for (auto& [p, m] : entries_) {
    auto it = byHash.find(fnv1a(p));
    if (it == byHash.end()) continue;
    const unsigned char* r = it->second;
    if (getLE(r + 8, 8) != m.size || static_cast<int64_t>(getLE(r + 16, 8)) != m.mtime) continue;
    for (size_t k = 0; k < m.like.size(); ++k) m.like[k] = static_cast<int8_t>(r[24 + k]);
    m.hasLike = true;
  }
}

std::shared_ptr<const Index::LibrarySnapshot> Index::snapshot(double maxAgeSec) const {
  std::lock_guard<std::mutex> sl(snapMu_);
  const uint64_t g = gen_.load();
  const auto now = std::chrono::steady_clock::now();
  if (snap_ && (snap_->generation == g || (busy_.load() && now - snapAt_ < std::chrono::duration<double>(maxAgeSec)))) return snap_;
  auto s = std::make_shared<LibrarySnapshot>();
  {
    std::lock_guard<std::mutex> lk(mu_);
    s->generation = gen_.load();
    s->files.reserve(entries_.size());
    for (const auto& [p, m] : entries_) {
      if (m.kind != Kind::Audio) continue;
      SnapshotEntry e;
      e.path = p, e.type = m.type.empty() ? m.sound : m.type, e.typeConf = m.typeConf, e.shot = m.shot;
      e.root = m.root, e.pcMask = m.pcMask, e.tone = m.tone, e.seconds = m.seconds, e.bpm = m.bpm;
      e.hasLike = m.hasLike, e.like = m.like;
      s->files.push_back(std::move(e));
    }
  }
  s->prepare();
  snap_ = std::move(s);
  snapAt_ = now;
  return snap_;
}

Index::~Index() { stop(), endAsker(); }

void Index::setCacheFile(const std::string& file) {
  std::lock_guard<std::mutex> lk(mu_);
  cacheFile_ = file;
}

void Index::setRoots(const std::vector<std::pair<std::string, bool>>& roots) {
  std::lock_guard<std::mutex> lk(mu_);
  roots_ = roots;
}

void Index::setPace(const Pace& p) {
  std::lock_guard<std::mutex> lk(mu_);
  pace_ = p;
}

void Index::setListening(const Listening& l) {
  std::lock_guard<std::mutex> lk(mu_);
  listen_ = l;
}

void Index::rebuild() {
  stop();
  {
    std::lock_guard<std::mutex> lk(mu_);
    entries_.clear();
    for (const auto& [p, t] : tags_) {  // (as load() keeps a tagged file it has nothing else about)
      FileMeta m;
      m.path = p;
      m.kind = kindOf(p);
      m.tags = t;
      entries_[p] = std::move(m);
    }
  }
  ++gen_;
  start();
}

namespace {
int64_t steadyNs() {
  return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
}  // namespace

Index::Status Index::status() const {
  Status st;
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& [p, m] : entries_) {
      if (!listable(m.kind)) continue;
      ++st.files;
      if (m.kind != Kind::Audio) continue;
      ++st.audio;
      if (m.analysed && m.factsVersion >= sound::kFactsVersion) ++st.analysed;
      else if (listen_.quiet.covers(p)) ++st.quiet;
      else ++st.waiting;
    }
    st.off = !listen_.on;
  }
  st.onBattery = !st.off && onBattery_.load();
  st.busy = busy_.load();
  st.held = holdUntil_.load() > steadyNs();
  st.capReached = capReached_.load();
  return st;
}

void Index::holdFor(double seconds) {
  const int64_t until = steadyNs() + static_cast<int64_t>(seconds * 1e9);
  int64_t cur = holdUntil_.load();
  while (until > cur && !holdUntil_.compare_exchange_weak(cur, until)) {
  }
}

bool Index::sleepFor(double seconds) {
  if (seconds <= 0) return !cancel_;
  std::unique_lock<std::mutex> lk(sleepMu_);
  wake_.wait_for(lk, std::chrono::duration<double>(seconds), [this] { return cancel_.load(); });
  gl::threads::woke();  // K-142: CPU report
  return !cancel_;
}

bool Index::rest(std::chrono::steady_clock::time_point t0, double minGap) {
  if (cancel_) return false;
  const Pace& p = runPace_;
  if (p.filesPerSec > 0 || p.walkPerSec > 0 || p.share < 1) {
    const double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double byShare = p.share > 0 && p.share < 1 ? spent * (1.0 / p.share - 1.0) : 0.0;
    const double wait = std::max(minGap - spent, byShare);
    if (wait > 0) {
      ++rests_;
      if (!sleepFor(std::min(wait, 2.0))) return false;
    }
  }
  while (holdUntil_.load() > steadyNs()) {  // the song plays, the user drags: wait (re-checked)
    ++rests_;
    if (!sleepFor(0.1)) return false;
  }
  return !cancel_;
}

void Index::start() {
  stop();
  std::vector<std::pair<std::string, bool>> roots;
  {
    std::lock_guard<std::mutex> lk(mu_);
    roots = roots_;
    runPace_ = pace_;
    runListen_ = listen_;
  }
  cancel_ = false;
  busy_ = true;
  done_ = 0;
  pending_ = 0;
  worker_ = std::thread([this, roots]() { gl::threads::setName("gl-index"); run(roots); });
}

void Index::stop() {
  {
    std::lock_guard<std::mutex> lk(sleepMu_);  // (a resting worker sees it at once)
    cancel_ = true;
  }
  wake_.notify_all();
  if (worker_.joinable()) {
    if (worker_.get_id() == std::this_thread::get_id()) {
      worker_.detach();
    } else {
      // The worker runs as a background job: on a busy machine it may not get a core again for
      // seconds (Windows: about 4 s), so it is lifted to normal scheduling until it has ended.
      platform::ThreadLift lift(worker_);
      gl::threads::safeJoin(worker_);
    }
  }
  busy_ = false;
}

void Index::stopAtExit() {
  static std::atomic<Index*> target{nullptr};
  Index* none = nullptr;
  if (!target.compare_exchange_strong(none, this)) return;
  std::atexit([] {
    if (Index* ix = target.load()) ix->stop(), ix->endAsker();
  });
}

void Index::waitIdle() {
  if (worker_.joinable()) worker_.join();
  busy_ = false;
}

bool applyLoopFacts(const std::string& path, FileMeta& m) {
  loopfile::Info li;
  if (remotefs::isRemote(path) || !loopfile::read(path, li)) return false;
  m.fileTags = li.tags;
  m.slices = li.format == loopfile::Format::Sliced ? static_cast<int>(li.slices.size()) : 0;
  if (li.loop && li.bpm > 0) {
    double bpm = li.bpm;
    // WAV loops keep the browser's tempo range (as wavAcidTempo folds it).
    if (li.format == loopfile::Format::Wav) {
      while (bpm < 70) bpm *= 2;
      while (bpm > 180) bpm /= 2;
    }
    m.bpm = std::round(bpm * 100) / 100;
  }
  if (li.format == loopfile::Format::Tagged || li.format == loopfile::Format::Sliced) {
    if (!li.loop) m.bpm = 0;  // a one-shot: no tempo, whatever its name says
  }
  if (li.key >= 0) {
    m.key = li.key;
    m.minor = li.minor;
  }
  return true;
}

FileMeta Index::describe(const std::string& path, bool analyse) {
  FileMeta m;
  m.path = path;
  m.kind = kindOf(path);
  std::error_code ec;
  m.size = static_cast<uint64_t>(fs::file_size(path, ec));
  if (ec) m.size = 0;
  m.mtime = static_cast<int64_t>(fileMtime(path));
  const std::vector<std::string> parts = tailParts(path, 1);
  const std::string name = parts.empty() ? std::string() : parts[0];
  if (m.kind == Kind::Audio) {
    m.bpm = bpmFromName(name);
    keyFromName(name, m.key, m.minor);
    // K-161: a loop file's own facts win over its name (sliced and tagged loops are small and
    // read at once; other formats when analysed).
    const std::string ext = extOf(path);
    if (analyse || ext == ".rx2" || ext == ".caf") applyLoopFacts(path, m);
  }
  if (analyse && m.kind == Kind::Audio) {
    m.analysed = true;
    if (m.size > 0 && m.size < (96u << 20)) {
      if (SamplePtr s = loadSample(path)) {
        m.seconds = s->seconds();
        m.rate = s->sampleRate;
        m.channels = s->left == s->right ? 1 : 2;
        m.peaks = encodePeaks(computePeaks(s->left, s->right, 64));
        if (m.bpm <= 0 && m.fileTags.empty()) m.bpm = wavAcidTempo(path);
        if (m.bpm <= 0 && m.fileTags.empty()) {
          const auto tags = autoTags(path);
          if (std::find(tags.begin(), tags.end(), "loop") != tags.end()) m.bpm = bpmFromLength(m.seconds);
        }
        // K-218: what the audio itself says (this runs on the indexer's thread; cached).
        std::vector<float> mono(s->left.size());
        const std::vector<float>& rv = s->right.vec();
        for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (s->left[i] + (i < rv.size() ? rv[i] : s->left[i]));
        const sound::Analysis an = sound::analyse(mono, s->sampleRate, m.seconds);
        m.sound = an.kind;
        const bool oneShot = !m.fileTags.empty() && m.bpm <= 0;  // the file says it is not a loop
        if (m.bpm <= 0 && !oneShot && an.bpm > 0)  // (one-shots have too few onsets to give one)
          m.bpm = an.bpm, m.bpmHeard = true;
        if (m.key < 0 && an.key >= 0) m.key = an.key, m.minor = an.minor, m.keyHeard = true;
        applyFacts(m, s->left, rv, s->sampleRate);  // K-478: the facts from the same decode
      }
    }
  }
  return m;
}

void Index::applyFacts(FileMeta& m, const std::vector<float>& left, const std::vector<float>& right, double rate) {
  sound::FactsInput in;
  in.left = left.data();
  in.right = right.size() == left.size() && right.data() != left.data() ? right.data() : nullptr;
  in.frames = left.size();
  in.rate = rate;
  in.k218.kind = m.sound;
  in.bpm = m.bpm;
  const std::vector<std::string> named = autoTags(m.path);
  in.nameSaysLoop = std::find(named.begin(), named.end(), "loop") != named.end();
  in.fileSaysOneShot = !m.fileTags.empty() && m.bpm <= 0;
  const sound::Facts f = sound::describe(in);
  m.type = f.kind, m.typeConf = f.kindConf, m.shot = f.shot, m.root = f.root, m.pcMask = f.pcMask;
  m.beat0 = f.beat0, m.tone = f.tone, m.lufs = f.lufs, m.peakDb = f.peakDb, m.attackMs = f.attackMs, m.decayMs = f.decayMs;
  m.hasLike = f.hasLike, m.like = f.like;
  // The audio unsure, the name clear: one kind word in the name or its folders decides.
  if (!m.type.empty() && m.typeConf < kNameWinsUnder) {
    const auto& known = sound::knownKinds();
    std::string only;
    int count = 0;
    for (const std::string& t : named)
      if (std::find(known.begin(), known.end(), t) != known.end()) only = t, ++count;
    if (count == 1) m.type = only, m.typeConf = static_cast<float>(kNameWinsUnder);
  }
  m.factsVersion = sound::kFactsVersion;
}

bool Index::analyseNow(const std::string& path, FileMeta* out) {
  if (kindOf(path) != Kind::Audio) return false;
  FileMeta m = describe(path, true);
  m.tags = tagsOf(path);
  put(m);
  if (out) *out = m;
  return true;
}

void Index::analyseSoon(const std::string& path) {
  std::lock_guard<std::mutex> lk(askMu_);
  if (path.empty() || path == askNow_) {
    askNext_.clear();
    return;
  }
  if (asking_) {
    askNext_ = path;
    return;
  }
  if (asker_.joinable()) gl::threads::safeJoin(asker_);  // (it has ended: this does not wait)
  asking_ = true;
  askNow_ = path;
  asker_ = std::thread([this, now = path]() mutable {
    gl::threads::setName("gl-index-ask");
    while (!now.empty()) {
      analyseNow(now);
      std::lock_guard<std::mutex> l(askMu_);
      askNow_.swap(askNext_);
      askNext_.clear();
      now = askNow_;
      asking_ = !now.empty();
      ++gen_;  // (a list that asked during the last file reads again)
    }
  });
}

bool Index::analysing(const std::string& path) const {
  std::lock_guard<std::mutex> lk(askMu_);
  return !path.empty() && (path == askNow_ || path == askNext_);
}

void Index::endAsker() {
  {
    std::lock_guard<std::mutex> lk(askMu_);
    askNext_.clear();
  }
  if (asker_.joinable()) gl::threads::safeJoin(asker_);
}

void Index::put(const FileMeta& m) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    FileMeta c = m;
    c.path = keyOf(m.path);
    if (auto t = tags_.find(c.path); t != tags_.end()) c.tags = t->second;
    const std::string key = c.path;
    entries_[key] = std::move(c);
  }
  ++gen_;
}

bool Index::lookup(const std::string& pathIn, FileMeta& out) const {
  const std::string path = keyOf(pathIn);
  std::lock_guard<std::mutex> lk(mu_);
  auto it = entries_.find(path);
  if (it == entries_.end()) return false;
  out = it->second;
  return true;
}

size_t Index::size() const {
  std::lock_guard<std::mutex> lk(mu_);
  return entries_.size();
}

namespace {
// Ranking works on squared distances. A different type adds more than any two vectors can differ by
// (24 dimensions of at most 254 steps), so other types come after; a different one-shot / loop adds a
// little.
constexpr float kOtherTypePenalty = 1000.0f;
constexpr float kOtherShotPenalty = 0.25f;
bool percussiveType(const std::string& t) { return sound::isPercussive(t) || t == "clap" || t == "tom" || t == "riser"; }
float likeScore(const std::string& tt, sound::Shot ts, const sound::LikeVector& tl, const std::string& ct, sound::Shot cs,
                const sound::LikeVector& cl, bool anyType) {
  float d = sound::likeDistanceSq(tl, cl, sound::likeWeights(percussiveType(tt)));
  if (!anyType && ct != tt) d += kOtherTypePenalty;
  if (ts != sound::Shot::Unknown && cs != sound::Shot::Unknown && ts != cs) d += kOtherShotPenalty;
  return d;
}
}  // namespace

fit::Sound fitSound(const FileMeta& m) {
  fit::Sound s;
  const std::string& t = m.type.empty() ? m.sound : m.type;
  s.loop = m.shot == sound::Shot::Loop || (m.shot == sound::Shot::Unknown && m.bpm > 0);
  s.bpm = m.bpm;
  s.bpmHeard = m.bpmHeard;
  s.keyHeard = m.keyHeard;
  if (percussiveType(t)) return s;  // drums have no key (a stray note in a click is not one)
  if (m.pcMask != 0) s.pcMask = static_cast<uint16_t>(m.pcMask & 0x0FFF);
  else if (m.root >= 0) s.pcMask = static_cast<uint16_t>(1u << (m.root % 12));
  else if (m.key >= 0) s.pcMask = sound::scaleMask(m.key, m.minor);
  return s;
}

void Index::LibrarySnapshot::prepare() {
  likes.resize(files.size());
  typeIds.resize(files.size());
  shots.resize(files.size());
  hasLike.resize(files.size());
  std::map<std::string, uint16_t> ids;
  for (size_t i = 0; i < files.size(); ++i) {
    likes[i] = files[i].like;
    typeIds[i] = ids.emplace(files[i].type, static_cast<uint16_t>(ids.size())).first->second;
    shots[i] = static_cast<uint8_t>(files[i].shot);
    hasLike[i] = files[i].hasLike;
  }
}

std::string packOf(const std::string& path) {
  const fs::path p(path);
  return p.parent_path().parent_path().string();
}

std::vector<size_t> similar(const Index::LibrarySnapshot& snap, const std::string& pathIn, const LikeOptions& opt) {
  std::vector<size_t> out;
  const std::string path = keyOf(pathIn);
  auto it = std::lower_bound(snap.files.begin(), snap.files.end(), path, [](const Index::SnapshotEntry& e, const std::string& p) { return e.path < p; });
  if (it == snap.files.end() || it->path != path || !it->hasLike) return out;
  const Index::SnapshotEntry& t = *it;
  const std::string pack = opt.samePack ? packOf(t.path) : std::string();
  const auto& w = sound::likeWeights(percussiveType(t.type));
  const size_t self = static_cast<size_t>(it - snap.files.begin());
  const bool flat = snap.likes.size() == snap.files.size();  // prepared (snapshot() always is)
  const uint16_t tid = flat ? snap.typeIds[self] : 0;
  const uint8_t tshot = static_cast<uint8_t>(t.shot);
  // The nearest so far, the farthest of them on top.
  std::vector<std::pair<float, size_t>> best;
  if (opt.limit == 0) return out;
  best.reserve(std::min(opt.limit, snap.files.size()));
  for (size_t i = 0; i < snap.files.size(); ++i) {
    if (i == self) continue;
    bool has, sameType;
    uint8_t cshot;
    const sound::LikeVector* cl;
    if (flat) {
      has = snap.hasLike[i], sameType = snap.typeIds[i] == tid, cshot = snap.shots[i], cl = &snap.likes[i];
    } else {
      const Index::SnapshotEntry& c = snap.files[i];
      has = c.hasLike, sameType = c.type == t.type, cshot = static_cast<uint8_t>(c.shot), cl = &c.like;
    }
    if (!has) continue;
    if (opt.samePack && packOf(snap.files[i].path) != pack) continue;
    // Farther than the farthest kept: out as soon as that shows, for most sounds before their vector is read.
    const float enough = best.size() == opt.limit ? best.front().first : std::numeric_limits<float>::infinity();
    const bool otherType = !opt.anyType && !sameType;
    if (otherType && kOtherTypePenalty > enough) continue;
    float d = sound::likeDistanceSq(t.like, *cl, w, enough);
    if (otherType) d += kOtherTypePenalty;
    if (tshot != 0 && cshot != 0 && tshot != cshot) d += kOtherShotPenalty;
    const std::pair<float, size_t> x{d, i};
    if (best.size() < opt.limit) {
      best.push_back(x);
      std::push_heap(best.begin(), best.end());
    } else if (x < best.front()) {
      std::pop_heap(best.begin(), best.end());
      best.back() = x;
      std::push_heap(best.begin(), best.end());
    }
  }
  std::sort_heap(best.begin(), best.end());
  for (const auto& x : best) out.push_back(x.second);
  return out;
}

std::string Index::likeTarget(const std::string& like) const {
  const std::string path = keyOf(like);
  if (like.empty() || entries_.count(path)) return path;
  const std::string want = lower(like);
  const FileMeta* named = nullptr;
  for (const auto& [p, m] : entries_) {
    if (m.kind != Kind::Audio) continue;
    const auto parts = tailParts(p, 1);
    const std::string name = parts.empty() ? std::string() : lower(parts[0]);
    if (name != want && (name.size() <= want.size() || name[want.size()] != '.' || name.compare(0, want.size(), want) != 0)) continue;
    if (!named || (m.hasLike && !named->hasLike)) named = &m;
  }
  return named ? named->path : path;
}

std::vector<FileMeta> Index::search(const Query& q, size_t limit) const {
  std::vector<FileMeta> out;
  if (!q.like.empty()) {  // K-478: more like this, nearest first
    std::vector<std::pair<float, const FileMeta*>> scored;  // (the few that are listed are copied, not all)
    {
      std::lock_guard<std::mutex> lk(mu_);
      const std::string target = likeTarget(q.like);
      auto t = entries_.find(target);
      if (t == entries_.end() || !t->second.hasLike) return out;
      const FileMeta& tm = t->second;
      const std::string tt = tm.type.empty() ? tm.sound : tm.type;
      const std::string pack = q.likeSamePack ? packOf(target) : std::string();
      Query rest = q;
      rest.like.clear();
      for (const auto& [p, m] : entries_) {
        if (p == target || !m.hasLike || !listable(m.kind) || !matches(m, rest)) continue;
        if (q.fitsMin >= 0 && fit::fit(fitSound(m), song_, false).score + 1e-6f < q.fitsMin) continue;
        if (q.likeSamePack && packOf(p) != pack) continue;
        if (q.likeOwnType && !tt.empty() && (m.type.empty() ? m.sound : m.type) != tt) continue;
        scored.push_back({likeScore(tt, tm.shot, tm.like, m.type.empty() ? m.sound : m.type, m.shot, m.like, q.likeAnyType), &m});
      }
      const size_t n = std::min(limit, scored.size());
      std::partial_sort(scored.begin(), scored.begin() + static_cast<long>(n), scored.end(),
                        [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second->path < b.second->path; });
      for (size_t i = 0; i < n; ++i) out.push_back(*scored[i].second);
    }
    return out;
  }
  if (q.fitsMin >= 0) {  // K-478 L3: fits the song, best first
    std::vector<std::pair<float, FileMeta>> scored;
    {
      std::lock_guard<std::mutex> lk(mu_);
      for (const auto& [p, m] : entries_) {
        if (!listable(m.kind) || !matches(m, q)) continue;
        const float sc = fit::fit(fitSound(m), song_, false).score;
        if (sc + 1e-6f >= q.fitsMin) scored.push_back({sc, m});
      }
    }
    const size_t n = std::min(limit, scored.size());
    std::partial_sort(scored.begin(), scored.begin() + static_cast<long>(n), scored.end(),
                      [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second.path < b.second.path; });
    for (size_t i = 0; i < n; ++i) out.push_back(std::move(scored[i].second));
    return out;
  }
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& [p, m] : entries_) {
      if (!listable(m.kind) || !matches(m, q)) continue;
      out.push_back(m);
      if (out.size() >= limit * 4) break;  // enough to sort and cut
    }
  }
  std::sort(out.begin(), out.end(), [](const FileMeta& a, const FileMeta& b) {
    // Plain string work: a stored path need not convert to the system code page (Windows).
    auto nameOf = [](const std::string& p) {
      const auto parts = tailParts(p, 1);
      return parts.empty() ? std::string() : lower(parts[0]);
    };
    const std::string na = nameOf(a.path), nb = nameOf(b.path);
    return na != nb ? na < nb : a.path < b.path;
  });
  if (out.size() > limit) out.resize(limit);
  return out;
}

void Index::setSongContext(const fit::SongContext& c) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (song_ == c) return;
    song_ = c;
  }
  ++gen_;  // the fits: results change
}

fit::SongContext Index::songContext() const {
  std::lock_guard<std::mutex> lk(mu_);
  return song_;
}

void Index::setTags(const std::string& pathIn, std::vector<std::string> tags) {
  const std::string path = keyOf(pathIn);
  for (auto& t : tags) {
    t = lower(t);
    t.erase(std::remove_if(t.begin(), t.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) || c == ','; }), t.end());
  }
  tags.erase(std::remove(tags.begin(), tags.end(), std::string()), tags.end());
  std::sort(tags.begin(), tags.end());
  tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (tags.empty()) tags_.erase(path);
    else tags_[path] = tags;
    auto it = entries_.find(path);
    if (it == entries_.end()) {
      FileMeta m;
      m.path = path;
      m.kind = kindOf(path);
      it = entries_.emplace(path, m).first;
    }
    it->second.tags = tags;
  }
  ++gen_;
  save();
}

std::vector<std::string> Index::tagsOf(const std::string& path) const {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = tags_.find(keyOf(path));
  return it == tags_.end() ? std::vector<std::string>{} : it->second;
}

void Index::movePath(const std::string& fromIn, const std::string& toIn) {
  const std::string from = keyOf(fromIn), to = toIn.empty() ? std::string() : keyOf(toIn);
  if (from.empty() || from == to) return;
  // `p` equal to `from` or inside it -> its new key ("" when forgotten); nullopt-like flag in `hit`.
  auto mapKey = [&](const std::string& p, bool& hit) -> std::string {
    hit = false;
    if (p == from) {
      hit = true;
      return to;
    }
    const size_t n = fileops::matchedLength(p, from);  // K-32: another spelling of one path on this file system
    if (n != std::string::npos) {
      hit = true;
      return to.empty() ? std::string() : to + p.substr(n);
    }
    return p;
  };
  bool changed = false;
  {
    std::lock_guard<std::mutex> lk(mu_);
    std::map<std::string, FileMeta> moved;
    for (auto it = entries_.begin(); it != entries_.end();) {
      bool hit = false;
      std::string k = mapKey(it->first, hit);
      if (!hit) {
        ++it;
        continue;
      }
      if (!k.empty()) {
        FileMeta m = std::move(it->second);
        m.path = k;
        moved[k] = std::move(m);
      }
      it = entries_.erase(it);
      changed = true;
    }
    for (auto& [k, m] : moved) entries_[k] = std::move(m);
    std::map<std::string, std::vector<std::string>> movedTags;
    for (auto it = tags_.begin(); it != tags_.end();) {
      bool hit = false;
      std::string k = mapKey(it->first, hit);
      if (!hit) {
        ++it;
        continue;
      }
      if (!k.empty()) movedTags[k] = std::move(it->second);
      it = tags_.erase(it);
      changed = true;
    }
    for (auto& [k, t] : movedTags) tags_[k] = std::move(t);
  }
  if (!changed) return;
  ++gen_;
  save();
}

std::vector<std::pair<std::string, int>> Index::tagCounts(size_t limit) const {
  std::map<std::string, int> n;
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& [p, m] : entries_) {
      std::set<std::string> mine(m.fileTags.begin(), m.fileTags.end());
      if (auto t = tags_.find(p); t != tags_.end()) mine.insert(t->second.begin(), t->second.end());
      for (std::string& t : autoTags(m.path)) mine.insert(std::move(t));
      if (!m.sound.empty()) mine.insert(m.sound);  // K-218
      for (const std::string& t : mine)
        if (!t.empty() && t != "starred") ++n[t];
    }
  }
  std::vector<std::pair<std::string, int>> out(n.begin(), n.end());
  std::stable_sort(out.begin(), out.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
  if (out.size() > limit) out.resize(limit);
  return out;
}

std::vector<std::pair<std::string, int>> Index::typeCounts() const {
  std::map<std::string, int> n;
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& [p, m] : entries_) {
      const std::string& t = !m.type.empty() ? m.type : m.sound;
      if (!t.empty()) ++n[t];
    }
  }
  std::vector<std::pair<std::string, int>> out(n.begin(), n.end());
  std::stable_sort(out.begin(), out.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
  return out;
}

std::vector<std::string> Index::allTags() const {
  std::set<std::string> s;
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& [p, t] : tags_) s.insert(t.begin(), t.end());
  }
  return {s.begin(), s.end()};
}

bool Index::save() const {
  Json root = Json::makeObject();
  std::string file, like;
  {
    std::lock_guard<std::mutex> lk(mu_);
    file = cacheFile_;
    if (file.empty()) return false;
    root.object["format"] = Json::makeString("gridline-browser-index");
    root.object["version"] = Json::makeNumber(kCacheVersion);
    Json files = Json::makeObject();
    for (const auto& [p, m] : entries_) {
      if (!m.analysed) continue;
      Json e = Json::makeObject();
      e.object["s"] = Json::makeNumber(static_cast<double>(m.size));
      e.object["m"] = Json::makeNumber(static_cast<double>(m.mtime));
      if (m.seconds > 0) e.object["sec"] = Json::makeNumber(std::round(m.seconds * 1000) / 1000);
      if (m.rate > 0) e.object["rate"] = Json::makeNumber(m.rate);
      if (m.channels > 0) e.object["ch"] = Json::makeNumber(m.channels);
      if (m.bpm > 0) e.object["bpm"] = Json::makeNumber(m.bpm);
      if (m.key >= 0) e.object["key"] = Json::makeNumber(m.key + (m.minor ? 12 : 0));
      if (!m.peaks.empty()) e.object["peaks"] = Json::makeString(m.peaks);
      if (!m.fileTags.empty()) {
        Json ft = Json::makeArray();
        for (const auto& x : m.fileTags) ft.array.push_back(Json::makeString(x));
        e.object["ft"] = std::move(ft);
      }
      if (m.slices > 0) e.object["sl"] = Json::makeNumber(m.slices);
      if (!m.sound.empty()) e.object["snd"] = Json::makeString(m.sound);
      if (m.bpmHeard || m.keyHeard) e.object["heard"] = Json::makeNumber((m.bpmHeard ? 1 : 0) + (m.keyHeard ? 2 : 0));
      if (m.factsVersion > 0) {  // K-478 (short keys: the cache holds tens of thousands of entries)
        auto r2 = [](double v) { return std::round(v * 100) / 100; };
        e.object["fv"] = Json::makeNumber(m.factsVersion);
        if (!m.type.empty()) e.object["ty"] = Json::makeString(m.type), e.object["tc"] = Json::makeNumber(r2(m.typeConf));
        if (m.shot != sound::Shot::Unknown) e.object["sh"] = Json::makeNumber(static_cast<int>(m.shot));
        if (m.root >= 0) e.object["rt"] = Json::makeNumber(m.root);
        if (m.pcMask) e.object["pm"] = Json::makeNumber(m.pcMask);
        if (m.beat0 >= 0) e.object["b0"] = Json::makeNumber(std::round(m.beat0 * 1000) / 1000);
        if (m.tone >= 0) e.object["tn"] = Json::makeNumber(r2(m.tone));
        if (m.lufs > -144) e.object["lu"] = Json::makeNumber(std::round(m.lufs * 10) / 10);
        if (m.peakDb > -144) e.object["pk"] = Json::makeNumber(std::round(m.peakDb * 10) / 10);
        if (m.attackMs >= 0) e.object["at"] = Json::makeNumber(std::round(m.attackMs));
        if (m.decayMs >= 0) e.object["dc"] = Json::makeNumber(std::round(m.decayMs));
      }
      files.object[p] = std::move(e);
    }
    root.object["files"] = std::move(files);
    Json tags = Json::makeObject();
    for (const auto& [p, t] : tags_) {
      Json a = Json::makeArray();
      for (const auto& x : t) a.array.push_back(Json::makeString(x));
      tags.object[p] = std::move(a);
    }
    root.object["tags"] = std::move(tags);
    like = likenessBytes();
  }
  // The disk is written outside the lock: the browser's lookups never wait on it.
  std::error_code ec;
  fs::create_directories(fs::path(file).parent_path(), ec);
  writeFileAtomic(likenessPathOf(file), like);
  return writeFileAtomic(file, jsonStringify(root, 0));
}

bool Index::load() {
  std::string file;
  {
    std::lock_guard<std::mutex> lk(mu_);
    file = cacheFile_;
  }
  std::ifstream in(file, std::ios::binary);
  if (!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  Json j;
  if (!jsonParseOrMend(ss.str(), j, "Browser index") || j.text("format") != "gridline-browser-index") return false;
  std::string like;
  if (std::ifstream lf(likenessPathOf(file), std::ios::binary); lf)
    like.assign(std::istreambuf_iterator<char>(lf), std::istreambuf_iterator<char>());
  std::lock_guard<std::mutex> lk(mu_);
  if (const Json* t = j.find("tags"); t && t->is(Json::Type::Object))
    for (const auto& [p, a] : t->object) {
      std::vector<std::string> v;
      for (const auto& x : a.array)
        if (x.is(Json::Type::String)) v.push_back(x.str);
      if (!v.empty()) tags_[p] = v;
    }
  // Older analyses are redone; a version 4 cache keeps its entries (their facts come in stage B).
  if (const Json* f = j.find("files"); f && f->is(Json::Type::Object) && j.num("version") >= kOldestKeptVersion)
    for (const auto& [p, e] : f->object) {
      FileMeta m;
      m.path = p;
      m.kind = kindOf(p);
      m.analysed = true;
      m.size = jsonInt<uint64_t>(e.num("s"));
      m.mtime = jsonInt<int64_t>(e.num("m"));
      m.seconds = e.num("sec");
      m.rate = e.num("rate");
      m.channels = jsonInt<int>(e.num("ch"));
      m.bpm = e.num("bpm");
      int k = jsonInt<int>(e.num("key", -1));
      if (k >= 0 && k < 24) m.key = k % 12, m.minor = k >= 12;
      m.peaks = e.text("peaks");
      if (const Json* ft = e.find("ft"); ft && ft->is(Json::Type::Array))
        for (const auto& x : ft->array)
          if (x.is(Json::Type::String)) m.fileTags.push_back(x.str);
      m.slices = jsonInt<int>(e.num("sl"));
      m.sound = e.text("snd");
      const int heard = jsonInt<int>(e.num("heard"));
      m.bpmHeard = heard & 1, m.keyHeard = (heard & 2) != 0;
      m.factsVersion = jsonInt<int>(e.num("fv"));
      if (m.factsVersion > 0) {
        m.type = e.text("ty");
        m.typeConf = static_cast<float>(e.num("tc"));
        const int sh = jsonInt<int>(e.num("sh"));
        m.shot = sh >= 0 && sh <= 3 ? static_cast<sound::Shot>(sh) : sound::Shot::Unknown;
        m.root = jsonInt<int>(e.num("rt", -1));
        m.pcMask = static_cast<uint16_t>(jsonInt<int>(e.num("pm")) & 0xfff);
        m.beat0 = static_cast<float>(e.num("b0", -1));
        m.tone = static_cast<float>(e.num("tn", -1));
        m.lufs = static_cast<float>(e.num("lu", -144));
        m.peakDb = static_cast<float>(e.num("pk", -144));
        m.attackMs = static_cast<float>(e.num("at", -1));
        m.decayMs = static_cast<float>(e.num("dc", -1));
      }
      if (auto t = tags_.find(p); t != tags_.end()) m.tags = t->second;
      entries_[p] = std::move(m);
    }
  for (const auto& [p, t] : tags_)
    if (!entries_.count(p)) {
      FileMeta m;
      m.path = p;
      m.kind = kindOf(p);
      m.tags = t;
      entries_[p] = std::move(m);
    }
  applyLikeness(like);
  ++gen_;
  return true;
}

void Index::run(std::vector<std::pair<std::string, bool>> roots) {
  struct Todo {
    std::string path;
    bool analyse;
  };
  std::vector<Todo> todo;
  std::set<std::string> seen;
  bool changed = false;
  // GitHub #66: nobody waits for the index: it runs as a background job and keeps to its pace
  // (Pace, holdFor), so a first run on a large library never takes a core from the music or the
  // interface. A cancelled pass keeps what it found (saved below); the next one goes on from there.
  lowPriority_ = platform::backgroundThisThread();
  // (on a busy machine the thread may get here only after a stop: its lift came first, and the line
  // above undid it, so the thread lifts itself; stop() sets cancel_ before it lifts)
  if (cancel_) platform::normalThisThread();
  const double walkGap = runPace_.walkPerSec > 0 ? 64.0 / runPace_.walkPerSec : 0.0;
  const double fileGap = runPace_.filesPerSec > 0 ? 1.0 / runPace_.filesPerSec : 0.0;
  // K-478 B5/B6: asked before each sound; false ends the listening of this pass.
  const auto quiet = [&](const std::string& p) { return !runListen_.on || (!runListen_.quiet.empty() && runListen_.quiet.covers(p)); };
  auto askAt = std::chrono::steady_clock::time_point{};
  const auto listening = [&] {
    if (cancel_ || !runListen_.on) return false;
    const auto now = std::chrono::steady_clock::now();
    if (runListen_.mayUsePower && now >= askAt) {
      askAt = now + std::chrono::seconds(5);
      onBattery_ = !runListen_.mayUsePower();
    }
    return !onBattery_.load();
  };
  onBattery_ = false;
  auto lap = std::chrono::steady_clock::now();
  size_t walked = 0;
  rest(lap, 0);  // (a hold already asked for: nothing starts while the song plays)
  // 1. Walk: register every listable file at once (search works right away).
  for (const auto& [root, analyse] : roots) {
    if (cancel_) break;
    // K-42: a web or network drive is never walked or analysed (each file read would download it);
    // the browser's tree lists its folders one at a time as they are opened.
    if (remotefs::isRemote(root)) continue;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) continue;
    remotefs::countWalk();
    std::vector<FileMeta> batch;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
      if (cancel_ || seen.size() >= kMaxFiles) break;
      if ((++walked & 63) == 0) {
        if (!rest(lap, walkGap)) break;
        lap = std::chrono::steady_clock::now();
      }
      const std::string name = it->path().filename().string();
      if (name.empty() || name[0] == '.') {
        std::error_code e2;
        if (it->is_directory(e2)) it.disable_recursion_pending();
        continue;
      }
      std::error_code e2;
      if (!it->is_regular_file(e2)) continue;
      const std::string p = keyOf(it->path().string());
      const Kind k = kindOf(p);
      if (!listable(k) || !seen.insert(p).second) continue;
      const uint64_t size = static_cast<uint64_t>(it->file_size(e2));
      const int64_t mtime = static_cast<int64_t>(fileMtime(it->path()));
      FileMeta old;
      bool have = false;
      {
        std::lock_guard<std::mutex> lk(mu_);
        auto f = entries_.find(p);
        if (f != entries_.end()) old = f->second, have = true;
      }
      const bool fresh = have && old.size == size && old.mtime == mtime;
      if (fresh && (old.analysed || !(analyse && k == Kind::Audio))) continue;
      FileMeta m = describe(p, false);
      if (fresh) m = old;
      batch.push_back(m);
      changed = true;
      if (analyse && k == Kind::Audio && !quiet(p)) todo.push_back({p, true});
      if (batch.size() >= 256) {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& b : batch) {
          if (auto t = tags_.find(b.path); t != tags_.end()) b.tags = t->second;
          entries_[b.path] = b;
        }
        batch.clear();
        ++gen_;
      }
    }
    std::lock_guard<std::mutex> lk(mu_);
    for (auto& b : batch) {
      if (auto t = tags_.find(b.path); t != tags_.end()) b.tags = t->second;
      entries_[b.path] = b;
    }
    ++gen_;
  }
  // Files under a walked root that are gone.
  if (!cancel_) {
    std::lock_guard<std::mutex> lk(mu_);
    for (auto it = entries_.begin(); it != entries_.end();) {
      bool under = false;
      for (const auto& r : roots) {
        const std::string pre = keyOf((fs::path(r.first) / "").string());
        if (it->first.compare(0, pre.size(), pre) == 0) under = true;
      }
      if (under && !seen.count(it->first) && !tags_.count(it->first)) {
        it = entries_.erase(it);
        changed = true;
      } else {
        ++it;
      }
    }
    ++gen_;
  }
  if (changed && !cancel_) save();  // what the walk found survives a pass cut short
  if (!cancel_) capReached_ = seen.size() >= kMaxFiles;  // K-478 L5: library_status says so
  // 2. Analyse new / changed audio.
  pending_ = todo.size();
  size_t sinceSave = 0;
  auto lastSave = std::chrono::steady_clock::now();
  if (!todo.empty()) rest(std::chrono::steady_clock::now(), 0);
  // J-51: stop() also interrupts the analysis of one long file (the decoders
  // check the flag between blocks): the entry is then not stored.
  DecodeCancelScope cancellable(&cancel_);
  for (const auto& t : todo) {
    if (!listening()) break;
    const auto t0 = std::chrono::steady_clock::now();
    FileMeta m = describe(t.path, true);
    if (cancel_) break;
    {
      std::lock_guard<std::mutex> lk(mu_);
      if (auto tg = tags_.find(m.path); tg != tags_.end()) m.tags = tg->second;
      entries_[m.path] = std::move(m);
    }
    ++gen_;
    ++done_;
    if (++sinceSave >= 300 || std::chrono::steady_clock::now() - lastSave > std::chrono::seconds(30)) {
      save();
      sinceSave = 0;
      lastSave = std::chrono::steady_clock::now();
    }
    if (!rest(t0, fileGap)) break;
  }
  // 3. K-478 stage B: the facts of files analysed before them (a version 4 cache) or whose likeness
  // vector was lost (a damaged likeness file). Newest folders first: what the user added last is what
  // they are most likely to look for. Only the facts fields change; tempo, key and tags stay.
  std::vector<std::string> later;
  if (!cancel_) {
    std::vector<std::pair<std::string, int64_t>> cand;
    std::map<std::string, int64_t> folderNewest;
    {
      std::lock_guard<std::mutex> lk(mu_);
      for (const auto& [p, m] : entries_) {
        if (m.kind != Kind::Audio || !m.analysed || m.seconds <= 0 || !seen.count(p) || quiet(p)) continue;
        if (m.factsVersion >= sound::kFactsVersion && m.hasLike) continue;
        const std::string dir = fs::path(p).parent_path().string();
        cand.push_back({p, 0});
        int64_t& n = folderNewest[dir];
        n = std::max(n, m.mtime);
      }
    }
    for (auto& [p, t] : cand) t = folderNewest[fs::path(p).parent_path().string()];
    std::stable_sort(cand.begin(), cand.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
    for (auto& c : cand) later.push_back(std::move(c.first));
  }
  factsPending_ = later.size();
  bool factsChanged = false;
  for (const std::string& p : later) {
    if (!listening()) break;
    const auto t0 = std::chrono::steady_clock::now();
    FileMeta cur;
    {
      std::lock_guard<std::mutex> lk(mu_);
      auto it = entries_.find(p);
      if (it == entries_.end()) {
        --factsPending_;
        continue;
      }
      cur = it->second;
    }
    FileMeta upd = cur;
    SamplePtr s = cur.size > 0 && cur.size < (96u << 20) ? loadSample(p) : nullptr;
    if (cancel_) break;
    if (s) applyFacts(upd, s->left, s->right.vec(), s->sampleRate);
    else upd.factsVersion = sound::kFactsVersion;  // not decodable: not tried again until it changes
    {
      std::lock_guard<std::mutex> lk(mu_);
      auto it = entries_.find(p);
      if (it != entries_.end() && it->second.size == cur.size && it->second.mtime == cur.mtime) copyFacts(upd, it->second);
    }
    factsChanged = true;
    ++gen_;
    --factsPending_;
    if (++sinceSave >= 300 || std::chrono::steady_clock::now() - lastSave > std::chrono::seconds(30)) {
      save();
      sinceSave = 0;
      lastSave = std::chrono::steady_clock::now();
    }
    if (!rest(t0, fileGap)) break;
  }
  if (changed || !todo.empty() || factsChanged) save();
  pending_ = done_.load();  // (what this pass leaves is the next one's: no progress stands still)
  busy_ = false;
}

}  // namespace gl::browse
