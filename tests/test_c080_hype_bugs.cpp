// Gridline - c080-hype-bugs: fixes found taking the 0.7.9 release shots.
//   1. the ruler's marker chips (markerchips::layout): two markers at the same place sit side by side, never
//      on top of each other; a name with no room before the next place is cut, a chip with no room left out;
//   2. the song's key from its key marker (a section marker at the same place does not hide it), with the
//      flat spelling the key box and the piano roll use (Db major, not C#);
//   3. the audio load meter gives no reading until a whole window of blocks is measured.
#include <cmath>
#include <vector>
#include "Check.h"
#include "core/Harmony.h"
#include "core/MarkerChips.h"
#include "core/Project.h"
#include "core/SongTools.h"
#include "engine/AudioEngine.h"

using namespace gl;
namespace mc = gl::markerchips;

namespace {

bool overlaps(const mc::Chip& a, const mc::Chip& b) { return a.shown && b.shown && a.x0 < b.x1 && b.x0 < a.x1; }

void testChips() {
  {  // a key marker and a section marker on bar 1: side by side, the section first
    std::vector<mc::Item> it(2);
    it[0] = {100, 70, 1, 0};  // "Db major" (key)
    it[1] = {100, 60, 0, 0};  // "Chorus" (section)
    it.push_back({400, 50, 0, 0});
    const auto c = mc::layout(it, 22, 2, 1e9f);
    expect(c[0].shown && c[1].shown && c[2].shown, "chips: all three shown");
    expect(!overlaps(c[0], c[1]) && !overlaps(c[1], c[2]) && !overlaps(c[0], c[2]), "chips: same place, no overlap");
    expect(c[1].x0 == 100 && c[0].x0 >= c[1].x1, "chips: the section first at the marker, the key after it");
    expect(!c[0].cut && !c[1].cut, "chips: room enough, nothing cut");
    expect(c[0].group == c[1].group && c[0].groupSize == 2 && c[2].groupSize == 1, "chips: groups by place");
  }
  {  // crowded: the next place close by cuts the second chip; a third has no room
    std::vector<mc::Item> it = {{0, 60, 0, 0}, {0, 70, 1, 0}, {0, 40, 2, 0}, {100, 50, 0, 0}};
    const auto c = mc::layout(it, 22, 2, 1e9f);
    expect(c[0].shown && !c[0].cut, "crowded: the first keeps its width");
    expect(c[1].shown && c[1].cut && c[1].x1 <= 98, "crowded: the second is cut before the next place");
    expect(!c[2].shown, "crowded: no room for the third");
    for (size_t i = 0; i < c.size(); ++i)
      for (size_t j = i + 1; j < c.size(); ++j) expect(!overlaps(c[i], c[j]), "crowded: no two chips overlap");
  }
  {  // one marker right before another: cut, never into the next one (at least minW)
    std::vector<mc::Item> it = {{0, 120, 0, 0}, {40, 50, 0, 0}};
    const auto c = mc::layout(it, 22, 2, 1e9f);
    expect(c[0].cut && c[0].x1 == 38 && !overlaps(c[0], c[1]), "near: cut at the next marker");
  }
  {  // bands (Smooth): the last chip of a place reaches toward the next marker, not past it
    std::vector<mc::Item> it = {{0, 60, 0, 300}, {0, 50, 1, 300}, {300, 40, 0, 500}};
    const auto c = mc::layout(it, 22, 2, 1e9f);
    expect(c[0].x1 == 60 && c[1].x0 == 62 && c[1].x1 == 298, "bands: the second chip of the place carries the band");
    expect(c[2].x1 == 500, "bands: the last place reaches its end");
  }
  {  // order of the input does not change the layout
    std::vector<mc::Item> a = {{10, 30, 0, 0}, {10, 30, 1, 0}}, b = {{10, 30, 1, 0}, {10, 30, 0, 0}};
    const auto ca = mc::layout(a, 22, 2, 1e9f), cb = mc::layout(b, 22, 2, 1e9f);
    expect(ca[0].x0 == cb[1].x0 && ca[1].x0 == cb[0].x0, "chips: input order does not matter");
  }
  expect(mc::layout({}, 22, 2, 1e9f).empty(), "chips: no markers, no chips");
}

void testKey() {
  Song s;
  Marker key;
  key.name = "Db major";
  key.pos = 0;
  key.keyRoot = 1;
  key.keyScale = 1;
  Marker sec;
  sec.name = "Chorus";
  sec.pos = 0;
  s.markers = {key, sec};
  const ops::KeyAt k = ops::keyAt(s, 0);
  expect(k.found() && k.root == 1 && k.scale == 1, "key: the key marker at bar 1, a section marker beside it");
  const ops::KeyAt k2 = ops::keyAt(s, 100000);
  expect(k2.found() && k2.root == 1 && k2.scale == 1, "key: in effect later in the song");
  s.markers = {sec, key};  // the section first in the list: the same key
  expect(ops::keyAt(s, 0).root == 1 && ops::keyAt(s, 0).found(), "key: marker order does not matter");
  expect(harmony::keyUsesFlats(1, 1), "key: Db major is written with flats");
  expect(!harmony::keyUsesFlats(7, 1), "key: G major is written with sharps");
  // A chord read before the key marker does not decide the key: the key marker does.
  Song idSrc;
  harmony::typeChords(s.harmony, idSrc, 0, 1920, "C# F#");
  expect(ops::keyAt(s, 0).root == 1 && ops::keyAt(s, 0).scale == 1, "key: chords do not change the key");
  HarmonyKey hk;
  hk.root = 1;
  hk.scale = 1;
  expect(harmony::keyName(hk, true).rfind("Db", 0) == 0, "key: named Db with flats");
}

void testCpu() {
  CpuMeter m;
  expect(!m.seeded(), "cpu: no reading before a window");
  m.add(0.001, 0.05);
  expect(!m.seeded(), "cpu: half a window is no reading yet");
  m.add(0.001, 0.05);
  expect(m.seeded() && std::fabs(m.load() - 0.02f) < 0.001f, "cpu: a whole window reads its load");
  AudioEngine eng(44100);
  expect(eng.cpuLoad() < 0.0f, "cpu: an engine that ran no block has no reading (a dash, not 0 or 100)");
  std::vector<float> L(512), R(512);
  for (int i = 0; i < 40; ++i) eng.process(L.data(), R.data(), 512);
  expect(eng.cpuLoad() >= 0.0f && eng.cpuLoad() < 1.0f, "cpu: after real blocks, a reading");
}

}  // namespace

int main() {
  testChips();
  testKey();
  testCpu();
  return finish();
}
