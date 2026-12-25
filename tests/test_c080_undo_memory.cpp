// Gridline: c080 undo memory (K-471 slice P1). A whole-song edit (Document::editSong) keeps only the
// song members it changed; every member that grows with the project is shared, not copied, per step.
// Checks:
//  * on a big song shaped like an FL import (megabytes of FL origin data, a long receipt, workspaces,
//    chat), each small whole-song edit (the tempo) costs under 1 MB of heap, measured by counting every
//    allocation of this program;
//  * an edit of each of those members is undone and redone exactly;
//  * 500 seeded edits of every kind, then undo all and redo all, pass through the same song states
//    (compared with operator==, the project text and the members operator== does not compare).
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <random>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/Song.h"
#include "core/Undo.h"

// ---- live heap bytes: every allocation of this program counted ----
namespace {
std::atomic<std::size_t> gLive{0};
constexpr std::size_t kHead = 16;  // keeps the default new alignment
}  // namespace
void* operator new(std::size_t n) {
  unsigned char* p = static_cast<unsigned char*>(std::malloc(n + kHead));
  if (!p) throw std::bad_alloc();
  *reinterpret_cast<std::size_t*>(p) = n;
  gLive += n;
  return p + kHead;
}
void operator delete(void* q) noexcept {
  if (!q) return;
  unsigned char* p = static_cast<unsigned char*>(q) - kHead;
  gLive -= *reinterpret_cast<std::size_t*>(p);
  std::free(p);
}
void operator delete(void* q, std::size_t) noexcept { operator delete(q); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)
// The nothrow forms too: a sanitizer's own nothrow new (std::get_temporary_buffer) must not reach the
// counting delete above (it would read a header that is not there).

using namespace gl;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

// A song shaped like a big FL import: about 20 MB of FL origin data and a few more large members.
Song bigSong() {
  Song s = makeEmptySong();
  for (int i = 0; i < 40; ++i) {
    Channel c;
    c.id = s.allocateId();
    c.name = "Ch " + std::to_string(i);
    c.plugin = defaultPluginState("gl.synth");
    c.mixerTrack = s.masterId();
    s.channels.push_back(c);
  }
  for (int i = 0; i < 200; ++i) s.flOrigin.blobs["ch/" + std::to_string(i)] = std::string(100 * 1024, static_cast<char>('a' + i % 26));
  s.trackReceipt.assign(512 * 1024, 'r');
  for (int i = 0; i < 4; ++i) s.workspaceCopy["layout" + std::to_string(i)] = std::string(128 * 1024, 'w');
  for (int i = 0; i < 2000; ++i) {
    ChatMessage m;
    m.id = "m" + std::to_string(i);
    m.hlc = static_cast<uint64_t>(i);
    m.text = std::string(100, 'c');
    s.collabChat.push_back(m);
  }
  for (int i = 0; i < 8; ++i) {
    SongLfo l;
    l.id = s.allocateId();
    l.name = "LFO " + std::to_string(i);
    s.lfos.push_back(l);
  }
  return s;
}

void testMemoryPerStep() {
  Document d(bigSong());
  d.setMaxUndoLevels(UndoStack::kMaxLevels);
  d.setMaxUndoBytes(size_t{1} << 40);
  const int kSteps = 20;
  const std::size_t before = gLive.load();
  for (int i = 0; i < kSteps; ++i) d.editSong("tempo", [i](Song& s) { s.tempo = 100.0 + i; });
  const std::size_t now = gLive.load(), grown = now > before ? now - before : 0;
  const double perStep = static_cast<double>(grown) / kSteps;
  std::printf("# undo memory per small whole-song edit on a big song: %.0f bytes (%.3f MB), %d steps, song FL data %.1f MB\n", perStep,
              perStep / (1024.0 * 1024.0), kSteps, 200 * 100 * 1024 / (1024.0 * 1024.0));
  check(perStep < 1024.0 * 1024.0, "a small edit of a big song costs under 1 MB per undo step");
  check(d.song().tempo == 100.0 + kSteps - 1, "the edits are in the song");
  for (int i = 0; i < kSteps; ++i) d.undo();
  check(d.song().tempo == bigSong().tempo, "undo gives the tempo back");
}

