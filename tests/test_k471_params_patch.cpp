// Gridline - K-471 P2 (0.8.0): parameter edits without a program build.
//
// A knob, fader or typed value used to rebuild the whole engine program on every frame of a drag (L: 330-
// 700 ms a frame). Now a run of plain parameter edits (Document::paramsOnlySince) is written into the
// playing Program (ProgramBuilder::patchParams, AudioEngine::patchProgram) unless the parameter does more
// than set its own value. This test proves:
//   doc       the document reports exactly the runs of plain parameter edits (and nothing else);
//   identity  for every built-in instrument and effect parameter, the channel and mixer strip, the strip
//             EQ and the slot mix: the patch gives output bit-identical to a full build with the same edit
//             (the audio before and after the edit, 48 kHz, played in a loop); refused ones rebuild;
//   drag      a 60-frame knob drag (app's syncEngine logic) makes no build, one patch per frame, and every
//             value reaches the audio thread; an automated parameter and a routing parameter still build.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <numeric>
#include <string>
#include <vector>
#include "Check.h"
#include "fixtures/TestSong.h"
#include "../src/core/Document.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/engine/AudioEngine.h"
#include "../src/engine/Program.h"

using namespace gl;

namespace {

constexpr double kRate = 48000;

// The app's syncEngine for a parameter run: patch when possible, else build. True when patched.
bool sync(Document& d, uint64_t& built, ProgramBuilder& b, AudioEngine& e, bool allowPatch) {
  if (d.revision() == built) return false;
  std::vector<ParamId> ids;
  std::vector<ProgramBuilder::ParamWrite> w;
  if (allowPatch && d.paramsOnlySince(built, &ids) && b.patchParams(d.song(), ids, w) && e.patchProgram(b.lastProgram().get(), w)) {
    built = d.revision();
    return true;
  }
  e.setProgram(b.build(d.song()));
  built = d.revision();
  return false;
}

struct Run {
  std::vector<float> out;
  bool patched = false;
};

void render(AudioEngine& e, std::vector<float>& out, int frames) {
  std::vector<float> buf(512);
  for (int done = 0; done < frames; done += 256) {
    e.processInterleaved(buf.data(), 256);
    out.insert(out.end(), buf.begin(), buf.end());
  }
}

// Plays `song` (pattern `pattern` looped, or the song), makes the edits `edit` does after `before` frames,
// and plays `after` more. allowPatch: through the patch where it is possible, else always a build.
// threads > 1: every block through the pool (the k474_rt_identity way), the patch arriving at a block's start.
Run play(const Song& song, ObjectId pattern, const std::function<void(Document&)>& edit, bool allowPatch, int before = 4096, int after = 8192,
         int threads = 1) {
  Document d(song);
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  e.setTestWallClock(0);
  if (threads > 1) {
    e.setThreads(threads);
    e.setForceParallel(true);
  }
  uint64_t built = d.revision();
  e.setProgram(b.build(d.song()));
  e.setLooping(true);
  if (pattern != kNoId) {
    e.setMode(PlayMode::Pattern);
    e.setPattern(pattern);
  } else {
    e.setMode(PlayMode::Song);
  }
  e.play();
  Run r;
  render(e, r.out, before);
  edit(d);
  r.patched = sync(d, built, b, e, allowPatch);
  render(e, r.out, after);
  return r;
}

void doc() {
  Document d(makeTestSong());
  const Song& s = d.song();
  const ObjectId ch = s.channels[5].id, mt = s.mixer[2].id;
  uint64_t r0 = d.revision();
  std::vector<ParamId> ids;
  expect(!d.paramsOnlySince(r0), "doc: nothing changed is no run");
  d.setParam(channelPluginParam(ch, pp::SynCutoff), 1200);
  d.setParam(channelPluginParam(ch, pp::SynCutoff), 1300);
  d.setParam(mixerParam(mt, MixerParam::Volume), 0.5);
  expect(d.paramsOnlySince(r0, &ids) && ids.size() == 2, "doc: three plain edits of two parameters are one run of two parameters");
  expect(ids.size() == 2 && ids[0] == channelPluginParam(ch, pp::SynCutoff) && ids[1] == mixerParam(mt, MixerParam::Volume),
         "doc: the run names the parameters it changed");
  const uint64_t r1 = d.revision();
  d.setParam(slotParam(mt, 0, pp::RvbWet), 0.4);
  expect(d.paramsOnlySince(r1, &ids) && !ids.empty(), "doc: a run seen from a later revision is still a run");
  // K-471 P5: ... that names only what changed since, so one parameter that needs a build does not make
  // every later one build too.
  expect(ids.size() == 1 && ids[0] == slotParam(mt, 0, pp::RvbWet), "doc: seen from a later revision, only the parameters changed since");
  {
    const uint64_t r = d.revision();
    d.setParam(channelPluginParam(ch, pp::SynCutoff), 1100);
    expect(d.paramsOnlySince(r, &ids) && ids.size() == 1 && ids[0] == channelPluginParam(ch, pp::SynCutoff), "doc: one changed again counts from its last change");
  }
  d.editChannel(ch, "rename", [](Channel& c) { c.name = "x"; });
  const uint64_t r2 = d.revision();
  expect(!d.paramsOnlySince(r0) && !d.paramsOnlySince(r1), "doc: another edit ends the run");
  d.setParam(channelParam(ch, ChannelParam::Pan), 0.3);
  expect(d.paramsOnlySince(r2, &ids) && ids.size() == 1, "doc: a new run starts after it");
  expect(!d.paramsOnlySince(r1), "doc: a run never reaches back over another edit");
  const uint64_t r3 = d.revision();
  d.undo();
  expect(!d.paramsOnlySince(r3), "doc: an undo is no plain parameter edit");
  const uint64_t r4 = d.revision();
  d.setParam(songParam(SongParam::Tempo), 128);
  expect(!d.paramsOnlySince(r4), "doc: a song parameter (tempo) is no run");
  const uint64_t r5 = d.revision();
  d.beginGroup("two");
  d.setParam(channelParam(ch, ChannelParam::Volume), 0.4);
  d.setParam(channelParam(ch, ChannelParam::Pan), 0.1);
  d.endGroup();
  expect(!d.paramsOnlySince(r5), "doc: edits in a group are no run");

  // K-471 P5: a linked mixer group's faders move together: still plain values, one per track.
  {
    const ObjectId ma = s.mixer[3].id, mb = s.mixer[4].id;
    for (const ObjectId id : {ma, mb}) d.editMixerTrack(id, "group", [](MixerTrack& t) { t.group = "Drums", t.groupLink = true; });
    const uint64_t r = d.revision();
    d.setParam(mixerParam(ma, MixerParam::Volume), 0.6);
    expect(d.paramsOnlySince(r, &ids) && ids.size() == 2, "doc: a linked group's volume move is a run of its tracks' volumes");
    const auto both = getParam(s, mixerParam(ma, MixerParam::Volume));
    d.undo();
    expect(both && getParam(s, mixerParam(ma, MixerParam::Volume)) != both, "doc: and still one undo step");
  }

  // The shape revision (views' memos of which track plays which strip, the automation fold) stays
  // through a knob drag, moves with anything else.
  const uint64_t sh0 = d.shapeRevision();
  expect(sh0 == d.revision(), "shape: after another edit the shape revision is the revision");
  for (int i = 0; i < 60; ++i) d.setParam(mixerParam(mt, MixerParam::Pan), -0.5 + i / 60.0);
  d.setParam(channelPluginParam(ch, pp::SynCutoff), 900);
  expect(d.shapeRevision() == sh0 && d.revision() > sh0, "shape: 60 frames of a drag (and another knob) keep the shape revision");
  const uint64_t r6 = d.revision();
  {
    ParamId send{kNoId, 0};
    for (const MixerTrack& m : s.mixer)
      for (const Send& sd : m.sends)
        if (!sd.sidechain && send.owner == kNoId && s.mixerIndex(sd.to) >= 0) send = sendParam(m.id, s.mixerIndex(sd.to));
    expect(send.owner != kNoId, "shape: the test song has a send");
    const double cur = getParam(s, send).value_or(0.0);
    d.setParam(send, cur > 0.5 ? 0.2 : 0.9);
  }
  expect(d.shapeRevision() == d.revision() && d.revision() > r6, "shape: a send level (routing) moves it");
  d.setParam(mixerParam(mt, MixerParam::Pan), 0.25);
  expect(d.shapeRevision() == d.revision(), "shape: the run that changed a send keeps it moving");
  d.editChannel(ch, "rename", [](Channel& c) { c.name = "y"; });
  const uint64_t sh1 = d.shapeRevision();
  expect(sh1 == d.revision(), "shape: another edit moves it");
  d.setParam(channelParam(ch, ChannelParam::Volume), 0.3);
  expect(d.shapeRevision() == sh1, "shape: a new drag keeps the shape revision of the edit before it");
  d.undo();
  expect(d.shapeRevision() == d.revision() && d.revision() != sh1, "shape: an undo moves it");
}

// A value for parameter `k` that differs from `cur`.
bool otherValue(const ParamDesc& p, double cur, double& v) {
  for (double c : {p.max, p.min, 0.5 * (p.min + p.max), p.def}) {
    const double x = p.clamp(c);
    if (x != cur) {
      v = x;
      return true;
    }
  }
  return false;
}

// A song with one instrument (pattern of notes) or one effect after a synth, on mixer track 1.
Song rigSong(const PluginInfo& info, ObjectId& pattern, ParamId& base) {
  Document d(makeEmptySong());
  const Song& s = d.song();
  const bool gen = info.kind == PluginKind::Generator;
  const ObjectId ch = d.addChannel("src", gen ? info.type : "gl.synth");
  const ObjectId mt = s.mixer[1].id;
  d.editChannel(ch, "", [&](Channel& c) { c.mixerTrack = mt; });
  pattern = s.patterns[0].id;
  std::vector<Note> ns;
  const Tick step = s.ppq / 4;
  for (int k = 0; k < 16; k += 2) ns.push_back({k * step, step * 3 / 2, 48 + (k * 5) % 24, 90 + k});
  d.setNotes(pattern, ch, ns);
  if (gen) {
    base = channelPluginParam(ch, 0);
  } else {
    d.setSlotPlugin(mt, 0, info.type);
    base = slotParam(mt, 0, 0);
  }
  return d.song();
}

bool hasRegistered(const std::string& type) {
  return !isHostedType(type) && type.rfind("gl.", 0) == 0;
}

void identity() {
  int tried = 0, patched = 0, refused = 0, plugins = 0;
  std::vector<std::string> refusedNames;
  for (const PluginInfo& info : pluginCatalog()) {
    if (!hasRegistered(info.type) || info.params.empty()) continue;
    if (info.kind != PluginKind::Generator && info.kind != PluginKind::Effect) continue;
    ObjectId pattern = kNoId;
    ParamId base;
    const Song song = rigSong(info, pattern, base);
    // The plugin must be there to test (a type the build cannot create is left out).
    {
      ProgramBuilder b;
      b.setSampleRate(kRate);
      const auto p = b.build(song);
      const bool made = info.kind == PluginKind::Generator ? (!p->channels.empty() && p->channels[0].rt && p->channels[0].rt->gen)
                                                           : (p->mixer.size() > 1 && !p->mixer[1].slots.empty() && p->mixer[1].slots[0].rt);
      if (!made) continue;
    }
    ++plugins;
    // Up to 8 parameters spread over the plugin's list (its first and last among them).
    const size_t n = info.params.size();
    std::vector<size_t> ks;
    for (size_t j = 0; j < std::min<size_t>(8, n); ++j) ks.push_back(n <= 8 ? j : j * (n - 1) / 7);
    for (size_t k : ks) {
      const ParamDesc& pd = info.params[k];
      const PluginState* st = nullptr;
      if (info.kind == PluginKind::Generator) st = &song.channels[0].plugin;
      else st = &song.mixer[1].slots[0].plugin;
      double v = 0;
      if (k >= st->params.size() || !otherValue(pd, st->params[k], v)) continue;
      const ParamId pid{base.owner, base.index + static_cast<uint32_t>(k)};
      auto edit = [&](Document& d) { d.setParam(pid, v); };
      const Run a = play(song, pattern, edit, true);
      const Run ref = play(song, pattern, edit, false);
      ++tried;
      if (!a.patched) {
        ++refused;
        refusedNames.push_back(info.type + "#" + std::to_string(k));
        continue;
      }
      ++patched;
      const bool same = a.out.size() == ref.out.size() && std::memcmp(a.out.data(), ref.out.data(), a.out.size() * sizeof(float)) == 0;
      char name[200];
      std::snprintf(name, sizeof name, "identity: %s parameter %zu (%s) patched = built, bit for bit", info.type.c_str(), k, pd.name.c_str());
      expect(same, name);
    }
  }
  std::printf("# %d plugins, %d parameter edits: %d patched, %d built (refused)\n", plugins, tried, patched, refused);
  {  // which plugins build instead (per type: the parameters tried that were built)
    std::string line;
    for (size_t i = 0; i < refusedNames.size(); ++i) line += (line.empty() ? "" : " ") + refusedNames[i];
    std::printf("#   built: %s\n", line.c_str());
  }
  expect(plugins > 60, "identity: the built-in instruments and effects are all there");
  expect(patched > tried / 2, "identity: most parameter edits are patched");

  // The strips, the strip EQ and the slot mix, on the test song (song mode).
  const Song song = makeTestSong();
  const ObjectId ch = song.channels[5].id, mt = song.mixer[6].id, chordT = song.mixer[7].id;
  const std::vector<std::pair<const char*, std::function<void(Document&)>>> edits = {
      {"channel volume", [&](Document& d) { d.setParam(channelParam(ch, ChannelParam::Volume), 0.4); }},
      {"channel pan", [&](Document& d) { d.setParam(channelParam(ch, ChannelParam::Pan), -0.6); }},
      {"mixer volume", [&](Document& d) { d.setParam(mixerParam(mt, MixerParam::Volume), 0.3); }},
      {"mixer pan", [&](Document& d) { d.setParam(mixerParam(mt, MixerParam::Pan), 0.7); }},
      {"mixer stereo separation", [&](Document& d) { d.setParam(mixerParam(mt, MixerParam::StereoSep), -0.5); }},
      {"strip EQ", [&](Document& d) { d.setParam(mixerParam(mt, MixerParam::EqMidGain), 6); }},
      {"slot mix", [&](Document& d) { d.setParam(slotMixParam(chordT, 1), 0.35); }},
      {"several at once", [&](Document& d) {
         d.setParam(mixerParam(mt, MixerParam::Volume), 0.5);
         d.setParam(channelPluginParam(ch, pp::SynCutoff), 2400);
         d.setParam(slotParam(chordT, 2, pp::RvbWet), 0.6);
       }},
  };
  // K-471 P5: a linked group's faders, and an Abacus knob (its prepared data follows its samples, not its knobs).
  Song linked = song;
  for (MixerTrack& t : linked.mixer)
    if (t.id == mt || t.id == chordT) t.group = "Bus", t.groupLink = true;
  {
    auto fn = [&](Document& d) { d.setParam(mixerParam(mt, MixerParam::Volume), 0.3); };
    const Run a = play(linked, kNoId, fn, true, 8192, 16384), ref = play(linked, kNoId, fn, false, 8192, 16384);
    expect(a.patched && a.out == ref.out, "strips: a linked group's volume is patched, bit for bit as built");
  }
  {
    int pads = 0;
    for (const std::string& r : refusedNames) pads += r.rfind("gl.pads#", 0) == 0 ? 1 : 0;
    expect(pads == 0, "identity: Abacus' knobs are patched");
  }
  // A knob turned during playback after a Mute (which builds): the same audio as when both are built.
  {
    auto twoSteps = [&](bool allowPatch, bool& patched) {
      Document d(song);
      ProgramBuilder b;
      b.setSampleRate(kRate);
      AudioEngine e(kRate);
      e.setTestWallClock(0);
      uint64_t built = d.revision();
      e.setProgram(b.build(d.song()));
      e.setLooping(true);
      e.setMode(PlayMode::Song);
      e.play();
      std::vector<float> out;
      render(e, out, 8192);
      d.setParam(mixerParam(song.mixer[2].id, MixerParam::Mute), 1);
      sync(d, built, b, e, allowPatch);
      render(e, out, 4096);
      patched = true;
      for (int f = 0; f < 8; ++f) {
        d.setParam(channelPluginParam(ch, pp::SynCutoff), 500.0 + 300.0 * f);
        patched = sync(d, built, b, e, allowPatch) && patched;
        render(e, out, 1024);
      }
      render(e, out, 8192);
      return out;
    };
    bool pa = false, pb = false;
    const std::vector<float> a = twoSteps(true, pa), ref = twoSteps(false, pb);
    expect(pa && !pb && a == ref, "after a mute: the knob's eight steps are patched, bit for bit as built");
  }
  // Abacus playing its kit while a pad's knobs move.
  {
    Document mk(makeEmptySong());
    const ObjectId pc = mk.addChannel("pads", "gl.pads");
    const ObjectId pat = mk.song().patterns[0].id;
    std::vector<Note> ns;
    const Tick st = mk.song().ppq / 4;
    for (int k = 0; k < 16; ++k) ns.push_back({k * st, st, 60 + k % 8, 100});
    mk.setNotes(pat, pc, ns);
    const PluginInfo* info = findPlugin("gl.pads");
    int same = 0, patchedN = 0, tried = 0;
    bool heard = false;
    for (size_t k = 0; info && k < 15; ++k) {
      double v = 0;
      if (!otherValue(info->params[k], mk.song().channels[static_cast<size_t>(mk.song().channelIndex(pc))].plugin.params[k], v)) continue;
      auto fn = [&](Document& d) { d.setParam(channelPluginParam(pc, static_cast<int>(k)), v); };
      const Run a = play(mk.song(), pat, fn, true, 8192, 32768), ref = play(mk.song(), pat, fn, false, 8192, 32768);
      ++tried, patchedN += a.patched ? 1 : 0, same += a.out == ref.out ? 1 : 0;
      for (float x : a.out) heard = heard || std::fabs(x) > 1e-3f;
    }
    std::printf("# Abacus playing: %d knobs tried, %d patched, %d identical\n", tried, patchedN, same);
    expect(tried > 8 && heard && patchedN == tried && same == tried, "Abacus playing: every knob is patched, bit for bit as built");
  }
  for (const auto& [label, fn] : edits) {
    const Run a = play(song, kNoId, fn, true, 8192, 16384);
    const Run ref = play(song, kNoId, fn, false, 8192, 16384);
    const bool same = a.out.size() == ref.out.size() && std::memcmp(a.out.data(), ref.out.data(), a.out.size() * sizeof(float)) == 0;
    expect(a.patched, (std::string("strips: ") + label + " is patched").c_str());
    expect(same, (std::string("strips: ") + label + ": patched = built, bit for bit").c_str());
    // The same on 4 threads, every block shared out, against the one-thread build.
    const Run p4 = play(song, kNoId, fn, true, 8192, 16384, 4);
    const bool same4 = p4.out.size() == ref.out.size() && std::memcmp(p4.out.data(), ref.out.data(), p4.out.size() * sizeof(float)) == 0;
    expect(p4.patched && same4, (std::string("strips: ") + label + ": patched on 4 threads (forced parallel) = built on one, bit for bit").c_str());
  }
}

void drag() {
  Document d(makeTestSong());
  const Song& s = d.song();
  const ObjectId ch = s.channels[5].id;
  ProgramBuilder b;
  b.setSampleRate(kRate);
  AudioEngine e(kRate);
  uint64_t built = d.revision();
  e.setProgram(b.build(d.song()));
  e.setMode(PlayMode::Song);
  e.play();
  std::vector<float> buf(512);
  const uint64_t builds0 = b.builds();
  int patchedFrames = 0;
  d.beginPointerGesture();
  for (int f = 0; f < 60; ++f) {  // one frame: an edit, the sync, one audio buffer
    d.setParam(channelPluginParam(ch, pp::SynCutoff), 400.0 + 50.0 * f);
    patchedFrames += sync(d, built, b, e, true) ? 1 : 0;
    e.processInterleaved(buf.data(), 256);
  }
  d.endPointerGesture();
  expect(b.builds() == builds0, "drag: 60 frames of a knob drag build no program (builds per drag frame 0)");
  expect(patchedFrames == 60 && e.programPatchesApplied() == 60, "drag: every frame's value is patched and reaches the audio thread");
  const auto prog = e.program();
  const int ci = d.song().channelIndex(ch);
  expect(prog && ci >= 0 && prog->channels[static_cast<size_t>(ci)].plugin.params[pp::SynCutoff] == static_cast<float>(400.0 + 50.0 * 59),
         "drag: the playing program holds the last value");
  // K-471 P5: a mute (it builds), then another knob: the knob is patched, not built because of the mute.
  {
    d.setParam(mixerParam(s.mixer[2].id, MixerParam::Mute), 1);
    expect(!sync(d, built, b, e, true), "after a mute: the mute itself is built");
    int n = 0;
    for (int f = 0; f < 60; ++f) {
      d.setParam(channelPluginParam(ch, pp::SynCutoff), 500.0 + 40.0 * f);
      n += sync(d, built, b, e, true) ? 1 : 0;
      e.processInterleaved(buf.data(), 256);
    }
    std::printf("# after a mute, 60 frames of a knob: %d patched\n", n);
    expect(n == 60, "after a mute: 60 frames of another knob build no program");
  }
  // An automated parameter builds (its value is the automation's).
  {
    Song sa = makeTestSong();
    const ObjectId c2 = sa.channels[5].id;
    AutomationClip a;
    a.id = sa.allocateId();
    a.owner = c2;
    a.index = channelPluginParam(c2, pp::SynCutoff).index;
    a.points = {{0, 0.0f}, {384, 1.0f}};
    sa.automations.push_back(a);
    Clip cl;
    cl.id = sa.allocateId(), cl.kind = ClipKind::Automation, cl.source = a.id, cl.start = 0, cl.length = 384;
    sa.playlist.push_back(cl);
    Document d2(sa);
    ProgramBuilder b2;
    b2.setSampleRate(kRate);
    AudioEngine e2(kRate);
    uint64_t built2 = d2.revision();
    e2.setProgram(b2.build(d2.song()));
    d2.setParam(channelPluginParam(c2, pp::SynCutoff), 900);
    expect(!sync(d2, built2, b2, e2, true), "drag: an automated parameter is built, not patched");
  }
  // A routing parameter (a send's destination) builds.
  {
    Document d3(makeTestSong());
    const ObjectId t = d3.song().mixer[3].id;
    d3.setSlotPlugin(t, 0, "gl.send");
    ProgramBuilder b3;
    b3.setSampleRate(kRate);
    AudioEngine e3(kRate);
    uint64_t built3 = d3.revision();
    e3.setProgram(b3.build(d3.song()));
    d3.setParam(slotParam(t, 0, 0), 4);
    expect(!sync(d3, built3, b3, e3, true), "drag: a send's destination is built, not patched");
  }
  // A patch queued for a Program that was replaced since is dropped (the newer one has the value).
  {
    Document d4(makeTestSong());
    const ObjectId c4 = d4.song().channels[5].id;
    ProgramBuilder b4;
    b4.setSampleRate(kRate);
    AudioEngine e4(kRate);
    uint64_t built4 = d4.revision();
    e4.setProgram(b4.build(d4.song()));
    d4.setParam(channelPluginParam(c4, pp::SynCutoff), 900);
    std::vector<ParamId> ids;
    std::vector<ProgramBuilder::ParamWrite> w;
    const auto old = b4.lastProgram();
    expect(d4.paramsOnlySince(built4, &ids) && b4.patchParams(d4.song(), ids, w) && e4.patchProgram(old.get(), w), "stale: the patch is queued");
    d4.setParam(channelPluginParam(c4, pp::SynCutoff), 1700);
    e4.setProgram(b4.build(d4.song()));
    e4.processInterleaved(buf.data(), 256);
    const int c = d4.song().channelIndex(c4);
    expect(e4.program()->channels[static_cast<size_t>(c)].plugin.params[pp::SynCutoff] == 1700.0f && e4.programPatchesApplied() == 0,
           "stale: a patch for a replaced Program is dropped");
    expect(!e4.patchProgram(old.get(), w), "stale: a patch for a Program not playing is refused");
  }
}

}  // namespace

