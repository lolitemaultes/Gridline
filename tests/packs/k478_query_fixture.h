// Gridline — K-478 L3: a fixed set of index entries and search texts for the golden test of the search
// keys that existed before K-478 (test_k478_query.cpp). Only fields older than K-478 are set, so the
// same fixture runs against the code before and after; the golden lists in the test were produced by
// the code before (b5fdaa2). Deterministic, no files.
#pragma once
#include <string>
#include <vector>
#include "core/BrowserIndex.h"

namespace k478q {

inline std::vector<gl::browse::FileMeta> fixture() {
  using gl::browse::FileMeta;
  using gl::browse::Kind;
  std::vector<FileMeta> v;
  struct Row {
    const char* path;
    double seconds, bpm;
    int key;
    bool minor;
    const char* sound;
    std::vector<std::string> tags, fileTags;
  };
  const std::vector<Row> rows = {
      {"/lib/Pack One/Kicks/kick_hard_01.wav", 0.4, 0, -1, false, "kick", {}, {}},
      {"/lib/Pack One/Kicks/kick_soft_02.wav", 0.6, 0, -1, false, "kick", {"starred"}, {}},
      {"/lib/Pack One/Snares/snare_tight.wav", 0.3, 0, -1, false, "snare", {}, {}},
      {"/lib/Pack One/Snares/clap_wide.wav", 0.5, 0, -1, false, "snare", {"mine"}, {}},
      {"/lib/Pack One/Hats/hh_closed.wav", 0.1, 0, -1, false, "hat", {}, {}},
      {"/lib/Pack One/Hats/hat_open.wav", 0.9, 0, -1, false, "cymbal", {}, {}},
      {"/lib/Pack One/Loops/drum_loop_120bpm.wav", 8.0, 120, -1, false, "drums", {}, {}},
      {"/lib/Pack One/Loops/break_174.wav", 5.517, 174, -1, false, "drums", {"starred", "dnb"}, {}},
      {"/lib/Pack One/Loops/groove 90 bpm.wav", 10.667, 90, -1, false, "drums", {}, {}},
      {"/lib/Pack Two/Bass/bass_Am_128.wav", 7.5, 128, 9, true, "bass", {}, {}},
      {"/lib/Pack Two/Bass/sub_808_C.wav", 1.8, 0, 0, false, "bass", {}, {}},
      {"/lib/Pack Two/Bass/reese_F#min.wav", 3.2, 0, 6, true, "bass", {"dark"}, {}},
      {"/lib/Pack Two/Keys/piano_chords_Cmaj_100.wav", 9.6, 100, 0, false, "tonal", {}, {}},
      {"/lib/Pack Two/Keys/rhodes_Ebmin_85.wav", 11.294, 85, 3, true, "tonal", {}, {}},
      {"/lib/Pack Two/Keys/organ_G.wav", 4.0, 0, 7, false, "tonal", {}, {}},
      {"/lib/Pack Two/Pads/pad_warm_Dm.wav", 6.0, 0, 2, true, "tonal", {"starred"}, {}},
      {"/lib/Pack Two/Leads/lead_saw_E_140.wav", 6.857, 140, 4, false, "tonal", {}, {}},
      {"/lib/Pack Two/Vox/vocal_chop_Bb.wav", 1.2, 0, 10, false, "vocal", {}, {}},
      {"/lib/Pack Two/Vox/vox_phrase_95bpm_Gm.wav", 10.105, 95, 7, true, "vocal", {}, {}},
      {"/lib/Pack Two/FX/riser_long.wav", 8.0, 0, -1, false, "fx", {}, {}},
      {"/lib/Pack Two/FX/impact_boom.wav", 2.5, 0, -1, false, "fx", {"cinematic"}, {}},
      {"/lib/Pack Two/FX/noise_sweep.wav", 4.0, 0, -1, false, "fx", {}, {}},
      {"/lib/Pack Three/perc_conga_hi.wav", 0.35, 0, -1, false, "perc", {}, {}},
      {"/lib/Pack Three/shaker_16th_110.wav", 4.364, 110, -1, false, "perc", {}, {}},
      {"/lib/Pack Three/tom_floor.wav", 0.8, 0, -1, false, "perc", {}, {}},
      {"/lib/Pack Three/ride_bell.wav", 1.5, 0, -1, false, "cymbal", {}, {}},
      {"/lib/Pack Three/crash_big.wav", 3.0, 0, -1, false, "cymbal", {}, {}},
      {"/lib/Pack Three/guitar_strum_A_120.wav", 8.0, 120, 9, false, "tonal", {}, {}},
      {"/lib/Pack Three/strings_legato_Cm.wav", 12.0, 0, 0, true, "tonal", {}, {}},
      {"/lib/Pack Three/brass_stab_F.wav", 0.7, 0, 5, false, "tonal", {}, {}},
      {"/lib/Acid/loop_acid_126.wav", 7.619, 126, -1, false, "", {}, {"loop", "drums", "house"}},
      {"/lib/Acid/oneshot_tagged.wav", 0.5, 0, -1, false, "", {}, {"oneshot", "kick"}},
      {"/lib/Misc/untitled 1.wav", 2.0, 0, -1, false, "", {}, {}},
      {"/lib/Misc/untitled 2.wav", 0.0, 0, -1, false, "", {}, {}},
      {"/lib/Misc/Field Recording Rain.wav", 45.0, 0, -1, false, "fx", {"ambience"}, {}},
      {"/lib/Midi/progression_Am.mid", 0, 0, -1, false, "", {}, {}},
      {"/lib/Projects/song_one.gridline", 0, 0, -1, false, "", {}, {}},
      {"/lib/Presets/warm pad.glpreset", 0, 0, -1, false, "", {}, {}},
      {"/lib/Pack Two/Bass/bass_slide_Am_128_2bars.wav", 3.75, 128, 9, true, "bass", {}, {}},
      {"/lib/Pack One/Loops/top_loop_120bpm_4bars.wav", 8.0, 120, -1, false, "hat", {}, {}},
  };
  for (const Row& r : rows) {
    FileMeta m;
    m.path = r.path;
    m.kind = gl::browse::kindOf(r.path);
    m.analysed = m.kind == Kind::Audio;
    m.seconds = r.seconds;
    m.rate = r.seconds > 0 ? 44100 : 0;
    m.bpm = r.bpm;
    m.key = r.key;
    m.minor = r.minor;
    m.sound = r.sound;
    m.tags = r.tags;
    m.fileTags = r.fileTags;
    v.push_back(m);
  }
  return v;
}

// Search texts with the keys that existed before K-478 (and plain words).
inline const std::vector<std::string>& oldQueries() {
  static const std::vector<std::string> q = {
      "",           "kick",          "Kick hard",     "type:audio",    "type:midi",     "type:project", "type:preset",
      "tag:starred", "#starred",     "tag:dark",      "tag:loop",      "tag:kick",      "tag:loop,drums", "bpm:120",
      "bpm:120-130", "bpm:>130",     "bpm:<100",      "key:Am",        "key:a",         "key:C",        "key:f#m",
      "key:Ebmin",   "scale:minor",  "scale:major",   "len:<1",        "len:>5",        "len:2-9",      "sound:kick",
      "sound:bass",  "sound:drums,perc", "sound:hat", "beats:16",      "beats:8-32",    "beats:>20",    "pack two bass",
      "bass key:am", "type:audio bpm:120", "loop sound:drums", "\"pack one\" snare", "riser", "vocal scale:minor", "fx len:>3",
      "808",        "chord",         "piano",         "untitled",      "#mine",         "tag:cinematic", "dnb",
  };
  return q;
}

}  // namespace k478q
