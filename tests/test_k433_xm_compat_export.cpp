// Gridline - K-433 (GitHub #81): Strict FastTracker II (.xm) Compatibility Mode & Standard-Compliant
// .xm (v0x0104) Binary Exporter tests.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "collab/Session.h"
#include "core/Document.h"
#include "core/Project.h"
#include "core/TrackerData.h"
#include "core/TrackerGrid.h"
#include "core/TrackerImport.h"
#include "core/TrackerModule.h"
#include "core/TrackerStream.h"
#include "core/XmCompat.h"
#include "core/XmExport.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

uint16_t rd16(const std::vector<uint8_t>& b, size_t off) {
  return static_cast<uint16_t>(b[off]) | (static_cast<uint16_t>(b[off + 1]) << 8);
}
uint32_t rd32(const std::vector<uint8_t>& b, size_t off) {
  return static_cast<uint32_t>(b[off]) | (static_cast<uint32_t>(b[off + 1]) << 8) | (static_cast<uint32_t>(b[off + 2]) << 16) |
         (static_cast<uint32_t>(b[off + 3]) << 24);
}

// Writes a minimal mono 16-bit PCM WAV file for testing sample export/round-trip.
bool writeMonoWav16(const std::string& path, const std::vector<int16_t>& pcm, uint32_t sampleRate = 8363) {
  std::ofstream f(path, std::ios::binary);
  if (!f) return false;
  auto w16 = [&](uint16_t v) {
    uint8_t b[2] = {static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF)};
    f.write(reinterpret_cast<const char*>(b), 2);
  };
  auto w32 = [&](uint32_t v) {
    uint8_t b[4] = {static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF), static_cast<uint8_t>((v >> 16) & 0xFF),
                    static_cast<uint8_t>((v >> 24) & 0xFF)};
    f.write(reinterpret_cast<const char*>(b), 4);
  };
  const uint32_t dataBytes = static_cast<uint32_t>(pcm.size() * 2);
  f.write("RIFF", 4);
  w32(36 + dataBytes);
  f.write("WAVE", 4);
  f.write("fmt ", 4);
  w32(16);
  w16(1);  // PCM
  w16(1);  // mono
  w32(sampleRate);
  w32(sampleRate * 2);
  w16(2);
  w16(16);
  f.write("data", 4);
  w32(dataBytes);
  for (int16_t s : pcm) w16(static_cast<uint16_t>(s));
  return static_cast<bool>(f);
}

fs::path testScratchDir(const std::string& tag) {
  const fs::path d = fs::temp_directory_path() / ("gridline_k433_" + tag);
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d, ec);
  return d;
}

std::vector<uint8_t> encodeStream(uint8_t lane, const std::vector<tracker::Cell>& cells, uint8_t speed = 6, uint8_t bpm = 135) {
  tracker::StreamHeader h;
  h.lane = lane;
  tracker::StreamWriter sw(h);
  for (const tracker::Cell& c : cells) {
    tracker::StreamRow r;
    r.cell = c;
    r.speed = speed;
    r.passes = 1;
    r.bpm = bpm;
    sw.row(r);
  }
  return sw.finish();
}

// ---------------------------------------------------------------------------
// 1. Persistence, byte-identical empty JSON, 1-step undo/redo & collab sync
// ---------------------------------------------------------------------------
void testPersistenceUndoCollab() {
  // Byte-identical JSON when Strict .xm is off.
  const Song empty = makeEmptySong();
  expect(!empty.strictXm && empty.xmChannels == 0, "empty song defaults: strictXm=false, xmChannels=0");
  const std::string emptyJson = jsonStringify(songToJson(empty), 2);
  expect(emptyJson.find("\"strictXm\"") == std::string::npos, "empty project JSON omits strictXm key completely");

  // Round-trip when strictXm is off yields byte-identical JSON.
  Song parsedEmpty;
  std::string err;
  Json jEmpty;
  expect(jsonParse(emptyJson, jEmpty) && songFromJson(jEmpty, parsedEmpty, &err), "empty JSON parses cleanly");
  expect(!parsedEmpty.strictXm && parsedEmpty.xmChannels == 0, "parsed empty song keeps strictXm=false, xmChannels=0");
  expect(jsonStringify(songToJson(parsedEmpty), 2) == emptyJson, "empty project JSON round-trips byte-identically");

  // 1-step undo/redo via Document.
  Document doc;
  doc.reset(empty);
  xm::setStrictXm(doc, true, 12);
  expect(doc.song().strictXm && doc.song().xmChannels == 12, "setStrictXm(true, 12) enables strict mode with 12 channels");

  // JSON round-trip when ON.
  const std::string onJson = jsonStringify(songToJson(doc.song()), 2);
  expect(onJson.find("\"strictXm\"") != std::string::npos, "enabled strictXm serializes strictXm block");
  Song parsedOn;
  Json jOn;
  expect(jsonParse(onJson, jOn) && songFromJson(jOn, parsedOn, &err), "strictXm JSON parses cleanly");
  expect(parsedOn.strictXm && parsedOn.xmChannels == 12, "strictXm & xmChannels round-trip through JSON");
  expect(parsedOn == doc.song(), "Song::operator== matches after JSON round-trip");

  // Clamping & even channel stepping.
  xm::setStrictXmChannels(doc, 15);
  expect(doc.song().xmChannels == 16, "odd channel count 15 clamps up to even 16");
  xm::setStrictXmChannels(doc, 2);
  expect(doc.song().xmChannels == 4, "channel count below 4 clamps to 4");
  xm::setStrictXmChannels(doc, 64);
  expect(doc.song().xmChannels == 32, "channel count above 32 clamps to 32");

  // Undo each step cleanly.
  expect(doc.undo(), "undo 32 -> 4");
  expect(doc.song().xmChannels == 4, "after undo: xmChannels == 4");
  expect(doc.undo(), "undo 4 -> 16");
  expect(doc.song().xmChannels == 16, "after undo: xmChannels == 16");
  expect(doc.undo(), "undo 16 -> 12");
  expect(doc.song().xmChannels == 12, "after undo: xmChannels == 12");
  expect(doc.undo(), "undo enable Strict .xm in 1 step");
  expect(!doc.song().strictXm && doc.song().xmChannels == 0, "1-step undo restores strictXm=false, xmChannels=0");
  expect(jsonStringify(songToJson(doc.song()), 2) == emptyJson, "JSON after undo is byte-identical to initial empty song");
  expect(doc.redo(), "1-step redo re-enables Strict .xm");
  expect(doc.song().strictXm && doc.song().xmChannels == 12, "after redo: strictXm=true, xmChannels=12");

  // Two-peer collaboration sync.
  using namespace gl::collab;
  using namespace sim;
  Clock clock;
  Net net(433);
  Peer a, b;
  a.label = "Alice";
  b.label = "Bob";
  a.id = crypto::Identity::generate();
  b.id = crypto::Identity::generate();
  a.doc.reset(empty);
  a.folder = tmpDir("k433_collab_a");
  b.folder = tmpDir("k433_collab_b");
  a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, "collab session created");
  net.add(&a);
  b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
  expect(b.s != nullptr, "collab peer joined");
  a.s->admitMember(memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  sim::settle(net, {&a, &b}, clock);

  xm::setStrictXm(a.doc, true, 16);
  sim::settle(net, {&a, &b}, clock);
  expect(b.doc.song().strictXm && b.doc.song().xmChannels == 16, "collab sync carries strictXm=true and xmChannels=16 to peer");
  xm::setStrictXmChannels(b.doc, 24);
  sim::settle(net, {&a, &b}, clock);
  expect(a.doc.song().xmChannels == 24, "collab sync carries xmChannels=24 back from peer");
}

