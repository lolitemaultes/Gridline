// Gridline - K-476 M4: a source's home (where it was made: a channel or a mixer track, display only).
//   - A source made from a knob's Modulate menu takes the knob's owner (macro::ownerFor) as its home; one
//     made on the board has none.
//   - Saved and read back; a project with no homes writes no "home" key (older files byte-equal).
//   - Removing its channel or mixer track clears it; the engine ignores it (the same program).
#include <cstdio>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Lfo.h"
#include "core/Macros.h"
#include "core/Params.h"
#include "core/Project.h"
#include "core/flp/FlpExport.h"
#include "core/flp/FlpOrigin.h"

using namespace gl;

namespace {

void testHome() {
  Document d(makeEmptySong());
  const ObjectId lead = d.addChannel("Lead", "gl.synth");
  const ObjectId t1 = d.song().mixer[1].id;
  const ObjectId board = lfo::addNew(d);
  const ObjectId fromKnob = lfo::newForKnob(d, channelParam(lead, ChannelParam::Pan));
  const ObjectId fromStrip = lfo::newForKnob(d, mixerParam(t1, MixerParam::Pan), nullptr, LfoKind::Chaos);
  const Song& s = d.song();
  expect(s.lfo(board) && s.lfo(board)->home == kNoId, "a source made on the board has no home");
  expect(s.lfo(fromKnob) && s.lfo(fromKnob)->home == lead, "a source made from a channel knob's menu: the channel is its home");
  expect(s.lfo(fromStrip) && s.lfo(fromStrip)->home == t1, "one made from a mixer knob's menu: the mixer track");
  expect(macro::ownerFor(s, channelParam(lead, ChannelParam::Pan)) == lead, "(the home is the knob's macro owner)");

  // Saved and read back.
  const Json j = songToJson(s);
  Song back;
  std::string err;
  Json jr;
  expect(jsonParse(jsonCompact(j), jr) && songFromJson(jr, back, &err), ("read back " + err).c_str());
  expect(back.lfo(fromKnob) && back.lfo(fromKnob)->home == lead && back.lfo(fromStrip)->home == t1 && back.lfo(board)->home == kNoId,
         "homes are saved and read back");
  // No homes: no "home" key at all.
  Document e(makeEmptySong());
  lfo::addNew(e);
  expect(jsonCompact(songToJson(e.song())).find("\"home\"") == std::string::npos, "a project without homes writes no \"home\" key");

  // Its channel or track removed: no home.
  d.removeChannel(lead);
  d.removeMixerTrack(t1);
  expect(d.song().lfo(fromKnob)->home == kNoId && d.song().lfo(fromStrip)->home == kNoId, "removing the channel or track clears the home");
  // A home that names nothing in a file reads as none.
  Json bad = songToJson(back);
  for (auto& jl : bad.object["lfos"].array) jl.object["home"] = Json::makeNumber(987654);
  Song b2;
  expect(songFromJson(bad, b2, &err) && b2.lfo(fromKnob) && b2.lfo(fromKnob)->home == kNoId, "a home naming nothing reads as none");
}

// R14: an FL Studio project has no modulation board: the export says how many links stay behind, once each, whatever
// control they move; a controller link that swings round the knob or is turned over is written as the plain range, and said.
void testFlExport() {
  Document d(makeEmptySong());
  const ObjectId lead = d.addChannel("Lead", "gl.synth");
  const ObjectId src = lfo::addNew(d);
  auto exported = [&] {
    flp::ExportReport rep;
    flp::Bytes out;
    flp::ExportOptions opt;
    expect(flp::exportFlp(d.song(), out, rep, opt), "the project exports");
    return rep;
  };
  const char* board = "modulation board links not written (kept in the Gridline project)";
  const char* range = "controller links: mapping curve / range not written";
  expect(exported().counts.count(board) == 0, "no board links: nothing to say");
  expect(lfo::link(d, src, channelParam(lead, ChannelParam::Pan)) && lfo::link(d, src, channelParam(lead, ChannelParam::Volume)) &&
             lfo::link(d, src, channelPluginParam(lead, 3)),
         "three board links");
  {
    flp::ExportReport rep = exported();
    expect(rep.counts[board] == 3, ("the export counts the 3 board links (" + std::to_string(rep.counts[board]) + ")").c_str());
    expect(rep.counts["controller links without FL target"] == 0, "and none of them as a controller link");
  }
  // Controller links (a channel's instrument): plain, then round the knob's value, then turned over.
  Song s = makeEmptySong();
  Document e(s);
  const ObjectId ctl = e.addChannel("Ctl", "gl.synth");
  const ObjectId pad = e.addChannel("Pad", "gl.synth");
  auto withLink = [&](uint8_t mode, bool invert) {
    Song x = e.song();
    ModLink l;
    l.sourceOwner = ctl;
    const ParamId pid = channelParam(pad, ChannelParam::Pan);
    l.owner = pid.owner;
    l.index = pid.index;
    l.mode = mode;
    l.amount = 0.3f;
    l.invert = invert;
    x.modLinks.push_back(l);
    flp::ExportReport rep;
    flp::Bytes out;
    flp::exportFlp(x, out, rep, {});
    return rep.counts[range];
  };
  expect(withLink(kModAbsolute, false) == 0, "a plain controller link is written whole");
  expect(withLink(kModAround, false) == 1, "one that swings round the knob's value: reported");
  expect(withLink(kModAbsolute, true) == 1, "one turned over: reported");
}

// An imported controller link swung round the knob, given another amount or turned over is a changed link: the export must
// not write the original bytes back as if nothing had happened. A plain link's fingerprint stays what older projects hold.
void testFlOrigin() {
  Song s = makeEmptySong();
  ModLink l;
  l.sourceOwner = s.mixer[1].id;
  l.owner = s.mixer[2].id;
  l.index = 1;
  s.modLinks = {l};
  const flp::IndexMap m;
  const uint64_t plain = flp::fingerprintModLinks(s, m);
  auto with = [&](auto&& edit) {
    Song x = s;
    edit(x.modLinks[0]);
    return flp::fingerprintModLinks(x, m);
  };
  const uint64_t around = with([](ModLink& x) { x.mode = kModAround, x.amount = 0.3f; });
  expect(around != plain, "FL origin: a link swung round the knob is a changed link");
  expect(with([](ModLink& x) { x.mode = kModAround, x.amount = 0.5f; }) != around, "FL origin: so is one with another amount");
  expect(with([](ModLink& x) { x.mode = kModAround, x.amount = 0.3f, x.direction = kModBothWays + 1; }) != around, "FL origin: and one in another direction");
  expect(with([](ModLink& x) { x.invert = true; }) != plain, "FL origin: and one turned over");
  // Drawn on the link the file brought: its curve kind alone says "Drawn", the points and the bend say which.
  const uint64_t drawn = with([](ModLink& x) { x.curve = ModCurve::Drawn; });
  expect(drawn != plain, "FL origin: and one set to a drawn curve");
  expect(with([](ModLink& x) { x.curve = ModCurve::Drawn, x.curveShape.points.resize(3); }) != drawn, "FL origin: and one with points drawn into it");
  expect(with([](ModLink& x) { x.curveShape.bend = 0.4f; }) != plain, "FL origin: and one bent");
  expect(with([](ModLink& x) { x.curveShape.steps = 5; }) != plain, "FL origin: and one with another number of steps");
  expect(with([](ModLink& x) { x.amount = 0.3f; }) == plain, "FL origin: an amount a plain link does not use changes nothing");
}

}  // namespace

int main() {
  testHome();
  testFlExport();
  testFlOrigin();
  return finish();
}
