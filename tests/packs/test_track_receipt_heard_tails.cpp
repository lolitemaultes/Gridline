// Gridline - K-321o: Heard in windows, tails that go quiet for longer than the probe (4 s) and come back
// for the next read. An echo still rings where the probe hears nothing: a volume automation or a slow step
// gate after it shuts before the read ends, a volume automation starts at zero, or a level gate is opened again
// by another sound. (The probe plays on with the transport stopped at the start: automation gives its value
// there, step gates open.) The windows must give exactly what the full renders give there too, for clips of
// one file on two channels as well (one use, two routes); and a sound nothing can bring back must not cost
// the joined windows.
#include "heard_windows_common.h"

namespace {

// The volume of mixer insert `mi`, stepped: (song seconds at 120 bpm, value) held until the next.
void volumeSteps(Song& s, size_t mi, const std::vector<std::pair<double, float>>& steps, double length) {
  AutomationClip a;
  const ParamId id = mixerParam(s.mixer[mi].id, MixerParam::Volume);
  a.id = s.allocateId(), a.owner = id.owner, a.index = id.index;
  for (const auto& [at, v] : steps) {
    AutoPoint p;
    p.pos = static_cast<Tick>(at * static_cast<double>(ticksPerSecond(s))), p.value = v, p.shape = AutoShape::Hold;
    a.points.push_back(p);
  }
  s.automations.push_back(a);
  Clip k;
  k.id = s.allocateId(), k.kind = ClipKind::Automation, k.source = a.id, k.track = 5;
  k.start = 0, k.length = static_cast<Tick>(length * static_cast<double>(ticksPerSecond(s)));
  s.playlist.push_back(k);
}

}  // namespace

