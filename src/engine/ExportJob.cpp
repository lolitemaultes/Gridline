// Gridline — complete export. See ExportJob.h.
#include "ExportJob.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <map>
#include <new>
#include <set>
#include "../core/Arrangements.h"
#include "../core/Automation.h"
#include "../core/Crash.h"
#include "../core/I18n.h"
#include "../core/Meter.h"
#include "../core/MidiFile.h"
#include "../core/VideoSoundFile.h"
#include "Freeze.h"
#include "Loudness.h"
#include "ProvenanceRender.h"
#include "Sample.h"
#include "TrackReceiptPass.h"

namespace fs = std::filesystem;

namespace gl {
namespace {
bool hasFrozen(const Song& s) {
  for (const auto& c : s.channels)
    if (c.freeze.frozen()) return true;
  for (const auto& m : s.mixer)
    if (m.freeze.frozen()) return true;
  return false;
}
}  // namespace


MidiFileData exportScopeMidi(const Song& song, const RenderJob& job) {
  switch (job.scope) {
    case RenderScope::Pattern: return patternToMidi(song, job.pattern);
    case RenderScope::Range: return songRangeToMidi(song, job.start, job.end);
    default: return songToMidi(song);
  }
}

std::vector<WavMarker> scopeMarkers(const Song& song, const RenderJob& job, Tick start, Tick end) {
  std::vector<WavMarker> out;
  if (job.scope == RenderScope::Pattern) return out;
  TempoMap map;
  map.build(song);
  for (const auto& m : song.markers) {
    // K-179: a meter change is a cue too, named by its meter ("6/8", or "Verse (6/8)").
    std::string name = m.name;
    if (m.isMeter()) {
      const std::string meter = std::to_string(m.timeSigNum) + "/" + std::to_string(m.timeSigDen);
      name = name.empty() || name == meter ? meter : name + " (" + meter + ")";
    }
    if (m.pos < start || m.pos >= end || name.empty()) continue;
    out.push_back({static_cast<int64_t>(std::llround(map.samplesBetween(static_cast<double>(start), static_cast<double>(m.pos), job.sampleRate))),
                   name});
  }
  return out;
}

namespace {

// The names of one export's files. The plan (plannedExportFiles) and the export both ask here, in the same order.
class Names {
 public:
  explicit Names(const ExportSettings& s) : s_(s), base_(safeFileName(s.baseName)) {
    for (ExportFormat f : s.formats) audio_.push_back(exportFormatExt(f));
    tok_ = {{'P', s.projectTitle.empty() ? base_ : s.projectTitle},
            {'S', s.render.scope == RenderScope::Pattern ? "Pattern" : s.render.scope == RenderScope::Range ? "Range" : "Song"},
            {'R', std::to_string(s.render.sampleRate)}};
  }
  const std::string& base() const { return base_; }
  std::string path(const std::string& sub, const std::string& stem, const std::string& ext) const {
    return ((sub.empty() ? fs::path(s_.folder) : fs::path(s_.folder) / sub) / (stem + ext)).string();
  }
  std::string mix() {
    std::vector<std::string> exts = audio_;
    if (s_.midi) exts.push_back(".mid");  // (one number for the mix and its MIDI file)
    return mix_ = claim({}, base_, exts, true);
  }
  std::string part(const SplitPart& p, const std::string& sub) {
    char num[8];
    std::snprintf(num, sizeof num, "%02d", p.index);
    auto t = tok_;
    t['N'] = num;
    t['T'] = p.name;
    t['F'] = s_.formats.empty() ? "" : exportFormatName(s_.formats[0]);
    return claim(sub, expandNamePattern(s_.partPattern, t), audio_, true);
  }
  std::string midi() { return claim({}, mix_.empty() ? base_ : mix_, {".mid"}, false); }