// Each large member on its own: changed by an edit, undone and redone exactly.
void testEachMember() {
  Document d(bigSong());
  const Song start = d.song();
  struct Case {
    const char* name;
    void (*edit)(Song&);
  };
  const Case cases[] = {
      {"flOrigin", [](Song& s) { s.flOrigin.blobs["ch/3"] = "changed"; }},
      {"lfos", [](Song& s) { s.lfos[2].name = "Wobble"; }},
      {"rackAutoLanes", [](Song& s) { s.rackAutoLanes.push_back(SongAutoLane{s.masterId(), 3, "Lane", 0x123456}); }},
      {"keptSends", [](Song& s) { s.keptSends.push_back(KeptSend{s.mixer[1].id, s.masterId(), 0.5f, true, 1}); }},
      {"trackReceipt", [](Song& s) { s.trackReceipt = "{}"; }},
      {"flExportGridline", [](Song& s) { s.flExportGridline = "suite"; }},
      {"ara", [](Song& s) {
         AraDoc a;
         a.type = "vst3:abc";
         a.archive = "ara1:AAAA";
         s.ara.push_back(a);
       }},
  };
  for (const auto& c : cases) {
    const Song before = d.song();
    d.editSong(c.name, c.edit);
    Song want = before;
    c.edit(want);
    check(d.song() == want && !(d.song() == before), std::string("an edit of ") + c.name + " is made");
    d.undo();
    check(d.song() == before && projectToText(d.song()) == projectToText(before), std::string("undo of ") + c.name + " is exact");
    d.redo();
    check(d.song() == want && projectToText(d.song()) == projectToText(want), std::string("redo of ") + c.name + " is exact");
  }
  // Members operator== does not compare ride along with an edit that changes something else.
  const Song before = d.song();
  d.editSong("view", [](Song& s) {
    s.tempo = 133.0;
    s.pluginWindows.push_back({s.channels[0].id, -1});
    s.portLinks.push_back({"In 1", "Tone:out_1"});
    s.workspaceCopy["studio"] = "{}";
    s.collabChat.pop_back();
  });
  const Song after = d.song();
  d.undo();
  check(d.song().pluginWindows == before.pluginWindows && d.song().portLinks == before.portLinks &&
            d.song().workspaceCopy == before.workspaceCopy && d.song().collabChat == before.collabChat && d.song().tempo == before.tempo,
        "undo restores the uncompared members the edit changed");
  d.redo();
  check(d.song().pluginWindows == after.pluginWindows && d.song().portLinks == after.portLinks &&
            d.song().workspaceCopy == after.workspaceCopy && d.song().collabChat == after.collabChat && d.song().tempo == 133.0,
        "redo puts them back");
  (void)start;
}

bool sameState(const Song& a, const Song& b) {
  return a == b && a.pluginWindows == b.pluginWindows && a.portLinks == b.portLinks && a.workspaceCopy == b.workspaceCopy &&
         a.collabChat == b.collabChat && projectToText(a) == projectToText(b);
}