// ---------------------------------------------------------------------------
// 2. Strict .xm Validator, Guards & FT2 Cell Authoring
// ---------------------------------------------------------------------------
void testValidatorGuardsAndAuthoring() {
  // Clean 4-channel FT2 song -> 0 errors, 0 warnings.
  Document doc;
  doc.reset(makeEmptySong());
  xm::setStrictXm(doc, true, 8);
  const ObjectId c1 = doc.addChannel("Lead", "gl.tracker");
  const ObjectId c2 = doc.addChannel("Bass", "gl.tracker");
  expect(c1 != kNoId && c2 != kNoId, "added tracker channels");
  const ObjectId p0 = doc.song().patterns[0].id;
  doc.addClip(p0, 0, 0);
  doc.patchSong([&](Song& s) {
    s.tempo = 128.0;
    Note n;
    n.start = 0;
    n.length = s.ppq / 2;
    n.pitch = 60;  // C-4
    n.velocity = 100;
    s.patterns[0].notes[c1].push_back(n);
  });

  // Author FT2 effects & vol column via xm::setXmEffect / xm::setXmVolume.
  {
    Song s = doc.song();
    const trk::Grid g = trk::gridOf(s, s.patterns[0]);
    const trk::Track tr = trk::buildTrack(s, s.patterns[0], c1, g, 1);
    auto& nv = s.patterns[0].notes[c1];
    expect(xm::setXmEffect(nv, tr, g, 0, 0, 0, 0x04, 0x46).refused.empty(), "setXmEffect 446 (vibrato) succeeds");
    expect(xm::setXmVolume(nv, tr, g, 0, 0, 0, 0x40).refused.empty(), "setXmVolume 0x40 succeeds");
    expect(xm::setXmEffect(nv, tr, g, 1, 0, 0, 0x0A, 0x02).refused.empty(), "setXmEffect A02 on continuation row succeeds");
    expect(!nv[0].tracker.empty(), "note carries authored tracker stream");
    const std::vector<tracker::Cell> rows = trk::moduleRows(nv[0], 2);
    expect(rows.size() >= 2 && rows[0].efx == 0x04 && rows[0].param == 0x46 && rows[0].vol == 0x40, "row 0 FT2 effect & vol stored");
    expect(rows[1].efx == 0x0A && rows[1].param == 0x02, "row 1 FT2 effect stored");
    // Clear row 1 effect
    expect(xm::setXmEffect(nv, tr, g, 1, 0, 0, -1, 0).refused.empty(), "clear FT2 effect succeeds");
    const std::vector<tracker::Cell> rows2 = trk::moduleRows(nv[0], 2);
    expect(rows2[1].efx == 0 && rows2[1].param == 0, "cleared row 1 FT2 effect is 0");
    doc.reset(s);
  }

  const xm::ValidationReport cleanRep = xm::validateSong(doc.song());
  expect(cleanRep.clean(), "clean FT2 song validates with 0 errors and 0 warnings");

  // Guard checks in Strict .xm mode.
  std::string why;
  expect(xm::canUseInstrument(doc.song(), "gl.tracker", &why), "gl.tracker allowed in Strict .xm");
  expect(!xm::canUseInstrument(doc.song(), "gl.synth", &why) && !why.empty(), "gl.synth blocked in Strict .xm");
  expect(!xm::canUseInstrument(doc.song(), "vst3:test", &why) && !why.empty(), "hosted VST3 blocked in Strict .xm");
  expect(!xm::canAddMixerEffect(doc.song(), &why) && !why.empty(), "mixer FX blocked in Strict .xm");
  expect(!xm::canCreateAutomation(doc.song(), &why) && !why.empty(), "automation clips blocked in Strict .xm");
  expect(xm::canUseNotePitch(doc.song(), 12, &why), "C-0 (12) allowed");
  expect(xm::canUseNotePitch(doc.song(), 107, &why), "B-7 (107) allowed");
  expect(!xm::canUseNotePitch(doc.song(), 11, &why), "B--1 (11) rejected");
  expect(!xm::canUseNotePitch(doc.song(), 108, &why), "C-8 (108) rejected");
  expect(xm::canSetPatternRows(doc.song(), 256, &why), "256 rows allowed");
  expect(!xm::canSetPatternRows(doc.song(), 257, &why), "257 rows rejected");
  expect(!xm::canAddOrderEntry(doc.song(), 256, &why), "257th order entry rejected");

  // Parse FT2 effect letters.
  uint8_t efx = 0;
  expect(xm::parseXmEffectLetter('0', efx) && efx == 0, "parse effect '0'");
  expect(xm::parseXmEffectLetter('f', efx) && efx == 15, "parse effect 'f'");
  expect(xm::parseXmEffectLetter('G', efx) && efx == 16, "parse effect 'G'");
  expect(xm::parseXmEffectLetter('X', efx) && efx == 33, "parse effect 'X'");
  expect(!xm::parseXmEffectLetter('Z', efx), "reject non-XM effect 'Z'");

  // Build a song packed with every violation category and confirm validator catches every single one!
  Song bad = doc.song();
  bad.xmChannels = 4;  // limit 4, we'll add 6 channels
  bad.swing = 0.25;
  bad.tempo = 280.0;
  // Add non-XM built-in synth, hosted VST3, convertible gl.sampler, and exceed channel limit
  auto addCh = [&](const std::string& name, const std::string& type) -> ObjectId {
    Channel c;
    c.id = bad.nextId++;
    c.name = name;
    c.plugin.type = type;
    bad.channels.push_back(c);
    return c.id;
  };
  const ObjectId chSynth = addCh("Synth", "gl.synth");
  const ObjectId chVst = addCh("HostedVST", "vst3:demo");
  const ObjectId chSmp = addCh("OneShot", "gl.sampler");
  const ObjectId chExtra1 = addCh("Extra1", "gl.tracker");
  const ObjectId chExtra2 = addCh("Extra2", "gl.tracker");
  (void)chSynth;
  (void)chVst;
  (void)chSmp;
  (void)chExtra1;
  (void)chExtra2;
  // Pattern > 256 rows
  bad.patterns[0].bars = 20;  // 20 * 16 = 320 rows
  // Out-of-range note + invalid FT2 effect + invalid vol-col byte
  Note badNote;
  badNote.start = 0;
  badNote.length = bad.ppq / 4;
  badNote.pitch = 112;  // E-8 (out of range!)
  badNote.velocity = 100;
  tracker::Cell badCell{};
  badCell.note = 49;
  badCell.vol = 0x55;   // invalid FT2 vol-col gap (0x51..0x5F)
  badCell.efx = 35;     // invalid FT2 effect code
  badCell.param = 0x11;
  badNote.tracker = encodeStream(0, {badCell});
  bad.patterns[0].notes[c1].push_back(badNote);
  // Mixer effect
  bad.mixer[0].slots[0].plugin.type = "gl.reverb";
  // Automation clip
  AutomationClip ac;
  ac.id = bad.nextId++;
  ac.name = "Filter";
  bad.automations.push_back(ac);

  const xm::ValidationReport badRep = xm::validateSong(bad);
  expect(badRep.hasErrors(), "bad song has errors");
  expect(badRep.hasCode(xm::Code::TooManyChannels), "catches TooManyChannels");
  expect(badRep.hasCode(xm::Code::HostedPlugin), "catches HostedPlugin");
  expect(badRep.hasCode(xm::Code::UnsupportedPlugin), "catches UnsupportedPlugin");
  expect(badRep.hasCode(xm::Code::SamplerConvertible), "catches SamplerConvertible");
  expect(badRep.hasCode(xm::Code::PatternTooLong), "catches PatternTooLong");
  expect(badRep.hasCode(xm::Code::NoteOutOfRange), "catches NoteOutOfRange");
  expect(badRep.hasCode(xm::Code::InvalidXmEffect), "catches InvalidXmEffect");
  expect(badRep.hasCode(xm::Code::InvalidXmVolCol), "catches InvalidXmVolCol");
  expect(badRep.hasCode(xm::Code::MixerEffects), "catches MixerEffects");
  expect(badRep.hasCode(xm::Code::AutomationClips), "catches AutomationClips");
  expect(badRep.hasCode(xm::Code::TempoRange), "catches TempoRange");
  expect(badRep.hasCode(xm::Code::SwingGroove), "catches SwingGroove");

  // Guard: canAddChannel refuses when at limit
  expect(!xm::canAddChannel(bad, &why), "canAddChannel blocks when at/above channel limit");
}

