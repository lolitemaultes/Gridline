// Gridline — "samplers" pack, J-33 group "dwave": Wave Program catalogue
// entry and the program text codec (PluginState::data).
//   WP1
//   name <program name>
//   prog <play mode> <glide auto> <drive A on> <drive B on> <delay on> <ping-pong> <reverb on> <chorus on>
//        <clip volume> <compatible velocity> <sinc> <hq> <bend range> <cc7> <cc10> <cc11> <cc1>
//   plfo <k> <wave> <sync> <rate> <phase> <attack>
//   trig <group> <type> <probability> <overlap>      (groups that differ from the defaults)
//   Z <zone numbers…>   N <zone name>   F <sample path>   (one triple per zone)
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include "../Packs.h"
#include "dwave.h"

namespace gl::packs::samplers {

namespace dw {

DwZone::DwZone() {
  slot[0] = {2, 2, 1.f};      // velocity → voice gain
  slot[1] = {3, 34, 0.75f};   // mod wheel → slot 3 amount
  slot[2] = {12, 1, 0.5f};    // zone LFO 2 → pitch
}

namespace {

// Every numeric zone field in one fixed order (shared by both directions).
template <class Z, class F>
void zoneFields(Z& z, F& f) {
  f(z.root), f(z.lo), f(z.hi), f(z.vlo), f(z.vhi), f(z.muteGroup), f(z.trigGroup), f(z.parallel), f(z.gain), f(z.pan);
  f(z.ticks), f(z.rate), f(z.loopMode), f(z.loopStart), f(z.loopEnd), f(z.sampleStart);
  f(z.tune), f(z.transpose), f(z.fine), f(z.keytrack), f(z.ts), f(z.tsSync), f(z.tsTime), f(z.tsGrain), f(z.tsSmooth);
  for (auto& v : z.send) f(v);
  for (auto& fl : z.f) f(fl.type), f(fl.cut), f(fl.res), f(fl.shape);
  f(z.beatSync), f(z.waveSlice);
  for (auto& v : z.amp) f(v);
  for (int k = 0; k < 4; ++k) f(z.fxOn[k]), f(z.fxA[k]), f(z.fxB[k]);
  for (auto& e : z.menv)
    for (auto& v : e) f(v);
  for (auto& l : z.lfo) f(l.wave), f(l.sync), f(l.rate), f(l.phase), f(l.attack);
  for (auto& s : z.slot) f(s.src), f(s.dst), f(s.amt);
}

struct Writer {
  std::string s;
  void operator()(int v) { s += " " + std::to_string(v); }
  void operator()(bool v) { s += v ? " 1" : " 0"; }
  void operator()(float v) {
    char b[32];
    std::snprintf(b, sizeof b, " %.9g", static_cast<double>(v));
    s += b;
  }
};
struct Reader {
  std::istringstream in;
  bool ok = true;
  double next() {
    double v = 0;
    if (!(in >> v)) ok = false;
    return v;
  }
  void operator()(int& v) { v = static_cast<int>(next()); }
  void operator()(bool& v) { v = next() != 0; }
  void operator()(float& v) { v = static_cast<float>(next()); }
};

}  // namespace

std::string formatProgram(const DwProgram& p) {
  std::string s = "WP1\nname " + p.name + "\n";
  char b[512];
  std::snprintf(b, sizeof b, "prog %d %d %d %d %d %d %d %d %d %d %d %d %d %.9g %.9g %.9g %.9g\n", p.playMode, p.glideAuto, p.driveOn[0],
                p.driveOn[1], p.delayOn, p.pingPong, p.revOn, p.choOn, p.clipVolume, p.compatVelocity, p.sinc, p.hq, p.bendRange,
                static_cast<double>(p.cc7), static_cast<double>(p.cc10), static_cast<double>(p.cc11), static_cast<double>(p.cc1));
  s += b;
  for (int k = 0; k < 2; ++k) {
    std::snprintf(b, sizeof b, "plfo %d %d %d %.9g %.9g %.9g\n", k, p.plfo[k].wave, p.plfo[k].sync, static_cast<double>(p.plfo[k].rate),
                  static_cast<double>(p.plfo[k].phase), static_cast<double>(p.plfo[k].attack));
    s += b;
  }
  for (int g = 0; g < 100; ++g) {
    const DwTrigger& t = p.trig[static_cast<size_t>(g)];
    if (t.type == 0 && t.prob == 1.f && t.overlap == 0.f) continue;
    std::snprintf(b, sizeof b, "trig %d %d %.9g %.9g\n", g, t.type, static_cast<double>(t.prob), static_cast<double>(t.overlap));
    s += b;
  }
  for (const DwZone& z0 : p.zones) {
    DwZone z = z0;
    Writer w;
    zoneFields(z, w);
    s += "Z" + w.s + "\nN " + z.name + "\nF " + z.path + "\n";
  }
  return s;
}

bool parseProgram(const std::string& text, DwProgram& p) {
  p = DwProgram{};
  std::istringstream in(text);
  std::string line;
  if (!std::getline(in, line) || line != "WP1") return false;
  while (std::getline(in, line)) {
    if (line.rfind("name ", 0) == 0) {
      p.name = line.substr(5);
    } else if (line.rfind("prog ", 0) == 0) {
      std::istringstream l(line.substr(5));
      int v[13] = {};
      for (int& x : v) l >> x;
      p.playMode = v[0], p.glideAuto = v[1], p.driveOn[0] = v[2], p.driveOn[1] = v[3], p.delayOn = v[4], p.pingPong = v[5];
      p.revOn = v[6], p.choOn = v[7], p.clipVolume = v[8], p.compatVelocity = v[9], p.sinc = v[10], p.hq = v[11], p.bendRange = v[12];
      l >> p.cc7 >> p.cc10 >> p.cc11 >> p.cc1;
    } else if (line.rfind("plfo ", 0) == 0) {
      std::istringstream l(line.substr(5));
      int k = 0, w = 0, sy = 0;
      l >> k >> w >> sy;
      if (k < 0 || k > 1) continue;
      p.plfo[k].wave = w, p.plfo[k].sync = sy != 0;
      l >> p.plfo[k].rate >> p.plfo[k].phase >> p.plfo[k].attack;
    } else if (line.rfind("trig ", 0) == 0) {
      std::istringstream l(line.substr(5));
      int g = -1;
      l >> g;
      if (g < 0 || g >= 100) continue;
      DwTrigger& t = p.trig[static_cast<size_t>(g)];
      l >> t.type >> t.prob >> t.overlap;
    } else if (line.rfind("Z ", 0) == 0 || line == "Z") {
      DwZone z;
      Reader r;
      r.in.str(line.size() > 1 ? line.substr(1) : std::string());
      zoneFields(z, r);
      if (!r.ok) return false;
      p.zones.push_back(z);
    } else if (line.rfind("N ", 0) == 0 && !p.zones.empty()) {
      p.zones.back().name = line.substr(2);
    } else if (line.rfind("F ", 0) == 0 && !p.zones.empty()) {
      p.zones.back().path = line.substr(2);
    }
  }
  return true;
}

}  // namespace dw

namespace {

using namespace dw;

// ---- factory presets (original programs). They play only Gridline's built-in drum sounds (builtin:*,
// rendered by its own drum synths), so they never depend on a user's files. The sustained tones loop one
// cycle of the built-in toms' settled tail (cycle boundaries measured on the rendered sounds at 44.1 kHz):
// low tom 25237..25695 (96.3 Hz, root G2 +31 cents), high tom 19368..19639 (162.7 Hz, root E3 +22 cents).
constexpr int kLowTomLoop[2] = {25237, 25695}, kHighTomLoop[2] = {19368, 19639};

DwZone toneZone(const char* name, const char* path, const int* loop, int root, int fine) {
  DwZone z;
  z.name = name, z.path = path;
  z.root = root, z.fine = fine;
  z.loopMode = 2, z.loopStart = loop[0], z.loopEnd = loop[1], z.sampleStart = loop[0];
  z.send[0] = z.send[1] = z.send[2] = 0.f;
  return z;
}

DwZone hitZone(const char* name, const char* sound, int key, float gain, float delay, float reverb) {
  DwZone z;
  z.name = name, z.path = std::string("builtin:") + sound;
  z.root = z.lo = z.hi = key;
  z.loopMode = 1;  // one-shot: the hit plays out after the note ends
  z.gain = gain;
  z.send[0] = delay, z.send[1] = 0.f, z.send[2] = reverb;
  z.amp[3] = 0.25f;  // the release a choke (mute group) uses
  return z;
}

void slot(DwZone& z, int k, int src, int dst, float amt) { z.slot[k] = {src, dst, amt}; }

PluginInfo::Preset preset(const DwProgram& p, std::vector<std::pair<int, float>> knobs) {
  return PluginInfo::Preset{p.name, std::move(knobs), formatProgram(p)};
}

// A slow pad: a looped low-tom sine body panned by its own LFO, plus breathy air (the open hat bounced
// through a key-tracked band-pass a fifth plus an octave up, swept by program LFO 1), into chorus and plate.
PluginInfo::Preset harborPad() {
  DwProgram p;
  p.name = "Harbor Glass Pad";
  p.choOn = p.revOn = true;
  p.plfo[0].wave = 2;  // triangle
  DwZone body = toneZone("Body", "builtin:tomlo", kLowTomLoop, 43, 31);
  body.gain = 4.f;
  body.amp[0] = 0.45f, body.amp[1] = 0.5f, body.amp[2] = 0.85f, body.amp[3] = 0.5f;
  body.send[1] = 0.75f, body.send[2] = 0.65f;
  body.lfo[0].rate = 0.2f;              // 0.8 Hz
  slot(body, 3, 11, 3, 0.8f);           // zone LFO 1 > pan
  DwZone air;
  air.name = "Air", air.path = "builtin:openhat";
  air.keytrack = 0;  // the noise plays at its own speed; the filter follows the key
  air.loopMode = 4, air.loopStart = 2000, air.loopEnd = 14000, air.sampleStart = 2000;  // bounce: a slow swell
  air.gain = 9.f;
  air.f[0] = {3, 10.f / 127.f, 0.85f, 0.f};  // band pass at the key + 19 semitones (with key > F1 cutoff)
  air.amp[0] = 0.55f, air.amp[1] = 0.5f, air.amp[2] = 0.8f, air.amp[3] = 0.55f;
  air.send[1] = 0.5f, air.send[2] = 0.8f;
  slot(air, 3, 1, 7, 1.f);     // key > F1 cutoff (one semitone per key)
  slot(air, 4, 5, 7, 0.7f);    // program LFO 1 > F1 cutoff (about +-8 semitones)
  slot(air, 5, 16, 7, 0.8f);   // Mod value 1 > F1 cutoff: a brightness macro
  p.zones = {body, air};
  return preset(p, {{DwLfo1Rate, 0.15f}, {DwChoDelay, 0.3f}, {DwChoDepth, 0.6f}, {DwChoRate, 0.2f}, {DwChoFb, 0.2f}, {DwRevRoom, 0.7f},
                    {DwRevDamp, 0.55f}, {DwRevDiffusion, 0.8f}, {DwRevDecay, 0.6f}});
}

// A legato bass: the low tom from its last droop into the looped cycle (sustained loop), a bit-reduced grit
// that mod envelope 1 fades out, automatic glide between overlapping notes, then drive A.
PluginInfo::Preset rubberBass() {
  DwProgram p;
  p.name = "Rubber Legato Bass";
  p.playMode = 2, p.glideAuto = true, p.driveOn[0] = true;
  DwZone z = toneZone("Bass", "builtin:tomlo", kLowTomLoop, 43, 31);
  z.loopMode = 3, z.sampleStart = 15020;  // starts 105 Hz and settles onto the note
  z.gain = 3.f;
  z.amp[0] = 0.f, z.amp[1] = 0.45f, z.amp[2] = 0.8f, z.amp[3] = 0.22f;
  z.fxOn[2] = true, z.fxA[2] = 0.6f, z.fxB[2] = 0.15f;  // bit reducer (256 levels), 15 % mix
  z.menv[0][0] = 0.f, z.menv[0][1] = 0.4f, z.menv[0][2] = 0.f, z.menv[0][3] = 0.3f;
  slot(z, 3, 9, 22, 0.8f);  // mod env 1 > bit reducer mix
  p.zones = {z};
  return preset(p, {{DwGlide, 0.32f}, {DwDriveA, 0.55f}});
}

// A kit on the octave from C4: kick, rim, snare (two takes in round robin), clap, closed hat, low tom, open
// hat (choked by the closed hat), high tom. Rim, snares and clap echo ping-pong; hats vary in brightness.
PluginInfo::Preset echoKit() {
  DwProgram p;
  p.name = "Echo Room Kit";
  p.delayOn = p.pingPong = p.revOn = true;
  DwZone kick = hitZone("Kick", "kick", 60, 1.f, 0.f, 0.2f);
  DwZone rim = hitZone("Rim", "rim", 61, 1.2f, 0.7f, 0.5f);
  DwZone snA = hitZone("Snare A", "snare", 62, 0.9f, 0.55f, 0.6f), snB = snA;
  snA.trigGroup = snB.trigGroup = 1;
  snB.name = "Snare B", snB.fine = 60;
  snB.f[0] = {2, 0.35f, 0.3f, 0.f};  // high pass near 180 Hz: a thinner second take
  DwZone clap = hitZone("Clap", "clap", 63, 1.f, 0.75f, 0.65f);
  DwZone hat = hitZone("Closed hat", "hat", 64, 4.f, 0.f, 0.3f), open = hitZone("Open hat", "openhat", 66, 3.f, 0.2f, 0.4f);
  hat.muteGroup = open.muteGroup = 1;
  for (DwZone* h : {&hat, &open}) {
    h->f[0] = {1, 0.75f, 0.3f, 0.f};  // low pass near 3.4 kHz
    slot(*h, 3, 15, 7, 0.75f);        // random > F1 cutoff: up to +16 semitones per hit
  }
  DwZone lo = hitZone("Low tom", "tomlo", 65, 1.f, 0.25f, 0.45f), hi = hitZone("High tom", "tomhi", 67, 1.f, 0.25f, 0.45f);
  p.zones = {kick, rim, snA, snB, clap, hat, lo, open, hi};
  for (DwZone& k : p.zones) k.gain *= 1.3f;  // K-481 batch 3: the whole kit +2.3 dB (it sat at -16.5 LUFS)
  p.trig[1].type = 1;  // round robin
  return preset(p, {{DwDelayTime, 0.5f}, {DwDelayFb, 0.4f}, {DwDelayHighCut, 0.6f}, {DwRevRoom, 0.35f}, {DwRevDecay, 0.3f}});
}

// A mono lead: the looped high-tom sine ring-modulated by a carrier that follows the key (a bell-like
// timbre), delayed vibrato from zone LFO 2, a tempo-synced pan from program LFO 2, into delay and plate.
PluginInfo::Preset orbitLead() {
  DwProgram p;
  p.name = "Orbit Bell Lead";
  p.playMode = 1, p.glideAuto = true, p.hq = true;
  p.delayOn = p.revOn = true;
  p.plfo[1].sync = true;
  DwZone z = toneZone("Bell", "builtin:tomhi", kHighTomLoop, 52, 22);
  z.gain = 8.7f;  // K-481 batch 3: was 4 (-19.8 LUFS on the lead phrase; Master volume was already at its top)
  z.amp[0] = 0.12f, z.amp[1] = 0.55f, z.amp[2] = 0.45f, z.amp[3] = 0.45f;
  z.fxOn[0] = true, z.fxA[0] = 0.f, z.fxB[0] = 0.45f;  // ring modulator, 45 % mix
  z.lfo[1].attack = 0.45f;                             // the vibrato fades in over about 0.4 s
  z.slot[2].amt = 0.6f;                                // zone LFO 2 > pitch: about +-19 cents
  slot(z, 3, 1, 17, 1.f);                              // key > ring carrier (1.68 x the note)
  slot(z, 4, 6, 3, 0.8f);                              // program LFO 2 > pan
  z.send[0] = 0.7f, z.send[2] = 0.55f;
  p.zones = {z};
  return preset(p, {{DwGlide, 0.25f}, {DwLfo2Rate, 0.25f}, {DwDelayTime, 0.75f}, {DwDelayFb, 0.45f}, {DwRevRoom, 0.5f}, {DwRevDecay, 0.45f}});
}

// K-481 bank (2026-12-15): more original programs on the same built-in sounds. Each zone's gain is its level
// (fitted to -13 LUFS on the category phrase), Master volume left at its top.
PluginInfo::Preset tone(const char* name, std::vector<DwZone> zones, int playMode, bool cho, bool rev, bool delay,
                        std::vector<std::pair<int, float>> knobs) {
  DwProgram p;
  p.name = name, p.playMode = playMode, p.glideAuto = playMode == 2;
  p.choOn = cho, p.revOn = rev, p.delayOn = delay;
  p.zones = std::move(zones);
  return preset(p, std::move(knobs));
}
DwZone low(const char* name, float gain, float a, float d, float s, float r) {
  DwZone z = toneZone(name, "builtin:tomlo", kLowTomLoop, 43, 31);
  z.gain = gain, z.amp[0] = a, z.amp[1] = d, z.amp[2] = s, z.amp[3] = r;
  return z;
}
DwZone high(const char* name, float gain, float a, float d, float s, float r) {
  DwZone z = toneZone(name, "builtin:tomhi", kHighTomLoop, 52, 22);
  z.gain = gain, z.amp[0] = a, z.amp[1] = d, z.amp[2] = s, z.amp[3] = r;
  return z;
}
std::vector<PluginInfo::Preset> bank481() {
  std::vector<PluginInfo::Preset> v;
  {  // Keys: two tom bodies an octave apart, a short decay, chorus
    DwZone a = high("Body", 5.f, 0.f, 0.55f, 0.35f, 0.35f), b = high("Octave", 2.5f, 0.f, 0.45f, 0.2f, 0.3f);
    b.transpose = 12;
    a.send[1] = b.send[1] = 0.6f;
    v.push_back(tone("Tom Glass Keys", {a, b}, 0, true, false, false, {{DwChoDepth, 0.5f}}));
  }
  {  // Bass: the low tom body, a low pass that opens with mod envelope 1, mono
    DwZone z = low("Bass", 7.3f, 0.f, 0.5f, 0.85f, 0.2f);
    z.f[0] = {1, 0.35f, 0.35f, 0.f};
    z.menv[0][0] = 0.f, z.menv[0][1] = 0.35f, z.menv[0][2] = 0.f, z.menv[0][3] = 0.2f;
    slot(z, 3, 9, 7, 0.7f);  // mod env 1 > F1 cutoff
    v.push_back(tone("Filtered Tom Bass", {z}, 1, false, false, false, {}));
  }
  {  // Bass: driven and bit-reduced, no glide
    DwZone z = low("Grit", 3.f, 0.f, 0.5f, 0.8f, 0.2f);
    z.fxOn[2] = true, z.fxA[2] = 0.5f, z.fxB[2] = 0.25f;
    DwProgram p;
    p.name = "Gritty Tom Bass", p.playMode = 1, p.driveOn[0] = true;
    p.zones = {z};
    v.push_back(preset(p, {{DwDriveA, 0.65f}}));
  }
  {  // Pad: two detuned high-tom bodies, slow swell, chorus and plate
    DwZone a = high("Left", 1.7f, 0.5f, 0.5f, 0.9f, 0.6f), b = high("Right", 1.7f, 0.5f, 0.5f, 0.9f, 0.6f);
    a.fine = 12, b.fine = 32, a.pan = 0.2f, b.pan = 0.8f;
    a.send[1] = b.send[1] = 0.7f, a.send[2] = b.send[2] = 0.6f;
    v.push_back(tone("Twin Tom Pad", {a, b}, 0, true, true, false, {{DwRevRoom, 0.65f}, {DwRevDecay, 0.6f}, {DwChoDepth, 0.6f}}));
  }
  {  // Pad: the ring-modulated high tom, very slow, into a long plate
    DwZone z = high("Bell", 3.7f, 0.6f, 0.5f, 0.85f, 0.65f);
    z.fxOn[0] = true, z.fxA[0] = 0.3f, z.fxB[0] = 0.35f;
    z.send[2] = 0.8f;
    v.push_back(tone("Ring Halo Pad", {z}, 0, false, true, false, {{DwRevRoom, 0.8f}, {DwRevDecay, 0.75f}}));
  }
  {  // Pluck: the high tom body with a fast decay and a little delay
    DwZone z = high("Pluck", 12.4f, 0.f, 0.35f, 0.f, 0.3f);
    z.send[0] = 0.4f;
    v.push_back(tone("Tom Pluck", {z}, 0, false, false, true, {{DwDelayTime, 0.5f}, {DwDelayFb, 0.35f}}));
  }
  {  // Lead: the high tom a fifth up, mono, vibrato, plate
    DwZone z = high("Lead", 6.f, 0.05f, 0.5f, 0.85f, 0.3f);
    z.transpose = 7;
    z.slot[2].amt = 0.5f;
    z.send[2] = 0.4f;
    DwProgram p;
    p.name = "Fifth Tom Lead", p.playMode = 1, p.glideAuto = true, p.revOn = true;
    p.zones = {z};
    v.push_back(preset(p, {{DwGlide, 0.2f}, {DwRevRoom, 0.4f}}));
  }
  {  // Texture: the open hat bounced through a band pass swept by program LFO 1
    DwZone air;
    air.name = "Wind", air.path = "builtin:openhat";
    air.keytrack = 0, air.loopMode = 4, air.loopStart = 2000, air.loopEnd = 14000, air.sampleStart = 2000;
    air.gain = 2.4f;
    air.f[0] = {3, 0.8f, 0.45f, 0.f};
    air.amp[0] = 0.25f, air.amp[1] = 0.5f, air.amp[2] = 0.85f, air.amp[3] = 0.6f;
    air.send[2] = 0.8f;
    slot(air, 4, 5, 7, 0.5f);  // program LFO 1 > F1 cutoff
    DwProgram p;
    p.name = "Hat Wind", p.revOn = true;
    p.plfo[0].wave = 2;
    p.zones = {air};
    v.push_back(preset(p, {{DwLfo1Rate, 0.12f}, {DwRevRoom, 0.7f}, {DwRevDecay, 0.65f}}));
  }
  {  // Sequence: the high tom body cut short, into a ping-pong echo
    DwZone z = high("Step", 14.5f, 0.f, 0.32f, 0.f, 0.15f);
    z.send[0] = 0.55f;
    DwProgram p;
    p.name = "Tom Echo Steps", p.delayOn = p.pingPong = true;
    p.zones = {z};
    v.push_back(preset(p, {{DwDelayTime, 0.5f}, {DwDelayFb, 0.4f}}));
  }
  {  // FX: the clap into a long ping-pong echo and plate
    DwZone clap = hitZone("Clap", "clap", 60, 2.f, 0.85f, 0.7f);
    clap.lo = 0, clap.hi = 127;
    DwProgram p;
    p.name = "Clap Canyon", p.delayOn = p.pingPong = p.revOn = true;
    p.zones = {clap};
    v.push_back(preset(p, {{DwDelayTime, 0.75f}, {DwDelayFb, 0.6f}, {DwRevRoom, 0.8f}, {DwRevDecay, 0.7f}}));
  }
  {  // Bell: high tom ring-modulated by a key-tracked carrier, a long decay, delay
    DwZone z = high("Chime", 7.f, 0.f, 0.65f, 0.f, 0.55f);
    z.fxOn[0] = true, z.fxA[0] = 0.f, z.fxB[0] = 0.55f;
    slot(z, 3, 1, 17, 1.f);  // key > ring carrier
    z.send[0] = 0.4f, z.send[2] = 0.5f;
    v.push_back(tone("Ring Tom Chime", {z}, 0, false, true, true, {{DwDelayTime, 0.75f}, {DwDelayFb, 0.3f}, {DwRevRoom, 0.5f}}));
  }
  {  // Brass & Strings: both tom bodies stacked an octave apart, slow attack, chorus
    DwZone a = low("Low", 2.f, 0.35f, 0.5f, 0.9f, 0.45f), b = high("High", 3.f, 0.4f, 0.5f, 0.9f, 0.45f);
    b.transpose = -7;
    a.f[0] = {2, 0.15f, 0.2f, 0.f};  // a gentle high pass: the low tom's loop carries a little DC
    a.send[1] = b.send[1] = 0.7f;
    v.push_back(tone("Tom Ensemble", {a, b}, 0, true, true, false, {{DwChoDepth, 0.7f}, {DwRevRoom, 0.5f}}));
  }
  return v;
}

}  // namespace

PluginInfo waveProgramInfo() {
  using namespace dw;
  auto pct = [](const char* n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Continuous, ParamScale::Linear, {}}; };
  std::vector<ParamDesc> q(DwCount, pct("(unused)", 0));
  q[DwMaster] = pct("Master volume", 1), q[DwGlide] = pct("Glide", 0);
  q[DwLfo1Rate] = pct("LFO 1 rate", 0.1), q[DwLfo1Phase] = pct("LFO 1 phase", 1), q[DwLfo1Attack] = pct("LFO 1 attack", 0);
  q[DwLfo2Rate] = pct("LFO 2 rate", 0.1), q[DwLfo2Phase] = pct("LFO 2 phase", 1), q[DwLfo2Attack] = pct("LFO 2 attack", 0);
  q[DwDelayTime] = pct("Delay time", 0.75), q[DwDelayFb] = pct("Delay feedback", 0.75), q[DwDelayLowCut] = pct("Delay low cut", 0.5);
  q[DwDelayHighCut] = pct("Delay high cut", 0.75);
  q[DwRevRoom] = pct("Reverb room", 0.25), q[DwRevDamp] = pct("Reverb damping", 0.5), q[DwRevDiffusion] = pct("Reverb diffusion", 0.75);
  q[DwRevDecay] = pct("Reverb decay", 0.25);
  q[DwChoDelay] = pct("Chorus delay", 0.25), q[DwChoDepth] = pct("Chorus depth", 0.5), q[DwChoRate] = pct("Chorus rate", 0.25);
  q[DwChoFb] = pct("Chorus feedback", 0);
  q[DwModVal1] = pct("Mod value 1", 0), q[DwModVal2] = pct("Mod value 2", 0), q[DwModVal3] = pct("Mod value 3", 0);
  q[DwModVal4] = pct("Mod value 4", 0);
  q[DwDriveA] = pct("Drive A", 0), q[DwDriveB] = pct("Drive B", 0);
  PluginInfo p{"gl.waveprogram", "Folio", "Sampler", PluginKind::Generator, std::move(q), false, {}};
  p.presets = {harborPad(), rubberBass(), echoKit(), orbitLead()};
  for (auto& pr : bank481()) p.presets.push_back(std::move(pr));  // K-481 bank (2026-12-15)
  p.editorWidth = 980;
  p.ownTitleBand = true;  // the editor draws the title band (wordmark and tagline)
  // K-481 batch 3 (2026-12-12): each failing preset's level, fitted to -13 LUFS on its category phrase (true
  // peak at most -0.5 dBTP): replaces the preset's own value, or adds one.
  for (const auto& [name, level] : std::initializer_list<std::pair<const char*, float>>{
      {"Rubber Legato Bass", 0.5766f}})
    for (auto& pr : p.presets)
      if (pr.name == name) {
        bool set = false;
        for (auto& kv : pr.values)
          if (kv.first == DwMaster) kv.second = level, set = true;
        if (!set) pr.values.push_back({DwMaster, level});
      }
  for (auto& d : p.params)  // K-535: the program layout's gap slots are no controls
    if (d.name == "(unused)") d.hidden = true;
  return p;
}

}  // namespace gl::packs::samplers
