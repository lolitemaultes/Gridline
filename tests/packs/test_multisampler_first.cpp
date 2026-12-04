// Gridline — Multisampler: the first sample added to an untouched instance (the factory set it opens
// with, nothing edited, no preset loaded) takes the factory set's place; once anything was edited an
// added sample joins the zones as before. One undo brings the factory set back, and the rule reads
// the state itself, so it holds across a project save / load.
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/AudioBuffer.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/WavWriter.h"
#include "packs/samplers/samplers.h"

using namespace gl;
using namespace gl::packs::samplers;
namespace fs = std::filesystem;

namespace {

std::string writeTone(const std::string& name) {
  fs::path d = fs::temp_directory_path() / "gridline_test_multisampler_first";
  fs::create_directories(d);
  AudioBuffer b(1, 4410);
  for (size_t i = 0; i < 4410; ++i) b.at(0, i) = 0.4f * std::sin(static_cast<float>(i) * 0.0627f);
  const std::string p = (d / name).string();
  writeWav(p, b, 44100, 24);
  return p;
}

size_t factoryZones(const PluginState& st) { return parseZoneMap(st.data, static_cast<int>(st.params[MsFactorySet] + 0.5f)).zones.size(); }

// The channel's state after an add, written as the editor writes it (one edit, one undo step).
void addToChannel(Document& d, ObjectId c, const std::vector<std::string>& files, int atKey = -1) {
  const ZoneMap m = zoneMapAfterAdd(d.song().channel(c)->plugin, files, false, true, atKey);
  d.editChannel(c, "add sample", [&](Channel& ch) { ch.plugin.data = serializeZoneMap(m); });
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("multisampler_first");
  const std::string a = writeTone("First Take.wav");
  const std::string b = writeTone("Second Take.wav");
  const std::string c3 = writeTone("Third Take.wav");

  // ---- the rule itself
  const PluginState fresh = defaultPluginState("gl.multisampler");
  const size_t nFactory = factoryZones(fresh);
  expect(nFactory == 10, "a new Multisampler plays its 10 factory zones");
  expect(isUntouchedFactory(fresh), "a new Multisampler is untouched");
  {
    PluginState s = defaultPluginState("gl.sampler");
    expect(!isUntouchedFactory(s), "another type is never an untouched Multisampler");
  }
  {
    PluginState s = fresh;
    s.params[MsRelease] = 1.5f;
    expect(!isUntouchedFactory(s), "a changed parameter: touched");
  }
  {
    const PluginInfo* info = findPlugin("gl.multisampler");
    bool allTouched = info && !info->presets.empty();
    for (size_t i = 0; info && i < info->presets.size(); ++i) allTouched = allTouched && !isUntouchedFactory(presetState(*info, i));
    expect(allTouched, "every factory preset loaded: touched");
  }
  {
    PluginState s = fresh;
    ZoneMap m = parseZoneMap(s.data, 0);
    m.zones[2].gain = -3;
    s.data = serializeZoneMap(m);
    expect(!isUntouchedFactory(s), "an edited zone: touched");
    ZoneMap e;
    s.data = serializeZoneMap(e);
    expect(!isUntouchedFactory(s), "every zone removed: touched");
  }
  {
    PluginState s = fresh;
    s.params.resize(MsFactorySet);  // an older, shorter state, normalised as a load does
    normalizePluginState(s);
    expect(isUntouchedFactory(s) && factoryZones(s) == nFactory, "an old short state at its defaults loads as it was");
  }

  // ---- fresh add replaces the factory set
  {
    size_t first = 99, added = 0;
    const ZoneMap m = zoneMapAfterAdd(fresh, {a}, false, true, -1, &first, nullptr, &added);
    expect(m.zones.size() == 1 && m.zones[0].path == a && first == 0 && added == 1, "fresh: the first sample replaces the factory zones");
    expect(m.zones.size() == 1 && m.zones[0].lo == 0 && m.zones[0].hi == 127, "fresh: the one sample plays across the keyboard");
  }
  {
    const ZoneMap m = zoneMapAfterAdd(fresh, {a, b, c3}, false, true, -1);
    bool ok = m.zones.size() == 3;
    for (const Zone& z : m.zones) ok = ok && z.path.rfind("tone:", 0) != 0;
    expect(ok && m.zones[0].path == a && m.zones[2].path == c3, "fresh, several files: the first replaces the set, the rest are added");
  }
  {
    const ZoneMap m = zoneMapAfterAdd(fresh, {a}, false, false, 48);
    expect(m.zones.size() == 1 && m.zones[0].lo == 48 && m.zones[0].hi == 48, "fresh, dropped on a key: one zone on that key");
  }
  {
    std::vector<std::string> failed;
    size_t added = 7;
    const ZoneMap m = zoneMapAfterAdd(fresh, {"/nonexistent/none.wav"}, false, true, -1, nullptr, &failed, &added);
    expect(added == 0 && failed.size() == 1, "fresh, an unreadable file: nothing added (the editor then changes nothing)");
    (void)m;
  }

  // ---- once edited, an add appends as before
  {
    PluginState s = fresh;
    s.params[MsAttack] = 0.4f;
    size_t first = 0;
    const ZoneMap m = zoneMapAfterAdd(s, {a}, false, true, -1, &first);
    expect(m.zones.size() == nFactory + 1 && first == nFactory && m.zones.back().path == a, "edited: the sample joins the factory zones");
  }
  {
    PluginState s = presetState(*findPlugin("gl.multisampler"), 1);
    const ZoneMap m = zoneMapAfterAdd(s, {a}, false, true, -1);
    expect(m.zones.size() == factoryZones(s) + 1, "a preset loaded: the sample joins its zones");
  }
  {
    const ZoneMap one = zoneMapAfterAdd(fresh, {a}, false, true, -1);
    PluginState s = fresh;
    s.data = serializeZoneMap(one);
    const ZoneMap two = zoneMapAfterAdd(s, {b}, false, true, -1);
    expect(two.zones.size() == 2 && two.zones[0].path == a && two.zones[1].path == b, "the second sample joins the first");
  }
  {
    const ZoneMap m = zoneMapAfterAdd(fresh, {a, b}, true, true, -1);
    expect(m.zones.size() == 2, "Folder (replace) still replaces");
  }

  // ---- in a project: one undo, save / load
  {
    Document d;
    const ObjectId ch = d.addChannel("Multisampler", "gl.multisampler");
    expect(d.song().channel(ch) && isUntouchedFactory(d.song().channel(ch)->plugin), "project: a new Multisampler channel is untouched");
    // Saved and loaded untouched: still untouched, and the first add still replaces.
    Song back;
    expect(songFromJson(songToJson(d.song()), back) && back.channel(ch) && isUntouchedFactory(back.channel(ch)->plugin),
           "save / load: an untouched instance stays untouched");
    expect(back.channel(ch) && zoneMapAfterAdd(back.channel(ch)->plugin, {a}, false, true, -1).zones.size() == 1,
           "save / load: the first add after loading still replaces");

    addToChannel(d, ch, {a});
    const PluginState after = d.song().channel(ch)->plugin;
    expect(parseZoneMap(after.data).zones.size() == 1 && !isUntouchedFactory(after), "project: the add left one zone, no longer untouched");
    d.undo();
    const PluginState undone = d.song().channel(ch)->plugin;
    expect(isUntouchedFactory(undone) && factoryZones(undone) == nFactory, "one undo brings the factory set back");
    d.redo();
    expect(parseZoneMap(d.song().channel(ch)->plugin.data).zones.size() == 1, "redo: the sample again");

    // Saved and loaded edited: an add appends.
    Song back2;
    expect(songFromJson(songToJson(d.song()), back2) && back2.channel(ch) && !isUntouchedFactory(back2.channel(ch)->plugin),
           "save / load: an edited instance stays edited");
    expect(back2.channel(ch) && zoneMapAfterAdd(back2.channel(ch)->plugin, {b}, false, true, -1).zones.size() == 2,
           "save / load: an add after loading an edited instance appends");

    // A knob turned in a project, saved and loaded: touched, the add appends.
    const ObjectId ch2 = d.addChannel("Multisampler 2", "gl.multisampler");
    d.editChannel(ch2, "volume", [](Channel& x) { x.plugin.params[MsVolume] = 0.5f; });
    Song back3;
    expect(songFromJson(songToJson(d.song()), back3) && back3.channel(ch2) &&
               zoneMapAfterAdd(back3.channel(ch2)->plugin, {a}, false, true, -1).zones.size() == nFactory + 1,
           "save / load: a turned knob keeps the factory zones on add");
  }
  return finish();
}