// ---------------------------------------------------------------------------
// 3 & 4. Binary format invariants + Full Multi-Channel Round-Trip Test
// ---------------------------------------------------------------------------
void testBinaryFormatAndFullRoundTrip() {
  const fs::path scratch = testScratchDir("roundtrip");

  // Prepare 16-bit PCM sample (forward loop) with full dynamic range & non-trivial shape
  std::vector<int16_t> pcm16(256);
  for (size_t i = 0; i < pcm16.size(); ++i) {
    const double s = std::sin(2.0 * 3.141592653589793 * static_cast<double>(i) / 32.0) * 24000.0 +
                     static_cast<double>(static_cast<int>(i) - 128) * 40.0;
    pcm16[i] = static_cast<int16_t>(std::clamp<long>(std::lround(s), -32768, 32767));
  }
  const std::string wav16Path = (scratch / "lead16.wav").string();
  expect(writeMonoWav16(wav16Path, pcm16), "wrote 16-bit test WAV");

  // Prepare 8-bit exact PCM sample (all samples exact multiples of 256 so exporter picks 8-bit delta PCM!)
  std::vector<int16_t> pcm8(128);
  for (size_t i = 0; i < pcm8.size(); ++i) {
    const int8_t v8 = static_cast<int8_t>(std::clamp<long>(std::lround(std::sin(2.0 * 3.141592653589793 * static_cast<double>(i) / 16.0) * 110.0), -128, 127));
    pcm8[i] = static_cast<int16_t>(static_cast<int>(v8) * 256);
  }
  const std::string wav8Path = (scratch / "bass8.wav").string();
  expect(writeMonoWav16(wav8Path, pcm8), "wrote 8-bit quantized test WAV");

  // Build 4-channel Strict .xm song
  Document doc;
  doc.reset(makeEmptySong());
  xm::setStrictXm(doc, true, 4);
  doc.patchSong([&](Song& s) {
    s.info.title = "FT2 RoundTrip Test";
    s.tempo = 135.0;
    s.patterns[0].name = "Main";
    s.patterns[0].bars = 4;  // 64 rows
    s.patterns[0].stepsPerBar = 16;
  });

  // Instrument 1: Lead16 (16-bit forward loop + vol/pan envelopes + vibrato)
  const ObjectId ch1 = doc.addChannel("Lead16", "gl.tracker");
  // Instrument 2: Bass8 (8-bit ping-pong loop)
  const ObjectId ch2 = doc.addChannel("Bass8", "gl.tracker");
  // Instrument 3: Pad (empty placeholder instrument, 0 samples -> tests 29-byte XM instrument header)
  const ObjectId ch3 = doc.addChannel("EmptyPad", "gl.tracker");
  // Instrument 4: Arp (uses 16-bit sample one-shot)
  const ObjectId ch4 = doc.addChannel("ArpLead", "gl.tracker");

  // Second pattern (32 rows)
  const ObjectId pat0Id = doc.song().patterns[0].id;
  const ObjectId pat1Id = doc.addPattern("Bridge", 2, 16);

  // Order list: [Pat 0, Pat 1, Pat 0], with SongLoop marker at entry 1 (restartPos = 1)
  doc.addClip(pat0Id, 0, 0);
  const Tick pat0Len = doc.song().patternLength(*doc.song().pattern(pat0Id));
  const Tick pat1Len = doc.song().patternLength(*doc.song().pattern(pat1Id));
  doc.addClip(pat1Id, 0, pat0Len);
  doc.addClip(pat0Id, 0, pat0Len + pat1Len);

  doc.patchSong([&](Song& s) {
    // Restart marker at order index 1
    Marker loopMk;
    loopMk.pos = pat0Len;
    loopMk.name = "Loop";
    loopMk.action = MarkerAction::SongLoop;
    s.markers.push_back(loopMk);

    // Configure Instrument 1 (Lead16)
    {
      tracker::InstrumentText t;
      t.name = "Lead16";
      t.files = {wav16Path};
      t.fileOf[0] = 0;
      t.sampleNames[0] = "Lead16Smp";
      t.def.fadeout = 512;
      t.def.vibType = 1;
      t.def.vibSweep = 12;
      t.def.vibDepth = 8;
      t.def.vibRate = 24;
      t.def.vol.flags = tracker::kEnvOn | tracker::kEnvSustain | tracker::kEnvLoop;
      t.def.vol.count = 4;
      t.def.vol.sustain = 1;
      t.def.vol.loopStart = 1;
      t.def.vol.loopEnd = 2;
      t.def.vol.x[0] = 0;  t.def.vol.y[0] = 64;
      t.def.vol.x[1] = 10; t.def.vol.y[1] = 48;
      t.def.vol.x[2] = 24; t.def.vol.y[2] = 32;
      t.def.vol.x[3] = 40; t.def.vol.y[3] = 0;
      t.def.pan.flags = tracker::kEnvOn;
      t.def.pan.count = 3;
      t.def.pan.x[0] = 0;  t.def.pan.y[0] = 16;
      t.def.pan.x[1] = 16; t.def.pan.y[1] = 48;
      t.def.pan.x[2] = 32; t.def.pan.y[2] = 32;
      auto& sp = t.def.samples[0];
      sp.length = static_cast<int32_t>(pcm16.size());
      sp.loopStart = 32;
      sp.loopLength = 128;
      sp.loop = tracker::kLoopForward;
      sp.volume = 58;
      sp.finetune = -16;
      sp.pan = 96;
      sp.relNote = 2;
      Channel* c = s.channel(ch1);
      c->plugin.data = tracker::encodeInstrument(t);
    }

    // Configure Instrument 2 (Bass8 — 8-bit ping-pong)
    {
      tracker::InstrumentText t;
      t.name = "Bass8";
      t.files = {wav8Path};
      t.fileOf[0] = 0;
      t.sampleNames[0] = "Bass8Smp";
      auto& sp = t.def.samples[0];
      sp.length = static_cast<int32_t>(pcm8.size());
      sp.loopStart = 16;
      sp.loopLength = 64;
      sp.loop = tracker::kLoopPingPong;
      sp.volume = 64;
      sp.finetune = 8;
      sp.pan = 160;
      sp.relNote = -12;
      Channel* c = s.channel(ch2);
      c->plugin.data = tracker::encodeInstrument(t);
    }

    // Configure Instrument 4 (ArpLead — 16-bit one-shot)
    {
      tracker::InstrumentText t;
      t.name = "ArpLead";
      t.files = {wav16Path};
      t.fileOf[0] = 0;
      t.sampleNames[0] = "ArpSmp";
      auto& sp = t.def.samples[0];
      sp.length = static_cast<int32_t>(pcm16.size());
      sp.loop = tracker::kLoopOff;
      sp.volume = 60;
      sp.pan = 128;
      Channel* c = s.channel(ch4);
      c->plugin.data = tracker::encodeInstrument(t);
    }

    // Populate Pattern 0 across all 4 channels with FT2 notes C-0..B-7, === Note-Off, vol col & effects 0/1/2/3/4/A/C/E/F
    const Tick rowTicks = s.ppq / 4;
    Pattern* p0 = s.pattern(pat0Id);

    auto pushTrackerNote = [&](Pattern& pat, ObjectId ch, int lane, int startRow, int pitch, const std::vector<tracker::Cell>& cells) {
      Note n;
      n.start = static_cast<Tick>(startRow) * rowTicks;
      n.length = static_cast<Tick>(std::max<size_t>(1, cells.size())) * rowTicks;
      n.pitch = pitch;
      n.velocity = 100;
      n.tracker = encodeStream(static_cast<uint8_t>(lane), cells);
      pat.notes[ch].push_back(n);
    };

    // Ch 0 (Lead16): row 0 = C-4, vol=0x48 (vol 56), efx=0x04 (vibrato 46); row 1 = efx 0x0A (vol slide 04);
    //                row 2 = efx 0x01 (porta up 08); row 3 = efx 0x02 (porta down 04); row 4 = Note-Off (97)
    {
      std::vector<tracker::Cell> cs(5);
      cs[0] = {49, 1, 0x48, 0x04, 0x46};  // C-4, vol=0x48, 446
      cs[1] = {0, 0, 0, 0x0A, 0x04};      // A04
      cs[2] = {0, 0, 0, 0x01, 0x08};      // 108
      cs[3] = {0, 0, 0, 0x02, 0x04};      // 204
      cs[4] = {97, 0, 0, 0, 0};           // === Note-Off
      pushTrackerNote(*p0, ch1, 0, 0, 60, cs);
    }
    // Ch 1 (Bass8): row 0 = C-0 (lowest FT2 note = 1), efx 0x0C (set vol 30); row 2 = E-0 glide with 0x03 (tone porta 10)
    {
      std::vector<tracker::Cell> cs(4);
      cs[0] = {1, 2, 0x50, 0x0C, 0x30};   // C-0, vol=0x50, C30
      cs[2] = {5, 0, 0, 0x03, 0x10};      // E-0, 310
      pushTrackerNote(*p0, ch2, 1, 0, 12, cs);
    }
    // Ch 2 (EmptyPad): row 0 = plain note B-7 (highest FT2 note = 96, MIDI 107) without tracker stream (tests standard Note -> XM conversion)
    {
      Note n;
      n.start = 0;
      n.length = 2 * rowTicks;  // starts row 0, automatic Note-Off at row 2!
      n.pitch = 107;            // B-7
      n.velocity = 127;
      p0->notes[ch3].push_back(n);
    }
    // Ch 3 (ArpLead): row 0 = C-5 (61), efx 0x00 (arpeggio 047); row 1 = efx 0x0E (retrig E93); row 2 = efx 0x0F (speed F06)
    {
      std::vector<tracker::Cell> cs(3);
      cs[0] = {61, 4, 0x38, 0x00, 0x47};  // C-5, vol=0x38, 047
      cs[1] = {0, 0, 0x62, 0x0E, 0x93};   // vol slide down 2, E93
      cs[2] = {0, 0, 0, 0x0F, 0x06};      // F06
      pushTrackerNote(*p0, ch4, 3, 0, 72, cs);
    }

    // Pattern 1 (Bridge, 32 rows): single note on ch 0 row 4
    Pattern* p1 = s.pattern(pat1Id);
    {
      std::vector<tracker::Cell> cs(2);
      cs[0] = {53, 1, 0x40, 0x00, 0x37};  // E-4, 037
      cs[1] = {97, 0, 0, 0, 0};
      pushTrackerNote(*p1, ch1, 0, 4, 64, cs);
    }
  });

  // Strict .xm validator MUST pass with 0 errors and 0 warnings on this song!
  const xm::ValidationReport preVal = xm::validateSong(doc.song());
  if (!preVal.clean()) {
    for (const auto& iss : preVal.issues)
      std::printf("# unexpected issue: %s — %s\n", iss.title.c_str(), iss.detail.c_str());
  }
  expect(preVal.clean(), "rich 4-channel FT2 song validates with 0 errors and 0 warnings");

  // Export to .xm binary
  std::vector<uint8_t> bytes;
  xm::ExportReport rep;
  std::string err;
  expect(xm::exportXmBytes(doc.song(), bytes, rep, {}, &err), "exportXmBytes succeeds");
  if (!err.empty()) std::printf("# export err: %s\n", err.c_str());
  expect(rep.channels == 4, "export report: 4 channels");
  expect(rep.patterns == 2, "export report: 2 patterns");
  expect(rep.orders == 3, "export report: 3 orders");
  expect(rep.instruments == 4, "export report: 4 instruments");
  expect(rep.samples == 3, "export report: 3 samples");
  expect(rep.speed == 6 && rep.bpm == 135, "export report: speed 6, BPM 135");
  expect(rep.warnings.empty(), "export report: 0 warnings");

  // --- Byte-level Extended Module v0x0104 binary format checks ---
  expect(bytes.size() > 336, "XM file exceeds 336-byte header");
  expect(std::memcmp(bytes.data(), "Extended Module: ", 17) == 0, "XM magic signature at 0..16");
  expect(bytes[37] == 0x1A, "XM 0x1A separator byte at offset 37");
  expect(std::memcmp(bytes.data() + 38, "Gridline            ", 20) == 0, "XM tracker name 'Gridline' space-padded at 38..57");
  expect(rd16(bytes, 58) == 0x0104, "XM version 0x0104 at 58..59");
  expect(rd32(bytes, 60) == 276, "XM header size 276 at 60..63");
  expect(rd16(bytes, 64) == 3, "XM song length 3 at 64..65");
  expect(rd16(bytes, 66) == 1, "XM restart position 1 at 66..67");
  expect(rd16(bytes, 68) == 4, "XM channel count 4 at 68..69");
  expect(rd16(bytes, 70) == 2, "XM pattern count 2 at 70..71");
  expect(rd16(bytes, 72) == 4, "XM instrument count 4 at 72..73");
  expect(rd16(bytes, 74) == 1, "XM Linear frequency table flag 1 at 74..75");
  expect(rd16(bytes, 76) == 6, "XM default speed 6 at 76..77");
  expect(rd16(bytes, 78) == 135, "XM default BPM 135 at 78..79");
  expect(bytes[80] == 0 && bytes[81] == 1 && bytes[82] == 0, "XM order table [0, 1, 0] at 80..82");

  // Pattern 0 header at offset 336
  expect(rd32(bytes, 336) == 9, "Pattern 0 header length == 9");
  expect(bytes[340] == 0, "Pattern 0 packing type == 0");
  expect(rd16(bytes, 341) == 64, "Pattern 0 rows == 64");
  const uint16_t pat0Packed = rd16(bytes, 343);
  expect(pat0Packed > 0 && pat0Packed < 64 * 4 * 5, "Pattern 0 uses FT2 0x80 RLE compression (smaller than raw 1280 bytes)");

  // Walk past Pattern 0 & Pattern 1 to inspect Instrument 2 sample type byte (confirm 8-bit encoding!)
  size_t off = 336 + 9 + pat0Packed;
  expect(rd32(bytes, off) == 9 && rd16(bytes, off + 5) == 32, "Pattern 1 header length 9, rows 32");
  off += 9 + rd16(bytes, off + 7);
  // Instrument 1 (Lead16, 16-bit): 263-byte header + 40-byte sample header + 512 bytes PCM
  const uint32_t ins1Hdr = rd32(bytes, off);
  const uint16_t ins1Ns = rd16(bytes, off + 27);
  expect(ins1Hdr == 263 && ins1Ns == 1, "Instrument 1 header size 263, 1 sample");
  const uint8_t smp1Type = bytes[off + ins1Hdr + 14];
  expect((smp1Type & 0x10) != 0 && (smp1Type & 0x03) == 1, "Instrument 1 sample header: 16-bit + Forward loop");
  const uint32_t smp1Bytes = rd32(bytes, off + ins1Hdr);
  expect(smp1Bytes == 256 * 2, "Instrument 1 sample length 512 bytes (256 16-bit samples)");
  off += ins1Hdr + 40 + smp1Bytes;
  // Instrument 2 (Bass8, 8-bit): 263-byte header + 40-byte sample header + 128 bytes PCM
  const uint32_t ins2Hdr = rd32(bytes, off);
  const uint16_t ins2Ns = rd16(bytes, off + 27);
  expect(ins2Hdr == 263 && ins2Ns == 1, "Instrument 2 header size 263, 1 sample");
  const uint8_t smp2Type = bytes[off + ins2Hdr + 14];
  expect((smp2Type & 0x10) == 0 && (smp2Type & 0x03) == 2, "Instrument 2 sample header: 8-bit + PingPong loop");
  const uint32_t smp2Bytes = rd32(bytes, off + ins2Hdr);
  expect(smp2Bytes == 128, "Instrument 2 sample length 128 bytes (128 8-bit samples)");
  off += ins2Hdr + 40 + smp2Bytes;
  // Instrument 3 (EmptyPad, 0 samples): 29-byte header
  const uint32_t ins3Hdr = rd32(bytes, off);
  const uint16_t ins3Ns = rd16(bytes, off + 27);
  expect(ins3Hdr == 29 && ins3Ns == 0, "Instrument 3 (0-sample) header size 29");

  // --- Full Round-Trip through Gridline's own .xm importer (parseModule) ---
  tracker::Module mod;
  err.clear();
  expect(tracker::parseModule(bytes, mod, &err), "Gridline parseModule imports exported .xm cleanly");
  if (!err.empty()) std::printf("# parseModule err: %s\n", err.c_str());

  expect(mod.format == tracker::Format::Xm, "parsed format == Xm");
  expect(mod.title == "FT2 RoundTrip Test", "round-trip title matches");
  expect(mod.tracker == "Gridline", "round-trip tracker name == 'Gridline'");
  expect(mod.channels == 4, "round-trip channels == 4");
  expect(mod.speed == 6, "round-trip default speed == 6");
  expect(mod.bpm == 135, "round-trip default BPM == 135");
  expect(mod.linear, "round-trip Linear frequency table preserved");
  expect(mod.restart == 1, "round-trip restartPos == 1");
  expect(mod.orders == std::vector<uint8_t>({0, 1, 0}), "round-trip order list [0, 1, 0]");
  expect(mod.patterns.size() >= 2, "round-trip pattern bank has >= 2 patterns");
  expect(mod.patterns[0].rows == 64 && mod.patterns[1].rows == 32, "round-trip pattern row counts 64 & 32");

  // Check Pattern 0 cells: notes C-0..B-7, Note-Off ===, volume col, effects 0/1/2/3/4/A/C/E/F
  const auto& rp0 = mod.patterns[0];
  expect(rp0.at(0, 0).note == 49 && rp0.at(0, 0).instr == 1 && rp0.at(0, 0).vol == 0x48 && rp0.at(0, 0).efx == 0x04 && rp0.at(0, 0).param == 0x46,
         "ch0 row0: C-4 ins1 vol48 446 matches");
  expect(rp0.at(1, 0).efx == 0x0A && rp0.at(1, 0).param == 0x04, "ch0 row1: A04 matches");
  expect(rp0.at(2, 0).efx == 0x01 && rp0.at(2, 0).param == 0x08, "ch0 row2: 108 matches");
  expect(rp0.at(3, 0).efx == 0x02 && rp0.at(3, 0).param == 0x04, "ch0 row3: 204 matches");
  expect(rp0.at(4, 0).note == 97, "ch0 row4: explicit Note-Off (===) matches");

  expect(rp0.at(0, 1).note == 1 && rp0.at(0, 1).instr == 2 && rp0.at(0, 1).vol == 0x50 && rp0.at(0, 1).efx == 0x0C && rp0.at(0, 1).param == 0x30,
         "ch1 row0: C-0 ins2 vol50 C30 matches");
  expect(rp0.at(2, 1).note == 5 && rp0.at(2, 1).efx == 0x03 && rp0.at(2, 1).param == 0x10, "ch1 row2: E-0 glide 310 matches");

  expect(rp0.at(0, 2).note == 96 && rp0.at(0, 2).instr == 3, "ch2 row0: B-7 (note 96) ins3 matches");
  expect(rp0.at(2, 2).note == 97, "ch2 row2: automatic Note-Off for finite note length matches");

  expect(rp0.at(0, 3).note == 61 && rp0.at(0, 3).instr == 4 && rp0.at(0, 3).vol == 0x38 && rp0.at(0, 3).efx == 0x00 && rp0.at(0, 3).param == 0x47,
         "ch3 row0: C-5 ins4 vol38 047 matches");
  expect(rp0.at(1, 3).vol == 0x62 && rp0.at(1, 3).efx == 0x0E && rp0.at(1, 3).param == 0x93, "ch3 row1: vol-slide 62 + E93 matches");
  expect(rp0.at(2, 3).efx == 0x0F && rp0.at(2, 3).param == 0x06, "ch3 row2: F06 matches");

  // Pattern 1 check
  const auto& rp1 = mod.patterns[1];
  expect(rp1.at(4, 0).note == 53 && rp1.at(4, 0).instr == 1 && rp1.at(4, 0).efx == 0x00 && rp1.at(4, 0).param == 0x37,
         "pat1 ch0 row4: E-4 ins1 037 matches");
  expect(rp1.at(5, 0).note == 97, "pat1 ch0 row5: Note-Off matches");

  // Check Instruments (1-indexed in tracker::Module!), Envelopes, Loops & Exact Bit-for-Bit Decoded PCM Waveforms!
  expect(mod.instruments.size() > 4, "round-trip instrument table holds 1..4");
  {
    const auto& i1 = mod.instruments[1];
    expect(i1.name == "Lead16", "inst1 name matches");
    expect(i1.def.fadeout == 512 && i1.def.vibType == 1 && i1.def.vibSweep == 12 && i1.def.vibDepth == 8 && i1.def.vibRate == 24,
           "inst1 fadeout & vibrato match");
    expect(i1.def.vol.flags == (tracker::kEnvOn | tracker::kEnvSustain | tracker::kEnvLoop) && i1.def.vol.count == 4 &&
               i1.def.vol.sustain == 1 && i1.def.vol.loopStart == 1 && i1.def.vol.loopEnd == 2 &&
               i1.def.vol.x[0] == 0 && i1.def.vol.y[0] == 64 &&
               i1.def.vol.x[2] == 24 && i1.def.vol.y[2] == 32,
           "inst1 volume envelope points/sustain/loop match");
    expect(i1.def.pan.flags == tracker::kEnvOn && i1.def.pan.count == 3 && i1.def.pan.x[1] == 16 && i1.def.pan.y[1] == 48,
           "inst1 panning envelope matches");
    const auto& sp1 = i1.def.samples[0];
    expect(sp1.length == static_cast<int32_t>(pcm16.size()) && sp1.loop == tracker::kLoopForward && sp1.loopStart == 32 && sp1.loopLength == 128 &&
               sp1.volume == 58 && sp1.finetune == -16 && sp1.pan == 96 && sp1.relNote == 2,
           "inst1 sample metadata & forward loop match");
    expect(i1.samples[0].sixteenBit && i1.samples[0].data == pcm16, "inst1 16-bit delta PCM waveform round-trips bit-for-bit exactly");
  }
  {
    const auto& i2 = mod.instruments[2];
    expect(i2.name == "Bass8", "inst2 name matches");
    const auto& sp2 = i2.def.samples[0];
    expect(sp2.length == static_cast<int32_t>(pcm8.size()) && sp2.loop == tracker::kLoopPingPong && sp2.loopStart == 16 && sp2.loopLength == 64 &&
               sp2.volume == 64 && sp2.finetune == 8 && sp2.pan == 160 && sp2.relNote == -12,
           "inst2 sample metadata & ping-pong loop match");
    expect(!i2.samples[0].sixteenBit && i2.samples[0].data == pcm8, "inst2 8-bit delta PCM waveform round-trips bit-for-bit exactly");
  }
  {
    const auto& i3 = mod.instruments[3];
    expect(i3.name == "EmptyPad" && i3.sampleCount == 0, "inst3 0-sample instrument round-trips cleanly");
  }

  // Full Song rebuild via tracker::buildSong
  Song rebuilt;
  tracker::ImportReport impRep;
  tracker::ImportOptions impOpt;
  impOpt.sampleFolder = (scratch / "rebuilt_samples").string();
  impOpt.write = true;
  expect(tracker::buildSong(mod, "FT2 RoundTrip Test", impOpt, rebuilt, impRep, &err), "tracker::buildSong succeeds on exported .xm");
  expect(impRep.instruments == 3 && impRep.samples == 3 && impRep.loops, "rebuilt Song preserves 3 audible instruments, 3 samples & song loop");

  // Clean up scratch files
  std::error_code ec;
  fs::remove_all(scratch, ec);
}