int main() {
  const fs::path dir = fs::temp_directory_path() / "gridline_k321o_heard_tails";
  fs::remove_all(dir);
  {
    // A tail longer than the probe that goes quiet and comes back: the delay rings on, the insert's volume
    // is down from just before the read's end (1.8 s) until just before the next, silent read.
    // The probe (4 s) hears nothing, but the full renders hear the file at that read.
    Song s = base();
    const std::string f = loudThenSilent(dir.string(), "Stepped Echo-Test Song--120.00bpm-Am-[Clearance Required].wav", 1.0, 6.0);
    const ObjectId c = audioChannel(s, f, "stepped");
    const size_t mi = newInsert(s);
    route(s, c, mi);
    delayOn(s, mi, 0.97f);
    addClip(s, c, 0, 1, 1.0, 0), addClip(s, c, 2, 3, 12.0, 0);
    volumeSteps(s, mi, {{0, 0.8f}, {1.8, 0.0f}, {11.5, 0.8f}}, 16.0);
    const Result full = heardOf(s, HeardWindows::Full), win = heardOf(s, HeardWindows::Windows);
    const double h = heardSeconds(full.m, "Stepped Echo", 2.0);
    std::printf("# full renders: the silent read heard once the volume is back: %.3f s\n", h);
    expect(full.ran && win.ran && h > 0.5, "a stepped tail: quiet for 9.7 s, the delay is heard again at the next read");
    expect(same("a stepped tail", full, win), "a stepped tail longer than the probe: the windows give what the full renders give");
  }
  {
    // The same through a step gate after the delay: at 40 bpm a bar is 6 s, and the gate is open for
    // its first quarter only (shut for 4.5 s).
    Song s = base();
    s.tempo = 40.0;
    const std::string f = loudThenSilent(dir.string(), "Gated Echo-Test Song--120.00bpm-Am-[Clearance Required].wav", 1.0, 6.0);
    const ObjectId c = audioChannel(s, f, "gated");
    const size_t mi = newInsert(s);
    route(s, c, mi);
    delayOn(s, mi, 0.97f);
    PluginState g = defaultPluginState("gl.timegate");
    g.params[pp::TgModel] = 0;
    g.params[pp::TgGateOn] = 1;
    for (int k = 4; k < pp::kGateSteps; ++k) g.params[static_cast<size_t>(pp::TgGate + k)] = 0;
    s.mixer[mi].slots[1].plugin = g;
    const auto clipAt = [&](double a, double b, double at) {  // (seconds at 40 bpm)
      const double tps = static_cast<double>(s.beatTicks()) * 40.0 / 60.0;
      Clip& k = *s.clip(addClip(s, c, a, b, 0));
      k.start = static_cast<Tick>(at * tps), k.length = static_cast<Tick>((b - a) * tps);
    };
    clipAt(0, 1, 0.8), clipAt(2, 3, 6.3);  // (the gate: open 0-1.5 s and 6-7.5 s, shut when the first read ends)
    const Result full = heardOf(s, HeardWindows::Full), win = heardOf(s, HeardWindows::Windows);
    const double h = heardSeconds(full.m, "Gated Echo", 2.0);
    std::printf("# full renders: the silent read heard once the gate opens: %.3f s\n", h);
    expect(full.ran && win.ran && h > 0.5, "a gated tail: shut for 4.5 s, the delay is heard again at the next read");
    expect(same("a gated tail", full, win), "a gated tail longer than the probe: the windows give what the full renders give");
  }
  {
    // The insert's volume automation starts at zero and comes up for the first read (a fade-in): with the
    // transport stopped at the start (the probe) the insert is silent, though the delay still rings.
    Song s = base();
    const std::string f = loudThenSilent(dir.string(), "Fade In Echo-Test Song--120.00bpm-Am-[Clearance Required].wav", 1.0, 6.0);
    const ObjectId c = audioChannel(s, f, "fade in");
    const size_t mi = newInsert(s);
    route(s, c, mi);
    delayOn(s, mi, 0.97f);
    addClip(s, c, 0, 1, 1.0, 0), addClip(s, c, 2, 3, 12.0, 0);
    volumeSteps(s, mi, {{0, 0.0f}, {0.9, 0.8f}, {15.5, 0.8f}}, 16.0);
    const Result full = heardOf(s, HeardWindows::Full), win = heardOf(s, HeardWindows::Windows);
    const double h = heardSeconds(full.m, "Fade In Echo", 2.0);
    std::printf("# full renders: the silent read heard through the delay: %.3f s\n", h);
    expect(full.ran && win.ran && h > 0.5, "a volume that starts at zero: the delay is heard at the next read");
    expect(same("a volume that starts at zero", full, win), "a volume that starts at zero: the windows give what the full renders give");
  }
  {
    // A level gate after a quiet echo shuts once the read is over; another sound on the same insert opens it
    // again at the next read, and the echo comes through with it.
    Song s = base();
    const std::string f = loudThenSilent(dir.string(), "Opened Echo-Test Song--120.00bpm-Am-[Clearance Required].wav", 1.0, 6.0);
    const ObjectId c = audioChannel(s, f, "opened"), other = audioChannel(s, writeFile(dir.string(), "plain loop.wav", 6.0), "other");
    const size_t mi = newInsert(s);
    route(s, c, mi), route(s, other, mi);
    delayOn(s, mi, 0.97f);
    s.mixer[mi].slots[0].plugin.params[pp::DlyWet] = 0.1f;
    PluginState g = defaultPluginState("gl.gate");
    g.params[pp::GtThreshold] = -20.0f;
    g.params[pp::GtRelease] = 0.02f;
    s.mixer[mi].slots[1].plugin = g;
    addClip(s, c, 0, 1, 1.0, 0), addClip(s, c, 2, 3, 10.0, 0), addClip(s, other, 0, 2, 9.8, 1);
    const Result full = heardOf(s, HeardWindows::Full), win = heardOf(s, HeardWindows::Windows);
    const double h = heardSeconds(full.m, "Opened Echo", 2.0);
    std::printf("# full renders: the silent read heard once another sound opens the gate: %.3f s\n", h);
    expect(full.ran && win.ran && h > 0.5, "a gate another sound opens: the delay is heard again at the next read");
    expect(same("a gate another sound opens", full, win), "a gate another sound opens: the windows give what the full renders give");
  }
  {
    // One file on one playlist track from two channels: the first straight to the master, the second through
    // the echo and the volume automation. One use in the receipt, so both routes count.
    Song s = base();
    const std::string f = loudThenSilent(dir.string(), "Routes Echo-Test Song--120.00bpm-Am-[Clearance Required].wav", 1.0, 6.0);
    const ObjectId dry = audioChannel(s, f, "dry"), wet = audioChannel(s, f, "wet");
    const size_t mi = newInsert(s);
    route(s, wet, mi);
    delayOn(s, mi, 0.97f);
    addClip(s, dry, 0, 0.5, 0.0, 0), addClip(s, wet, 0, 1, 1.0, 0), addClip(s, wet, 2, 3, 12.0, 0);
    volumeSteps(s, mi, {{0, 0.0f}, {0.9, 0.8f}, {15.5, 0.8f}}, 16.0);
    const Result full = heardOf(s, HeardWindows::Full), win = heardOf(s, HeardWindows::Windows);
    expect(full.ran && win.ran && heardSeconds(full.m, "Routes Echo", 2.0) > 0.5, "one file on two routes: the echo is heard again at the next read");
    expect(same("two routes", full, win), "one file on two routes: the windows give what the full renders give");
  }
  {
    // Nothing on the way can bring a faded sound back (an EQ and a compressor, no automation): the windows
    // stay apart.
    Song s = base();
    const std::string f = writeFile(dir.string(), "Steady Route-Test Song--120.00bpm-Am-[Clearance Required].wav", 6.0);
    const ObjectId c = audioChannel(s, f, "steady");
    const size_t mi = newInsert(s);
    route(s, c, mi);
    s.mixer[mi].slots[0].plugin = defaultPluginState("gl.eq");
    s.mixer[mi].slots[1].plugin = defaultPluginState("gl.comp");
    addClip(s, c, 0, 1, 1.0, 0), addClip(s, c, 2, 3, 14.0, 0);
    const Result full = heardOf(s, HeardWindows::Full), win = heardOf(s, HeardWindows::Windows);
    expect(same("a steady route", full, win), "a steady route: the windows give what the full renders give");
    expect(win.stats.merges == 0 && win.stats.windows == 2, "a steady route: a sound that has faded does not join the windows");
  }
  fs::remove_all(dir);
  return finish();
}
