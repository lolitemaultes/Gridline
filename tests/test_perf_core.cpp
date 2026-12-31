// Gridline - K-471 P0 (0.8.0), benchmark B0 `perf_core`: what the core costs on the benchmark projects
// (engine/BenchSongs.h), in-process: copy, whole-song and channel edits (time and undo bytes), program
// builds, save and load, 100 undos and redos, and a collaborative edit sent to the other person.
//
// Counting gates fail the test (they never time anything):
//   * a whole-song edit keeps at most 1 MB of undo data, on L and on L with a 16 MB FL origin blob;
//   * a channel edit keeps at most 64 KB;
//   * load -> save -> load gives the same text (the measured paths change nothing);
//   * the benchmark projects are what they claim (sizes) and come out the same from the same seed.
// Times are reported only (JSON to stdout and to perf_core.json in the working folder). With
// GRIDLINE_PERF_FULL=1 every stage repeats 7 times (3 otherwise).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "../src/core/Document.h"
#include "../src/core/Project.h"
#include "../src/core/Params.h"
#include "../src/engine/BenchSongs.h"
#include "../src/engine/Program.h"

using namespace gl;
using namespace sim;

namespace {

double nowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
double median(std::vector<double> v) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  const size_t n = v.size();
  return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

struct Row {
  std::string name;
  std::vector<std::pair<std::string, double>> v;
  void add(const std::string& k, double x) { v.emplace_back(k, x); }
};

Row measure(const std::string& name, const Song& song, int repeat) {
  Row row;
  row.name = name;
  std::vector<double> copyMs, editMs, chanMs, build1, build2, saveMs, loadMs, undoMs, redoMs;
  size_t editBytes = 0, chanBytes = 0, historyBytes = 0, jsonBytes = 0;
  for (int r = 0; r < repeat; ++r) {
    double t = nowMs();
    Song copy = song;
    copyMs.push_back(nowMs() - t);
    Document doc(std::move(copy));
    size_t h0 = doc.history().bytes();
    t = nowMs();
    doc.editSong("bench edit", [r](Song& x) { x.tempo = 101.0 + r; });
    editMs.push_back(nowMs() - t);
    editBytes = doc.history().bytes() - h0;
    h0 = doc.history().bytes();
    t = nowMs();
    doc.editChannel(song.channels[0].id, "bench edit", [r](Channel& c) { c.gain = 0.5f + 0.01f * static_cast<float>(r); });
    chanMs.push_back(nowMs() - t);
    chanBytes = doc.history().bytes() - h0;
    ProgramBuilder b;
    b.setSampleRate(44100);
    t = nowMs();
    (void)b.build(doc.song());
    build1.push_back(nowMs() - t);
    t = nowMs();
    (void)b.build(doc.song());
    build2.push_back(nowMs() - t);
    t = nowMs();
    const std::string text = projectToText(doc.song());
    saveMs.push_back(nowMs() - t);
    jsonBytes = text.size();
    Song back;
    t = nowMs();
    loadProjectText(text, "", back);
    loadMs.push_back(nowMs() - t);
    Document d2(song);
    for (int k = 0; k < 100; ++k) d2.editSong("bench edit", [k](Song& x) { x.tempo = 90.0 + 0.5 * k; });
    historyBytes = d2.history().bytes();
    t = nowMs();
    for (int k = 0; k < 100; ++k) d2.undo();
    undoMs.push_back(nowMs() - t);
    t = nowMs();
    for (int k = 0; k < 100; ++k) d2.redo();
    redoMs.push_back(nowMs() - t);
  }
  row.add("song_copy_ms", median(copyMs));
  row.add("edit_song_ms", median(editMs));
  row.add("edit_song_undo_bytes", static_cast<double>(editBytes));
  row.add("edit_channel_ms", median(chanMs));
  row.add("edit_channel_undo_bytes", static_cast<double>(chanBytes));
  row.add("program_build_first_ms", median(build1));
  row.add("program_build_again_ms", median(build2));
  row.add("save_serialize_ms", median(saveMs));
  row.add("load_text_ms", median(loadMs));
  row.add("json_bytes", static_cast<double>(jsonBytes));
  row.add("undo_100_ms", median(undoMs));
  row.add("redo_100_ms", median(redoMs));
  row.add("history_100_song_edits_bytes", static_cast<double>(historyBytes));
  return row;
}

double get(const Row& r, const std::string& k) {
  for (const auto& kv : r.v)
    if (kv.first == k) return kv.second;
  return -1;
}

// A collaborative pair on `song`: the time one volume edit takes to go out (flushLocal).
Row collabFlush(const std::string& name, const Song& song, int repeat) {
  Row row;
  row.name = name + "+collab";
  Clock clock;
  Net net(7);
  Peer a, b;
  a.label = "Alex";
  b.label = "Sam";
  a.id = crypto::Identity::generate();
  b.id = crypto::Identity::generate();
  a.doc.reset(song);
  a.folder = tmpDir("perf_core_a");
  b.folder = tmpDir("perf_core_b");
  std::string err;
  double t = nowMs();
  a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
  row.add("session_create_ms", nowMs() - t);
  net.add(&a);
  t = nowMs();
  b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
  a.s->admitMember(memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  settle(net, {&a, &b}, clock);
  row.add("join_and_settle_ms", nowMs() - t);
  const bool same = songText(a) == songText(b);
  expect(same, (name + ": the collaborator receives the whole benchmark project").c_str());
  std::vector<double> flush;
  const ObjectId ch = song.channels[0].id;
  for (int k = 0; k < repeat * 4; ++k) {
    a.doc.setParam(channelParam(ch, ChannelParam::Volume), 0.3 + 0.01 * k, false);
    t = nowMs();
    a.s->flushLocal();
    flush.push_back(nowMs() - t);
    settle(net, {&a, &b}, clock);
  }
  row.add("flush_local_ms", median(flush));
  expect(songText(a) == songText(b), (name + ": the volume edits reached the collaborator").c_str());
  return row;
}

}  // namespace

int main() {
  const bool full = std::getenv("GRIDLINE_PERF_FULL") != nullptr;
  const int repeat = full ? 7 : 3;
  std::vector<Row> rows;
  Song m, l, l2;
  expect(benchsongs::make("M", m), "M builds");
  expect(benchsongs::make("L", l), "L builds");
  benchsongs::make("L", l2);
  expect(projectToText(l) == projectToText(l2), "L: the same seed gives the same project");
  std::printf("# L sizes: %zu channels, %zu clips, %zu notes, %zu mixer tracks, %zu automations, %zu checkpoints, %zu rooms, %zu scenes\n",
              l.channels.size(), l.playlist.size(), benchsongs::noteCount(l), l.mixer.size(), l.automations.size(),
              l.historyCheckpoints.size(), l.stageRooms.size(), l.live.scenes.size());
  expect(l.channels.size() == 200 && l.playlist.size() == 2060 && benchsongs::noteCount(l) == 100000 && l.mixer.size() == makeEmptySong().mixer.size() + 120 &&
             l.automations.size() == 60 && l.historyCheckpoints.size() == 20 && l.stageRooms.size() == 3 && l.live.scenes.size() == 16,
         "L: 200 channels, 2 000 + 60 clips, 100 000 notes, 120 tracks added, 60 automations, 20 checkpoints, 4 rooms, 16 scenes");
  {
    const Tick end = l.lengthTicks();
    const double minutes = static_cast<double>(end) / l.ppq / l.tempo;
    std::printf("# L arrangement: %.1f minutes\n", minutes);
    expect(minutes >= 29.0 && minutes <= 31.0, "L: a 30-minute arrangement");
  }
  // Load -> save -> load gives the same text.
  for (const Song* s : {&m, &l}) {
    const std::string t1 = projectToText(*s);
    Song back;
    std::string err;
    const bool ok = loadProjectText(t1, "", back, &err);
    expect(ok && projectToText(back) == t1, "benchmark project: load, save, load gives the same text");
  }
  Song lfl = l;  // L with a 16 MB FL origin blob (XL's, without its sample files)
  lfl.flOrigin.blobs["bench"] = std::string(size_t{16} << 20, 'x');
  rows.push_back(measure("M", m, repeat));
  rows.push_back(measure("L", l, repeat));
  rows.push_back(measure("L+origin", lfl, repeat));
  rows.push_back(collabFlush("M", m, repeat));
  if (full) rows.push_back(collabFlush("L", l, repeat));
  for (const Row& r : rows) {
    if (r.name.find("collab") != std::string::npos) continue;
    expect(get(r, "edit_song_undo_bytes") <= 1024.0 * 1024.0, (r.name + ": a whole-song edit keeps at most 1 MB of undo data").c_str());
    expect(get(r, "edit_channel_undo_bytes") <= 64.0 * 1024.0, (r.name + ": a channel edit keeps at most 64 KB of undo data").c_str());
  }
  std::string out = "{\"perf_core\": {";
  for (size_t i = 0; i < rows.size(); ++i) {
    out += (i ? ", \"" : "\"") + rows[i].name + "\": {";
    for (size_t k = 0; k < rows[i].v.size(); ++k) {
      char b[160];
      std::snprintf(b, sizeof b, "%s\"%s\": %.3f", k ? ", " : "", rows[i].v[k].first.c_str(), rows[i].v[k].second);
      out += b;
    }
    out += "}";
  }
  out += "}, \"repeat\": " + std::to_string(repeat) + "}\n";
  std::printf("%s", out.c_str());
  std::ofstream("perf_core.json") << out;
  return finish();
}
