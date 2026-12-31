// Gridline — Mix check: what is worth checking in the mix, where it is and its likely cause. A list in a narrow
// window; from kWideW on the whole song over its bars with the list and the chosen finding below. Main says it in
// everyday words, Advanced gives the measurements. It points and opens; it never changes the mix.
#include "MixCheckUi.h"
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/ClampSafe.h"
#include "../core/Crash.h"
#include "../core/I18n.h"
#include "../core/Meter.h"
#include "../core/Platform.h"
#include "../core/PluginInfo.h"
#include "../core/ProjectArchive.h"
#include "../core/ThreadName.h"
#include "../engine/MixCheck.h"
#include "../engine/Sample.h"
#include "../host/HostedPlugins.h"
#include "A11yTree.h"
#include "App.h"
#include "ClipGridView.h"
#include "HostedUi.h"
#include "LayoutShellUi.h"
#include "Theme.h"
#include "Widgets.h"
#include "WorkerStall.h"

namespace gl::mixcheckui {

using i18n::tr;
using mixcheck::Finding;
using mixcheck::Kind;
using theme::pal;

namespace {

constexpr float kWideW = 760, kNarrowSize = 420, kWideSize = 1100, kWindowH = 640, kWideH = 820;
constexpr float kPad = 12, kRowH = 38, kTile = 18, kLabelW = 108, kListW = 340, kChartMax = 440;
constexpr const char* kWindow = "Mix check";
constexpr const char* kViewSetting = "ui.mixCheckView";
constexpr const char* kReferenceSetting = "ui.mixCheckReference";

struct Job {
  std::thread worker;
  std::atomic<bool> running{false}, finished{false}, cancel{false};
  std::atomic<double> progress{0};
  std::mutex mu;
  mixcheck::Report report;
  App* app = nullptr;  // whose song (as a plugin, Gridline may be open several times in one host)
  uint64_t revision = 0, project = 0;
  StallWatch watch;
  WorkerBeat beat;
} job;
std::vector<archive::CopyHold> holds;

struct View {
  bool measured = false;
  mixcheck::Report report;
  int barsBefore = 0;  // the bars of the song's ruler before the first one measured
  uint64_t revision = 0, project = 0;
  std::string open;  // the finding shown (mixcheck::keyOf)
  bool closed = false;  // the person folded it: none is open
  bool showIntended = false;
  std::vector<Finding> against;  // where the song differs from the reference
  int resize = 0;  // 1: to the full view, -1: back to the list (at the next Begin)
};

// The finished song to compare with: read once, kept until another is chosen.
struct Reference {
  std::thread worker;
  std::atomic<bool> running{false}, finished{false}, cancel{false};
  std::mutex mu;
  mixcheck::Profile read;  // the worker's
  std::string path;        // what `profile` is of, or what is being read
  mixcheck::Profile profile;
  bool ready = false;
  int64_t written = 0;     // when the file was
};

// One for each window of Gridline (as a plugin it may be open several times in one host).
struct Panel {
  View view;
  Reference reference;
};
std::map<const App*, std::unique_ptr<Panel>> panels;
Panel* panel = nullptr;  // of the window being drawn

void enter(const App& a) {
  std::unique_ptr<Panel>& p = panels[&a];
  if (!p) p = std::make_unique<Panel>();
  panel = p.get();
}

bool advanced(const App& a) { return a.settings.getString(kViewSetting) == "advanced"; }

// What a finding is about: the mixer, the two sides, the tone or the loudness. One colour and one strip each.
constexpr int kFamilies = 4;
int family(Kind k) {
  switch (k) {
    case Kind::MonoLoss:
    case Kind::WideBass:
    case Kind::Side: return 1;
    case Kind::Dull:
    case Kind::RefTone:
    case Kind::Rumble: return 2;
    case Kind::Peaks:
    case Kind::Between:
    case Kind::Squashed:
    case Kind::Drop:
    case Kind::StartSilence:
    case Kind::RefLoudness:
    case Kind::RefRange:
    case Kind::EndSilence: return 3;
    default: return 0;
  }
}
bool aboutTracks(Kind k) { return family(k) == 0; }

ImU32 kindColour(Kind k) {
  static constexpr uint32_t c[] = {0x4FB8B0, 0x5A8FD8, 0xC9A43C, 0xD85A8F};  // of the default pattern and track colours
  return theme::rgb(c[family(k)]);
}
// The colour as a line or a bar on the window's own face: deeper on light ones.
ImU32 kindInk(Kind k) { return pal().dark ? kindColour(k) : theme::mix(kindColour(k), theme::rgb(0x000000), 0.42f); }

std::string fmt(const char* f, double v) {
  char b[160];
  std::snprintf(b, sizeof b, f, v);
  return b;
}

std::string trackName(const Song& s, ObjectId id) {
  const int i = s.mixerIndex(id);
  return i < 0 ? std::string() : i == 0 ? std::string(tr("Master")) : mixerTrackName(s, static_cast<size_t>(i));
}

// Where a cause is now: its effect may have been moved or removed since the song was measured.
struct Where {
  int track = -1, slot = -1;
  bool gone = false;  // the effect (the track may still be there)
};
Where whereIs(const Song& s, const mixcheck::Place& p) {
  Where w{s.mixerIndex(p.track), p.slot};
  if (p.slot < 0) return w;
  if (p.uid == 0) {
    const std::vector<EffectSlot>* own = w.track < 0 ? nullptr : &s.mixer[static_cast<size_t>(w.track)].slots;
    w.gone = !own || static_cast<size_t>(p.slot) >= own->size() || (*own)[static_cast<size_t>(p.slot)].plugin.type.empty();
    return w;
  }
  for (size_t i = 0; i < s.mixer.size(); ++i)
    for (size_t k = 0; k < s.mixer[i].slots.size(); ++k)
      if (s.mixer[i].slots[k].uid == p.uid && !s.mixer[i].slots[k].plugin.type.empty()) return {static_cast<int>(i), static_cast<int>(k)};
  w.gone = true;
  return w;
}

std::string causeName(const Song& s, const mixcheck::Place& p) {
  const Where w = whereIs(s, p);
  if (w.track < 0 || w.gone) return {};
  if (w.slot < 0) return tr("Stereo separation");
  const PluginState& e = s.mixer[static_cast<size_t>(w.track)].slots[static_cast<size_t>(w.slot)].plugin;
  const PluginInfo* info = findPlugin(e.type);
  return info ? info->name : e.type;
}

int barNumber(int bar) { return panel->view.barsBefore + bar + 1; }

std::string barsText(const Finding& f) {
  char b[80];
  if (f.wholeSong) return tr("Whole song");
  if (f.kind == Kind::EndSilence) {
    std::snprintf(b, sizeof b, tr("After bar %d"), barNumber(f.lastBar));
    return b;
  }
  if (f.kind == Kind::StartSilence) {
    std::snprintf(b, sizeof b, tr("Before bar %d"), barNumber(f.firstBar));
    return b;
  }
  if (f.firstBar == f.lastBar) std::snprintf(b, sizeof b, tr("Bar %d"), barNumber(f.firstBar));
  else std::snprintf(b, sizeof b, tr("Bars %d\xE2\x80\x93%d"), barNumber(f.firstBar), barNumber(f.lastBar));
  return b;
}

std::string trackNames(const Song& s, const std::vector<ObjectId>& ids) {
  std::string v;
  for (ObjectId id : ids)
    if (s.mixerIndex(id) >= 0) v += (v.empty() ? "" : ", ") + trackName(s, id);
  return v;
}

struct Words {
  std::string title, tag, says, why, because, tryThis;
};

Words words(const Song& s, const Finding& f, bool adv) {
  Words w;
  char b[400];
  switch (f.kind) {
    case Kind::ReverbOnly: {
      const std::string n = trackName(s, f.track), r = trackName(s, f.reverb);
      w.title = tr("Heard only through the reverb");
      std::snprintf(b, sizeof b, tr("%s: reverb only"), n.c_str());
      w.tag = b;
      std::snprintf(b, sizeof b, adv ? tr("%s has no direct path to the Master. You hear only its reverb.")
                                     : tr("%s sounds far away: you hear only its echo, not the sound itself."), n.c_str());
      w.says = b;
      w.why = adv ? tr("Cause") : tr("Why");
      std::snprintf(b, sizeof b, adv ? tr("The track is sent only to %s.") : tr("The track is connected only to %s."), r.c_str());
      w.because = b;
      w.tryThis = tr("Connect it to the Master, or to its group, as well.");
      break;
    }
    case Kind::MonoLoss: {
      const std::string c = f.causes.empty() ? std::string() : causeName(s, f.causes[0]);
      const int at = f.causes.empty() ? -1 : whereIs(s, f.causes[0]).track;
      const std::string where = at < 0 ? std::string() : trackName(s, s.mixer[static_cast<size_t>(at)].id);
      w.title = adv ? tr("Lost in mono") : tr("Weaker on one speaker");
      w.tag = adv ? fmt("\xE2\x88\x92%.1f dB", f.amount) : std::string(tr("Weaker"));
      if (!adv) {
        w.says = tr("On a phone or a single speaker, the song gets quieter and some parts may fade.");
      } else if (f.worstBar >= 0) {
        std::snprintf(b, sizeof b, tr("%.1f dB quieter in mono, most of all in bar %d: %.1f dB."), f.amount, barNumber(f.worstBar), f.worst);
        w.says = b;
      } else {
        w.says = fmt(tr("%.1f dB quieter in mono."), f.amount);
      }
      if (c.empty()) {
        const std::string from = trackNames(s, f.tracks);
        w.why = from.empty() ? tr("No cause found in the mixer") : tr("Mostly from");
        w.because = from.empty() ? tr("An installed plugin or the sounds themselves may be very wide.") : from + ".";
        w.tryThis = tr("Look for parts that sound very wide and make them narrower.");
      } else {
        w.why = tr("Possible cause");
        std::snprintf(b, sizeof b, adv ? tr("%s on %s.") : tr("%s on %s may be spreading the sound too far."), c.c_str(), where.c_str());
        w.because = b;
        std::vector<ObjectId> others = f.tracks;
        others.erase(std::remove(others.begin(), others.end(), s.mixer[static_cast<size_t>(at)].id), others.end());
        if (!others.empty()) {
          std::snprintf(b, sizeof b, tr("Most of the loss comes from %s."), trackNames(s, others).c_str());
          w.because += std::string(" ") + b;
        }
        w.tryThis = tr("Turn it down a little and listen on one speaker.");
      }
      break;
    }
    case Kind::Dull:
      w.title = adv ? tr("Highs fade away") : tr("This part sounds dull");
      w.tag = adv ? fmt("\xE2\x88\x92%.0f dB", f.amount) : std::string(tr("Duller"));
      if (adv) {
        std::snprintf(b, sizeof b, tr("Above 5 kHz the mix is %.0f dB weaker in bars %d\xE2\x80\x93%d than in the rest of the song, although it is about as loud."), f.amount,  // count-ok: a bar
                      barNumber(f.firstBar), barNumber(f.lastBar));
        w.says = b;
      } else {
        std::snprintf(b, sizeof b, tr("From bar %d the bright, airy part of the sound almost disappears, so the music can seem muffled."), barNumber(f.firstBar));  // count-ok: a bar
        w.says = b;
      }
      std::snprintf(b, sizeof b, tr("Check which bright instruments stop or get quieter at bar %d."), barNumber(f.firstBar));
      w.tryThis = b;
      break;
    case Kind::LowBoosts: {
      const std::string n = trackName(s, f.track);
      const int c = static_cast<int>(f.causes.size());
      w.title = i18n::plural(c, adv ? "Low end boosted %d time" : "Bass turned up %d time", adv ? "Low end boosted %d times" : "Bass turned up %d times");
      w.tag = adv ? i18n::pluralf(c, "%s: %d low boost", "%s: %d low boosts", n.c_str(), c)
                  : i18n::pluralf(c, "%s: bass turned up %d time", "%s: bass turned up %d times", n.c_str(), c);
      w.says = adv ? i18n::pluralf(c, "%d effect raises the low end of %s by about %.0f dB.", "%d effects in a row raise the low end of %s, together by about %.0f dB.", c, n.c_str(), f.amount)
                   : i18n::pluralf(c, "%d effect on %s adds more bass. It can make the mix boomy.", "%d effects on %s each add more bass. Together they can make the mix boomy.", c, n.c_str());
      w.tryThis = tr("Turn them off one at a time and keep the ones you miss.");
      break;
    }
    case Kind::Peaks:
      w.title = adv ? tr("Over 0 dB on the Master") : tr("Too loud: it may distort");
      w.tag = adv ? fmt("+%.1f dB", f.amount) : std::string(tr("Too loud"));
      std::snprintf(b, sizeof b, adv ? tr("The highest peak is %.1f dB over full scale, in bar %d.") : tr("The loudest moment is more than a file or a speaker can take, so it can crackle."), f.amount,
                    barNumber(f.worstBar));
      w.says = b;
      w.tryThis = adv ? fmt(tr("Turn the Master down by about %.0f dB, or put a Limiter last on it."), std::ceil(f.amount + 1)) : std::string(tr("Turn the Master down a little, or put a Limiter last on it."));
      break;
    case Kind::NoPath: {
      const std::string n = trackName(s, f.track);
      w.title = tr("Not heard at all");
      std::snprintf(b, sizeof b, tr("%s: not heard"), n.c_str());
      w.tag = b;
      std::snprintf(b, sizeof b, adv ? tr("%s is sent nowhere, so it never reaches the Master.") : tr("%s plays, but its sound goes nowhere."), n.c_str());
      w.says = b;
      w.tryThis = tr("Connect it to the Master or to its group. If it should be silent, mute it.");
      break;
    }
    case Kind::Buried: {
      const std::string n = trackName(s, f.track), by = trackNames(s, f.tracks);
      w.title = tr("Hardly heard");
      std::snprintf(b, sizeof b, tr("%s: hardly heard"), n.c_str());
      w.tag = b;
      std::snprintf(b, sizeof b, adv ? tr("%s lies at least 10 dB under the rest, in every range it plays in, for %.0f%% of its time.") : tr("%s plays, but the other tracks cover it almost all the time."), n.c_str(),
                    std::floor(f.amount * 100));
      w.says = b;
      if (!by.empty()) w.why = tr("Covered by"), w.because = by + ".";
      w.tryThis = tr("Turn it up, move it to a range where it has room, or leave it out.");
      break;
    }
    case Kind::TrackMono: {
      const std::string n = trackName(s, f.track);
      w.title = adv ? tr("Track lost in mono") : tr("Fades on one speaker");
      std::snprintf(b, sizeof b, adv ? tr("%s: lost in mono") : tr("%s: fades"), n.c_str());
      w.tag = b;
      if (adv) std::snprintf(b, sizeof b, tr("%s loses %.1f dB when its two sides are added together: they work against each other."), n.c_str(), f.amount);
      else std::snprintf(b, sizeof b, tr("%s is there in headphones, but on a phone or a single speaker it almost disappears."), n.c_str());
      w.says = b;
      w.tryThis = tr("Look for a widener, a very short delay or a reversed polarity on one side of this track, and turn it down or off.");
      break;
    }
    case Kind::WideBass:
      w.title = adv ? tr("Low end out of the middle") : tr("Bass fades on one speaker");
      w.tag = adv ? fmt("\xE2\x88\x92%.1f dB", f.amount) : std::string(tr("Bass fades"));
      w.says = adv ? fmt(tr("Below 120 Hz the two sides differ so much that %.1f dB are lost in mono."), f.amount)
                   : std::string(tr("The bass is not the same on the left and on the right. On a phone, a single speaker or a club system much of it disappears."));
      w.tryThis = tr("Make the lowest tracks narrower, so that their bass comes from the middle.");
      break;
    case Kind::Between:
      w.title = adv ? tr("True peak over 0 dB") : tr("It may crackle as an MP3");
      w.tag = adv ? fmt("+%.1f dB", f.amount) : std::string(tr("Near the limit"));
      std::snprintf(b, sizeof b, adv ? tr("Between its samples the signal reaches %.1f dB over full scale, most of all in bar %d.") : tr("The loudest moment is so close to the limit that an MP3 or a streaming service can push it over."), f.amount,
                    barNumber(f.worstBar));
      w.says = b;
      w.tryThis = fmt(tr("Turn the Master down by about %.0f dB, or lower the ceiling of its Limiter by as much."), std::ceil(f.amount + 0.5));
      break;
    case Kind::Squashed:
      w.title = adv ? tr("Hardly any peaks left") : tr("Pressed flat");
      w.tag = adv ? fmt("%.1f dB", f.amount) : std::string(tr("Flat"));
      w.says = adv ? fmt(tr("The highest peak is only %.1f dB over the average loudness."), f.amount)
                   : std::string(tr("The quiet and the loud moments are almost equally loud, so drums and accents lose their punch."));
      w.tryThis = tr("Ease off the Limiter, Compressor or Maximizer on the Master.");
      break;
    case Kind::StartSilence:
      w.title = tr("Silence at the start");
      w.tag = adv ? fmt("%.1f s", f.amount) : std::string(tr("Silence"));
      w.says = adv ? fmt(tr("The first %.1f seconds are quieter than \xE2\x88\x92" "60 dB."), f.amount)
                   : i18n::plural(std::lround(f.amount), "Nothing is heard for about %d second.", "Nothing is heard for about %d seconds.");
      w.tryThis = tr("Move everything closer to the start of the song.");
      break;
    case Kind::Doubled: {
      const int c = static_cast<int>(f.tracks.size());
      std::string names;
      for (size_t i = 0; i < f.tracks.size() && i < 4; ++i) names += (i ? ", " : "") + trackName(s, f.tracks[i]);
      if (c > 4) names += ", ...";
      const std::string group = trackName(s, f.reverb);
      w.title = tr("Heard twice");
      std::snprintf(b, sizeof b, tr("%s: heard twice"), names.c_str());
      w.tag = c == 1 ? std::string(b) : i18n::plural(c, "%d track heard twice", "%d tracks heard twice");
      std::snprintf(b, sizeof b, adv ? tr("%s: sent to %s and also straight to the Master.") : tr("%s: the sound reaches the mix through %s and once more on its own. It is louder than its fader says."), names.c_str(), group.c_str());
      w.says = b;
      std::snprintf(b, sizeof b, tr("Keep the way through %s and turn the one to the Master off."), group.c_str());
      w.tryThis = b;
      break;
    }
    case Kind::Side: {
      const bool left = f.amount > 0;
      const double d = std::fabs(f.amount);
      w.title = left ? tr("Louder on the left") : tr("Louder on the right");
      w.tag = adv ? fmt(left ? tr("Left +%.1f dB") : tr("Right +%.1f dB"), d) : std::string(left ? tr("Left") : tr("Right"));
      w.says = adv ? fmt(left ? tr("The left side is %.1f dB louder than the right over the whole song.") : tr("The right side is %.1f dB louder than the left over the whole song."), d)
                   : std::string(left ? tr("The whole song leans to the left speaker.") : tr("The whole song leans to the right speaker."));
      w.tryThis = tr("Look at the pan of the loudest tracks, and at the Master's.");
      break;
    }
    case Kind::Rumble:
      w.title = adv ? tr("Strong level below 20 Hz") : tr("Deep sound nobody hears");
      w.tag = adv ? fmt("\xE2\x88\x92%.0f dB", f.amount) : std::string(tr("Rumble"));
      w.says = adv ? fmt(tr("What is below 20 Hz is only %.0f dB under the whole mix."), f.amount)
                   : std::string(tr("A very deep rumble takes up room. You hardly hear it, but the rest has to be quieter because of it."));
      w.tryThis = tr("Put a low cut on the tracks that need no deep bass.");
      break;
    case Kind::TwoReverbs: {
      const int c = static_cast<int>(f.tracks.size());
      std::string names;
      for (size_t i = 0; i < f.tracks.size() && i < 4; ++i) names += (i ? ", " : "") + trackName(s, f.tracks[i]);
      if (c > 4) names += ", ...";
      w.title = tr("Two reverbs on one track");
      std::snprintf(b, sizeof b, tr("%s: 2 reverbs"), names.c_str());
      w.tag = c == 1 ? std::string(b) : i18n::plural(c, "%d track: 2 reverbs", "%d tracks: 2 reverbs each");
      std::snprintf(b, sizeof b, adv ? tr("%s: a reverb on the track and a send to %s.") : tr("%s: the sound goes through two reverbs. That can make it blurry and distant."), names.c_str(),
                    trackName(s, f.reverb).c_str());
      w.says = b;
      w.tryThis = tr("Turn off the reverb on the track itself and listen again.");
      break;
    }
    case Kind::EndSilence:
      w.title = tr("Silence at the end");
      w.tag = adv ? fmt("%.1f s", f.amount) : std::string(tr("Silence"));
      w.says = adv ? fmt(tr("The last %.1f seconds are quieter than \xE2\x88\x92" "60 dB."), f.amount)
                   : i18n::plural(std::lround(f.amount), "The music is over, but the song goes on for about %d more second.", "The music is over, but the song goes on for about %d more seconds.");
      w.tryThis = tr("Move the end of the song closer to the last note.");
      break;
    case Kind::RefTone: {
      const bool more = f.amount > 0;
      const double d = std::fabs(f.amount);
      const int t = std::clamp(f.tone, 0, mixcheck::kTones - 1);
      const char* const titles[mixcheck::kTones][2] = {{tr("Less bass than the reference"), tr("More bass than the reference")},
                                                       {tr("Thinner than the reference"), tr("Thicker than the reference")},
                                                       {tr("Weaker middle than the reference"), tr("Stronger middle than the reference")},
                                                       {tr("Darker than the reference"), tr("Brighter than the reference")}};
      const char* const plain[mixcheck::kTones][2] = {
          {tr("Next to the reference, your song has little weight at the bottom."), tr("Next to the reference, your song is heavy at the bottom.")},
          {tr("Next to the reference, your song sounds thin: it lacks warmth."), tr("Next to the reference, your song sounds thick. That can turn muddy.")},
          {tr("Next to the reference, voices and melodies stand further back in your song."), tr("Next to the reference, voices and melodies push forward in your song.")},
          {tr("Next to the reference, your song sounds dull."), tr("Next to the reference, your song sounds bright. That can become sharp.")}};
      const char* const measured[mixcheck::kTones] = {tr("40 to 150 Hz: %+.1f dB against the reference, both at the same loudness."), tr("150 to 600 Hz: %+.1f dB against the reference, both at the same loudness."),
                                                      tr("600 Hz to 4 kHz: %+.1f dB against the reference, both at the same loudness."), tr("4 to 16 kHz: %+.1f dB against the reference, both at the same loudness.")};
      const char* const tags[mixcheck::kTones][2] = {{tr("Less bass"), tr("More bass")}, {tr("Thinner"), tr("Thicker")}, {tr("Weaker middle"), tr("Stronger middle")}, {tr("Darker"), tr("Brighter")}};
      w.title = titles[t][more];
      w.tag = adv ? fmt(more ? "+%.1f dB" : "\xE2\x88\x92%.1f dB", d) : std::string(tags[t][more]);
      w.says = adv ? fmt(measured[t], f.amount) : std::string(plain[t][more]);
      w.tryThis = tr("Play both at the same volume. If you like the reference better, change the tracks that matter most here, a little at a time.");
      break;
    }
    case Kind::RefLoudness: {
      const bool more = f.amount > 0;
      w.title = more ? tr("Louder than the reference") : tr("Quieter than the reference");
      w.tag = adv ? fmt(more ? "+%.1f LU" : "\xE2\x88\x92%.1f LU", std::fabs(f.amount)) : std::string(more ? tr("Louder") : tr("Quieter overall"));
      if (adv) std::snprintf(b, sizeof b, tr("This song: %.1f LUFS. The reference: %.1f LUFS."), panel->view.report.profile.loudness, panel->reference.profile.loudness), w.says = b;
      else w.says = more ? tr("Your song plays louder than the reference from start to end.") : tr("Your song plays quieter than the reference from start to end. Finished songs are made louder in the last step.");
      w.tryThis = more ? tr("Turn the Master down, or ease off its Limiter.") : tr("Finish the mix first, then raise the gain of the Limiter on the Master.");
      break;
    }
    case Kind::RefRange: {
      const bool more = f.amount > 0;
      w.title = more ? tr("More contrast than the reference") : tr("Less contrast than the reference");
      w.tag = adv ? fmt(more ? "+%.1f LU" : "\xE2\x88\x92%.1f LU", std::fabs(f.amount)) : std::string(more ? tr("More contrast") : tr("Less contrast"));
      if (adv) std::snprintf(b, sizeof b, tr("Loudness range: %.1f LU here, %.1f LU in the reference."), panel->view.report.profile.range, panel->reference.profile.range), w.says = b;
      else w.says = more ? tr("The quiet and the loud parts are further apart than in the reference.") : tr("The quiet and the loud parts are closer together than in the reference, so the big moments may feel smaller.");
      w.tryThis = more ? tr("Bring the quiet parts up a little, or leave it if the song needs the contrast.") : tr("Let the quiet parts be quieter, or ease off the compression on the Master.");
      break;
    }
    default:
      w.title = adv ? tr("Sudden drop") : tr("Suddenly quiet");
      w.tag = adv ? fmt("\xE2\x88\x92%.0f dB", f.amount) : std::string(tr("Quieter"));
      w.says = adv ? fmt(tr("About %.0f dB quieter than the two bars before."), f.amount) : std::string(tr("The music gets much quieter here and then comes back."));
      w.tryThis = tr("Check which parts stop here. If you like the pause, mark it as intended.");
      break;
  }
  if (w.why.empty() && w.because.empty() && !aboutTracks(f.kind)) {
    const std::string from = trackNames(s, f.tracks);
    if (!from.empty()) w.why = f.kind == Kind::Drop || f.kind == Kind::Dull ? tr("Quieter or silent here") : f.kind == Kind::Peaks || f.kind == Kind::Between ? tr("Loudest there") : tr("Mostly from"), w.because = from + ".";
  }
  return w;
}

// ---------------------------------------------------------------- measuring

void finish(App& a);

void start(App& a) {
  if (job.running) return;
  if (job.finished && job.app && job.app != &a) {  // another window's result it has not taken yet
    Panel* mine = panel;
    enter(*job.app);
    finish(*job.app);
    panel = mine;
  }
  if (job.worker.joinable()) job.worker.join();
  captureHostedStates(a);
  Song song = a.doc.song();
  holds = archive::holdCopiesOf(song);
  job.cancel = false, job.finished = false, job.progress = 0;
  job.app = &a;
  job.revision = a.doc.revision(), job.project = a.doc.projectEpoch();
  job.running = true;
  RenderJob r;
  r.arrangementOnly = livelook::gridHidden(a);
  r.threads = std::max(1, a.processingThreads());
  r.cancel = &job.cancel;
  r.progress = [](double p) {
    job.beat.beat();
    job.progress = p;
  };
  workerstall::start(job.watch, job.beat);
  job.worker = std::thread([song = std::move(song), r]() {
    threads::setName("gl-mixcheck");
    host::UiThreadRenderScope scope;
    mixcheck::Report out;
    try {
      out = mixcheck::run(song, r);
    } catch (...) {
      crash::reportCurrentException("Mix check");
      out = {};
      out.error = "An internal error stopped the measurement.";
    }
    {
      std::lock_guard<std::mutex> lk(job.mu);
      job.report = std::move(out);
    }
    job.finished = true;
    job.running = false;
  });
}

void compare() {
  panel->view.against = panel->view.measured && panel->reference.ready ? mixcheck::against(panel->view.report, panel->reference.profile) : std::vector<Finding>{};
}

std::string referenceName() {
  const size_t cut = panel->reference.path.find_last_of("/\\");
  const std::string file = cut == std::string::npos ? panel->reference.path : panel->reference.path.substr(cut + 1);
  const size_t dot = file.rfind('.');
  return dot == std::string::npos || dot == 0 ? file : file.substr(0, dot);
}

int64_t writtenAt(const std::string& path) {
  std::error_code ec;
  const auto t = std::filesystem::last_write_time(std::filesystem::u8path(path), ec);
  return ec ? 0 : static_cast<int64_t>(t.time_since_epoch().count());
}

// Reads the file again at the next frame if it could not be read or was written since.
void lookAgain() {
  Reference& r = panel->reference;
  if (!r.running && !r.finished && !r.path.empty() && (!r.ready || writtenAt(r.path) != r.written)) r.path.clear();
}

// Follows the setting: reads the file it names, off this thread.
void followReference(App& a) {
  if (panel->reference.finished.exchange(false)) {
    if (panel->reference.worker.joinable()) panel->reference.worker.join();
    std::lock_guard<std::mutex> lk(panel->reference.mu);
    panel->reference.profile = panel->reference.read;
    panel->reference.ready = !panel->reference.cancel && panel->reference.profile.loudness > -70;
    if (panel->reference.cancel) panel->reference.path.clear();  // (not read to its end: read again when it is chosen again)
    compare();
  }
  if (!panel->view.measured) return;
  const std::string want = a.settings.getString(kReferenceSetting);
  if (want == panel->reference.path) return;
  if (panel->reference.running) {
    panel->reference.cancel = true;
    return;
  }
  if (panel->reference.finished) return;
  panel->reference.path = want;
  panel->reference.ready = false;
  compare();
  if (want.empty()) return;
  panel->reference.written = writtenAt(want);
  panel->reference.cancel = false;
  panel->reference.running = true;
  panel->reference.worker = std::thread([want, r = &panel->reference]() {
    threads::setName("gl-mixref");
    mixcheck::Profile p;
    try {
      DecodeCancelScope scope(&r->cancel);
      if (const SamplePtr s = loadSample(want)) {
        const std::vector<float>& right = s->right;
        AudioBuffer b(2, std::min(s->left.size(), right.size()));
        for (size_t i = 0; i < b.frames; ++i) b.at(0, i) = s->left[i], b.at(1, i) = right[i];
        if (!r->cancel) p = mixcheck::profileOf(b, static_cast<int>(s->sampleRate));
      }
    } catch (...) {
      crash::reportCurrentException("Mix check reference");
    }
    {
      std::lock_guard<std::mutex> lk(r->mu);
      r->read = p;
    }
    r->finished = true;
    r->running = false;
  });
}

void chooseReference(App& a) {
  const std::string now = a.settings.getString(kReferenceSetting);
  const size_t cut = now.find_last_of("/\\");
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = "Compare with a song";
  a.fileDialog.dir = cut != std::string::npos && cut > 0 ? now.substr(0, cut) : gl::platform::homeEnv() ? gl::platform::homeEnv() : ".";
  a.fileDialog.exts = audioFileExtensions();
  a.fileDialog.onOk = [&a](const std::string& p) {
    a.settings.set(kReferenceSetting, p);
    enter(a);
    lookAgain();
  };
}

void finish(App& a) {
  if (job.app != &a) return;
  host::runUiThreadTasks();  // hosted plugin calls of the render on its worker (the plugin's window has no ExportUi to do it)
  if (job.running) workerstall::watch(a, job.watch, job.beat, "Mix check", {});
  if (!job.finished.exchange(false)) return;
  if (job.worker.joinable()) job.worker.join();
  holds.clear();
  mixcheck::Report r;
  {
    std::lock_guard<std::mutex> lk(job.mu);
    r = std::move(job.report);
    job.report = {};
  }
  if (r.cancelled || job.project != a.doc.projectEpoch()) return;
  if (!r.error.empty()) {
    a.notify(r.error, true);
    return;
  }
  panel->view.report = std::move(r);
  panel->view.revision = job.revision, panel->view.project = job.project;
  panel->view.measured = true;
  lookAgain();
  compare();
  panel->view.open.clear();
  panel->view.closed = false;
}

// ---------------------------------------------------------------- drawing

struct Item {
  const Finding* f;
  std::string key;
  bool intended;
};

std::vector<Item> items(const Song& s) {
  std::vector<Item> v;
  for (const auto* all : {&panel->view.report.findings, &panel->view.against}) {
    for (const Finding& f : *all) {
      if (aboutTracks(f.kind) && s.mixerIndex(f.track) < 0) continue;  // the track was removed since
      std::string k = mixcheck::keyOf(f, panel->view.report.bars);
      const bool in = std::find(s.mixIntended.begin(), s.mixIntended.end(), k) != s.mixIntended.end();
      v.push_back({&f, std::move(k), in});
    }
  }
  return v;
}

void setIntended(App& a, const std::string& key, bool on) {
  const bool current = panel->view.revision == a.doc.revision();
  a.doc.editSong(on ? "mark as intended" : "mark as not intended", [&](Song& s) {
    auto& v = s.mixIntended;
    v.erase(std::remove(v.begin(), v.end(), key), v.end());
    if (on) v.push_back(key);
  });
  if (current) panel->view.revision = a.doc.revision();
}

void tile(ImDrawList* dl, ImVec2 p, Kind k, float size = kTile) {
  const ImU32 ink = theme::rgb(0x14181A);
  dl->AddRectFilled(p, ImVec2(p.x + size, p.y + size), kindColour(k), 3);
  const float u = size / 14 * 0.78f, o = (size - 14 * u) / 2, w = std::max(1.2f, 1.7f * u);
  const auto at = [&](float x, float y) { return ImVec2(p.x + o + x * u, p.y + o + y * u); };
  const auto line = [&](std::initializer_list<ImVec2> pts) { dl->AddPolyline(pts.begin(), static_cast<int>(pts.size()), ink, w); };
  if (k == Kind::ReverbOnly) {
    line({at(2, 10.5f), at(2, 7), at(11.5f, 7)});
    line({at(8, 3.5f), at(11.5f, 7), at(8, 10.5f)});
  } else if (k == Kind::Buried) {
    dl->PathLineTo(at(1.5f, 8));
    dl->PathBezierCubicCurveTo(at(2.5f, 0.5f), at(11.5f, 0.5f), at(12.5f, 8));
    dl->PathStroke(ink, w);
    line({at(4.5f, 11), at(9.5f, 11)});
  } else if (k == Kind::TrackMono) {
    line({at(1.5f, 3.5f), at(1.5f, 10.5f)});
    line({at(12.5f, 3.5f), at(12.5f, 10.5f)});
    line({at(4.8f, 4.8f), at(9.2f, 9.2f)});
    line({at(9.2f, 4.8f), at(4.8f, 9.2f)});
  } else if (k == Kind::WideBass) {
    line({at(5.5f, 7), at(1.5f, 7)});
    line({at(4, 4), at(1.5f, 7), at(4, 10)});
    line({at(8.5f, 7), at(12.5f, 7)});
    line({at(10, 4), at(12.5f, 7), at(10, 10)});
  } else if (k == Kind::Between) {
    line({at(1.5f, 4.5f), at(12.5f, 4.5f)});
    dl->PathLineTo(at(2, 12));
    dl->PathBezierCubicCurveTo(at(5, -2.5f), at(9, -2.5f), at(12, 12));
    dl->PathStroke(ink, w);
  } else if (k == Kind::Squashed) {
    line({at(1.5f, 2.5f), at(12.5f, 2.5f)});
    line({at(1.5f, 11.5f), at(12.5f, 11.5f)});
    line({at(1.5f, 7), at(12.5f, 7)});
  } else if (k == Kind::StartSilence) {
    line({at(12.5f, 3), at(12.5f, 11)});
    line({at(9.2f, 5), at(9.2f, 9)});
    line({at(1, 7), at(6.2f, 7)});
  } else if (k == Kind::MonoLoss) {
    dl->AddCircle(at(5.2f, 7), 3.7f * u, ink, 0, w);
    dl->AddCircle(at(8.8f, 7), 3.7f * u, ink, 0, w);
  } else if (k == Kind::Drop) {
    line({at(1.5f, 4), at(7, 4), at(7, 10.5f), at(12.5f, 10.5f)});
  } else if (k == Kind::Peaks) {
    line({at(1.5f, 4), at(12.5f, 4)});
    line({at(3, 7.5f), at(3, 12)});
    line({at(7, 1.5f), at(7, 12)});
    line({at(11, 7.5f), at(11, 12)});
  } else if (k == Kind::NoPath) {
    line({at(1.5f, 7), at(6, 7)});
    line({at(8.5f, 4.5f), at(12.5f, 9.5f)});
    line({at(12.5f, 4.5f), at(8.5f, 9.5f)});
  } else if (k == Kind::Doubled) {
    line({at(1.5f, 4.5f), at(12.5f, 4.5f)});
    line({at(1.5f, 9.5f), at(12.5f, 9.5f)});
    line({at(10, 2), at(12.5f, 4.5f), at(10, 7)});
    line({at(10, 7), at(12.5f, 9.5f), at(10, 12)});
  } else if (k == Kind::Side) {
    line({at(1.5f, 8.5f), at(12.5f, 3.5f)});
    line({at(7, 6), at(7, 12)});
    line({at(4, 12), at(10, 12)});
  } else if (k == Kind::Rumble) {
    dl->PathLineTo(at(1.5f, 7));
    dl->PathBezierCubicCurveTo(at(4, 0), at(5, 0), at(7, 7));
    dl->PathBezierCubicCurveTo(at(9, 14), at(10, 14), at(12.5f, 7));
    dl->PathStroke(ink, w);
  } else if (k == Kind::Dull) {
    dl->PathLineTo(at(1.5f, 4.5f));
    dl->PathLineTo(at(5.5f, 4.5f));
    dl->PathBezierCubicCurveTo(at(8.5f, 4.5f), at(8.5f, 10), at(12.5f, 10));
    dl->PathStroke(ink, w);
  } else if (k == Kind::RefTone) {
    line({at(1.5f, 7), at(12.5f, 7)});
    line({at(4, 7), at(4, 2.5f)});
    line({at(10, 7), at(10, 11.5f)});
  } else if (k == Kind::RefLoudness) {
    line({at(4, 12), at(4, 6.5f)});
    line({at(10, 12), at(10, 2)});
  } else if (k == Kind::RefRange) {
    line({at(4, 9), at(4, 5)});
    line({at(10, 12), at(10, 2)});
  } else if (k == Kind::LowBoosts) {
    line({at(2, 11), at(12, 11)});
    line({at(3.5f, 7.5f), at(10.5f, 7.5f)});
    line({at(5, 4), at(9, 4)});
  } else if (k == Kind::TwoReverbs) {
    for (int i = 0; i < 3; ++i) {
      dl->PathArcTo(at(0.5f, 7), (4 + 3.2f * static_cast<float>(i)) * u, -0.75f, 0.75f);
      dl->PathStroke(ink, w);
    }
  } else {
    line({at(1.5f, 3), at(1.5f, 11)});
    line({at(4.8f, 5), at(4.8f, 9)});
    line({at(7.8f, 7), at(13, 7)});
  }
}

float levelY(double lufs, float top, float h) {
  const double level = std::max(-70.0, panel->view.report.loudness), lo = level - 14, hi = level + 8;
  return top + h * static_cast<float>(1 - std::clamp((lufs - lo) / (hi - lo), 0.0, 1.0));
}

// A line of steps, two points a bar; level stretches become one segment (many tiny ones draw thick).
void steps(ImDrawList* dl, const std::vector<ImVec2>& pts, ImU32 col, float thick) {
  std::vector<ImVec2> v;
  for (const ImVec2& p : pts) {
    if (v.size() > 1 && std::fabs(v.back().y - p.y) < 0.25f && std::fabs(v[v.size() - 2].y - p.y) < 0.25f) v.back().x = p.x;
    else v.push_back(p);
  }
  dl->AddPolyline(v.data(), static_cast<int>(v.size()), col, thick);
}

// Loudness of bars [first, last] as a stepped line.
void loudnessLine(ImDrawList* dl, ImVec2 p, float w, float h, int first, int last, float thick) {
  const float step = w / static_cast<float>(last - first + 1);
  std::vector<ImVec2> pts;
  for (int i = first; i <= last; ++i) {
    const float x = p.x + step * static_cast<float>(i - first), y = levelY(panel->view.report.bars[static_cast<size_t>(i)].level, p.y, h);
    pts.push_back(ImVec2(x, y)), pts.push_back(ImVec2(x + step, y));
  }
  steps(dl, pts, pal().text, thick);
}

struct Span {
  float x0, x1;
};
Span spanOf(const Finding& f, float x, float w) {
  const float n = static_cast<float>(std::max<size_t>(1, panel->view.report.bars.size()));
  if (f.wholeSong) return {x, x + w};
  if (f.kind == Kind::EndSilence) {
    const float a = x + w * std::min(1.0f, static_cast<float>(f.lastBar + 1) / n);
    return {std::min(a, x + w - 6), x + w};
  }
  if (f.kind == Kind::StartSilence) return {x, x + std::max(6.0f, w * static_cast<float>(f.firstBar) / n)};
  const float a = x + w * static_cast<float>(f.firstBar) / n, b = x + w * static_cast<float>(f.lastBar + 1) / n;
  return {a, std::max(b, a + 6)};
}

void choose(const std::string& key) {
  panel->view.open = key;
  panel->view.closed = false;
}

// A finding's place on the song, to click.
bool mark(const Item& it, const Song& s, bool adv, ImVec2 a, ImVec2 b, bool label = false) {
  ImGui::SetCursorScreenPos(a);
  ImGui::PushID(it.key.c_str());
  if (label) ImGui::PushID("label");
  const bool hit = ImGui::InvisibleButton("##mark", ImVec2(std::max(1.0f, b.x - a.x), std::max(1.0f, b.y - a.y)));
  if (!label && a11ytree::collecting()) a11ytree::node(a11y::Role::Button, words(s, *it.f, adv).title, barsText(*it.f));
  if (label) ImGui::PopID();
  ImGui::PopID();
  return hit;
}

struct Mark {
  const Item* item;
  ImVec2 a, b;
  bool label = false;
};
// Where marks lie over each other a click takes the first one added: the labels, then the shortest.
void clickMarks(const Song& s, bool adv, std::vector<Mark>& marks) {
  std::stable_sort(marks.begin(), marks.end(), [](const Mark& x, const Mark& y) { return x.label != y.label ? x.label : x.b.x - x.a.x < y.b.x - y.a.x; });
  std::string hit;
  for (const Mark& m : marks)
    if (mark(*m.item, s, adv, m.a, m.b, m.label)) hit = m.item->key;
  if (!hit.empty()) choose(hit);
}

void overview(const Song& s, const std::vector<Item>& list, bool adv) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x, h = 44;
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.well);
  dl->AddRect(p, ImVec2(p.x + w, p.y + h), P.line);
  if (!panel->view.report.bars.empty()) loudnessLine(dl, ImVec2(p.x + 1, p.y + 4), w - 2, h - 8, 0, static_cast<int>(panel->view.report.bars.size()) - 1, 1.5f);
  float y = p.y + h + 4;
  for (int k = 0; k < kFamilies; ++k) {
    if (std::none_of(list.begin(), list.end(), [&](const Item& i) { return family(i.f->kind) == k; })) continue;
    dl->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + w, y + 10), P.well);
    const Item* on = nullptr;
    std::vector<Mark> marks;
    for (const Item& i : list) {
      if (family(i.f->kind) != k) continue;
      const Span sp = spanOf(*i.f, p.x, w);
      dl->AddRectFilled(ImVec2(sp.x0, y), ImVec2(sp.x1, y + 10), kindColour(i.f->kind), 2);
      if (i.key == panel->view.open) on = &i;
      const bool covered = std::any_of(marks.begin(), marks.end(), [&](const Mark& o) { return o.a.x == sp.x0 && o.b.x == sp.x1; });
      if (!covered) marks.push_back({&i, ImVec2(sp.x0, y), ImVec2(sp.x1, y + 10)});
    }
    clickMarks(s, adv, marks);
    if (on) {
      const Span sp = spanOf(*on->f, p.x, w);
      dl->AddRect(ImVec2(sp.x0 - 1, y - 1), ImVec2(sp.x1 + 1, y + 11), P.text, 3.0f, 2.0f);
    }
    y += 13;
  }
  ImGui::SetCursorScreenPos(ImVec2(p.x, y));
  ImGui::Dummy(ImVec2(w, 6));
}