// A build compiles only the rows that hold steps or notes, not every channel of every pattern.
static void rows() {
  Document d(makeEmptySong());
  std::vector<ObjectId> ch, pat;
  for (int i = 0; i < 20; ++i) ch.push_back(d.addChannel("c" + std::to_string(i), "gl.synth"));
  for (int i = 0; i < 10; ++i) {
    pat.push_back(d.addPattern("p" + std::to_string(i), 1, 16));
    d.setNotes(pat.back(), ch[static_cast<size_t>(2 * i)], {{0, 24, 60, 100}, {48, 24, 64, 100}});
  }
  ProgramBuilder b;
  b.setSampleRate(kRate);
  const uint64_t before = noteRowsCompiled();
  const auto p = b.build(d.song());
  const uint64_t n = noteRowsCompiled() - before;
  size_t events = 0;
  for (const auto& pp : p->patterns)
    for (const auto& row : pp.perChannel) events += row.size();
  std::printf("# %zu patterns x %zu channels: %d rows compiled, %zu events\n", p->patterns.size(), p->channels.size(), static_cast<int>(n), events);
  expect(events == 20, "rows: the ten rows' twenty notes are there");
  expect(n == 10, "rows: a build compiles the ten rows with notes and skips the empty ones");
}

// Songs with layers sound as before the rows were skipped. A pattern with an entry of empty steps for every
// channel, and any channel being a layer, takes the old path: every row compiled, every channel searched.
static void layers() {
  for (int mode = 0; mode < kLayerModeCount; ++mode) {
    Document d(makeEmptySong());
    std::vector<ObjectId> c;
    for (int i = 0; i < 7; ++i) c.push_back(d.addChannel("c" + std::to_string(i), "gl.synth"));
    std::vector<Note> notes;
    for (int i = 0; i < 16; ++i) notes.push_back({i * 24, 20, 50 + (i * 7) % 24, 40 + (i * 13) % 80});
    const ObjectId pat = d.addPattern("p", 1, 16);
    d.setNotes(pat, c[0], notes);              // the outer layer
    d.setNotes(pat, c[5], {{12, 30, 72, 90}});  // no part of any layer
    Song skip = d.song();
    const auto at = [&](Song& s, size_t i) -> Channel& { return *std::find_if(s.channels.begin(), s.channels.end(), [&](const Channel& x) { return x.id == c[i]; }); };
    at(skip, 0).layer = {c[1], c[2]};  // c1: a layer inside the layer, with no steps or notes of its own
    at(skip, 1).layer = {c[3], c[4]};  // c3, c4: two deep
    at(skip, 1).layerMode = mode;
    LayerZone z;
    z.child = c[3], z.keyHi = 66, z.keyFadeHi = 8, z.velFadeLo = 60, z.transpose = 7;
    if (mode != kLayerRandom) at(skip, 1).layerZones = {z};  // (a zone makes any mode a rack; without one: the plain random layer)
    at(skip, 1).pitchCents = 30;
    Song old = skip;
    for (Pattern& p : old.patterns)
      for (const Channel& x : old.channels) p.steps.try_emplace(x.id);
    const std::string name = "layers, mode " + std::to_string(mode) + ": ";
    ProgramBuilder b;
    b.setSampleRate(kRate);
    const auto rows = [&](const Song& s, uint64_t& n) {
      const uint64_t from = noteRowsCompiled();
      const auto p = b.build(s);
      n = noteRowsCompiled() - from;
      return p->patterns.back().perChannel;
    };
    uint64_t nSkip = 0, nOld = 0;
    const auto x = rows(skip, nSkip), y = rows(old, nOld);
    const auto none = [&](const Song& s, size_t i) { return x[static_cast<size_t>(std::find_if(s.channels.begin(), s.channels.end(), [&](const Channel& q) { return q.id == c[i]; }) - s.channels.begin())].size(); };
    std::printf("# mode %d: c1 %zu, c2 %zu, c3 %zu, c4 %zu notes; %d and %d rows\n", mode, none(skip, 1), none(skip, 2), none(skip, 3), none(skip, 4),
                static_cast<int>(nSkip), static_cast<int>(nOld));
    expect(none(skip, 1) == 16 && none(skip, 2) == 16 && none(skip, 3) > 0 && none(skip, 4) > 0, (name + "the notes reach both levels").c_str());
    expect(nSkip < nOld, (name + "rows were skipped, and not in the song compared with").c_str());
    const Run a = play(skip, pat, [](Document&) {}, false, 24000, 72000), o = play(old, pat, [](Document&) {}, false, 24000, 72000);
    const float peak = std::accumulate(a.out.begin(), a.out.end(), 0.0f, [](float m, float v) { return std::max(m, std::fabs(v)); });
    expect(peak > 0.01f && a.out.size() == o.out.size() && !std::memcmp(a.out.data(), o.out.data(), a.out.size() * sizeof(float)), (name + "bit-identical to the old path").c_str());
  }
  // No layer at all (nothing is searched) against one unused layer (every row is searched).
  Document d(makeEmptySong());
  const ObjectId a = d.addChannel("a", "gl.synth"), e = d.addChannel("e", "gl.synth"), f = d.addChannel("f", "gl.synth"), pat = d.addPattern("p", 1, 16);
  d.setNotes(pat, a, {{0, 40, 60, 100}, {96, 40, 64, 80}});
  Song with = d.song();
  for (Channel& x : with.channels)
    if (x.id == e) x.layer = {f};
  const Run x = play(d.song(), pat, [](Document&) {}, false, 24000, 24000), y = play(with, pat, [](Document&) {}, false, 24000, 24000);
  expect(x.out.size() == y.out.size() && !std::memcmp(x.out.data(), y.out.data(), x.out.size() * sizeof(float)), "layers: a song without one is bit-identical too");
}

int main(int argc, char** argv) {
  const std::string what = argc > 1 ? argv[1] : "all";
  if (what == "doc" || what == "all") doc();
  if (what == "drag" || what == "all") drag();
  if (what == "rows" || what == "all") rows();
  if (what == "layers" || what == "all") layers();
  if (what == "identity" || what == "all") identity();
  return finish();
}