 private:
  // A stem unique in its folder: the name itself, else "name 2", "name 3"... (lower case: case-blind file systems).
  // K-475: with keepExisting also free on the disk, for every one of its files.
  std::string claim(const std::string& sub, const std::string& stem, const std::vector<std::string>& exts, bool ours) {
    auto key = [&](const std::string& n) {
      std::string k = sub + "/" + n;
      for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      return k;
    };
    auto used = [&](const std::string& n) {
      if (ours && taken_.count(key(n))) return true;
      if (!s_.keepExisting) return false;
      return std::any_of(exts.begin(), exts.end(), [&](const std::string& e) {
        const std::string p = path(sub, n, e);
        return std::find(s_.mayReplace.begin(), s_.mayReplace.end(), p) == s_.mayReplace.end() && exportFileExists(s_, p);
      });
    };
    std::string n = stem;
    for (int k = 2; used(n); ++k) {
      const std::string num = " " + std::to_string(k);
      size_t keep = stem.size();
      if (constexpr size_t kMost = 255 - 5; keep + num.size() > kMost && keep <= 255) {  // a file name's most bytes, less the longest extension
        keep = kMost - num.size();
        while (keep > 0 && (static_cast<unsigned char>(stem[keep]) & 0xC0) == 0x80) --keep;  // (whole letters)
      }
      n = stem.substr(0, keep) + num;
    }
    if (ours) taken_.insert(key(n));
    return n;
  }

  const ExportSettings& s_;
  std::string base_, mix_;
  std::vector<std::string> audio_;  // the extensions of the audio formats
  std::map<char, std::string> tok_;
  std::set<std::string> taken_;  // stems given so far
};

struct Writer {
  const Song& song;
  const ExportSettings& s;
  ExportOutcome& out;
  const std::atomic<bool>* cancel;
  const Names& names;

  bool first = true;