void box(App& a, ImDrawList* dl, ImVec2 p, ImVec2 q, const std::string& t) {
  const auto& P = pal();
  dl->AddRectFilled(p, q, P.surface700, 3);
  dl->AddRect(p, q, P.lineStrong, 3.0f);
  const float room = q.x - p.x - 12;
  const float tw = std::min(room, a.fontRegular->CalcTextSizeA(theme::kFontBody, FLT_MAX, 0, t.c_str()).x);
  theme::textEllipsis(dl, a.fontRegular, theme::kFontBody, ImVec2(std::floor((p.x + q.x - tw) / 2), theme::textTop(a.fontRegular, theme::kFontBody, p.y, q.y - p.y)), room, P.text,
                      t.c_str());
}

void arrow(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 c) {
  dl->AddLine(a, b, c, 2);
  const bool down = b.y > a.y + 1;
  const ImVec2 l = down ? ImVec2(b.x - 4, b.y - 6) : ImVec2(b.x - 6, b.y - 4), r = down ? ImVec2(b.x + 4, b.y - 6) : ImVec2(b.x - 6, b.y + 4);
  const ImVec2 head[3] = {l, b, r};
  dl->AddPolyline(head, 3, c, 2.0f);
}

void dashed(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 c) {
  const float len = std::max(std::fabs(b.x - a.x), std::fabs(b.y - a.y));
  for (float t = 0; t < len; t += 9) {
    const float e = std::min(len, t + 5);
    const auto at = [&](float d) { return ImVec2(a.x + (b.x - a.x) * d / len, a.y + (b.y - a.y) * d / len); };
    dl->AddLine(at(t), at(e), c, 1.5f);
  }
}

