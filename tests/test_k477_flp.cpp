// Gridline — K-477 H7: FL Studio export and the settings that follow the song's chords and key.
//  1. a song with no such setting: no report line (an export is quiet as before);
//  2. Plasma and Autox "Key from" (not Own), the arpeggiator's "Notes from" (not held keys), the chord generator's
//     "Lane chord" and Key Remap's key source (not its own key) each count once; one line gives the total, singular
//     for one;
//  3. the settings at their defaults count nothing.
//  4. Scribe's key from the song counts, in an instrument and on an audio clip.
//  K-574: location numbers and location ranges, which FL Studio does not have, are counted in the report; changing
//     metres are written, each at its own marker.
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/PluginInfo.h"
#include "core/flp/Flp.h"
#include "core/flp/FlpExport.h"
#include "packs/autox/autox.h"
#include "packs/modulation/modulation.h"
#include "packs/plasma/plasma.h"
#include "packs/scribe/scribe.h"
#include "engine/pitch/ScribeLink.h"
#include "engine/pitch/ScribeModel.h"

using namespace gl;

namespace {

int followLines(const Song& s, std::string* line = nullptr) {
  flp::Bytes bytes;
  flp::ExportReport rep;
  flp::ExportOptions eo;
  eo.useOrigin = false;
  expect(flp::exportFlp(s, bytes, rep, eo), "exported");
  int n = 0;
  for (const auto& w : rep.warnings)
    if (w.find("the song's chords or key") != std::string::npos) {
      ++n;
      if (line) *line = w;
    }
  return n;
}

PluginState& fxOf(Channel& c, const char* type) {
  for (PluginState& p : c.noteFx)
    if (p.type == type) return p;
  return c.noteFx.front();
}

void setParam(PluginState& p, int i, float v) {
  if (p.params.size() <= static_cast<size_t>(i)) p.params.resize(static_cast<size_t>(i) + 1, 0.0f);
  p.params[static_cast<size_t>(i)] = v;
}

}  // namespace

int main() {
  namespace md = packs::modulation;
  Document doc;
  doc.reset(makeEmptySong());
  const ObjectId lead = doc.addChannel("lead", "gl.plasma");
  doc.addNoteFx(lead, "gl.arp");
  doc.addNoteFx(lead, "gl.chord");
  doc.addNoteFx(lead, "gl.keymap");
  Song s = doc.song();
  if (s.mixer.size() > 1) s.mixer[1].slots[0].plugin = defaultPluginState("gl.autox");
  expect(followLines(s) == 0, "1: defaults: no line about settings that follow the song");

  Channel& c = s.channels.back();
  expect(c.noteFx.size() == 3, "setup: three note effects");
  setParam(c.plugin, packs::plasma::tailP(packs::plasma::T_KeyFrom), 1);
  std::string line;
  expect(followLines(s, &line) == 1 && line.find("1 setting ") != std::string::npos, "2: Plasma Key from: one line, one setting");
  setParam(fxOf(c, "gl.arp"), md::ArNotesFrom, 1);
  setParam(fxOf(c, "gl.chord"), md::ChType, md::kChLaneChord);
  setParam(fxOf(c, "gl.keymap"), md::KmSource, 2);
  setParam(s.mixer[1].slots[0].plugin, packs::autox::AxKeyFrom, 1);
  expect(followLines(s, &line) == 1 && line.find("5 settings ") != std::string::npos, "2: Plasma, arp, chord, keymap and Autox: 5 settings");
  setParam(fxOf(c, "gl.chord"), md::ChType, 3);
  expect(followLines(s, &line) == 1 && line.find("4 settings ") != std::string::npos, "3: a chord shape of its own does not count");
  {  // Scribe's "From the song's key", in an instrument and on an audio clip
    Song q = makeEmptySong();
    pitch::scribe::Model m;
    m.src = {"", 48000, 48000, 1};
    Channel sc;
    sc.id = q.allocateId(), sc.name = "Vocal", sc.plugin = defaultPluginState(packs::scribe::kType);
    q.channels.push_back(sc);
    Clip cl;
    cl.id = q.allocateId(), cl.kind = ClipKind::Audio, cl.source = sc.id, cl.length = 384;
    q.playlist.push_back(cl);
    auto put = [&](bool instrument, bool clip) {
      m.g.fromSong = instrument;
      q.channels.back().plugin.model = jsonCompact(pitch::scribe::toJson(m));
      m.g.fromSong = clip;
      q.playlist.back().scribe = pitch::link::clipLinkText(pitch::link::ClipLink{}, m);
    };
    put(false, false);
    expect(followLines(q) == 0, "4: Scribe with a key of its own: no line");
    put(true, false);
    expect(followLines(q, &line) == 1 && line.find("1 setting ") != std::string::npos, "4: a Scribe with its key from the song counts");
    put(true, true);
    expect(followLines(q, &line) == 1 && line.find("2 settings ") != std::string::npos, "4: so does an audio clip's Scribe edit");
  }
  {  // K-574: locations and changing metres
    Song m = makeEmptySong();
    auto report = [](const Song& x, flp::Bytes& bytes) {
      flp::ExportReport rep;
      flp::ExportOptions eo;
      eo.useOrigin = false;
      expect(flp::exportFlp(x, bytes, rep, eo), "K-574: exported");
      return rep;
    };
    auto countOf = [](const flp::ExportReport& rep, const std::string& start) {
      for (const auto& [k, v] : rep.counts)
        if (k.rfind(start, 0) == 0) return v;
      return 0;
    };
    const Tick bar = m.barTicks();
    auto marker = [&](Tick pos, const char* name) {
      Marker k;
      k.pos = pos, k.name = name;
      m.markers.push_back(k);
      return m.markers.size() - 1;
    };
    marker(0, "Intro");
    flp::Bytes bytes;
    flp::ExportReport rep = report(m, bytes);
    expect(countOf(rep, "markers: location") == 0, "K-574: a plain marker: nothing to report");
    m.markers[0].location = 1;
    m.markers[marker(bar, "Verse")].location = 2;
    m.markers.back().rangeLen = 2 * bar;
    rep = report(m, bytes);
    expect(countOf(rep, "markers: location numbers") == 2, "K-574: two location numbers are reported");
    expect(countOf(rep, "markers: location ranges") == 1, "K-574: one location range is reported");
    const size_t a = marker(2 * bar, "Three");
    m.markers[a].timeSigNum = 3, m.markers[a].timeSigDen = 4;
    const size_t b = marker(2 * bar + 6 * m.ppq, "Seven");
    m.markers[b].timeSigNum = 7, m.markers[b].timeSigDen = 8;
    report(m, bytes);
    Song back;
    flp::Report ir;
    std::string err, found;
    expect(importFlpBytes(bytes, back, ir, &err), ("K-574: read back " + err).c_str());
    for (const Marker& k : back.markers)
      if (k.isMeter()) found += std::to_string(k.pos * m.ppq / back.ppq) + ":" + std::to_string(k.timeSigNum) + "/" + std::to_string(k.timeSigDen) + " ";
    const std::string want = std::to_string(2 * bar) + ":3/4 " + std::to_string(2 * bar + 6 * m.ppq) + ":7/8 ";
    expect(found == want, ("K-574: each metre change is written at its own place [" + found + "]").c_str());
  }
  return finish();
}