  // K-321 c: `origin` is the render's trail (prov::Recorder), written beside every file.
  void write(const std::string& stem, RenderResult&& r, const receipt::OriginV2& origin, const std::string& sub = {}) {
    // K-495: a session that ends here (killed for want of memory, or from outside) says so next time.
    const std::string shown = stem + (s.formats.empty() ? "" : exportFormatExt(s.formats[0]));
    crash::StageScope stage(crash::Stage::ExportWrite, shown,
                            s.render.sampleRate > 0 ? static_cast<double>(r.audio.frames) / s.render.sampleRate : 0.0);
    if (!sub.empty()) {
      std::error_code ec;
      fs::create_directories(fs::path(s.folder) / sub, ec);
    }
    AudioBuffer buf = applyChannelMode(r.audio, s.channels);
    if (s.normalize && s.normalizeLoudness) {  // RN-09: loudness target, peak ceiling
      const LoudnessNormalization n = normalizeLoudness(buf, s.render.sampleRate, s.normalizeLufs, std::min(0.0, s.normalizeDb));
      if (first) out.ceilingLimited = n.ceilingLimited;
    } else if (s.normalize) {
      normalizeBuffer(buf, s.normalizeDb);
    }
    if (first) out.lufs = integratedLoudness(buf, s.render.sampleRate);
    first = false;
    WavMeta meta;
    if (s.markers) meta.markers = scopeMarkers(song, s.render, r.start, r.end);
    if (s.tempoInfo && s.render.scope != RenderScope::Range) {
      TempoMap map;
      map.build(song);
      meta.tempo = s.render.scope == RenderScope::Pattern ? song.tempo : map.bpmAt(0);
      meta.beats = static_cast<int>((r.end - r.start) * std::max(1, s.render.loops) / std::max<Tick>(1, song.ppq));
      // K-179: the meter where the render starts (the chunk holds one meter); a pattern's own meter.
      const MeterSeg g = MeterMap(song).segAt(r.start);
      meta.meterNum = g.num;
      meta.meterDen = g.den;
      if (s.render.scope == RenderScope::Pattern)
        if (const Pattern* p = song.pattern(s.render.pattern)) meta.meterNum = song.patternMeterNum(*p), meta.meterDen = song.patternMeterDen(*p);
      meta.loop = s.render.tail == TailMode::Wrap;
      // K-109: a loop export also carries the sampler loop ('smpl': the whole file loops), so
      // samplers that read it loop it seamlessly as they load it.
      if (meta.loop && buf.frames > 1) meta.loopStart = 0, meta.loopEnd = static_cast<int64_t>(buf.frames);
    }
    for (ExportFormat f : s.formats) {
      AudioFileOptions o;
      o.format = f;
      o.dither = s.dither;
      o.bits = f == ExportFormat::Flac ? s.flacBits : s.wavBits;
      o.bitrate = f == ExportFormat::Mp3 ? s.mp3Bitrate : f == ExportFormat::Ogg ? s.oggBitrate : f == ExportFormat::Opus ? s.opusBitrate : s.m4aBitrate;
      o.cancel = cancel;
      if (f == ExportFormat::Wav) o.meta = meta;
      const std::string path = names.path(sub, stem, exportFormatExt(f));
      std::string err;
      if (writeAudioFile(path, buf, s.render.sampleRate, o, &err)) {  // origin: prov
        out.files.push_back(path);
        try {  // K-307: the sidecar is a courtesy; nothing in it may stop the export
          prov::write(path, origin);  // J-219 / K-321 c: a later use of this render maps back exactly (Track Receipt)
        } catch (...) {
        }
      } else {
        out.errors.push_back(fs::path(path).filename().string() + ": " + err);
      }
    }
  }
};

// What an export is made of.
struct Units {
  bool mix = false;
  std::vector<ObjectId> stems;
  std::vector<int> tracks;
  std::vector<TrackSet> groups;  // J-31: track groups
  // K-344: several kinds of split in one export each get their own subfolder (one kind alone: as before).
  std::string mixerSub, playlistSub, groupsSub;
};
Units unitsOf(const Song& song, const ExportSettings& s) {
  Units u;
  if (s.formats.empty()) return u;
  if (s.splitMixer) u.stems = s.stemTracks.empty() ? usedInserts(song) : s.stemTracks;
  if (s.splitPlaylist) u.tracks = usedPlaylistTracks(song);
  if (s.splitPlaylistGroups) u.groups = playlistTrackGroups(song);
  u.mix = !(s.splitMixer || s.splitPlaylist || s.splitPlaylistGroups) || s.stemsIncludeMaster;
  if ((u.stems.empty() ? 0 : 1) + (u.tracks.empty() ? 0 : 1) + (u.groups.empty() ? 0 : 1) > 1)
    u.mixerSub = safeFileName(s.mixerFolder), u.playlistSub = safeFileName(s.playlistFolder), u.groupsSub = safeFileName(s.groupsFolder);
  return u;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// K-406: every arrangement (non-empty ones), each with its own settings and a name of its own.
struct ArrangementExport {
  int index = 0;
  std::string name;
  ExportSettings s;
};
bool everyArrangement(const Song& song, const ExportSettings& s) {
  return s.render.scope != RenderScope::Pattern && s.arrangement == -2 && arrangementCount(song) > 1;
}
std::vector<ArrangementExport> arrangementExports(const Song& song, const ExportSettings& s) {
  std::vector<ArrangementExport> v;
  const bool multiFolder = s.splitMixer || s.splitPlaylist || s.splitPlaylistGroups;
  std::set<std::string> taken;  // K-475: two of one name wrote over each other
  for (int i = 0; i < arrangementCount(song); ++i) {
    if (arrangementLengthTicks(song, i) <= 0) continue;
    ArrangementExport a{i, safeFileName(arrangementName(song, i)), s};
    const std::string name = a.name;
    for (int k = 2; !taken.insert(lower(a.name)).second; ++k) a.name = name + " " + std::to_string(k);
    a.s.arrangement = -1;
    if (multiFolder) a.s.folder = (fs::path(s.folder) / a.name).string();
    else a.s.baseName = s.baseName + " - " + a.name;
    a.s.projectTitle = (s.projectTitle.empty() ? s.baseName : s.projectTitle) + " - " + a.name;
    v.push_back(std::move(a));
  }
  return v;
}
// One arrangement other than the song's current one.
bool otherArrangement(const Song& song, const ExportSettings& s) {
  const int cur = song.arrangements.empty() ? 0 : song.currentArrangement;
  return s.render.scope != RenderScope::Pattern && s.arrangement >= 0 && s.arrangement < arrangementCount(song) && s.arrangement != cur;
}

// The files of runExportOne, in its order.
void planOne(std::vector<std::string>& files, const Song& song, const ExportSettings& s) {
  Names names(s);
  const Units u = unitsOf(song, s);
  auto add = [&](const std::string& stem, const std::string& sub) {
    for (ExportFormat f : s.formats) files.push_back(names.path(sub, stem, exportFormatExt(f)));
  };
  if (u.mix) add(names.mix(), {});
  for (ObjectId id : u.stems) {
    const int idx = song.mixerIndex(id);
    if (idx >= 0) add(names.part({id, -1, idx, mixerTrackName(song, static_cast<size_t>(idx))}, u.mixerSub), u.mixerSub);
  }
  for (int t : u.tracks) add(names.part({kNoId, t, t + 1, playlistTrackName(song, static_cast<size_t>(std::max(0, t)))}, u.playlistSub), u.playlistSub);
  for (const TrackSet& g : u.groups)
    if (!g.tracks.empty()) add(names.part({kNoId, g.tracks.front(), g.tracks.front() + 1, g.name}, u.groupsSub), u.groupsSub);
  if (s.midi) files.push_back(names.path({}, names.midi(), ".mid"));
}

}  // namespace

bool exportFileExists(const ExportSettings& s, const std::string& path) {
  if (s.onDisk) return s.onDisk(path);
  std::error_code ec;
  const fs::file_status st = fs::symlink_status(path, ec);  // (a link that leads nowhere is something too)
  return fs::exists(st);
}

void afterThese(ExportSettings& s, const std::vector<std::string>& files) {
  if (!s.keepExisting || files.empty()) return;
  auto is = [files](const std::string& p) { return std::any_of(files.begin(), files.end(), [&](const std::string& f) { return lower(f) == lower(p); }); };
  s.mayReplace.erase(std::remove_if(s.mayReplace.begin(), s.mayReplace.end(), is), s.mayReplace.end());
  s.onDisk = [is, before = s](const std::string& p) { return is(p) || exportFileExists(before, p); };
}

std::vector<std::string> plannedExportFiles(const Song& song, const ExportSettings& s) {
  std::vector<std::string> files;
  if (everyArrangement(song, s)) {
    for (ArrangementExport& a : arrangementExports(song, s)) {
      afterThese(a.s, files);
      planOne(files, songWithArrangement(song, a.index), a.s);
    }
  } else if (otherArrangement(song, s)) {
    planOne(files, songWithArrangement(song, s.arrangement), s);
  } else {
    planOne(files, song, s);
  }
  return files;
}

namespace {

void runExportInto(ExportOutcome& out, const Song& song, const ExportSettings& s, const std::function<void(double, const std::string&)>& progress,
                   const std::atomic<bool>* cancel);

void runExportOne(ExportOutcome& out, const Song& song, const ExportSettings& s, const std::function<void(double, const std::string&)>& progress,
                  const std::atomic<bool>* cancel) {
  std::error_code ec;
  fs::create_directories(s.folder, ec);
  if (ec) {
    out.errors.push_back("cannot create folder " + s.folder);
    return;
  }
  Names names(s);
  Writer w{song, s, out, cancel, names, true};
  const std::string& base = names.base();
  // Work units for the progress bar: the mix + each part.
  const Units u = unitsOf(song, s);
  const auto& stems = u.stems;
  const auto& tracks = u.tracks;
  const auto& groups = u.groups;
  const bool mix = u.mix;
  const double units = (mix ? 1.0 : 0.0) + static_cast<double>(stems.size()) + static_cast<double>(tracks.size()) +
                       static_cast<double>(groups.size());
  double done = 0;
  auto report = [&](double f, const std::string& what) {
    if (progress) progress(units > 0 ? std::min(1.0, (done + f) / units) : 1.0, what);
  };
  RenderJob job = s.render;
  job.cancel = cancel;
  if (mix && job.videoSound && job.scope != RenderScope::Pattern && song.video.exportable()) {
    // K-94: the video's sound copy may still be being made: the file is not begun before it is whole
    // (the bar shows how much of it there is, then starts again with the render)
    const auto wait = [&](double f) { if (progress) progress(f, i18n::N_("Waiting for the video's sound")); };
    const auto cancelled = [&] { return cancel && cancel->load(); };
    if (!video::waitForSound(song.video.shown()->fingerprint, song.video.sound, wait, cancelled)) {
      if (cancelled()) out.cancelled = true;
      else out.errors.push_back(kNoVideoSound);
      return;
    }
  }
  if (mix) {
    job.progress = [&](double f) { report(f, "Rendering " + base); };
    // K-87: frozen units play their renders (no plugins load for them) when the file is at the
    // export's rate; otherwise, and for a pattern, they play live.
    Song played;
    const bool frozenView = job.scope != RenderScope::Pattern && hasFrozen(song);
    if (frozenView) {
      Song copy = song;
      for (auto& c : copy.channels)
        if (c.freeze.frozen() && c.freeze.sampleRate != job.sampleRate) c.freeze = {};
      for (auto& m : copy.mixer)
        if (m.freeze.frozen() && m.freeze.sampleRate != job.sampleRate) m.freeze = {};
      played = freeze::exportView(copy, job.frozen);
    }
    // K-321 c: the mix's trail (frozen units' renders are named whole: they play in place).
    prov::Recorder rec(frozenView ? played : song);
    for (const auto* m : {&job.frozen.channels, &job.frozen.mixers})
      for (const auto& [id, smp] : *m)
        if (smp) rec.addWhole(smp->path, smp->seconds());
    job.tapPass = rec.pass();
    RenderResult r = renderAudio(frozenView ? played : song, job);
    job.tapPass = nullptr;
    job.frozen = {};
    if (r.cancelled) {
      out.cancelled = true;
      return;
    }
    if (!r.error.empty()) {
      out.errors.push_back(r.error == kNoVideoSound ? r.error : "Nothing to render: " + r.error);
      return;
    }
    out.frames = static_cast<int64_t>(r.audio.frames);
    out.peak = r.audio.peak();
    const receipt::OriginV2 og = prov::originOf(rec, r, job);
    w.write(names.mix(), std::move(r), og);
    done += 1;
  }
  std::string sub;
  // K-321 c: one recorder per part (RenderJob::partTap), read by the sink that writes the part.
  std::unique_ptr<prov::Recorder> partRec;
  job.partTap = [&partRec](const Song& part) {
    partRec = std::make_unique<prov::Recorder>(part);
    return partRec->pass();
  };
  auto partSink = [&](const SplitPart& p, RenderResult&& r) {
    if (out.frames == 0) {
      out.frames = static_cast<int64_t>(r.audio.frames);
      out.peak = r.audio.peak();
    }
    const receipt::OriginV2 og = partRec ? prov::originOf(*partRec, r, job) : receipt::OriginV2{};
    w.write(names.part(p, sub), std::move(r), og, sub);
    done += 1;
    return !(cancel && cancel->load());
  };
  if (!stems.empty()) {
    RenderJob sj = job;
    const double base0 = done;
    sj.progress = [&](double f) { report(f * static_cast<double>(stems.size()) - (done - base0), "Rendering mixer tracks"); };
    sub = u.mixerSub;
    renderStems(song, sj, stems, s.stemsMasterFx, partSink);
  }
  if (!tracks.empty() && !(cancel && cancel->load())) {
    RenderJob tj = job;
    const double base0 = done;
    tj.progress = [&](double f) { report(f * static_cast<double>(tracks.size()) - (done - base0), "Rendering playlist tracks"); };
    sub = u.playlistSub;
    renderPlaylistTracks(song, tj, tracks, partSink);
  }
  if (!groups.empty() && !(cancel && cancel->load())) {
    RenderJob gj = job;
    const double base0 = done;
    gj.progress = [&](double f) { report(f * static_cast<double>(groups.size()) - (done - base0), "Rendering playlist track groups"); };
    sub = u.groupsSub;
    renderPlaylistTrackSets(song, gj, groups, partSink);
  }
  if (cancel && cancel->load()) {
    out.cancelled = true;
    return;
  }
  if (s.midi) {
    MidiFileData m = exportScopeMidi(song, s.render);
    const std::string path = names.path({}, names.midi(), ".mid");
    std::string err;
    if (m.tracks.empty())
      out.errors.push_back("MIDI: no notes in the scope");
    else if (writeMidiFile(path, m, &err))
      out.files.push_back(path);
    else
      out.errors.push_back("MIDI: " + err);
  }
  if (progress) progress(1.0, "Done");
}

void runExportInto(ExportOutcome& out, const Song& song, const ExportSettings& s, const std::function<void(double, const std::string&)>& progress,
                   const std::atomic<bool>* cancel) {
  if (everyArrangement(song, s)) {
    // K-406: export every arrangement (non-empty ones; if all are empty, report an error).
    const std::vector<ArrangementExport> all = arrangementExports(song, s);
    if (all.empty()) {
      out.errors.push_back("Nothing to render: every arrangement is empty");
      return;
    }
    for (size_t k = 0; k < all.size(); ++k) {
      if (cancel && cancel->load()) {
        out.cancelled = true;
        return;
      }
      const Song arrSong = songWithArrangement(song, all[k].index);
      const std::string& arrName = all[k].name;
      ExportSettings sub = all[k].s;
      afterThese(sub, out.files);
      auto subProgress = [&](double f, const std::string& what) {
        if (progress) {
          const double overall = (static_cast<double>(k) + f) / static_cast<double>(all.size());
          progress(overall, arrName + ": " + what);
        }
      };
      ExportOutcome one;
      runExportOne(one, arrSong, sub, subProgress, cancel);
      if (out.frames == 0 && one.frames > 0) {
        out.frames = one.frames;
        out.peak = one.peak;
        out.lufs = one.lufs;
        out.ceilingLimited = one.ceilingLimited;
      }
      out.files.insert(out.files.end(), one.files.begin(), one.files.end());
      out.errors.insert(out.errors.end(), one.errors.begin(), one.errors.end());
      if (one.cancelled) {
        out.cancelled = true;
        return;
      }
    }
    if (progress) progress(1.0, "Done");
    return;
  }
  if (otherArrangement(song, s)) {
    Song arrSong = songWithArrangement(song, s.arrangement);
    ExportSettings single = s;
    single.arrangement = -1;
    runExportOne(out, arrSong, single, progress, cancel);
    return;
  }
  runExportOne(out, song, s, progress, cancel);
}

}  // namespace

ExportOutcome runExport(const Song& song, const ExportSettings& s, const std::function<void(double, const std::string&)>& progress,
                        const std::atomic<bool>* cancel) {
  // An exception must not leave the render's thread (the app would end at once): a project too long
  // for the memory there is, a file system error on a strange name. It comes back as the export's
  // error, and as a crash report (one, here: the callers never see the exception). Short of memory,
  // writing that report can fail as well; the error is in the outcome by then.
  ExportOutcome out;
  auto report = []() noexcept {
    try {
      crash::reportCurrentException("Exporting audio");
    } catch (...) {
    }
  };
  try {
    // K-495: the stage a session killed during the export leaves behind (Crash.h)
    double seconds = 0;
    if (s.render.scope == RenderScope::Range && s.render.end > s.render.start && s.render.sampleRate > 0) {
      TempoMap map;
      map.build(song);
      seconds = map.samplesBetween(static_cast<double>(s.render.start), static_cast<double>(s.render.end), s.render.sampleRate) / s.render.sampleRate *
                std::max(1, s.render.loops);
    }
    crash::StageScope stage(crash::Stage::ExportRender, safeFileName(s.baseName) + (s.formats.empty() ? "" : exportFormatExt(s.formats[0])), seconds);
    runExportInto(out, song, s, progress, cancel);
  } catch (const std::bad_alloc&) {
    out.errors.push_back("not enough memory for this render (try a lower sample rate, no oversampling or fewer loops)");
    report();
  } catch (const std::exception& e) {
    out.errors.push_back(std::string("the render stopped: ") + e.what());
    report();
  } catch (...) {
    out.errors.push_back("the render stopped on an unknown error");
    report();
  }
  return out;
}

}  // namespace gl