void legend(ImU32 c, const std::string& t) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + 4), ImVec2(p.x + 12, p.y + 11), c, 1);
  ImGui::Dummy(ImVec2(14, 14));
  ImGui::SameLine(0, 4);
  ImGui::PushFont(nullptr, theme::kFontCaption);
  ImGui::TextUnformatted(t.c_str());
  ImGui::PopFont();
}

void routePicture(App& a, const Finding& f, float w) {
  const Song& s = a.doc.song();
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float gap = 34, bw = std::floor((w - 2 * gap) / 3), top = p.y + 34, bh = 32, mid = top + bh / 2;
  const float x1 = p.x + bw + gap, x2 = p.x + 2 * (bw + gap);
  box(a, dl, ImVec2(p.x, top), ImVec2(p.x + bw, top + bh), f.tracks.size() > 1 ? std::string(tr("Each track")) : trackName(s, f.track));
  box(a, dl, ImVec2(x1, top), ImVec2(x1 + bw, top + bh), trackName(s, f.reverb));
  box(a, dl, ImVec2(x2, top), ImVec2(x2 + bw, top + bh), tr("Master"));
  arrow(dl, ImVec2(p.x + bw + 1, mid), ImVec2(x1 - 2, mid), kindInk(f.kind));
  arrow(dl, ImVec2(x1 + bw + 1, mid), ImVec2(x2 - 2, mid), kindInk(f.kind));
  const float l = p.x + bw / 2, r = x2 + bw / 2, y = p.y + 9;
  const bool twice = f.kind == Kind::Doubled;
  const ImU32 way = twice ? kindInk(f.kind) : P.textDim;
  const char* none = twice ? tr("And straight to the Master") : tr("No direct path");
  const float tw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0, none).x, c = (l + r) / 2;
  const auto part = [&](ImVec2 from, ImVec2 to) {
    if (twice) dl->AddLine(from, to, way, 2);
    else dashed(dl, from, to, way);
  };
  part(ImVec2(l, top), ImVec2(l, y));
  part(ImVec2(l, y), ImVec2(c - tw / 2 - 8, y));
  part(ImVec2(c + tw / 2 + 8, y), ImVec2(r, y));
  arrow(dl, ImVec2(r, y), ImVec2(r, top - 2), way);
  dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(std::floor(c - tw / 2), theme::textTop(a.fontRegular, theme::kFontCaption, y - 8, 16)), P.text, none);
  ImGui::Dummy(ImVec2(w, 34 + bh + 6));
}

