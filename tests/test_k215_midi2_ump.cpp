// Gridline — K-215 MIDI 2.0 Universal MIDI Packet (UMP) Foundation tests:
//   1. Exact MIDI 1.0 <-> MIDI 2.0 bit-scaling boundaries (min 0, center 0x40/0x2000, max 0x7F/0x3FFF)
//      and exhaustive downscale round-trips for 7->16, 7->32, 14->32.
//   2. Encode/decode round-trips for all Type 0 (Utility), Type 2 (MIDI 1.0 CV), and Type 4 (MIDI 2.0 CV)
//      packets: Note On/Off 16-bit vel + attributes, 32-bit Poly Pressure, 32-bit Registered/Assignable
//      Per-Note Controllers, 32-bit CC, Program Change w/ Bank Valid, 32-bit Channel Pressure,
//      32-bit Channel & Per-Note Pitch Bend, Per-Note Management.
//   3. Multi-packet stream parser handling mixed 32/64/96/128-bit streams across split chunks,
//      malformed/truncated packet safety, zero heap allocation (trivially copyable fixed structs).
//   4. High-resolution AudioEngine UMP bridge (16-bit velocity, 32-bit CC, 32-bit per-note bend without
//      7-bit quantization loss) and platform backend capability readout.
#include <cmath>
#include <cstdint>
#include <type_traits>
#include <vector>
#include "Check.h"
#include "core/Midi2Ump.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

using namespace gl;
using namespace gl::midi2;

