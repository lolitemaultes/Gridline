// K-480 S1: the surround data model. Song::surround and the mixer track's place (az, spread, sub,
// sbus): saved only when used, seeded from pan and back, undo labels, collaboration, parameters and
// shortest-arc automation. Silent; no audio device.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Automation.h"
#include "core/Demo.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/MixerOps.h"
#include "core/Params.h"
#include "core/Project.h"
#include "core/Song.h"
#include "core/SurroundOps.h"
#include "core/TrackerDemo.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

using namespace gl;

namespace {

static_assert(static_cast<uint32_t>(MixerParam::Azimuth) == 15, "Azimuth is appended after Focus");
static_assert(static_cast<uint32_t>(MixerParam::Spread) == 16, "Spread follows Azimuth");
static_assert(static_cast<uint32_t>(MixerParam::SubSend) == 17, "SubSend follows Spread");
static_assert(static_cast<uint32_t>(MixerParam::Count) == 18, "three new mixer parameters");
static_assert(static_cast<uint32_t>(MixerParam::Count) < kSendBase, "mixer parameters stay below the sends");

bool near(double a, double b, double eps = 1e-4) { return std::fabs(a - b) <= eps; }

uint64_t fnv(const std::string& s) {
  uint64_t h = 1469598103934665603ull;
  for (unsigned char c : s) h ^= c, h *= 1099511628211ull;
  return h;
}
std::string saved(const Song& s) { return jsonStringify(songToJson(s)); }

// Saved-text digests of every built-in song and project fixture, taken with the code before K-480
// (b5fdaa2, load then save). A project that never used surround must save byte for byte as before.
struct Golden {
  const char* name;
  uint64_t digest;
};
const Golden kGolden[] = {
    {"<empty>", 0xc6ee8b4811538a0cull},
    {"<demo>", 0x1656a42f03c10aa4ull},
    {"<tracker demo>", 0x5bdeff8a4bf47c9cull},
    {"assets/templates/Basics/Beat starter.gridline", 0x21677184beba8288ull},
    {"assets/templates/Basics/Empty with mixer tracks.gridline", 0x299986432db8709full},
    {"assets/templates/Mixing/Mixing desk.gridline", 0x6127331fa4f5051dull},
    {"tests/fixtures/k538_v7_store/v/20261211T144000Z-000001-4890.gridline", 0x0385b096ce339ca1ull},
    {"tests/fixtures/k538_v7_store/v/20261211T145000Z-000002-4890.gridline", 0x628ce7283ea63fe7ull},
    {"tests/fixtures/k538_v7_store/v/20261211T150000Z-000003-4890.gridline", 0xa450a8c02f31faa2ull},
};

void testUnusedSavesAsBefore() {
  for (const Golden& g : kGolden) {
    Song s;
    const std::string n = g.name;
    bool ok = true;
    if (n == "<empty>") s = makeEmptySong();
    else if (n == "<demo>") s = makeDemoTrack();
    else if (n == "<tracker demo>") s = makeTrackerDemo();
    else {
      std::string err;
      ok = loadProject(std::string(GRIDLINE_SOURCE_DIR) + "/" + n, s, &err);
      expect(ok, ("fixture loads: " + n + " " + err).c_str());
    }
    if (!ok) continue;
    const std::string text = saved(s);
    const bool same = fnv(text) == g.digest;
    if (!same) std::printf("# %s saves as 0x%016llx\n", g.name, static_cast<unsigned long long>(fnv(text)));
    expect(same, ("never used surround: saves byte for byte as before: " + n).c_str());
    expect(text.find("\"surround\"") == std::string::npos && text.find("\"az\"") == std::string::npos &&
               text.find("\"sbus\"") == std::string::npos && text.find("\"spread\"") == std::string::npos,
           ("no surround keys: " + n).c_str());
    expect(s.surround.isDefault() && !s.surround.on(), ("not in surround: " + n).c_str());
  }
}

// A song with an insert per kind of track: a stereo one panned left, one panned right, a mono one.
Song threeTracks() {
  Song s = makeEmptySong();
  while (s.mixer.size() < 5) {
    MixerTrack m;
    m.id = s.allocateId();
    s.mixer.push_back(m);
  }
  s.mixer[1].name = "Vocals", s.mixer[1].pan = -0.5f;
  s.mixer[2].name = "Drums", s.mixer[2].pan = 0.25f;
  s.mixer[3].name = "Bass", s.mixer[3].stereoSep = -1.0f;  // mono
  return s;
}

void testRoundTrip() {
  Song s = threeTracks();
  s.surround.layout = SurroundLayout::S71;
  s.surround.lfeLowpass = 90.0f;
  s.surround.bassToSub = true;
  s.surround.centre = SurroundCentre::Voice;
  s.surround.fromPan = false;
  MixerTrack& m = s.mixer[1];
  m.az = -135.0f, m.placed = true, m.spread = 0.8f, m.sub = 0.5f, m.sbus = true;
  s.mixer[2].az = 0.0f, s.mixer[2].placed = true;  // placed straight ahead: still written
  const std::string text = saved(s);
  for (const char* k : {"\"surround\"", "\"layout\"", "\"7.1\"", "\"lfeLowpass\"", "\"bassToSub\"", "\"centre\"", "\"voice\"", "\"fromPan\"",
                        "\"az\"", "\"spread\"", "\"sub\"", "\"sbus\""})
    expect(text.find(k) != std::string::npos, (std::string("round trip: writes ") + k).c_str());
  Song back;
  std::string err;
  expect(loadProjectText(text, "s.gridline", back, &err), "round trip: loads");
  expect(back.surround == s.surround, "round trip: the surround settings");
  expect(back.mixer.size() == s.mixer.size() && back.mixer[1] == s.mixer[1] && back.mixer[2] == s.mixer[2] && back.mixer[3] == s.mixer[3],
         "round trip: every track's place");
  expect(back.mixer[2].placed && back.mixer[2].az == 0.0f, "round trip: a track placed in front stays placed");
  expect(!back.mixer[3].placed && back.mixer[3].spread == surround::kSpreadStereo, "round trip: an unplaced track keeps the defaults");
  expect(saved(back) == text, "round trip: saves the same text again");
  for (const char* lay : {"5.1", "off"}) {
    Song t = s;
    t.surround.layout = surround::layoutOfKey(lay);
    Song b2;
    expect(loadProjectText(saved(t), "s.gridline", b2) && b2.surround.layout == t.surround.layout, (std::string("round trip: layout ") + lay).c_str());
  }
  // Out of range and junk values are clamped or ignored.
  Json j = songToJson(s);
  expect(j.find("surround") != nullptr, "junk values: the surround object is written");
  Json* sj = &j.object["surround"];
  sj->type = Json::Type::Object;
  sj->object["layout"] = Json::makeString("9.2");
  sj->object["lfeLowpass"] = Json::makeNumber(1e9);
  Json* mj = &j.object["mixer"].array[1];
  mj->object["az"] = Json::makeNumber(540.0);
  mj->object["spread"] = Json::makeNumber(-3.0);
  mj->object["sub"] = Json::makeNumber(7.0);
  Song junk;
  expect(songFromJson(j, junk), "junk values: loads");
  expect(junk.surround.layout == SurroundLayout::Off && junk.surround.lfeLowpass <= surround::kLfeMax, "junk values: unknown layout is off, crossover clamped");
  expect(near(junk.mixer[1].az, 180.0) || near(junk.mixer[1].az, -180.0), "junk values: 540 degrees is behind");
  expect(junk.mixer[1].spread == 0.0f && junk.mixer[1].sub == 1.0f, "junk values: spread and sub clamped");
}

void testOnOffOn() {
  Document d;
  d.reset(threeTracks());
  const Song before = d.song();
  const ObjectId voc = before.mixer[1].id, drums = before.mixer[2].id, bass = before.mixer[3].id;
  expect(surround::setLayout(d, SurroundLayout::S71), "on: turns surround on");
  expect(d.history().undoLabel() == "Surround: 7.1", "on: undo label");
  const Song& on = d.song();
  expect(on.surround.layout == SurroundLayout::S71, "on: the layout");
  expect(near(on.mixer[1].az, -15.0) && near(on.mixer[2].az, 7.5) && near(on.mixer[3].az, 0.0), "on: positions seeded from pan (pan x 30 degrees)");
  expect(on.mixer[1].placed && on.mixer[2].placed && on.mixer[3].placed && !on.mixer[0].placed, "on: every insert placed, the master not");
  expect(on.mixer[3].spread == 0.0f && on.mixer[1].spread == surround::kSpreadStereo, "on: a mono track has no spread, a stereo one the default");
  for (size_t i = 0; i < on.mixer.size(); ++i) expect(on.mixer[i].pan == before.mixer[i].pan, "on: pan is never written");
  expect(surround::place(d, voc, 40.0, 0.3), "place: moves a track");
  expect(d.history().undoLabel() == "Place Vocals 40° right, near", "place: undo label");
  expect(near(d.song().mixer[1].az, 40.0) && near(d.song().mixer[1].depth, 0.3) && d.song().mixer[1].pan == before.mixer[1].pan, "place: azimuth and distance, pan kept");
  surround::place(d, drums, -110.0, 0.0);
  expect(d.history().undoLabel() == "Place Drums 110° left, front", "place: left");
  surround::place(d, drums, 180.0, 0.9);
  expect(d.history().undoLabel() == "Place Drums behind, back", "place: behind");
  expect(d.history().undoLabel().find('\x04') == std::string::npos, "place: the undo label carries no translation context marker (coordinator b16)");
  surround::place(d, drums, -110.0, 0.0);
  expect(surround::setSurroundBus(d, drums, true) && d.history().undoLabel() == "Make Drums a surround bus" && d.song().mixer[2].sbus, "surround bus: on");
  expect(surround::setSubSend(d, bass, 0.6) && d.history().undoLabel() == "Sub send: Bass" && near(d.song().mixer[3].sub, 0.6), "sub send");
  expect(!surround::setSubSend(d, bass, 0.6), "sub send: no change, no step");
  const Song placed = d.song();
  expect(surround::setLayout(d, SurroundLayout::Off) && d.history().undoLabel() == "Surround off", "off: undo label");
  const Song& off = d.song();
  for (size_t i = 0; i < off.mixer.size(); ++i) {
    expect(off.mixer[i].pan == before.mixer[i].pan, "off: the stereo pans are back exactly");
    expect(off.mixer[i].az == placed.mixer[i].az && off.mixer[i].spread == placed.mixer[i].spread, "off: positions kept for next time");
  }
  // A track added while off, and a pan changed while off.
  const ObjectId late = d.addMixerTrack();
  d.setParam(mixerParam(late, MixerParam::Pan), 1.0, false);
  d.setParam(mixerParam(voc, MixerParam::Pan), 0.9, false);
  expect(surround::setLayout(d, SurroundLayout::S51), "on again: 5.1");
  const Song& again = d.song();
  expect(again.mixer[1].az == placed.mixer[1].az && again.mixer[2].az == placed.mixer[2].az, "on again: placed tracks keep their positions");
  const MixerTrack* lt = again.mixerTrack(late);
  expect(lt && lt->placed && near(lt->az, 30.0), "on again: a new track is seeded from its pan");
  expect(again.surround.layout == SurroundLayout::S51 && d.history().undoLabel() == "Surround: 5.1", "on again: layout and label");
  expect(!surround::setLayout(d, SurroundLayout::S51), "same layout: no step");
  // Undo walks back exactly (surround on, two pans, the new track, surround off).
  bool back = false;
  for (int k = 0; k < 8 && !back; ++k) back = d.undo() && d.song() == placed;
  expect(back, "undo: back to the placed mix");
  // The master is never placed and has no sub send of its own.
  expect(!surround::place(d, before.mixer[0].id, 30, 0) && !surround::setSurroundBus(d, before.mixer[0].id, true), "the master is not placed");
}

void testParams() {
  Song s = threeTracks();
  const ObjectId id = s.mixer[1].id;
  const auto az = describeParam(s, mixerParam(id, MixerParam::Azimuth));
  const auto sp = describeParam(s, mixerParam(id, MixerParam::Spread));
  const auto sb = describeParam(s, mixerParam(id, MixerParam::SubSend));
  expect(az && az->min == -180 && az->max == 180 && az->def == 0, "params: azimuth -180..180");
  expect(sp && sp->min == 0 && sp->max == 1 && near(sp->def, surround::kSpreadStereo), "params: spread 0..1");
  expect(sb && sb->min == 0 && sb->max == 1 && sb->def == 0, "params: sub send 0..1");
  auto listed = [&](const Song& x) {
    const auto l = listParams(x);
    return std::find(l.begin(), l.end(), mixerParam(id, MixerParam::Azimuth)) != l.end();
  };
  expect(!listed(s), "params: not offered for automation in a stereo project");
  s.surround.layout = SurroundLayout::S51;
  expect(listed(s), "params: offered in a surround project");
  Document d;
  d.reset(s);
  expect(d.setParam(mixerParam(id, MixerParam::Azimuth), 90.0, false) && near(d.song().mixer[1].az, 90.0), "params: set azimuth");
  expect(d.setParam(mixerParam(id, MixerParam::SubSend), 2.0, false) && d.song().mixer[1].sub == 1.0f, "params: sub clamped");
  Song back;
  expect(loadProjectText(saved(d.song()), "", back) && near(back.mixer[1].az, 90.0) && back.mixer[1].sub == 1.0f, "params: automated values are saved");
}

// Older builds: they read none of the new keys. A frozen copy of the old reader is the new reader
// with the keys removed (mixerTrackFromJson and songFromJson only read keys they name, and the
// old ones never named these), so the old view of a surround project is that.
void stripSurround(Json& j) {
  j.object.erase("surround");
  for (Json& m : j.object["mixer"].array)
    for (const char* k : {"az", "spread", "sub", "sbus"}) m.object.erase(k);
}

void testOldReader() {
  Document d;
  d.reset(threeTracks());
  surround::setLayout(d, SurroundLayout::S71);
  surround::place(d, d.song().mixer[1].id, 60, 0.5);
  surround::setSubSend(d, d.song().mixer[3].id, 0.7);
  surround::setSurroundBus(d, d.song().mixer[2].id, true);
  Song s = d.song();
  // An automation lane on the new azimuth parameter.
  AutomationClip ac;
  ac.id = s.allocateId(), ac.owner = s.mixer[1].id, ac.index = static_cast<uint32_t>(MixerParam::Azimuth);
  ac.points = {{0, 0.2f, 0.0f, AutoShape::Curve}, {s.barTicks(), 0.9f, 0.0f, AutoShape::Curve}};
  s.automations.push_back(ac);
  Clip c;
  c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = ac.id, c.track = 0, c.start = 0, c.length = s.barTicks() * 2;
  s.playlist.push_back(c);
  Json j = songToJson(s);
  stripSurround(j);
  Song old;
  expect(songFromJson(j, old), "old reader: opens a surround project");
  Song stereo = s;
  stereo.surround = SurroundSettings{};
  for (MixerTrack& m : stereo.mixer) m.az = 0, m.placed = false, m.spread = surround::kSpreadStereo, m.sub = 0, m.sbus = false;
  expect(old == stereo, "old reader: sees the stereo mix (pans, depth and everything else as saved)");
  for (size_t i = 0; i < old.mixer.size(); ++i) expect(old.mixer[i].pan == threeTracks().mixer[i].pan, "old reader: the kept pans");
  // Automation on a parameter an older build does not know: index Count stands in for 15..17 there.
  Song unk = old;
  for (AutomationClip& a : unk.automations) a.index = static_cast<uint32_t>(MixerParam::Count);
  expect(!describeParam(unk, mixerParam(unk.mixer[1].id, MixerParam::Count)), "old reader: an unknown index describes nothing");
  Song unkBack;
  expect(loadProjectText(saved(unk), "", unkBack) && unkBack.automations.size() == unk.automations.size() &&
             unkBack.automations[0] == unk.automations[0],
         "old reader: a lane on an unknown parameter is kept, not dropped");
  Document ud;
  ud.reset(unkBack);
  const MixerTrack before = ud.song().mixer[1];
  // Render one bar: the engine has no link for it, so nothing moves.
  ProgramBuilder b;
  AudioEngine e(44100);
  b.setSampleRate(44100);
  e.setThreads(1);
  e.setProgram(b.build(unkBack));
  e.setMode(PlayMode::Song);
  e.play();
  std::vector<float> L(256), R(256);
  bool finite = true;
  for (int k = 0; k < 44100 / 256; ++k) {
    e.process(L.data(), R.data(), 256);
    for (int i = 0; i < 256; ++i) finite = finite && std::isfinite(L[static_cast<size_t>(i)]) && std::isfinite(R[static_cast<size_t>(i)]);
  }
  double live = 0;
  expect(finite && !b.modulatedValue(mixerParam(unkBack.mixer[1].id, MixerParam::Count), live), "old reader: the lane stays inert");
  expect(ud.song().mixer[1] == before, "old reader: the track is untouched");
}

void testShortestArc() {
  expect(near(surround::arcDelta(170, -170), 20) && near(surround::arcDelta(-170, 170), -20) && near(surround::arcDelta(0, 90), 90), "arc: delta");
  expect(near(surround::wrapDeg(190), -170) && near(surround::wrapDeg(-190), 170) && near(surround::wrapDeg(540), -180), "arc: wrap");
  // K-480 S5: the short angle code of the Tracker Mix page's pan cell and the strip puck's tooltip.
  expect(surround::angleCode(110) == "R110" && surround::angleCode(-30) == "L30" && surround::angleCode(0.4) == "C" &&
             surround::angleCode(180) == "180" && surround::angleCode(-180) == "180" && surround::angleCode(-179.6) == "180" &&
             surround::angleCode(250) == "L110",
         "angle code: R110, L30, C, 180");
  expect(near(surround::arcLerp(170, -170, 0.5), -180) && near(surround::arcLerp(170, -170, 0.25), 175), "arc: lerp");
  Song s = threeTracks();
  s.surround.layout = SurroundLayout::S71;
  const ObjectId id = s.mixer[1].id;
  const auto desc = describeParam(s, mixerParam(id, MixerParam::Azimuth));
  auto clipFor = [&](MixerParam p, double from, double to) {
    const auto pd = describeParam(s, mixerParam(id, p));
    AutomationClip ac;
    ac.id = s.allocateId(), ac.owner = id, ac.index = static_cast<uint32_t>(p);
    ac.points = {{0, static_cast<float>(pd->toNormalized(from)), 0.0f, AutoShape::Curve},
                 {960, static_cast<float>(pd->toNormalized(to)), 0.0f, AutoShape::Curve}};
    s.automations.push_back(ac);
    Clip c;
    c.id = s.allocateId(), c.kind = ClipKind::Automation, c.source = ac.id, c.track = static_cast<int>(s.automations.size()) - 1, c.start = 0,
    c.length = 960;
    s.playlist.push_back(c);
  };
  clipFor(MixerParam::Azimuth, 170, -170);
  clipFor(MixerParam::Pan, 0.9, -0.9);
  const auto lanes = automationLanes(s);
  const AutomationLane* azl = nullptr;
  const AutomationLane* pl = nullptr;
  for (const auto& l : lanes) {
    if (l.targets(id, static_cast<uint32_t>(MixerParam::Azimuth))) azl = &l;
    if (l.targets(id, static_cast<uint32_t>(MixerParam::Pan))) pl = &l;
  }
  expect(azl && pl, "arc: both lanes built");
  if (!azl || !pl) return;
  auto deg = [&](double t) { return desc->fromNormalized(azl->valueAt(t)); };
  expect(near(deg(0), 170, 1e-3) && near(deg(960), -170, 1e-3), "arc: the ends");
  expect(near(deg(240), 175, 1e-3), "arc: a quarter of the way: 175 degrees (through the back)");
  expect(near(std::fabs(deg(480)), 180, 1e-3), "arc: half way: straight behind");
  expect(near(deg(720), -175, 1e-3), "arc: three quarters: -175 degrees");
  double maxStep = 0, prev = deg(0);
  for (int t = 8; t <= 960; t += 8) {
    const double v = deg(t);
    maxStep = std::max(maxStep, std::fabs(surround::arcDelta(prev, v)));
    prev = v;
  }
  expect(maxStep < 0.5, "arc: never swings round the front");
  expect(near(pl->valueAt(480), 0.5, 1e-6), "arc: other parameters interpolate straight");
  // A lane on a stereo song's azimuth (surround off) still takes the short way.
  s.surround.layout = SurroundLayout::Off;
  for (const auto& l : automationLanes(s))
    if (l.targets(id, static_cast<uint32_t>(MixerParam::Azimuth))) expect(near(desc->fromNormalized(l.valueAt(240)), 175, 1e-3), "arc: also with surround off");
}

void testCollab() {
  sim::Clock clock;
  sim::Net net(480);
  sim::Peer a, b;
  a.label = "Alex";
  b.label = "Sam";
  a.id = collab::crypto::Identity::generate();
  b.id = collab::crypto::Identity::generate();
  a.doc.reset(threeTracks());
  a.folder = sim::tmpDir("k480_a");
  b.folder = sim::tmpDir("k480_b");
  std::string err;
  a.s = collab::Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  net.add(&a);
  b.s = collab::Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  sim::settle(net, {&a, &b}, clock);
  expect(sim::songText(a) == sim::songText(b), "collab: joined");
  surround::setLayout(a.doc, SurroundLayout::S71);
  sim::settle(net, {&a, &b}, clock);
  expect(b.doc.song().surround.layout == SurroundLayout::S71 && b.doc.song().mixer[1].placed, "collab: turning surround on reaches the other side");
  // Both place a different track at the same time.
  const ObjectId voc = a.doc.song().mixer[1].id, drums = a.doc.song().mixer[2].id;
  surround::place(a.doc, voc, 40, 0.3);
  surround::place(b.doc, drums, -110, 0.6);
  surround::setSubSend(b.doc, a.doc.song().mixer[3].id, 0.4);
  sim::settle(net, {&a, &b}, clock);
  const Song& sa = a.doc.song();
  const Song& sb = b.doc.song();
  const bool same = sim::songText(a) == sim::songText(b);
  if (!same) {
    const std::string ta = sim::songText(a), tb = sim::songText(b);
    size_t k = 0;
    while (k < ta.size() && k < tb.size() && ta[k] == tb[k]) ++k;
    const size_t from = k > 30 ? k - 30 : 0;
    std::printf("# replicas differ at %zu\n", k); std::fwrite(ta.data() + from, 1, std::min<size_t>(400, ta.size() - from), stdout); std::printf("\n#----\n"); std::fwrite(tb.data() + from, 1, std::min<size_t>(400, tb.size() - from), stdout); std::printf("\n");
  }
  expect(same, "collab: the two replicas converge");
  expect(near(sa.mixer[1].az, 40) && near(sa.mixer[2].az, -110) && near(sb.mixer[1].az, 40) && near(sb.mixer[2].az, -110) && near(sb.mixer[3].sub, 0.4),
         "collab: both placements kept");
  b.doc.editSong("lfe", [](Song& s) { s.surround.lfeLowpass = 80.0f; });
  sim::settle(net, {&a, &b}, clock);
  expect(a.doc.song().surround.lfeLowpass == 80.0f, "collab: a surround setting reaches the other side");
}

// Found by testCollab (it fails on b5fdaa2 too, with no surround involved): two people change the
// distance of two tracks at once. Collaboration rebuilds the song from its shared document, whose
// project settings leave a plain Stage out; the loader then took the tracks' distance for a project of
// an early Stage build and chose the studio room, on one computer only.
void testSpaceTrack() {
  // S4: the room's own track (its reverb) is placed behind the listener, as wide as it goes; its pan and
  // distance stay as they were, so turning surround off gives the stereo mix back exactly.
  Document d;
  d.reset(threeTracks());
  const ObjectId voc = d.song().mixer[1].id;
  const ObjectId room = mixops::ensureStageRoom(d, {voc});
  const MixerTrack* r = d.song().mixerTrack(room);
  expect(r && !r->placed, "space track: made while off, not placed");
  const float pan0 = r ? r->pan : 0.0f, depth0 = r ? r->depth : 0.0f;
  surround::setLayout(d, SurroundLayout::S51);
  r = d.song().mixerTrack(room);
  expect(r && r->placed && near(std::fabs(r->az), 180.0) && near(r->spread, 1.0), "space track: turning surround on puts it behind, full spread");
  expect(r && r->pan == pan0 && r->depth == depth0, "space track: its pan and distance untouched");
  expect(near(d.song().mixer[1].az, -15.0), "space track: the other tracks are seeded from pan as before");
  // Made while surround is on: placed behind at once.
  Document e;
  e.reset(threeTracks());
  surround::setLayout(e, SurroundLayout::S71);
  const ObjectId room2 = mixops::ensureStageRoom(e, {e.song().mixer[2].id});
  const MixerTrack* r2 = e.song().mixerTrack(room2);
  expect(r2 && r2->placed && near(std::fabs(r2->az), 180.0) && near(r2->spread, 1.0), "space track: made while on, placed behind with full spread");
  expect(e.undo() && e.song().mixerTrack(room2) == nullptr, "space track: one undo takes the room away");
}

void testCollabDistanceKeepsRoom() {
  sim::Clock clock;
  sim::Net net(481);
  sim::Peer a, b;
  a.label = "Alex";
  b.label = "Sam";
  a.id = collab::crypto::Identity::generate();
  b.id = collab::crypto::Identity::generate();
  a.doc.reset(makeEmptySong());
  a.folder = sim::tmpDir("k480_room_a");
  b.folder = sim::tmpDir("k480_room_b");
  std::string err;
  a.s = collab::Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  net.add(&a);
  b.s = collab::Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  sim::settle(net, {&a, &b}, clock);
  a.doc.setParam(mixerParam(a.doc.song().mixer[1].id, MixerParam::Depth), 0.3, false);
  b.doc.setParam(mixerParam(a.doc.song().mixer[2].id, MixerParam::Depth), 0.6, false);
  sim::settle(net, {&a, &b}, clock);
  expect(a.doc.song().stage.roomType == 0 && b.doc.song().stage.roomType == 0, "collab: distance edits at once: still no room on both computers");
  expect(sim::songText(a) == sim::songText(b), "collab: distance edits at once: the replicas converge");
}

}  // namespace

int main() {
  testUnusedSavesAsBefore();
  testRoundTrip();
  testOnOffOn();
  testParams();
  testOldReader();
  testShortestArc();
  testCollab();
  testCollabDistanceKeepsRoom();
  testSpaceTrack();
  return finish();
}