void noPathPicture(App& a, const Finding& f, float w) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float bw = std::floor((w - 68) / 3), h = 32, mid = p.y + h / 2, x = p.x + w - bw, c = (p.x + bw + x) / 2;
  box(a, dl, p, ImVec2(p.x + bw, p.y + h), trackName(a.doc.song(), f.track));
  box(a, dl, ImVec2(x, p.y), ImVec2(p.x + w, p.y + h), tr("Master"));
  dashed(dl, ImVec2(p.x + bw + 4, mid), ImVec2(c - 12, mid), P.textDim);
  dashed(dl, ImVec2(c + 12, mid), ImVec2(x - 4, mid), P.textDim);
  dl->AddLine(ImVec2(c - 5, mid - 5), ImVec2(c + 5, mid + 5), kindInk(f.kind), 2);
  dl->AddLine(ImVec2(c + 5, mid - 5), ImVec2(c - 5, mid + 5), kindInk(f.kind), 2);
  ImGui::Dummy(ImVec2(w, h + 6));
}

// Two named bars, 0..1 long; the second (`own` = 1) or the first in the finding's colour.
void twoBars(App& a, Kind k, const char* const (&names)[2], const float (&part)[2], int own, float w) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  float lw = 0;
  for (const char* n : names) lw = std::max(lw, a.fontRegular->CalcTextSizeA(theme::kFontBody, FLT_MAX, 0, n).x);
  const float x = p.x + std::ceil(lw) + 12, room = std::max(20.0f, w - (x - p.x));
  for (int i = 0; i < 2; ++i) {
    const float y = p.y + 28 * static_cast<float>(i);
    dl->AddText(a.fontRegular, theme::kFontBody, ImVec2(p.x, theme::textTop(a.fontRegular, theme::kFontBody, y, 20)), P.text, names[i]);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + std::max(2.0f, room * std::clamp(part[i], 0.0f, 1.0f)), y + 20), i == own ? kindInk(k) : P.textDim, 2);
  }
  ImGui::Dummy(ImVec2(w, 54));
}