void testSeededEdits() {
  Song base = makeEmptySong();
  for (int i = 0; i < 6; ++i) {
    Channel c;
    c.id = base.allocateId();
    c.name = "Ch " + std::to_string(i);
    c.plugin = defaultPluginState("gl.synth");
    c.mixerTrack = base.masterId();
    base.channels.push_back(c);
  }
  Document d(base);
  d.setMaxUndoLevels(UndoStack::kMaxLevels);
  d.setMaxUndoBytes(size_t{1} << 40);
  std::mt19937 rng(20261202u);
  auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
  std::vector<Song> states{d.song()};
  const int kEdits = 500;
  for (int i = 0; i < kEdits; ++i) {
    const int what = pick(14), v = pick(1000);
    const size_t pos = d.history().position();
    switch (what) {
      case 0: d.editSong("tempo", [v](Song& s) { s.tempo = 60.0 + v * 0.1; }); break;
      case 1: d.editSong("fl data", [v](Song& s) { s.flOrigin.blobs["k" + std::to_string(v % 7)] = std::string(static_cast<size_t>(v), 'f'); }); break;
      case 2: d.editSong("fl data off", [v](Song& s) { s.flOrigin.blobs.erase("k" + std::to_string(v % 7)); s.swing = v / 1000.0f; }); break;
      case 3: d.editSong("lfo", [&d, v](Song& s) {
          SongLfo l;
          l.id = s.allocateId();
          l.name = "L" + std::to_string(v);
          if (s.lfos.size() < 6) s.lfos.push_back(l);
          else s.lfos.erase(s.lfos.begin());
          (void)d;
        });
        break;
      case 4: d.editSong("receipt", [v](Song& s) { s.trackReceipt = v % 3 ? "{\"v\":" + std::to_string(v) + "}" : ""; }); break;
      case 5: d.editSong("export", [v](Song& s) { s.flExportGridline = v % 2 ? "suite" : "render"; }); break;
      case 6: d.editSong("lanes", [v](Song& s) {
          if (v % 2 && !s.rackAutoLanes.empty()) s.rackAutoLanes.pop_back();
          else s.rackAutoLanes.push_back(SongAutoLane{s.masterId(), static_cast<uint32_t>(v), "Lane", 0x445566});
        });
        break;
      case 7: d.editSong("sends", [v](Song& s) {
          if (v % 2 && !s.keptSends.empty()) s.keptSends.pop_back();
          else s.keptSends.push_back(KeptSend{s.mixer[1].id, s.masterId(), v / 1000.0f, v % 3 == 0, v % 4});
        });
        break;
      case 8: d.editSong("ara", [v](Song& s) {
          if (v % 2 && !s.ara.empty()) s.ara.pop_back();
          else {
            AraDoc a;
            a.type = "clap:x" + std::to_string(v);
            a.archive = "ara1:" + std::to_string(v);
            s.ara.push_back(a);
          }
        });
        break;
      case 9: d.editSong("view and more", [v](Song& s) {
          s.masterPitch = static_cast<float>(v % 25) - 12.0f;
          s.pluginWindows.push_back({s.channels[static_cast<size_t>(v) % s.channels.size()].id, -1});
          s.portLinks.push_back({"In " + std::to_string(v), "x:out"});
          s.workspaceCopy["w" + std::to_string(v % 3)] = std::to_string(v);
          ChatMessage m;
          m.id = "c" + std::to_string(v);
          m.text = "hello";
          s.collabChat.push_back(m);
        });
        break;
      case 10: d.editSong("channel name", [v](Song& s) { s.channels[static_cast<size_t>(v) % s.channels.size()].name = "N" + std::to_string(v); }); break;
      case 11: d.editSong("info", [v](Song& s) { s.info.comments = std::string(static_cast<size_t>(v % 50), 'i'); }); break;
      case 12: d.editChannel(d.song().channels[static_cast<size_t>(v) % d.song().channels.size()].id, "rename",
                             [v](Channel& c) { c.name = "R" + std::to_string(v); });
        break;
      default: d.editSong("mixed", [v](Song& s) {
          s.tempo = 90.0 + v % 50;
          s.flOrigin.blobs["mix"] = std::to_string(v);
          s.trackReceipt = std::to_string(v);
          s.lfos.clear();
        });
        break;
    }
    if (d.history().position() != pos) states.push_back(d.song());
  }
  const size_t n = states.size() - 1;
  check(n > 400 && d.history().position() == n, "the seeded edits are recorded: " + std::to_string(n));
  bool ok = true;
  for (size_t i = n; i > 0 && ok; --i) {
    ok = d.undo() && sameState(d.song(), states[i - 1]);
    if (!ok) std::printf("# undo differs at step %zu\n", i);
  }
  check(ok && !d.undo(), "undo of every edit passes through the same states");
  for (size_t i = 1; i <= n && ok; ++i) {
    ok = d.redo() && sameState(d.song(), states[i]);
    if (!ok) std::printf("# redo differs at step %zu\n", i);
  }
  check(ok && !d.redo(), "redo of every edit passes through the same states");
}

}  // namespace

int main() {
  testMemoryPerStep();
  testEachMember();
  testSeededEdits();
  return finish();
}