// ---------------------------------------------------------------------------
// 5. Non-Strict Graceful Export (gl.sampler conversion, VST skip, synth bounce)
// ---------------------------------------------------------------------------
void testNonStrictGracefulExport() {
  const fs::path scratch = testScratchDir("nonstrict");
  std::vector<int16_t> kickPcm(200);
  for (size_t i = 0; i < kickPcm.size(); ++i) {
    const double env = std::exp(-static_cast<double>(i) / 40.0);
    kickPcm[i] = static_cast<int16_t>(std::lround(std::sin(static_cast<double>(i) * 0.35) * env * 28000.0));
  }
  const std::string kickWav = (scratch / "kick.wav").string();
  expect(writeMonoWav16(kickWav, kickPcm), "wrote kick WAV");

  Document doc;
  doc.reset(makeEmptySong());
  const ObjectId chSmp = doc.addChannel("Kick", "gl.sampler");
  const ObjectId chSynth = doc.addChannel("LeadSynth", "gl.synth");
  const ObjectId chVst = doc.addChannel("ExternalVST", "vst3:missing.plugin");
  const ObjectId pat0 = doc.song().patterns[0].id;
  doc.addClip(pat0, 0, 0);
  doc.patchSong([&](Song& s) {
    s.info.title = "Hybrid DAW Song";
    s.channel(chSmp)->plugin.data = kickWav;
    s.mixer[0].slots[0].plugin.type = "gl.reverb";
    AutomationClip ac;
    ac.id = s.nextId++;
    ac.name = "Sweep";
    s.automations.push_back(ac);
    Note n1;
    n1.start = 0;
    n1.length = s.ppq / 2;
    n1.pitch = 60;
    n1.velocity = 110;
    s.patterns[0].notes[chSmp].push_back(n1);
    s.patterns[0].notes[chSynth].push_back(n1);
    s.patterns[0].notes[chVst].push_back(n1);
  });

  // Case A: bounceUnsupported = false (placeholders + warnings, valid parseable .xm)
  {
    std::vector<uint8_t> bytes;
    xm::ExportReport rep;
    std::string err;
    xm::ExportOptions opt;
    opt.bounceUnsupported = false;
    expect(xm::exportXmBytes(doc.song(), bytes, rep, opt, &err), "non-strict export (no bounce) succeeds");
    expect(rep.instruments == 3 && rep.samples == 1 && rep.bouncedInstruments == 0, "gl.sampler converted, synth & VST placeholders");
    expect(!rep.warnings.empty(), "non-strict export reports warnings for skipped items");
    tracker::Module mod;
    expect(tracker::parseModule(bytes, mod, &err), "non-strict exported .xm parses cleanly");
    expect(mod.instruments.size() > 3 && mod.instruments[1].samples[0].data == kickPcm,
           "converted gl.sampler carries intact bit-exact PCM waveform");
  }

  // Case B: bounceUnsupported = true (built-in synth offline-bounced to playable 16-bit sample!)
  {
    std::vector<uint8_t> bytes;
    xm::ExportReport rep;
    std::string err;
    xm::ExportOptions opt;
    opt.bounceUnsupported = true;
    expect(xm::exportXmBytes(doc.song(), bytes, rep, opt, &err), "non-strict export (with bounce) succeeds");
    expect(rep.bouncedInstruments == 1 && rep.samples == 2, "built-in synth bounced into playable 16-bit sample");
    tracker::Module mod;
    expect(tracker::parseModule(bytes, mod, &err), "bounced .xm parses cleanly");
    expect(mod.instruments.size() > 3 && !mod.instruments[2].samples[0].data.empty(),
           "bounced synth instrument has non-empty PCM sample");
    int32_t peak = 0;
    for (int16_t x : mod.instruments[2].samples[0].data) peak = std::max<int32_t>(peak, std::abs(static_cast<int32_t>(x)));
    expect(peak > 1500, "bounced synth sample has audible non-zero audio");
  }

  std::error_code ec;
  fs::remove_all(scratch, ec);
}

}  // namespace

int main() {
  testPersistenceUndoCollab();
  testValidatorGuardsAndAuthoring();
  testBinaryFormatAndFullRoundTrip();
  testNonStrictGracefulExport();
  return finish();
}