void sidePicture(App& a, const Finding& f, float w) {
  const float quiet = static_cast<float>(std::pow(10.0, -std::fabs(f.amount) / 20));
  const bool left = f.amount > 0;
  twoBars(a, f.kind, {tr("Left"), tr("Right")}, {left ? 1.0f : quiet, left ? quiet : 1.0f}, left ? 0 : 1, w);
}

void rumblePicture(App& a, const Finding& f, float w, bool adv) {
  twoBars(a, f.kind, {tr("The whole mix"), adv ? tr("Below 20 Hz") : tr("The rumble")}, {1, static_cast<float>(std::pow(10.0, -f.amount / 20))}, 1, w);
}

// The peak against full scale: what is over it in the finding's colour.
void peakPicture(App& a, const Finding& f, float w) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float x = std::floor(p.x + w * std::clamp(static_cast<float>(24 / (24 + f.amount)), 0.35f, 0.94f)), y = p.y + 20;
  const char* full = tr("As loud as it can be");
  dl->AddRectFilled(ImVec2(p.x, y), ImVec2(x, y + 20), P.textDim, 2);
  dl->AddRectFilled(ImVec2(x, y), ImVec2(p.x + w, y + 20), kindInk(f.kind), 2);
  dl->AddLine(ImVec2(x, y - 4), ImVec2(x, y + 24), P.text, 2);
  const float tw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0, full).x;
  dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(std::floor(clampSafe(x - tw / 2, p.x, p.x + w - tw)), p.y - 1), P.text, full);
  ImGui::Dummy(ImVec2(w, 50));
}

void barLabels(App& a, ImVec2 p, float w, int first, int last) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int n = last - first + 1;
  int every = 1;
  for (const int e : {1, 2, 4, 8, 16, 32, 64, 128, 256})
    if (every = e; w / static_cast<float>(n) * static_cast<float>(e) >= 44) break;
  for (int i = first; i <= last; ++i) {
    if ((i - first) % every) continue;
    char b[16];
    std::snprintf(b, sizeof b, "%d", barNumber(i));
    const float x = p.x + w * static_cast<float>(i - first) / static_cast<float>(n);
    if (x + a.fontMono->CalcTextSizeA(theme::kFontLabel, FLT_MAX, 0, b).x > p.x + w) break;
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(std::floor(x), p.y), P.text, b);
  }
}

void monoPicture(App& a, const Finding& f, float w, bool adv) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  if (!adv) {
    twoBars(a, f.kind, {tr("Two speakers"), tr("One speaker")}, {1, static_cast<float>(std::pow(10.0, -f.amount / 20))}, 1, w);
    return;
  }
  const auto& bars = panel->view.report.bars;
  const float h = 84, step = w / static_cast<float>(bars.size());
  double most = 6;
  for (const auto& b : bars) most = std::max(most, std::ceil(b.monoLoss));
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.well);
  for (size_t i = 0; i < bars.size(); ++i) {
    const float x = p.x + step * static_cast<float>(i), len = h * static_cast<float>(bars[i].monoLoss / most);
    dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + std::max(1.0f, step - (step > 4 ? 1.5f : 0.0f)), p.y + len), static_cast<int>(i) == f.worstBar ? kindInk(f.kind) : P.textDim);
  }
  barLabels(a, ImVec2(p.x, p.y + h + 4), w, 0, static_cast<int>(bars.size()) - 1);
  ImGui::Dummy(ImVec2(w, h + 22));
  legend(P.textDim, fmt(tr("Lost in mono, each bar (0 to %.0f dB)"), most));
  if (f.worstBar >= 0) {
    char b[64];
    std::snprintf(b, sizeof b, tr("Bar %d"), barNumber(f.worstBar));
    ImGui::SameLine(0, 14);
    legend(kindInk(f.kind), b);
  }
}

// Effects in a row, each with what it does under it.
void boostPicture(App& a, const Finding& f, float w, bool adv) {
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  std::vector<std::string> names;
  for (const mixcheck::Place& c : f.causes)
    if (std::string name = causeName(s, c); !name.empty() && names.size() < 4) names.push_back(std::move(name));
  const int n = static_cast<int>(names.size());
  if (n == 0) return;
  const float gap = 22, bw = std::floor((w - gap * static_cast<float>(n - 1)) / static_cast<float>(n)), h = 32;
  for (int i = 0; i < n; ++i) {
    const float x = p.x + (bw + gap) * static_cast<float>(i);
    box(a, dl, ImVec2(x, p.y), ImVec2(x + bw, p.y + h), names[static_cast<size_t>(i)]);
    if (i) arrow(dl, ImVec2(x - gap + 1, p.y + h / 2), ImVec2(x - 2, p.y + h / 2), kindInk(f.kind));
    const char* t = adv ? tr("raises lows") : tr("adds bass");
    const float tw = std::min(bw, a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0, t).x);
    theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(std::floor(x + (bw - tw) / 2), p.y + h + 4), bw, pal().text, t);
  }
  ImGui::Dummy(ImVec2(w, h + 22));
}

void roomsPicture(App& a, const Finding& f, float w) {
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float gap = 30, bw = std::floor((w - 2 * gap) / 3), h = 32, low = p.y + 46;
  const float x1 = p.x + bw + gap, x2 = p.x + 2 * (bw + gap), mid = p.y + 39;
  const ImU32 c = kindInk(f.kind);
  box(a, dl, ImVec2(p.x, mid - h / 2), ImVec2(p.x + bw, mid + h / 2), f.tracks.size() == 1 ? trackName(s, f.track) : std::string(tr("Each track")));
  box(a, dl, ImVec2(x1, mid - h / 2), ImVec2(x1 + bw, mid + h / 2), tr("Own reverb"));
  box(a, dl, ImVec2(x2, p.y), ImVec2(x2 + bw, p.y + h), trackName(s, f.reverb));
  box(a, dl, ImVec2(x2, low), ImVec2(x2 + bw, low + h), tr("The mix"));
  arrow(dl, ImVec2(p.x + bw + 1, mid), ImVec2(x1 - 2, mid), c);
  const float fork = x1 + bw + gap / 2;
  dl->AddLine(ImVec2(x1 + bw + 1, mid), ImVec2(fork, mid), c, 2);
  dl->AddLine(ImVec2(fork, p.y + h / 2), ImVec2(fork, low + h / 2), c, 2);
  arrow(dl, ImVec2(fork, p.y + h / 2), ImVec2(x2 - 2, p.y + h / 2), c);
  arrow(dl, ImVec2(fork, low + h / 2), ImVec2(x2 - 2, low + h / 2), c);
  ImGui::Dummy(ImVec2(w, 46 + h + 4));
}

void highsPicture(App& a, const Finding& f, float w, bool adv) {
  const auto& P = pal();
  const auto& bars = panel->view.report.bars;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  double hi = -144;
  for (const auto& b : bars) hi = std::max(hi, b.highs);
  const float h = 84, step = w / static_cast<float>(bars.size());
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.well);
  for (size_t i = 0; i < bars.size(); ++i) {
    const float x = p.x + step * static_cast<float>(i), len = h * static_cast<float>(std::clamp((bars[i].highs - hi + 45) / 48, 0.0, 1.0));
    const bool in = static_cast<int>(i) >= f.firstBar && static_cast<int>(i) <= f.lastBar;
    dl->AddRectFilled(ImVec2(x, p.y + h - len), ImVec2(x + std::max(1.0f, step - (step > 4 ? 1.5f : 0.0f)), p.y + h), in ? kindInk(f.kind) : P.textDim);
  }
  barLabels(a, ImVec2(p.x, p.y + h + 4), w, 0, static_cast<int>(bars.size()) - 1);
  ImGui::Dummy(ImVec2(w, h + 22));
  legend(P.textDim, adv ? tr("Above 5 kHz, each bar") : tr("Brightness, each bar"));
  ImGui::SameLine(0, 14);
  legend(kindInk(f.kind), barsText(f));
}

void silencePicture(const Finding& f, float w) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool start = f.kind == Kind::StartSilence;
  const float h = 28, cut = std::floor(w * (start ? 0.18f : 0.82f));
  const float m0 = start ? p.x + cut + 3 : p.x, m1 = start ? p.x + w : p.x + cut - 3, q0 = start ? p.x : p.x + cut, q1 = start ? p.x + cut : p.x + w;
  dl->AddRectFilled(ImVec2(m0, p.y), ImVec2(m1, p.y + h), P.textDim, 2);
  dl->AddRectFilled(ImVec2(q0, p.y), ImVec2(q1, p.y + h), theme::withAlpha(kindColour(f.kind), 0.28f), 2);
  dl->AddRect(ImVec2(q0, p.y), ImVec2(q1, p.y + h), kindInk(f.kind), 2.0f, 1.5f);
  ImGui::Dummy(ImVec2(w, h + 4));
  legend(P.textDim, tr("Music"));
  ImGui::SameLine(0, 14);
  legend(kindInk(f.kind), tr("Silence (not to scale)"));
}

void dropPicture(App& a, const Finding& f, float w) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const int n = static_cast<int>(panel->view.report.bars.size()), first = std::max(0, f.firstBar - 8), last = std::min(n - 1, f.lastBar + 8);
  const float h = 84, step = w / static_cast<float>(last - first + 1);
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.well);
  const ImVec2 q0(p.x + step * static_cast<float>(f.firstBar - first), p.y), q1(p.x + step * static_cast<float>(f.lastBar - first + 1), p.y + h);
  dl->AddRectFilled(q0, q1, theme::withAlpha(kindColour(f.kind), 0.28f), 2);
  dl->AddRect(q0, q1, kindInk(f.kind), 2.0f, 1.5f);
  loudnessLine(dl, ImVec2(p.x, p.y + 6), w, h - 12, first, last, 2);
  barLabels(a, ImVec2(p.x, p.y + h + 4), w, first, last);
  ImGui::Dummy(ImVec2(w, h + 22));
  legend(P.text, tr("Loudness, each bar"));
}