namespace {

static_assert(std::is_trivially_copyable_v<UmpPacket>, "UmpPacket must be trivially copyable (zero heap allocations)");
static_assert(sizeof(UmpPacket) == 16, "UmpPacket must be fixed 128-bit (4 x uint32_t)");
static_assert(std::is_trivially_copyable_v<UmpStreamParser>, "UmpStreamParser must be fixed-size zero allocation");

void testBitScalingBoundariesAndRoundTrips() {
  // Exact 7 -> 16 boundaries.
  expect(upscale7to16(0x00) == 0x0000u, "bitscale 7->16: min 0 -> 0x0000");
  expect(upscale7to16(0x40) == 0x8000u, "bitscale 7->16: center 0x40 -> 0x8000");
  expect(upscale7to16(0x7F) == 0xFFFFu, "bitscale 7->16: max 0x7F -> 0xFFFF");
  bool mono16 = true, rt16 = true;
  uint16_t prev16 = 0;
  for (int x = 0; x <= 127; ++x) {
    const uint16_t u = upscale7to16(static_cast<uint8_t>(x));
    if (x > 0 && u <= prev16) mono16 = false;
    prev16 = u;
    if (downscale16to7(u) != static_cast<uint8_t>(x)) rt16 = false;
  }
  expect(mono16 && rt16, "bitscale 7->16: strictly monotonic & exact round-trip for all 128 values");

  // Exact 7 -> 32 boundaries.
  expect(upscale7to32(0x00) == 0x00000000u, "bitscale 7->32: min 0 -> 0x00000000");
  expect(upscale7to32(0x40) == 0x80000000u, "bitscale 7->32: center 0x40 -> 0x80000000");
  expect(upscale7to32(0x7F) == 0xFFFFFFFFu, "bitscale 7->32: max 0x7F -> 0xFFFFFFFF");
  bool mono32 = true, rt32 = true;
  uint32_t prev32 = 0;
  for (int x = 0; x <= 127; ++x) {
    const uint32_t u = upscale7to32(static_cast<uint8_t>(x));
    if (x > 0 && u <= prev32) mono32 = false;
    prev32 = u;
    if (downscale32to7(u) != static_cast<uint8_t>(x)) rt32 = false;
  }
  expect(mono32 && rt32, "bitscale 7->32: strictly monotonic & exact round-trip for all 128 values");

  // Exact 14 -> 32 boundaries.
  expect(upscale14to32(0x0000) == 0x00000000u, "bitscale 14->32: min 0 -> 0x00000000");
  expect(upscale14to32(0x2000) == 0x80000000u, "bitscale 14->32: center 0x2000 -> 0x80000000");
  expect(upscale14to32(0x3FFF) == 0xFFFFFFFFu, "bitscale 14->32: max 0x3FFF -> 0xFFFFFFFF");
  bool mono14 = true, rt14 = true;
  uint32_t prev14 = 0;
  for (int x = 0; x <= 0x3FFF; ++x) {
    const uint32_t u = upscale14to32(static_cast<uint16_t>(x));
    if (x > 0 && u <= prev14) mono14 = false;
    prev14 = u;
    if (downscale32to14(u) != static_cast<uint16_t>(x)) rt14 = false;
  }
  expect(mono14 && rt14, "bitscale 14->32: strictly monotonic & exact round-trip for all 16384 values");

  // Velocity downscale note-on safety: tiny nonzero 16-bit velocity must never become 0 (Note-Off).
  expect(downscaleVelocity16to7(0) == 0, "vel downscale: 0 -> 0");
  expect(downscaleVelocity16to7(1) == 1, "vel downscale: 1 -> 1 (non-zero preserved)");
  expect(downscaleVelocity16to7(0x01FF) == 1, "vel downscale: 0x01FF -> 1");
  expect(downscaleVelocity16to7(0xFFFF) == 127, "vel downscale: 0xFFFF -> 127");

  // Bipolar 32-bit pitch bend boundaries.
  expect(bend32ToBipolar(0x00000000u) == -1.0, "bend32: min -> -1.0");
  expect(bend32ToBipolar(0x80000000u) == 0.0, "bend32: center -> exact 0.0");
  expect(bend32ToBipolar(0xFFFFFFFFu) == 1.0, "bend32: max -> +1.0");
  expect(bipolarToBend32(-1.0) == 0x00000000u && bipolarToBend32(0.0) == 0x80000000u && bipolarToBend32(1.0) == 0xFFFFFFFFu,
         "bend32: inverse bipolar round-trip exact at boundaries");
}

void testType0Type2Type4RoundTrips() {
  HighResMidiEvent ev;

  // Type 0: Utility (32-bit).
  {
    const UmpPacket pNoop = makeNoop();
    expect(pNoop.wordCount() == 1 && decodePacket(pNoop, ev) && ev.kind == HighResMidiEvent::Kind::UtilityNoop,
           "MT 0x0: NOOP encode/decode");
    const UmpPacket pClk = makeJrClock(0xBEEF);
    expect(pClk.wordCount() == 1 && decodePacket(pClk, ev) && ev.kind == HighResMidiEvent::Kind::UtilityJrClock && ev.attrData == 0xBEEF,
           "MT 0x0: JR Clock encode/decode");
    const UmpPacket pTs = makeJrTimestamp(0x1234);
    expect(pTs.wordCount() == 1 && decodePacket(pTs, ev) && ev.kind == HighResMidiEvent::Kind::UtilityJrTimestamp && ev.attrData == 0x1234,
           "MT 0x0: JR Timestamp encode/decode");
  }

  // Type 2: MIDI 1.0 Channel Voice in UMP (32-bit) + MIDI 1.0 <-> MIDI 2.0 translation.
  {
    const UmpPacket nOn = makeMidi1NoteOn(3, 5, 60, 0x40);
    expect(nOn.wordCount() == 1 && decodePacket(nOn, ev) && ev.kind == HighResMidiEvent::Kind::NoteOn &&
               ev.group == 3 && ev.channel == 5 && ev.note == 60 && ev.velocity16 == 0x8000u,
           "MT 0x2: Note On decodes with upscaled 16-bit center velocity 0x8000");

    const UmpPacket nOnZero = makeMidi1NoteOn(1, 2, 64, 0);
    expect(decodePacket(nOnZero, ev) && ev.kind == HighResMidiEvent::Kind::NoteOff && ev.note == 64,
           "MT 0x2: Note On vel=0 decodes as Note Off");

    const UmpPacket cc1 = makeMidi1CC(2, 4, 74, 127);
    UmpPacket cc2, ccBack;
    expect(translateMidi1ToMidi2(cc1, cc2) && cc2.wordCount() == 2 && cc2.words[1] == 0xFFFFFFFFu,
           "MT 0x2 -> 0x4: CC 127 translates to 0xFFFFFFFF");
    expect(translateMidi2ToMidi1(cc2, ccBack) && ccBack == cc1, "MT 0x4 -> 0x2: CC translates back identically");

    const UmpPacket pb1 = makeMidi1PitchBend(0, 1, 0x2000);
    UmpPacket pb2, pbBack;
    expect(translateMidi1ToMidi2(pb1, pb2) && pb2.words[1] == 0x80000000u,
           "MT 0x2 -> 0x4: Pitch Bend center 0x2000 translates to exact 0x80000000");
    expect(translateMidi2ToMidi1(pb2, pbBack) && pbBack == pb1, "MT 0x4 -> 0x2: Pitch Bend translates back identically");
  }

  // Type 4: MIDI 2.0 Channel Voice (64-bit) — all required opcodes.
  {
    const UmpPacket pOn = makeMidi2NoteOn(2, 7, 69, 0xA123, 0x03, 0x4567);
    expect(pOn.wordCount() == 2 && decodePacket(pOn, ev) && ev.kind == HighResMidiEvent::Kind::NoteOn &&
               ev.isMidi2 && ev.group == 2 && ev.channel == 7 && ev.note == 69 &&
               ev.velocity16 == 0xA123u && ev.attrType == 0x03u && ev.attrData == 0x4567u,
           "MT 0x4: Note On 16-bit velocity + attribute type/data round-trip");

    const UmpPacket pOff = makeMidi2NoteOff(1, 3, 60, 0x3456, 0x01, 0x89AB);
    expect(decodePacket(pOff, ev) && ev.kind == HighResMidiEvent::Kind::NoteOff &&
               ev.velocity16 == 0x3456u && ev.attrType == 0x01u && ev.attrData == 0x89ABu,
           "MT 0x4: Note Off 16-bit velocity + attribute round-trip");

    const UmpPacket pPoly = makeMidi2PolyPressure(0, 4, 72, 0x12345678u);
    expect(decodePacket(pPoly, ev) && ev.kind == HighResMidiEvent::Kind::PolyPressure &&
               ev.note == 72 && ev.value32 == 0x12345678u,
           "MT 0x4: 32-bit Poly Pressure round-trip");

    const UmpPacket pReg = makeMidi2RegisteredPerNoteCtrl(4, 2, 60, 74, 0xC0001234u);
    expect(decodePacket(pReg, ev) && ev.kind == HighResMidiEvent::Kind::RegisteredPerNoteCtrl &&
               ev.note == 60 && ev.controller == 74 && ev.value32 == 0xC0001234u,
           "MT 0x4: 32-bit Registered Per-Note Controller round-trip");

    const UmpPacket pAsgn = makeMidi2AssignablePerNoteCtrl(4, 2, 62, 12, 0x55AA33CCu);
    expect(decodePacket(pAsgn, ev) && ev.kind == HighResMidiEvent::Kind::AssignablePerNoteCtrl &&
               ev.note == 62 && ev.controller == 12 && ev.value32 == 0x55AA33CCu,
           "MT 0x4: 32-bit Assignable Per-Note Controller round-trip");

    const UmpPacket pCc = makeMidi2CC(5, 9, 1, 0x98765432u);
    expect(decodePacket(pCc, ev) && ev.kind == HighResMidiEvent::Kind::ControlChange &&
               ev.controller == 1 && ev.value32 == 0x98765432u,
           "MT 0x4: 32-bit Control Change round-trip");

    const UmpPacket pPb = makeMidi2PitchBend(0, 0, 0xC0000000u);
    expect(decodePacket(pPb, ev) && ev.kind == HighResMidiEvent::Kind::PitchBend &&
               ev.value32 == 0xC0000000u && std::fabs(ev.normalized - 0.5) < 1e-6,
           "MT 0x4: 32-bit Channel Pitch Bend round-trip");

    const UmpPacket pPnPb = makeMidi2PerNotePitchBend(1, 6, 67, 0x40000000u);
    expect(decodePacket(pPnPb, ev) && ev.kind == HighResMidiEvent::Kind::PerNotePitchBend &&
               ev.note == 67 && ev.value32 == 0x40000000u && std::fabs(ev.normalized - (-0.5)) < 1e-6,
           "MT 0x4: 32-bit Per-Note Pitch Bend round-trip");

    const UmpPacket pProgBank = makeMidi2ProgramChange(0, 10, 42, true, 12, 34);
    expect(decodePacket(pProgBank, ev) && ev.kind == HighResMidiEvent::Kind::ProgramChange &&
               ev.controller == 42 && ev.bankValid && ev.bankMsb == 12 && ev.bankLsb == 34,
           "MT 0x4: Program Change with Bank Valid flag round-trip");

    const UmpPacket pProgNoBank = makeMidi2ProgramChange(0, 10, 19, false, 99, 88);
    expect(decodePacket(pProgNoBank, ev) && ev.kind == HighResMidiEvent::Kind::ProgramChange &&
               ev.controller == 19 && !ev.bankValid && ev.bankMsb == 0 && ev.bankLsb == 0,
           "MT 0x4: Program Change without Bank Valid omits bank bytes");

    const UmpPacket pChP = makeMidi2ChannelPressure(3, 1, 0x77777777u);
    expect(decodePacket(pChP, ev) && ev.kind == HighResMidiEvent::Kind::ChannelPressure && ev.value32 == 0x77777777u,
           "MT 0x4: 32-bit Channel Pressure round-trip");

    const UmpPacket pMgmt = makeMidi2PerNoteManagement(0, 2, 64, true, true);
    expect(decodePacket(pMgmt, ev) && ev.kind == HighResMidiEvent::Kind::PerNoteManagement &&
               ev.note == 64 && ev.detach && ev.resetNote,
           "MT 0x4: Per-Note Management detach & reset flags round-trip");
  }
}

void testStreamParserMixedAndMalformed() {
  // Build a mixed stream: 32-bit Utility, 64-bit MIDI 2.0 NoteOn, 128-bit SysEx8/Data128,
  // 32-bit MIDI 1.0 CC, 64-bit MIDI 2.0 Per-Note Pitch Bend, 128-bit Flex Data.
  std::vector<uint32_t> stream;
  auto push = [&](const UmpPacket& p) {
    for (uint8_t i = 0; i < p.wordCount(); ++i) stream.push_back(p.words[i]);
  };
  const UmpPacket p1 = makeJrTimestamp(0x0042);
  const UmpPacket p2 = makeMidi2NoteOn(0, 0, 60, 0x8123);
  UmpPacket p3;  // 128-bit Data128 (MT 0x5)
  p3.words[0] = (0x5u << 28) | 0x01020304u;
  p3.words[1] = 0x11223344u;
  p3.words[2] = 0x55667788u;
  p3.words[3] = 0x99AABBCCu;
  const UmpPacket p4 = makeMidi1CC(0, 1, 7, 100);
  const UmpPacket p5 = makeMidi2PerNotePitchBend(0, 0, 60, 0x90000000u);
  UmpPacket p6;  // 128-bit UMP Stream (MT 0xF)
  p6.words[0] = (0xFu << 28) | 0x00010000u;
  p6.words[1] = 0x01020304u;
  p6.words[2] = 0x05060708u;
  p6.words[3] = 0x090A0B0Cu;

  push(p1);
  push(p2);
  push(p3);
  push(p4);
  push(p5);
  push(p6);

  // Feed in odd 3-word chunks to test splitting across 32/64/128-bit packet boundaries!
  UmpStreamParser parser;
  std::vector<UmpPacket> out;
  for (size_t pos = 0; pos < stream.size(); pos += 3) {
    const size_t chunk = std::min<size_t>(3, stream.size() - pos);
    parser.parse(stream.data() + pos, chunk, [&](const UmpPacket& pkt) { out.push_back(pkt); });
  }
  expect(!parser.hasPending(), "stream: no leftover words after complete mixed stream");
  expect(out.size() == 6, "stream: parsed all 6 mixed 32/64/128-bit packets");
  expect(out[0] == p1 && out[1] == p2 && out[2] == p3 && out[3] == p4 && out[4] == p5 && out[5] == p6,
         "stream: every packet matches bit-for-bit across split chunks");

  // Malformed / truncated packet safety.
  expect(parser.parse(nullptr, 5, [&](const UmpPacket&) {}) == 0, "stream: null buffer handled safely");
  const uint32_t trunc64[1] = {p2.words[0]};  // first word of a 64-bit packet only
  size_t got = parser.parse(trunc64, 1, [&](const UmpPacket&) {});
  expect(got == 0 && parser.hasPending() && parser.pendingWords() == 1 && parser.expectedWords() == 2,
         "stream: truncated 64-bit packet waits safely without emitting garbage");
  const uint32_t tail64[1] = {p2.words[1]};
  UmpPacket completed;
  got = parser.parse(tail64, 1, [&](const UmpPacket& pkt) { completed = pkt; });
  expect(got == 1 && !parser.hasPending() && completed == p2, "stream: second word completes truncated packet cleanly");

  // Reset discards incomplete trailing words safely.
  const uint32_t trunc128[2] = {p3.words[0], p3.words[1]};
  parser.parse(trunc128, 2, [&](const UmpPacket&) {});
  expect(parser.hasPending() && parser.pendingWords() == 2 && parser.expectedWords() == 4, "stream: partial 128-bit pending");
  parser.reset();
  expect(!parser.hasPending() && parser.pendingWords() == 0, "stream: reset clears partial state cleanly");
}

void testAudioEngineHighResBridge() {
  Song s = makeEmptySong();
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "HiResSynth";
  ch.plugin = defaultPluginState("gl.synth");
  ch.mixerTrack = s.mixer[1].id;
  s.channels.push_back(ch);

  AudioEngine engine(44100.0);
  ProgramBuilder builder;
  engine.setProgram(builder.build(s));
  engine.setMidiTarget(ch.id);

  // Two distinct 16-bit velocities that share the EXACT SAME 7-bit top bits (0x8100 vs 0x81FF -> both 7-bit 64!).
  const uint16_t vA = 0x8100u;
  const uint16_t vB = 0x81FFu;
  expect(downscale16to7(vA) == downscale16to7(vB), "bridge setup: both 16-bit velocities share the same 7-bit bucket");

  std::vector<float> L(256), R(256);
  engine.midi2Event(makeMidi2NoteOn(0, 0, 60, vA));
  engine.process(L.data(), R.data(), 256);
  const float velSeenA = engine.lastMidi2Velocity();
  float peak = 0.0f;
  for (float x : L) peak = std::max(peak, std::fabs(x));
  expect(peak > 0.01f, "bridge: MIDI 2.0 Note On triggers audible sound in AudioEngine");

  engine.midi2Event(makeMidi2NoteOn(0, 0, 60, vB));
  engine.process(L.data(), R.data(), 256);
  const float velSeenB = engine.lastMidi2Velocity();
  expect(velSeenB > velSeenA + 0.002f, "bridge: 16-bit velocity reaches engine without 7-bit quantization loss");

  // 32-bit CC precision check (two values in same 7-bit bucket).
  engine.midi2Event(makeMidi2CC(0, 0, 74, 0x80000000u));
  engine.process(L.data(), R.data(), 256);
  const double ccA = engine.lastMidi2CcValue();
  engine.midi2Event(makeMidi2CC(0, 0, 74, 0x80800000u));
  engine.process(L.data(), R.data(), 256);
  const double ccB = engine.lastMidi2CcValue();
  expect(ccB > ccA + 0.001, "bridge: 32-bit CC reaches engine without 7-bit quantization loss");

  // 32-bit Per-Note Pitch Bend precision check.
  engine.midi2Event(makeMidi2PerNotePitchBend(0, 0, 60, 0xA0000000u));
  engine.process(L.data(), R.data(), 256);
  expect(std::fabs(engine.lastMidi2PerNoteBend() - 0.5f) < 0.01f,
         "bridge: 32-bit per-note pitch bend drives engine expression at full precision");

  // Platform capability check.
  const PlatformCapability cap = platformCapability();
  expect(cap.backend && cap.backend[0] != '\0' && cap.detail && cap.detail[0] != '\0' && cap.nativeUmpSupported,
         "platform: UMP backend capability readout populated");
}

}  // namespace

int main() {
  testBitScalingBoundariesAndRoundTrips();
  testType0Type2Type4RoundTrips();
  testStreamParserMixedAndMalformed();
  testAudioEngineHighResBridge();
  return finish();
}
