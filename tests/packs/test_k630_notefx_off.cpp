// Gridline — K-630: note effects can be switched off and copied.
//  1. a switched-off effect plays nothing: the song sounds to the bit like one without it, and switched on
//     again like it did before; a chain with every effect on is saved without a trace of the switch;
//  2. the switch survives save and load, follows its effect when one is added, removed, moved or copied, and
//     each switch is one undo step; an effect type this version does not know is left out and the switches stay
//     with their effects;
//  3. no note hangs: switching off or on, adding or removing while a key is held, on the channel itself and on
//     the channel a Colour Router plays;
//  4. baking writes and removes the effects that play; a switched-off one stays, switched off;
//  5. a DAWproject file carries the switch both ways.
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/DawProject.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/NoteFx.h"
#include "engine/NoteFxBurn.h"
#include "packs/modulation/modulation.h"

using namespace gl;
namespace mod = gl::packs::modulation;

namespace {
struct Rig {
  ProgramBuilder builder;
  std::unique_ptr<AudioEngine> eng = std::make_unique<AudioEngine>(44100.0);
  std::vector<float> L, R;
  explicit Rig(const Song& s, bool play) {
    eng->setProgram(builder.build(s));
    eng->setMode(PlayMode::Pattern);
    if (!s.patterns.empty()) eng->setPattern(s.patterns[0].id);
    if (play) eng->play();
  }
  void update(const Song& s) { eng->setProgram(builder.build(s)); }
  void run(int frames, int block = 256) {
    const size_t at = L.size();
    L.resize(at + static_cast<size_t>(frames)), R.resize(at + static_cast<size_t>(frames));
    for (int pos = 0; pos < frames; pos += block)
      eng->process(L.data() + at + static_cast<size_t>(pos), R.data() + at + static_cast<size_t>(pos), std::min(block, frames - pos));
  }
  float tail(size_t n) const {
    float m = 0;
    for (size_t i = L.size() - std::min(n, L.size()); i < L.size(); ++i) m = std::max({m, std::fabs(L[i]), std::fabs(R[i])});
    return m;
  }
};

Document base(ObjectId& pat, ObjectId& ch) {
  Document d(makeEmptySong());
  pat = d.song().patterns[0].id;
  ch = d.addChannel("lead", "gl.synth");
  d.addNote(pat, ch, {0, 96, 60, 100});
  d.addNote(pat, ch, {96, 192, 64, 90});
  return d;
}
std::vector<float> render(const Song& s) {
  Rig r(s, true);
  r.run(88200);
  std::vector<float> out = r.L;
  out.insert(out.end(), r.R.begin(), r.R.end());
  return out;
}
Song through(const Song& s) {
  Song back;
  std::string err;
  if (!songFromJson(songToJson(s), back, &err)) return Song{};
  return back;
}
std::string text(const Song& s) { return jsonStringify(songToJson(s), 0); }
std::string chain(const Song& s, ObjectId ch) {  // "arp chord- velscale": '-' = switched off
  std::string t;
  const Channel* c = s.channel(ch);
  for (size_t k = 0; c && k < c->noteFx.size(); ++k) t += (t.empty() ? "" : " ") + c->noteFx[k].type.substr(3) + (c->noteFxOn(k) ? "" : "-");
  return t;
}
}  // namespace