// Each range over or under the reference, the line in the middle.
void tonePicture(App& a, const Finding& f, float w, bool adv) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const char* const plain[mixcheck::kTones] = {tr("Bass"), tr("Low middle"), tr("Middle"), tr("Highs")};
  const char* const hz[mixcheck::kTones] = {"40\xE2\x80\x93" "150 Hz", "150\xE2\x80\x93" "600 Hz", "0.6\xE2\x80\x93" "4 kHz", "4\xE2\x80\x93" "16 kHz"};
  const float h = 92, mid = std::floor(p.y + h / 2), col = w / mixcheck::kTones, bar = std::floor(std::min(44.0f, col * 0.5f));
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.well);
  for (int t = 0; t < mixcheck::kTones; ++t) {
    const double d = panel->view.report.profile.tones[static_cast<size_t>(t)] - panel->reference.profile.tones[static_cast<size_t>(t)];
    const float len = std::max(1.0f, (h / 2 - 5) * static_cast<float>(std::min(1.0, std::fabs(d) / 12))), x = std::floor(p.x + col * (static_cast<float>(t) + 0.5f) - bar / 2);
    dl->AddRectFilled(ImVec2(x, d > 0 ? mid - len : mid), ImVec2(x + bar, d > 0 ? mid : mid + len), t == f.tone ? kindInk(f.kind) : P.textDim, 2);
    const auto label = [&](ImFont* font, float size, float y, ImU32 c, const std::string& s) {
      const float tw = std::min(col - 4, font->CalcTextSizeA(size, FLT_MAX, 0, s.c_str()).x);
      theme::textEllipsis(dl, font, size, ImVec2(std::floor(p.x + col * (static_cast<float>(t) + 0.5f) - tw / 2), y), col - 2, c, s.c_str());
    };
    label(a.fontRegular, theme::kFontCaption, p.y + h + 4, P.text, adv ? hz[t] : plain[t]);
    if (adv) label(a.fontMono, theme::kFontLabel, p.y + h + 21, P.text, fmt("%+.1f", d));
  }
  dl->AddLine(ImVec2(p.x, mid), ImVec2(p.x + w, mid), P.text, 1.5f);
  ImGui::Dummy(ImVec2(w, h + (adv ? 38.0f : 22.0f)));
  legend(P.text, tr("The line is the reference"));
}

void picture(App& a, const Finding& f, bool adv) {
  const float w = std::floor(std::min(ImGui::GetContentRegionAvail().x, kChartMax));
  if (f.kind == Kind::ReverbOnly || f.kind == Kind::Doubled) routePicture(a, f, w);
  else if (f.kind == Kind::MonoLoss) monoPicture(a, f, w, adv);
  else if (f.kind == Kind::NoPath) noPathPicture(a, f, w);
  else if (f.kind == Kind::Side) sidePicture(a, f, w);
  else if (f.kind == Kind::Rumble) rumblePicture(a, f, w, adv);
  else if (f.kind == Kind::Peaks || f.kind == Kind::Between) peakPicture(a, f, w);
  else if (f.kind == Kind::Dull) highsPicture(a, f, w, adv);
  else if (f.kind == Kind::LowBoosts) boostPicture(a, f, w, adv);
  else if (f.kind == Kind::TwoReverbs) roomsPicture(a, f, w);
  else if (f.kind == Kind::StartSilence || f.kind == Kind::EndSilence) silencePicture(f, w);
  else if (f.kind == Kind::RefTone) tonePicture(a, f, w, adv);
  else if (f.kind == Kind::RefLoudness || f.kind == Kind::RefRange) {
    const bool range = f.kind == Kind::RefRange;
    const double own = range ? panel->view.report.profile.range : std::pow(10.0, panel->view.report.profile.loudness / 20), ref = range ? panel->reference.profile.range : std::pow(10.0, panel->reference.profile.loudness / 20), top = std::max({own, ref, 1e-6});
    twoBars(a, f.kind, {tr("This song"), tr("The reference")}, {static_cast<float>(own / top), static_cast<float>(ref / top)}, 0, w);
  } else if (f.kind == Kind::Buried) twoBars(a, f.kind, {tr("Covered"), tr("Heard")}, {static_cast<float>(f.amount), static_cast<float>(1 - f.amount)}, 0, w);
  else if (f.kind == Kind::WideBass || f.kind == Kind::TrackMono) twoBars(a, f.kind, {tr("Two speakers"), tr("One speaker")}, {1, static_cast<float>(std::pow(10.0, -f.amount / 20))}, 1, w);
  else if (f.kind == Kind::Squashed) twoBars(a, f.kind, {tr("Loudest moment"), tr("Average")}, {1, static_cast<float>(std::pow(10.0, -std::max(0.0, f.amount) / 20))}, 1, w);
  else dropPicture(a, f, w);
}

void openTrack(App& a, ObjectId id) {
  a.selMixer = id;
  a.showMixer = true;
  a.focusWindow = "Mixer";
}

// Buttons side by side while they fit.
bool action(const std::string& text, const char* id, const char* hint, bool& firstOne) {
  const std::string label = text + "##" + id;
  const float w = ui::TextButtonWidth(label.c_str());
  if (!firstOne) {
    ImGui::SameLine(0, theme::kS2);
    if (ImGui::GetContentRegionAvail().x < w) ImGui::NewLine();
  }
  firstOne = false;
  return ui::TextButton(label.c_str(), false, 0, hint);
}

void actions(App& a, const Item& it) {
  const Song& s = a.doc.song();
  const Finding& f = *it.f;
  char b[200];
  bool firstOne = true;
  // The tracks behind it, to open (what covers a track is the second one of interest).
  const auto openTracks = [&](const std::vector<ObjectId>& ids, size_t most, int from) {
    for (size_t i = 0; i < ids.size() && i < most; ++i) {
      if (s.mixerIndex(ids[i]) < 0) continue;
      std::snprintf(b, sizeof b, tr("Open %s"), trackName(s, ids[i]).c_str());
      if (action(b, ("openTrack" + std::to_string(from + static_cast<int>(i))).c_str(), "Show the track in the Mixer", firstOne)) openTrack(a, ids[i]);
    }
  };
  if (f.kind == Kind::Buried) {
    openTracks({f.track}, 1, 1);
    openTracks(f.tracks, 1, 2);
  } else if (f.kind == Kind::TrackMono) {
    openTracks({f.track}, 1, 1);
  } else if (f.kind == Kind::Drop || f.kind == Kind::Dull || f.kind == Kind::StartSilence || f.kind == Kind::EndSilence || f.kind == Kind::Peaks || f.kind == Kind::Between) {
    const size_t bar = std::min(static_cast<size_t>(f.firstBar), panel->view.report.bars.size() - 1);
    std::snprintf(b, sizeof b, tr("Go to bar %d"), barNumber(static_cast<int>(bar)));
    if (action(b, "goToBar", "Move the playhead there", firstOne)) {
      if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);
      a.engine.setPosition(panel->view.report.bars[bar].start);
    }
    openTracks(f.tracks, 1, 1);
  } else if (f.kind == Kind::LowBoosts || f.kind == Kind::TwoReverbs || f.kind == Kind::Doubled) {
    for (size_t i = 0; i < f.causes.size() && i < 3; ++i) {
      if (f.kind == Kind::LowBoosts && i > 0) break;
      if (s.mixerIndex(f.causes[i].track) < 0) continue;
      std::snprintf(b, sizeof b, tr("Open %s"), trackName(s, f.causes[i].track).c_str());
      if (action(b, ("openTrack" + std::to_string(i + 1)).c_str(), "Show the track in the Mixer", firstOne)) openTrack(a, f.causes[i].track);
    }
  } else if (const Where at = f.causes.empty() ? Where{} : whereIs(s, f.causes[0]); at.track >= 0) {
    const ObjectId track = s.mixer[static_cast<size_t>(at.track)].id;
    const bool effect = at.slot >= 0 && !at.gone;
    std::snprintf(b, sizeof b, tr("Open %s"), effect ? causeName(s, f.causes[0]).c_str() : trackName(s, track).c_str());
    if (action(b, effect ? "openEffect" : "openTrack", effect ? "Open the effect" : "Show the track in the Mixer", firstOne)) {
      if (!effect) openTrack(a, track);
      else if (!pluginWindowShown(a, PluginTarget{track, at.slot})) togglePluginWindow(a, PluginTarget{track, at.slot});
    }
    if (f.kind == Kind::MonoLoss && !f.tracks.empty() && f.tracks[0] != track) openTracks(f.tracks, 1, 1);
  } else if (!aboutTracks(f.kind)) {
    openTracks(f.tracks, 2, 1);
  }
  if (action(tr(it.intended ? "Not intended" : "Mark as intended"), "intended",
             it.intended ? "Count this as something to check again" : "This is how it should sound: leave it out of the list. Saved with the project", firstOne))
    setIntended(a, it.key, !it.intended);
}

void paragraph(App& a, const std::string& head, const std::string& text) {
  if (!head.empty()) {
    ImGui::PushFont(a.fontBold, 0.0f);
    ImGui::TextUnformatted(head.c_str());
    ImGui::PopFont();
  }
  if (!text.empty()) ImGui::TextUnformatted(text.c_str());
  ImGui::Dummy(ImVec2(0, 4));
}

void explain(App& a, const Words& w) {
  if (!w.why.empty() || !w.because.empty()) paragraph(a, w.why, w.because);
  paragraph(a, w.why.empty() && w.tryThis.empty() ? std::string() : tr("Try this"), w.tryThis);
}

// One line of the list. `fold`: it opens in place (the narrow window).
bool row(App& a, const Item& it, bool adv, bool on, bool fold) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const Words w = words(a.doc.song(), *it.f, adv);
  const Finding& f = *it.f;
  const std::string where = !aboutTracks(f.kind) ? barsText(f) : f.kind != Kind::Buried && f.tracks.size() > 1 ? i18n::plural(static_cast<int>(f.tracks.size()), "%d track", "%d tracks") : trackName(a.doc.song(), f.track);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  ImGui::PushID(it.key.c_str());
  const bool hit = ImGui::InvisibleButton("##row", ImVec2(width, kRowH));
  const bool hov = ImGui::IsItemHovered();
  if (a11ytree::collecting()) {
    a11ytree::node(fold ? a11y::Role::TreeItem : a11y::Role::ListItem, w.title, where);
    a11ytree::states(fold ? (on ? a11y::state::Expanded : a11y::state::Collapsed) : on ? a11y::state::Selected : 0);
  }
  ImGui::PopID();
  const ImVec2 q(p.x + width, p.y + kRowH);
  const bool lit = on && !fold;
  if (lit) dl->AddRectFilled(p, q, P.paper);
  else if (on || hov) dl->AddRectFilled(p, q, P.surface800);
  dl->AddLine(ImVec2(p.x, p.y), ImVec2(q.x, p.y), P.line);
  float x = p.x + kPad;
  if (fold) {
    ui::drawIcon(dl, on ? ui::Icon::ChevronDown : ui::Icon::Chevron, ImVec2(x + 5, p.y + kRowH / 2), 10, P.text);
    x += 20;
  }
  tile(dl, ImVec2(x, std::floor(p.y + (kRowH - kTile) / 2)), it.f->kind);
  x += kTile + 9;
  const ImU32 ink = lit ? P.ink : it.intended ? P.textDim : P.text;
  const float ww = std::min(std::floor((q.x - x) * 0.4f), std::ceil(a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0, where.c_str()).x));
  theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(std::floor(q.x - kPad - ww), theme::textTop(a.fontRegular, theme::kFontCaption, p.y, kRowH)), ww + 1, ink, where.c_str());
  ImFont* font = on && fold ? a.fontBold : a.fontRegular;
  theme::textEllipsis(dl, font, theme::kFontBody, ImVec2(x, theme::textTop(font, theme::kFontBody, p.y, kRowH)), q.x - kPad - ww - 10 - x, ink, w.title.c_str());
  return hit;
}

