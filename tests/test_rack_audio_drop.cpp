// Gridline: audio dropped on the channel rack becomes a Sampler channel. The drop table (a sample
// row is replaced, any other row is kept and the audio goes in a new Sampler below it), the drop
// plan for several files, and an arrangement audio clip carried onto the rack: the new Sampler
// holds the part of the file the clip plays (its trims), its reverse, pitch, stretch and tempo
// sync, and a note on it sounds like the clip.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/BrowserIndex.h"
#include "core/ExternalDrop.h"
#include "core/HeldFeatures.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "engine/ClipToSampler.h"
#include "engine/Render.h"
#include "engine/TimeStretch.h"

namespace fs = std::filesystem;
using namespace gl;
using browse::DropAction;
using browse::DropTarget;
using browse::Kind;

namespace {

std::string gDir;
void expect(bool ok, const std::string& name) { expect(ok, name.c_str()); }
bool near(double a, double b, double tol = 1e-3) { return std::fabs(a - b) <= tol; }

// A 16-bit mono WAV, half a second: a rising tone (so where a part of it starts can be heard).
std::string writeWav(const std::string& name) {
  const std::string p = gDir + "/" + name + ".wav";
  std::ofstream f(p, std::ios::binary);
  auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
  const uint32_t frames = 22050;
  f.write("RIFF", 4), u32(36 + frames * 2), f.write("WAVE", 4);
  f.write("fmt ", 4), u32(16), u16(1), u16(1), u32(44100), u32(44100 * 2), u16(2), u16(16);
  f.write("data", 4), u32(frames * 2);
  double ph = 0;
  for (uint32_t i = 0; i < frames; ++i) {
    ph += 2.0 * 3.141592653589793 * (200.0 + 800.0 * i / frames) / 44100.0;
    u16(static_cast<uint16_t>(static_cast<int16_t>(std::sin(ph) * 12000)));
  }
  return p;
}

float par(const PluginState& s, int i) { return s.params.size() > static_cast<size_t>(i) ? s.params[static_cast<size_t>(i)] : -999.0f; }

// A song with one sampler channel playing `wav` from one audio clip on track 0.
Song songWithClip(const std::string& wav, ObjectId& clip, ObjectId& ch) {
  Song s = makeEmptySong();
  s.tempo = 120;
  Channel c;
  c.id = s.allocateId();
  c.name = "Vocal take";
  c.plugin = defaultPluginState("gl.sampler");
  c.plugin.data = wav;
  c.mixerTrack = s.masterId();
  s.channels.push_back(c);
  Clip k;
  k.id = s.allocateId();
  k.kind = ClipKind::Audio;
  k.source = c.id;
  k.track = 0;
  k.start = 0;
  k.length = s.ppq;  // a beat: half a second at 120 BPM, the whole file
  if (s.tracks.size() < 8) s.tracks.resize(8);
  s.playlist.push_back(k);
  clip = k.id;
  ch = c.id;
  return s;
}

void testDropTable() {
  const browse::DropItem audio{Kind::Audio, "", PluginKind::Generator};
  expect(browse::dropAction(audio, DropTarget::Rack, "", false) == DropAction::NewSamplerChannel, "free space: a new sampler channel");
  expect(browse::dropAction(audio, DropTarget::Rack, "gl.sampler", true) == DropAction::ReplaceSample, "a sampler row: its sample is replaced");
  for (const char* t : {"gl.synth", "gl.scribe", "gl.kick", "vst3:Some Synth"})
    expect(browse::dropAction(audio, DropTarget::Rack, t, false) == DropAction::NewSamplerChannel,
           std::string("a row of ") + t + ": kept, a new sampler channel below it");
  // Scribe is public in 0.8.0: its row takes the whole file (rack_audio_drop_app drops onto it); held, it is no sample slot.
  if (held::scribe())
    expect(xdrop::rowTakesSample("gl.scribe") && xdrop::sampleSlot("gl.scribe") == xdrop::SampleSlot::Whole, "the pitch editor takes the whole file");
  else
    expect(!xdrop::rowTakesSample("gl.scribe") && xdrop::sampleSlot("gl.scribe") == xdrop::SampleSlot::None, "the pitch editor (held) is no sample slot");

  // Several files at once on a kept row: one new channel each, in order; the hint says the row stays.
  std::vector<xdrop::Item> items(3);
  const char* names[] = {"Kick.wav", "Snare.wav", "Hat.wav"};
  for (int i = 0; i < 3; ++i) items[static_cast<size_t>(i)].path = gDir + "/" + names[i], items[static_cast<size_t>(i)].name = names[i];
  std::vector<browse::DropItem> kinds(3, audio);
  xdrop::Context c;
  c.target = DropTarget::Rack;
  c.targetType = "gl.scribe";
  c.targetUsesSample = false;
  c.onChannel = true;
  c.targetName = "Lead vocal";
  xdrop::Plan p = xdrop::plan(items, kinds, c, {});
  expect(p.steps.size() == 3, "three files: three steps");
  bool allNew = true;
  for (size_t i = 0; i < p.steps.size(); ++i) allNew = allNew && p.steps[i].action == DropAction::NewSamplerChannel && p.steps[i].item == i;
  expect(allNew, "every file a new sampler channel, in the order dropped");
  expect(p.label.find("below Lead vocal (it stays as it is)") != std::string::npos, "hint: below the kept row (" + p.label + ")");
  // The free space and between rows.
  xdrop::Context f;
  f.target = DropTarget::Rack;
  p = xdrop::plan(items, kinds, f, {});
  expect(p.steps.size() == 3 && p.label.find("add 3 sampler channels") != std::string::npos, "free space: three new channels (" + p.label + ")");
  f.insertHere = true;
  p = xdrop::plan(items, kinds, f, {});
  expect(p.label.find("insert 3 sampler channels here") != std::string::npos, "between rows: inserted there (" + p.label + ")");
  // An unsupported file next to audio is reported, the audio still goes in.
  std::vector<xdrop::Item> mixed = {items[0], xdrop::Item{}};
  mixed[1].path = gDir + "/notes.xyz", mixed[1].name = "notes.xyz";
  std::vector<browse::DropItem> mk = {audio, browse::DropItem{Kind::Other, "", PluginKind::Generator}};
  p = xdrop::plan(mixed, mk, f, {});
  expect(p.steps.size() == 1 && p.unsupported.size() == 1, "an unsupported file is listed, the audio file still makes a channel");
}

void testWindowMath() {
  using cliptosampler::fileWindow;
  cliptosampler::Window w = fileWindow(0.1, 0.35, 0.5, false);
  expect(near(w.start, 0.1) && near(w.end, 0.35) && !w.reversed, "forward window: as it is");
  w = fileWindow(0.1, 0.35, 0.5, true);
  expect(near(w.start, 0.15) && near(w.end, 0.4) && w.reversed, "reversed window: mirrored over the file");
  w = fileWindow(-1, 9, 0.5, false);
  expect(near(w.start, 0) && near(w.end, 0.5), "a window past the file is clamped to it");
}

void testClipToSampler() {
  const std::string wav = writeWav("tone");
  ObjectId clip = kNoId, ch = kNoId;
  Song s = songWithClip(wav, clip, ch);
  // The source channel's own settings travel with the clip (a filter cutoff and attack set on it).
  s.channel(ch)->plugin.params[pp::SmpCutoff] = 5000.0f;
  s.channel(ch)->plugin.params[pp::SmpAttack] = 0.004f;

  // The whole clip: the whole file.
  cliptosampler::Window w;
  expect(cliptosampler::clipWindowOf(s, *s.clip(clip), w), "a playing audio clip has a window");
  expect(near(w.start, 0, 1e-3) && near(w.end, 0.5, 2e-3) && near(w.seconds, 0.5, 1e-3), "the whole clip: the whole file");
  PluginState st = cliptosampler::samplerFor(*s.clip(clip), *s.channel(ch), w);
  expect(st.type == "gl.sampler" && st.data == wav, "a sampler holding the clip's file");
  expect(near(par(st, pp::SmpStart), 0) && near(par(st, pp::SmpEnd), 1, 5e-3), "start and end: the whole sample");
  expect(near(par(st, pp::SmpCutoff), 5000) && near(par(st, pp::SmpAttack), 0.004f, 1e-6), "the source channel's settings are kept");
  expect(cliptosampler::channelName(s, *s.clip(clip)) == "Vocal take", "named after its source channel");
  s.clip(clip)->name = "Chorus hook";
  expect(cliptosampler::channelName(s, *s.clip(clip)) == "Chorus hook", "a clip's own name wins");

  // Trimmed: starts 0.1 s in (left edge dragged) and is cut to a quarter second.
  Clip& k = *s.clip(clip);
  k.audioStart = 0.1;
  k.length = s.ppq / 2;
  expect(cliptosampler::clipWindowOf(s, k, w), "a trimmed clip has a window");
  expect(near(w.start, 0.1, 2e-3) && near(w.end, 0.35, 3e-3), "trimmed: the part it plays (" + std::to_string(w.start) + ".." + std::to_string(w.end) + ")");
  st = cliptosampler::samplerFor(k, *s.channel(ch), w);
  expect(near(par(st, pp::SmpStart), 0.2, 5e-3) && near(par(st, pp::SmpEnd), 0.7, 7e-3), "trims become the sampler's start and end");

  // Reversed.
  k.reverse = true;
  expect(cliptosampler::clipWindowOf(s, k, w) && w.reversed, "a reversed clip plays backwards");
  st = cliptosampler::samplerFor(k, *s.channel(ch), w);
  expect(par(st, pp::SmpReverse) >= 0.5f, "the sampler plays it backwards too");
  k.reverse = false;
  expect(cliptosampler::clipWindowOf(s, k, w) && !w.reversed, "forward again");

  // Pitch, stretch, tempo sync.
  k.pitch = 300;
  st = cliptosampler::samplerFor(k, *s.channel(ch), w);
  expect(near(par(st, pp::SmpPitchShift), 300) && stretch::keepsPitch(stretch::modeOf(par(st, pp::SmpStretchMode))),
         "the clip's pitch: added to the pitch shift, stretching so its timing stays");
  k.pitch = 0;
  k.stretch = 2.0;
  k.syncBpm = 95;
  st = cliptosampler::samplerFor(k, *s.channel(ch), w);
  expect(near(par(st, pp::SmpTimeStretch), 2.0) && near(par(st, pp::SmpFitTempo), 95) && stretch::keepsPitch(stretch::modeOf(par(st, pp::SmpStretchMode))),
         "stretch and tempo sync: time stretch, fitted at the clip's tempo, pitch kept");
  k.tempoLock = true;
  st = cliptosampler::samplerFor(k, *s.channel(ch), w);
  expect(!stretch::keepsPitch(stretch::modeOf(par(st, pp::SmpStretchMode))), "a tempo-locked clip on a resampling channel keeps resampling");
  k.tempoLock = false, k.stretch = 1.0, k.syncBpm = 0;

  // Replacing a sample row's sample brings only the clip's part of the file.
  PluginState row = defaultPluginState("gl.sampler");
  row.params[pp::SmpCutoff] = 1234.0f;
  cliptosampler::applyWindow(row, w);
  expect(near(par(row, pp::SmpStart), 0.2, 5e-3) && near(par(row, pp::SmpCutoff), 1234.0f), "replace: the part of the file, the row's own settings stay");

  // A clip source that is not a sampler: a fresh sampler with its file.
  Channel other;
  other.name = "Scratch deck";
  other.plugin = defaultPluginState("gl.scratch");
  other.plugin.data = wav + "\nsomething else";
  st = cliptosampler::samplerForSource(other);
  expect(st.type == "gl.sampler" && st.data == wav, "another instrument's file in a fresh sampler");
  // No audio: nothing.
  Clip none = k;
  none.source = 987654;
  expect(!cliptosampler::clipWindowOf(s, none, w), "a clip without a source channel has no window");
}

double rmsOf(const AudioBuffer& b, size_t f0, size_t f1) {
  double e = 0;
  size_t n = 0;
  for (size_t i = f0; i < f1 && i < b.frames; ++i, ++n) e += b.at(0, i) * b.at(0, i) + b.at(1, i) * b.at(1, i);
  return n ? std::sqrt(e / static_cast<double>(n)) : 0.0;
}

// A note on the new Sampler sounds like the clip: the same part of the file, at the same speed.
void testSoundsLikeClip() {
  const std::string wav = writeWav("compare");
  ObjectId clip = kNoId, ch = kNoId;
  Song s = songWithClip(wav, clip, ch);
  Clip& k = *s.clip(clip);
  k.audioStart = 0.1;
  k.length = s.ppq / 2;
  RenderOptions o;
  o.tail = s.ppq;
  const AudioBuffer clipOnly = renderSong(s, o);

  cliptosampler::Window w;
  expect(cliptosampler::clipWindowOf(s, k, w), "window for the comparison");
  Song t = s;
  t.playlist.clear();
  Channel n;
  n.id = t.allocateId();
  n.name = cliptosampler::channelName(t, *s.clip(clip));
  n.plugin = cliptosampler::samplerFor(*s.clip(clip), *s.channel(ch), w);
  n.mixerTrack = t.masterId();
  t.channels.push_back(n);
  t.patterns[0].steps[n.id] = std::vector<uint8_t>(16, 0);
  t.patterns[0].steps[n.id][0] = 100;
  Clip pc;
  pc.id = t.allocateId();
  pc.kind = ClipKind::Pattern;
  pc.pattern = t.patterns[0].id;
  pc.track = 1;
  pc.start = 0;
  pc.length = t.ppq * 4;
  t.playlist.push_back(pc);
  const AudioBuffer note = renderSong(t, o);
  const size_t part = 44100 / 5;  // the first 0.2 s (inside the quarter second both play)
  expect(rmsOf(note, 0, part) > 1e-3, "a note on the new sampler makes sound");
  double xy = 0, xx = 0, yy = 0;
  for (size_t i = 0; i < part && i < note.frames && i < clipOnly.frames; ++i) {
    const double x = clipOnly.at(0, i), y = note.at(0, i);
    xy += x * y, xx += x * x, yy += y * y;
  }
  const double corr = xx > 0 && yy > 0 ? xy / std::sqrt(xx * yy) : 0;
  expect(corr > 0.9, "the note plays the clip's part of the file (correlation " + std::to_string(corr) + ")");
  // After the clip's end the sampler stops too (its end is the clip's end).
  expect(rmsOf(note, 44100 * 3 / 10, 44100 * 4 / 10) < rmsOf(note, 0, part) * 0.2, "the sampler stops where the clip ended");

  // Saved and loaded, the new channel keeps its trims.
  const std::string path = gDir + "/rackdrop.gridline";
  std::string err;
  expect(saveProject(path, t, &err), "save the song with the new sampler");
  Song back;
  expect(loadProject(path, back, &err), "load it back");
  const Channel* nb = back.channel(n.id);
  expect(nb && near(par(nb->plugin, pp::SmpStart), par(n.plugin, pp::SmpStart), 1e-6) && near(par(nb->plugin, pp::SmpEnd), par(n.plugin, pp::SmpEnd), 1e-6),
         "the trims are saved with the project");
}

// K-563: the clip's gain, pan and fades come along.
void testLevels() {
  const std::string wav = writeWav("levels");
  ObjectId clip = kNoId, ch = kNoId;
  Song s = songWithClip(wav, clip, ch);
  Clip& c = *s.clip(clip);
  cliptosampler::Window w;
  auto made = [&] {
    expect(cliptosampler::clipWindowOf(s, c, w), "levels: the clip's window");
    Channel n;
    n.plugin = cliptosampler::samplerFor(c, *s.channel(ch), w);
    const Channel& from = *s.channel(ch);
    cliptosampler::applyLevels(n, from.gain, from.pan, s, c, w);
    return n;
  };
  const Channel plain = made();
  expect(near(plain.gain, Channel{}.gain, 1e-6) && near(plain.pan, 0.0, 1e-6) && par(plain.plugin, pp::SmpFadeIn) == 0 && par(plain.plugin, pp::SmpFadeOut) == 0,
         "levels: a plain clip changes nothing");
  TempoMap map;
  map.build(s);
  const double secs = map.secondsAt(static_cast<double>(c.start + s.clipLength(c))) - map.secondsAt(static_cast<double>(c.start));
  c.gain = 0.5f, c.pan = -0.25f, c.fadeIn = secs * 0.1, c.fadeOut = secs * 0.2;
  const Channel n = made();
  expect(near(n.gain, 0.5 * Channel{}.gain, 1e-6), "levels: the clip's gain on a new channel's volume");
  expect(near(n.pan, -0.25, 1e-6), "levels: the clip's pan is the channel's pan");
  expect(near(par(n.plugin, pp::SmpFadeIn), 0.1, 1e-4), "levels: the fade in, as a part of what plays");
  expect(near(par(n.plugin, pp::SmpFadeOut), 0.2, 1e-4), "levels: the fade out, as a part of what plays");
  s.channel(ch)->gain = 0.3f, s.channel(ch)->pan = 0.5f;  // the clip plays through its channel's volume and pan
  const Channel through = made();
  expect(near(through.gain, 0.5 * 0.3, 1e-6), "levels: times the volume of the channel it played through");
  expect(near(through.pan, 0.25, 1e-6), "levels: and that channel's pan added");
  s.channel(ch)->gain = Channel{}.gain, s.channel(ch)->pan = 0.0f;
  c.gain = 40.0f, c.fadeIn = secs * 3;
  const Channel top = made();
  expect(top.gain > Channel{}.gain && top.gain <= 2.0f && near(par(top.plugin, pp::SmpFadeIn), 0.5, 1e-6), "levels: kept inside the channel's and the sampler's ranges");
  c.gain = 1, c.pan = 0, c.fadeIn = c.fadeOut = 0;
  s.channel(ch)->plugin.params[pp::SmpFadeIn] = 0.3f;
  expect(near(par(made().plugin, pp::SmpFadeIn), 0.3, 1e-6), "levels: without its own fades the source sampler's stay");
}

// K-563: the new channel plays through the mixer track of the channel its clip came from.
void testOutput() {
  Song s = makeEmptySong();
  MixerTrack bus;
  bus.id = s.allocateId();
  s.mixer.push_back(bus);
  auto out = [&](ObjectId source) {
    Channel n;
    n.mixerTrack = s.masterId();
    cliptosampler::applyOutput(n, s, source);
    return n.mixerTrack;
  };
  expect(out(bus.id) == bus.id, "output: the source channel's mixer track");
  expect(out(s.masterId()) == s.masterId(), "output: a source on the Master stays there");
  expect(out(kNoId) == s.masterId(), "output: a source without a mixer track gives the Master");
  expect(out(999999) == s.masterId(), "output: so does a track the song does not have");
}

}  // namespace

int main() {
  gDir = test::hermeticTestEnv("rackaudiodrop");
  testDropTable();
  testWindowMath();
  testClipToSampler();
  testSoundsLikeClip();
  testLevels();
  testOutput();
  return finish();
}