int main() {
  ObjectId pat = kNoId, ch = kNoId;
  {  // 1
    Document d = base(pat, ch);
    const std::vector<float> plain = render(d.song());
    expect(*std::max_element(plain.begin(), plain.end()) > 0.01f, "the song sounds");
    d.addNoteFx(ch, "gl.arp");
    const std::vector<float> arp = render(d.song());
    expect(arp != plain, "the arpeggiator changes it");
    const std::string saved = text(d.song());
    expect(saved.find("\"off\"") == std::string::npos, "a chain with every effect on saves nothing new");
    expect(d.setNoteFxOn(ch, 0, false), "switch off");
    expect(render(d.song()) == plain, "switched off: to the bit as without it");
    expect(d.setNoteFxOn(ch, 0, true) && text(d.song()) == saved, "switched on again: the same song file");
    expect(render(d.song()) == arp, "and the same sound");
    d.addNoteFx(ch, "gl.chord");
    d.setNoteFxOn(ch, 1, false);
    expect(render(d.song()) == arp, "a switched-off effect behind a playing one is passed by");
  }
  {  // 2
    Document d = base(pat, ch);
    d.addNoteFx(ch, "gl.arp"), d.addNoteFx(ch, "gl.chord"), d.addNoteFx(ch, "gl.velscale");
    d.setNoteFxOn(ch, 1, false);
    expect(chain(d.song(), ch) == "arp chord- velscale", "the middle one is off");
    expect(chain(through(d.song()), ch) == "arp chord- velscale", "saved and loaded");
    d.undo();
    expect(chain(d.song(), ch) == "arp chord velscale", "one undo step");
    d.redo();
    d.addNoteFx(ch, "gl.keymap", 0);
    expect(chain(d.song(), ch) == "keymap arp chord- velscale", "one added in front: the switch goes with its effect");
    d.moveNoteFx(ch, 2, 0);
    expect(chain(d.song(), ch) == "chord- keymap arp velscale", "moved to the front");
    d.moveNoteFx(ch, 0, 3);
    expect(chain(d.song(), ch) == "keymap arp velscale chord-", "moved to the end");
    d.moveNoteFx(ch, 0, 1);
    expect(chain(d.song(), ch) == "arp keymap velscale chord-", "another one moved: it stays");
    d.setParam(noteFxParam(ch, 3, 0), 2.0);
    const float v = d.song().channel(ch)->noteFx[3].params[0];
    expect(d.copyNoteFx(ch, 3), "copy");
    expect(chain(d.song(), ch) == "arp keymap velscale chord- chord-" && d.song().channel(ch)->noteFx[4].params[0] == v, "the copy has the settings and the switch");
    d.undo();
    expect(chain(d.song(), ch) == "arp keymap velscale chord-", "one undo step for the copy");
    d.copyNoteFx(ch, 3, 0);
    expect(chain(d.song(), ch) == "chord- arp keymap velscale chord-", "a copy at a chosen place");
    d.removeNoteFx(ch, 0);
    d.removeNoteFx(ch, 1);
    expect(chain(d.song(), ch) == "arp velscale chord-", "removed in front: it stays with its effect");
    d.removeNoteFx(ch, 2);
    expect(chain(d.song(), ch) == "arp velscale" && d.song().channel(ch)->noteFxOff == 0, "removed: no switch left behind");
    while (d.song().channel(ch)->noteFx.size() < static_cast<size_t>(kMaxNoteFx)) d.addNoteFx(ch, "gl.arp");
    expect(!d.copyNoteFx(ch, 0), "no copy when the chain is full");
    // An effect type a file from a newer version may hold.
    Document e = base(pat, ch);
    e.addNoteFx(ch, "gl.arp"), e.addNoteFx(ch, "gl.chord");
    e.setNoteFxOn(ch, 1, false);
    std::string j = text(e.song());
    const size_t at = j.find("gl.arp");
    expect(at != std::string::npos, "the file names the arpeggiator");
    if (at != std::string::npos) j.replace(at, 6, "gl.xyz");
    Json doc;
    Song back;
    std::string err;
    expect(jsonParse(j, doc) && songFromJson(doc, back, &err) && chain(back, ch) == "chord-", "an unknown type is left out: the switch stays with its effect");
  }
  {  // 3
    Document d = base(pat, ch);
    auto held = [&](const char* what, bool fxFirst, const std::function<void(Document&)>& change) {
      Document e(d.song());
      if (fxFirst) e.addNoteFx(ch, "gl.chord");
      Rig r(e.song(), false);
      r.eng->noteOn(ch, 60, 0.9f);
      r.run(8192);
      const float before = r.tail(4096);
      change(e);
      r.update(e.song());
      r.run(4096);
      r.eng->noteOff(ch, 60);
      r.run(132300);
      expect(before > 0.001f && r.tail(4410) < 1e-4f, what);
    };
    held("a held key: the first effect added, no note hangs", false, [&](Document& e) { e.addNoteFx(ch, "gl.arp"); });
    held("a held key: the only effect switched off, no note hangs", true, [&](Document& e) { e.setNoteFxOn(ch, 0, false); });
    held("a held key: the only effect removed, no note hangs", true, [&](Document& e) { e.removeNoteFx(ch, 0); });
    held("a held key: one of two switched off, no note hangs", true, [&](Document& e) { e.addNoteFx(ch, "gl.velscale"), e.setNoteFxOn(ch, 0, false); });
    {
      Document e(d.song());
      e.addNoteFx(ch, "gl.arp");
      e.setNoteFxOn(ch, 0, false);
      Rig r(e.song(), false);
      r.eng->noteOn(ch, 60, 0.9f);
      r.run(8192);
      e.setNoteFxOn(ch, 0, true);
      r.update(e.song());
      r.run(4096);
      r.eng->noteOff(ch, 60);
      r.run(132300);
      expect(r.tail(4410) < 1e-4f, "a held key: the only effect switched on, no note hangs");
      r.eng->noteOn(ch, 60, 0.9f);
      r.run(8192);
      expect(r.tail(8192) > 0.001f, "and the next key plays through it");
    }
    for (int way = 0; way < 2; ++way) {  // a Colour Router's note on another channel
      Document e = base(pat, ch);
      const ObjectId other = e.addChannel("other", "gl.synth");
      e.addNoteFx(ch, "gl.colormap");
      PluginState st = e.song().channel(ch)->noteFx[0];
      for (int g = 0; g < 16; ++g) st.params[static_cast<size_t>(mod::CmMap + g)] = 1;
      st.data = makeNoteFxData({other}, "");
      e.setNoteFxState(ch, 0, st, "route");
      Rig r(e.song(), false);
      r.eng->noteOn(ch, 60, 0.9f);
      r.run(8192);
      const float before = r.tail(4096);
      if (way == 0) e.setNoteFxOn(ch, 0, false);
      else e.removeNoteFx(ch, 0);
      r.update(e.song());
      r.run(4096);
      r.eng->noteOff(ch, 60);
      r.run(132300);
      expect(before > 0.001f && r.tail(4410) < 1e-4f, way == 0 ? "a routed note ends when the router is switched off" : "a routed note ends when the router is removed");
    }
  }
  {  // 4
    Document d = base(pat, ch);
    d.addNoteFx(ch, "gl.chord"), d.addNoteFx(ch, "gl.arp");
    d.setNoteFxOn(ch, 0, false);
    Document only = base(pat, ch);
    only.addNoteFx(ch, "gl.arp");
    expect(burnNoteFxToPattern(d, pat, ch) && burnNoteFxToPattern(only, pat, ch), "bake");
    expect(d.song().patterns[0].notes.at(ch) == only.song().patterns[0].notes.at(ch), "baked: what plays (the arpeggiator alone)");
    expect(chain(d.song(), ch) == "chord-", "the switched-off chord stays, switched off");
    expect(!burnNoteFxToPattern(d, pat, ch), "nothing left to bake");
  }
  {  // 5
    Document d = base(pat, ch);
    d.addNoteFx(ch, "gl.arp"), d.addNoteFx(ch, "gl.chord");
    d.setNoteFxOn(ch, 0, false);
    const dawproject::Parts parts = dawproject::toParts(d.song());
    dawproject::Source src;
    src.readBlob = [&](const std::string& name, std::string& bytes) {
      for (const auto& b : parts.blobs)
        if (b.first == name) return bytes = b.second, true;
      return false;
    };
    src.audioPath = [](const std::string&) { return std::string(); };
    Song back;
    expect(dawproject::fromParts(parts.project, &parts.metadata, src, back), "a DAWproject file opens again");
    bool found = false;
    for (const Channel& c : back.channels) found = found || chain(back, c.id) == "arp- chord";
    expect(found, "and the switched-off effect is still off");
  }
  return finish();
}