void listView(App& a, const std::vector<Item>& list, bool adv) {
  const auto& P = pal();
  for (const Item& it : list) {
    const bool on = it.key == panel->view.open;
    if (row(a, it, adv, on, true)) {
      panel->view.closed = on;
      panel->view.open = on ? std::string() : it.key;
    }
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
    if (!on) continue;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    const float in = kPad + 20 + kTile + 9;
    ImGui::Dummy(ImVec2(0, 2));
    ImGui::Indent(in);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - in - kPad);
    const Words t = words(a.doc.song(), *it.f, adv);
    paragraph(a, {}, t.says);
    ImGui::BeginChild("##picture", ImVec2(w - in - kPad, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
    picture(a, *it.f, adv);
    ImGui::EndChild();
    ImGui::Dummy(ImVec2(0, 2));
    explain(a, t);
    ImGui::BeginChild("##actions", ImVec2(w - in - kPad, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
    actions(a, it);
    ImGui::EndChild();
    ImGui::PopTextWrapPos();
    ImGui::Unindent(in);
    ImGui::Dummy(ImVec2(0, 6));
    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(p, ImVec2(p.x + w, ImGui::GetCursorScreenPos().y), P.surface800);
    dl->ChannelsMerge();
  }
}

// ---- the full view ----

struct Lanes {
  float x = 0, w = 0;
  int bars = 0;
  float at(double bar) const { return x + w * static_cast<float>(bar / std::max(1, bars)); }
};

void laneFrame(App& a, ImVec2 p, float w, float h, const char* name, const char* sub) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p, ImVec2(p.x + kLabelW, p.y + h), P.surface800);
  dl->AddRectFilled(ImVec2(p.x + kLabelW, p.y), ImVec2(p.x + w, p.y + h), P.well);
  dl->AddLine(ImVec2(p.x, p.y + h), ImVec2(p.x + w, p.y + h), P.line);
  theme::textEllipsis(dl, a.fontRegular, theme::kFontBody, ImVec2(p.x + kPad, p.y + 7), kLabelW - kPad - 4, P.text, name);
  if (sub && h > 44) theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(p.x + kPad, p.y + 26), kLabelW - kPad - 4, P.textDim, sub);
}

// `taken`: where this lane's labels already are (two findings of the whole song start at the same place).
using Labels = std::vector<std::pair<float, float>>;
void placeMark(App& a, const Item& it, const Lanes& L, float y, float h, bool adv, Labels& taken, std::vector<Mark>& marks) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const Span sp = spanOf(*it.f, L.x, L.w);
  const bool on = it.key == panel->view.open;
  const ImVec2 p0(sp.x0, y), p1(sp.x1, y + h);
  dl->ChannelsSetCurrent(0);
  dl->AddRectFilled(p0, p1, theme::withAlpha(kindColour(it.f->kind), 0.28f), 2);
  dl->AddRect(p0, p1, on ? P.text : kindInk(it.f->kind), 2.0f, on ? 2.0f : 1.0f);
  marks.push_back({&it, p0, p1});
  dl->ChannelsSetCurrent(1);
  const std::string tag = words(a.doc.song(), *it.f, adv).tag;
  const float tw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0, tag.c_str()).x, bw = kTile + 5 + tw + 6;
  float x = sp.x0 + 3;
  if (sp.x1 - sp.x0 < bw + 6) x = sp.x1 + 3 + bw <= L.x + L.w ? sp.x1 + 3 : std::max(L.x + 2, sp.x0 - 3 - bw);
  for (size_t i = 0; i < taken.size(); ++i)
    if (x < taken[i].second && x + bw > taken[i].first) x = taken[i].second + 4, i = static_cast<size_t>(-1);
  taken.emplace_back(x, x + bw);
  marks.push_back({&it, ImVec2(x, y + 3), ImVec2(x + bw, y + 3 + kTile), true});
  dl->AddRectFilled(ImVec2(x, y + 3), ImVec2(x + bw, y + 3 + kTile), on ? P.paper : P.field, 3);
  tile(dl, ImVec2(x, y + 3), it.f->kind);
  dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(std::floor(x + kTile + 5), theme::textTop(a.fontRegular, theme::kFontCaption, y + 3, kTile)), on ? P.ink : P.text, tag.c_str());
}

void songLanes(App& a, const std::vector<Item>& list, bool adv) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const auto& bars = panel->view.report.bars;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  const Lanes L{p.x + kLabelW, w - kLabelW, static_cast<int>(bars.size())};
  Labels labels;
  const auto marks = [&](int kinds, float top, float h) {  // the labels over every colour of the lane
    labels.clear();
    std::vector<Mark> placed;
    dl->ChannelsSplit(2);
    for (const Item& i : list)
      if (family(i.f->kind) == kinds) placeMark(a, i, L, top, h, adv, labels, placed);
    dl->ChannelsMerge();
    clickMarks(s, adv, placed);
  };
  float y = p.y;

  struct Section {
    int bar;
    const std::string* name;
  };
  std::vector<Section> sections;
  for (const Marker& m : s.markers) {
    if (m.isKey() || m.name.empty()) continue;
    const auto b = std::upper_bound(bars.begin(), bars.end(), m.pos, [](Tick t, const mixcheck::Bar& x) { return t < x.start; });
    if (b != bars.begin() && m.pos < bars.back().end) sections.push_back({static_cast<int>(b - bars.begin()) - 1, &m.name});
  }
  std::sort(sections.begin(), sections.end(), [](const Section& x, const Section& z) { return x.bar < z.bar; });

  const float rulerH = sections.empty() ? 22.0f : 36.0f;
  dl->AddRectFilled(p, ImVec2(p.x + w, y + rulerH), P.surface950);
  dl->AddText(a.fontRegular, theme::kFontBody, ImVec2(p.x + kPad, theme::textTop(a.fontRegular, theme::kFontBody, y, rulerH)), P.text, tr("Bar"));
  if (sections.empty()) barLabels(a, ImVec2(L.x + 4, y + 5), L.w - 4, 0, L.bars - 1);
  for (size_t i = 0; i < sections.size(); ++i) {
    const float x = L.at(sections[i].bar), end = i + 1 < sections.size() ? L.at(sections[i + 1].bar) : L.x + L.w;
    char b[16];
    std::snprintf(b, sizeof b, "%d", barNumber(sections[i].bar));
    dl->AddLine(ImVec2(x, y), ImVec2(x, y + rulerH), P.lineStrong);
    if (end - x < 20) continue;
    theme::textEllipsis(dl, a.fontMono, theme::kFontLabel, ImVec2(x + 5, y + 4), end - x - 7, P.textDim, b);
    theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(x + 5, y + 18), end - x - 7, P.text, sections[i].name->c_str());
  }
  y += rulerH;
  const float lanesTop = y;

  const auto lane = [&](float h, const char* name, const char* sub) {
    laneFrame(a, ImVec2(p.x, y), w, h, name, sub);
    for (const Section& q : sections) dl->AddLine(ImVec2(L.at(q.bar), y), ImVec2(L.at(q.bar), y + h), P.gridBar);
  };
  lane(112, tr("Loudness"), tr("Each bar"));
  loudnessLine(dl, ImVec2(L.x, y + 26), L.w, 80, 0, L.bars - 1, 1.5f);
  marks(3, y + 1, 110);
  y += 113;

  lane(64, adv ? tr("Mono loss") : tr("One speaker"), adv ? tr("0 to \xE2\x88\x92" "6 dB") : tr("How much is lost"));
  const float step = L.w / static_cast<float>(std::max(1, L.bars));
  for (int i = 0; i < L.bars; ++i)
    dl->AddRectFilled(ImVec2(L.at(i), y), ImVec2(L.at(i) + std::max(1.0f, step - (step > 4 ? 1.5f : 0.0f)), y + 64 * static_cast<float>(std::min(1.0, bars[static_cast<size_t>(i)].monoLoss / 6))),
                      P.textDim);
  marks(1, y + 1, 62);
  y += 65;

  double hi = -144;
  for (const auto& q : bars) hi = std::max(hi, q.highs);
  lane(64, adv ? tr("Highs") : tr("Brightness"), adv ? tr("Above 5 kHz") : tr("Each bar"));
  {
    std::vector<ImVec2> pts;
    for (int i = 0; i < L.bars; ++i) {
      const float at = y + 60 - 54 * static_cast<float>(std::clamp((bars[static_cast<size_t>(i)].highs - hi + 45) / 45, 0.0, 1.0));
      pts.push_back(ImVec2(L.at(i), at)), pts.push_back(ImVec2(L.at(i + 1), at));
    }
    steps(dl, pts, P.text, 1.5f);
  }
  marks(2, y + 1, 62);
  y += 65;

  const auto tracks = std::count_if(list.begin(), list.end(), [](const Item& i) { return aboutTracks(i.f->kind); });
  if (tracks > 0) {
    const float h = std::max(48.0f, 28 * static_cast<float>(tracks) + 2);
    lane(h, tr("Tracks"), tr("Routing, balance"));
    float ty = y + 2;
    std::vector<Mark> placed;
    for (const Item& i : list)
      if (aboutTracks(i.f->kind)) labels.clear(), dl->ChannelsSplit(2), placeMark(a, i, L, ty, 25, adv, labels, placed), dl->ChannelsMerge(), ty += 28;
    clickMarks(s, adv, placed);
    y += h + 1;
  }

  const ImVec2 m = ImGui::GetIO().MousePos;
  const bool in = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && m.x >= L.x && m.x < L.x + L.w && m.y >= p.y && m.y < y;
  int bar = -1;
  if (in) {
    bar = clampSafe(static_cast<int>((m.x - L.x) / L.w * static_cast<float>(L.bars)), 0, L.bars - 1);
    dl->AddLine(ImVec2(m.x, lanesTop), ImVec2(m.x, y), P.hot);
  }
  std::string read;
  char b[200];
  if (bar >= 0) {
    const auto& q = bars[static_cast<size_t>(bar)];
    if (adv) std::snprintf(b, sizeof b, tr("Bar %d   Loudness %.1f LUFS   Mono loss %.1f dB"), barNumber(bar), q.level, q.monoLoss);  // count-ok: a bar
    else std::snprintf(b, sizeof b, tr("Bar %d"), barNumber(bar));
    read = b;
  } else if (adv) {
    std::snprintf(b, sizeof b, tr("Whole song   Loudness %.1f LUFS   Mono loss %.1f dB"), panel->view.report.loudness, panel->view.report.monoLoss);
    read = b;
  } else {
    read = tr("Click a coloured part to see what it is about.");
  }
  dl->AddText(adv ? a.fontMono : a.fontRegular, theme::kFontCaption, ImVec2(p.x + kPad, theme::textTop(adv ? a.fontMono : a.fontRegular, theme::kFontCaption, y, 28)), P.text, read.c_str());
  ImGui::SetCursorScreenPos(ImVec2(p.x, y));
  ImGui::Dummy(ImVec2(w, 28));
}

void fullView(App& a, const std::vector<Item>& list, bool adv) {
  const auto& P = pal();
  songLanes(a, list, adv);
  if (list.empty()) return;
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  ImGui::BeginChild("##list", ImVec2(kListW, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoBackground);
  for (const Item& it : list) {
    if (row(a, it, adv, it.key == panel->view.open, false)) choose(it.key);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
  }
  ImGui::EndChild();
  const auto it = std::find_if(list.begin(), list.end(), [](const Item& i) { return i.key == panel->view.open; });
  float bottom = ImGui::GetCursorScreenPos().y;
  if (it != list.end()) {
    ImGui::SetCursorScreenPos(ImVec2(p.x + kListW + 20, p.y + 14));
    ImGui::BeginChild("##detail", ImVec2(w - kListW - 20 - kPad, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoBackground);
    const Words t = words(a.doc.song(), *it->f, adv);
    const float room = ImGui::GetContentRegionAvail().x;
    const bool beside = room >= 560;
    const float textW = beside ? std::floor(std::min(380.0f, room * 0.46f)) : room;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    tile(ImGui::GetWindowDrawList(), at, it->f->kind);
    ImGui::SetCursorScreenPos(ImVec2(at.x + kTile + 9, at.y - 1));
    ImGui::PushFont(a.fontBold, theme::kFontTitle);
    ImGui::TextUnformatted(t.title.c_str());
    ImGui::PopFont();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + textW);
    paragraph(a, {}, t.says);
    if (!beside) picture(a, *it->f, adv);
    explain(a, t);
    ImGui::PopTextWrapPos();
    ImGui::BeginChild("##actions", ImVec2(textW, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
    actions(a, *it);
    ImGui::EndChild();
    ImGui::EndGroup();
    if (beside) {
      ImGui::SetCursorScreenPos(ImVec2(at.x + textW + 28, at.y + 2));
      ImGui::BeginGroup();
      picture(a, *it->f, adv);
      ImGui::EndGroup();
    }
    ImGui::EndChild();
    bottom = std::max(bottom, ImGui::GetCursorScreenPos().y);
  }
  const float foot = std::max(bottom, ImGui::GetWindowPos().y + ImGui::GetWindowHeight());
  ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + kListW, p.y), ImVec2(p.x + kListW, foot), P.line);
  ImGui::GetWindowDrawList()->AddLine(p, ImVec2(p.x + w, p.y), P.line);
}

void toolbar(App& a, bool full) {
  ui::BeginToolbar("##mixcheckbar");
  if (job.running && job.app != &a) {
    ImGui::BeginDisabled();
    ui::TextButton(panel->view.measured ? "Measure again" : "Measure");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tr("Another Gridline window is measuring its song. Try again when it is done."));
  } else if (job.running) {
    if (ui::TextButton("Cancel", false, 0, "Stop measuring")) job.cancel = true;
    ImGui::SameLine(0, theme::kS3);
    ui::AlignTextToButton();
    ImGui::Text(tr("Measuring %d%%"), static_cast<int>(std::lround(100 * std::clamp(job.progress.load(), 0.0, 1.0))));
  } else if (ui::TextButton(panel->view.measured ? "Measure again" : "Measure", false, 0, "Play the whole song through in the background, without sound, and check it")) {
    start(a);
  }
  if (panel->view.measured) {
    const char* names[2] = {tr(C_("editor view", "Main")), tr("Advanced")};
    const char* hints[2] = {"Main: what you hear and what to try, in everyday words", "Advanced: the same with the measurements"};
    float seg = 0;
    for (const char* n : names) seg = std::max(seg, std::ceil(ImGui::CalcTextSize(n).x + 20));
    const float need = 2 * seg + 4 + theme::kS2 + 26;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - need - theme::kS2));
    int idx = advanced(a) ? 1 : 0;
    if (ui::Segmented("##mcview", names, 2, &idx, seg, 0, hints)) a.settings.set(kViewSetting, std::string(idx ? "advanced" : "main"));
    ImGui::SameLine(0, theme::kS2);
    if (ui::IconButton("##mcfull", full ? ui::Icon::WindowDockin : ui::Icon::WindowPopout, false, 26, full ? "Back to the list" : "Full view: the whole song at once")) panel->view.resize = full ? -1 : 1;
  }
  ui::EndToolbar();
}

void headline(App& a, const std::string& t) {
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted(t.c_str());
  ImGui::PopFont();
}

// Under the headline: the song to compare with.
void referenceRow(App& a) {
  const std::string want = a.settings.getString(kReferenceSetting);
  if (want.empty()) {
    if (ui::TextButton("Compare with a song...##reference", false, 0, "Choose a finished song you like and see where yours differs")) chooseReference(a);
    return;
  }
  const bool settled = want == panel->reference.path && !panel->reference.running && !panel->reference.finished;
  const std::string change = std::string(tr("Change")) + "##reference";
  const float end = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - kPad, buttons = ui::TextButtonWidth(change.c_str()) + 26 + 2 * theme::kS2;
  const std::string name = referenceName();
  char b[400];
  std::snprintf(b, sizeof b, !settled ? tr("Listening to %s") : panel->reference.ready ? tr("Compared with %s") : tr("Cannot read %s"), name.c_str());
  ui::AlignTextToButton();
  const ImVec2 at = ImGui::GetCursorScreenPos(), p(at.x, at.y + ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset);
  const float room = std::max(40.0f, end - ImGui::GetCursorPosX() - buttons), tw = std::min(room, std::ceil(ImGui::CalcTextSize(b).x) + 1);
  theme::textEllipsis(ImGui::GetWindowDrawList(), a.fontRegular, theme::kFontBody, p, tw, pal().text, b);
  ImGui::Dummy(ImVec2(tw, ImGui::GetTextLineHeight()));
  if (ImGui::IsItemHovered() && tw >= room) ImGui::SetTooltip("%s", b);
  ImGui::SameLine(0, theme::kS2);
  if (ui::TextButton(change.c_str(), false, 0, "Compare with another song")) chooseReference(a);
  ImGui::SameLine(0, theme::kS2);
  if (ui::IconButton("##noReference", ui::Icon::Close, false, 26, "Stop comparing")) a.settings.set(kReferenceSetting, std::string());
  if (settled && panel->reference.ready && panel->view.against.empty()) ImGui::TextUnformatted(tr("Tone, loudness and contrast are close to it."));
}

void body(App& a) {
  const bool full = ImGui::GetContentRegionAvail().x >= kWideW;
  toolbar(a, full);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##mixcheck", ImVec2(0, 0));
  ImGui::PopStyleVar();
  const Song& s = a.doc.song();
  const bool measured = panel->view.measured, silent = panel->view.report.loudness <= -70;
  const std::vector<Item> all = items(s);
  // (a silent song with tracks that lead nowhere: they are shown, not the empty state)
  if (!measured || panel->view.report.bars.empty() || (silent && all.empty())) {
    const ImVec2 p = ImGui::GetCursorScreenPos(), r = ImGui::GetContentRegionAvail();
    if (measured)
      ui::EmptyState(ImGui::GetWindowDrawList(), p, ImVec2(p.x + r.x, p.y + r.y), "The song is silent", "Add something to the playlist, then measure again.");
    else
      ui::EmptyState(ImGui::GetWindowDrawList(), p, ImVec2(p.x + r.x, p.y + r.y), "Find what is worth checking in your mix",
                     "Measure listens to the whole song in the background. It never changes your mix.");
    ImGui::EndChild();
    return;
  }
  std::vector<Item> list;
  int marked = 0;
  for (const Item& i : all) {
    marked += i.intended ? 1 : 0;
    if (!i.intended || panel->view.showIntended) list.push_back(i);
  }
  const bool adv = advanced(a);
  if (!list.empty() && std::none_of(list.begin(), list.end(), [](const Item& i) { return i.key == panel->view.open; }) && (full || !panel->view.closed)) choose(list.front().key);

  const int left = static_cast<int>(all.size()) - marked;
  ImGui::Dummy(ImVec2(0, 4));
  ImGui::Indent(kPad);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - kPad);
  headline(a, left > 0 ? i18n::plural(left, "%d thing to check", "%d things to check") : std::string(tr("Nothing stands out")));
  if (left == 0)
    ImGui::TextUnformatted(tr("Mix check found nothing to point out. Your ears decide the rest."));
  if (panel->view.revision != a.doc.revision()) {
    ImGui::PushStyleColor(ImGuiCol_Text, pal().textDim);
    ImGui::TextUnformatted(tr("The song has changed since this was measured."));
    ImGui::PopStyleColor();
  }
  if (!silent) referenceRow(a);
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0, 2));
  if (full) {
    ImGui::Unindent(kPad);
    fullView(a, list, adv);
  } else {
    ImGui::BeginChild("##overview", ImVec2(ImGui::GetContentRegionAvail().x - kPad, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoBackground);
    overview(s, list, adv);
    ImGui::EndChild();
    ImGui::Unindent(kPad);
    listView(a, list, adv);
  }
  if (marked > 0) {
    ImGui::Dummy(ImVec2(0, 6));
    ImGui::Indent(kPad);
    const std::string t = panel->view.showIntended ? std::string(tr("Hide what is marked as intended")) : i18n::plural(marked, C_("one", "Show %d marked as intended"), C_("many", "Show %d marked as intended"));
    if (ui::TextButton((t + "##showIntended").c_str())) panel->view.showIntended = !panel->view.showIntended;
    ImGui::Unindent(kPad);
  }
  ImGui::Dummy(ImVec2(0, 8));
  ImGui::EndChild();
}

}  // namespace

void draw(App& a) {
  enter(a);
  finish(a);
  if (panel->view.measured && panel->view.project != a.doc.projectEpoch()) panel->view = {};
  if (job.running && job.app == &a && job.project != a.doc.projectEpoch()) job.cancel = true;
  if (!a.showMixCheck) return;
  followReference(a);
  if (panel->view.measured && !panel->view.report.bars.empty()) {
    const MeterMap meter(a.doc.song());
    panel->view.barsBefore = static_cast<int>(meter.barIndex(panel->view.report.bars[0].start) - meter.barIndex(livelook::arrangementOrigin(a)));
  }
  layoutui::dockFlags(ui::windowTitle(kWindow).c_str(), 0);
  const ImGuiWindow* w = ImGui::FindWindowByName(ui::windowTitle(kWindow).c_str());
  if (!w || !w->DockIsActive) ImGui::SetNextWindowSizeConstraints(ImVec2(340, 240), ImVec2(FLT_MAX, FLT_MAX));
  if (panel->view.resize && w && w->DockIsActive) {
    ImGui::SetNextWindowDockID(0, ImGuiCond_Always);  // out of the dock first, its size at the next frame
  } else if (panel->view.resize && w) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 size(std::min(panel->view.resize > 0 ? kWideSize : kNarrowSize, vp->WorkSize.x - 40), std::min(panel->view.resize > 0 ? std::max(w->SizeFull.y, kWideH) : kWindowH, vp->WorkSize.y - 40));
    const float right = vp->WorkPos.x + vp->WorkSize.x - size.x - 20, low = vp->WorkPos.y + vp->WorkSize.y - size.y - 20;
    // (by name: BeginDockWindow's first size would take the place of SetNextWindowSize)
    ImGui::SetWindowSize(w->Name, size, ImGuiCond_Always);
    ImGui::SetWindowPos(w->Name, ImVec2(clampSafe(w->Pos.x, vp->WorkPos.x, std::max(vp->WorkPos.x, right)), clampSafe(w->Pos.y, vp->WorkPos.y, std::max(vp->WorkPos.y, low))), ImGuiCond_Always);
    panel->view.resize = 0;
  }
  if (ui::BeginDockWindow(kWindow, &a.showMixCheck, ImVec2(kNarrowSize, kWindowH))) body(a);
  ui::EndDockWindow();
}

void shutdown(const App* a) {
  for (auto it = panels.begin(); it != panels.end();) {
    if (a && it->first != a) {
      ++it;
      continue;
    }
    Reference& r = it->second->reference;
    r.cancel = true;
    if (r.worker.joinable()) r.worker.join();
    it = panels.erase(it);
  }
  panel = nullptr;
  if (a && job.app != a) return;
  job.cancel = true;
  host::serveUiThreadTasksWhile(job.running);
  if (job.worker.joinable()) job.worker.join();
  holds.clear();
  job.finished = false;
  job.app = nullptr;
}

void dev(App& a, const std::string& what) {
  enter(a);
  if (what == "measure") {
    a.showMixCheck = true;
    start(a);
    host::serveUiThreadTasksWhile(job.running);
    finish(a);
  } else if (what.rfind("reference", 0) == 0) {
    a.settings.set(kReferenceSetting, what.size() > 10 ? what.substr(10) : std::string());
    followReference(a);
    if (panel->reference.worker.joinable()) panel->reference.worker.join();
    followReference(a);
  } else if (what == "wide" || what == "narrow") {
    panel->view.resize = what == "wide" ? 1 : -1;
  } else if (what == "advanced" || what == "main") {
    a.settings.set(kViewSetting, what);
  } else if (what.rfind("open ", 0) == 0) {
    const std::vector<Item> v = items(a.doc.song());
    const size_t i = static_cast<size_t>(std::max(0, std::atoi(what.c_str() + 5)));
    if (i < v.size()) choose(v[i].key);
  } else if (what.rfind("intended ", 0) == 0) {
    const std::vector<Item> v = items(a.doc.song());
    const size_t i = static_cast<size_t>(std::max(0, std::atoi(what.c_str() + 9)));
    if (i < v.size()) setIntended(a, v[i].key, !v[i].intended);
  } else {
    std::printf("mixcheck measured %d bars %zu loudness %.1f mono %.1f\n", panel->view.measured ? 1 : 0, panel->view.report.bars.size(), panel->view.report.loudness, panel->view.report.monoLoss);
    for (const Item& i : items(a.doc.song())) std::printf("mixcheck %s | %s | %s | intended %d\n", i.key.c_str(), words(a.doc.song(), *i.f, true).says.c_str(), barsText(*i.f).c_str(), i.intended ? 1 : 0);
    std::fflush(stdout);
  }
}

}  // namespace gl::mixcheckui
