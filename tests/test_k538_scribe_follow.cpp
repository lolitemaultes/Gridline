// Gridline - K-538 (K-482 row, K-477's known gap): the FL Studio export's report counts Scribe's "from the song" key
// among the settings that follow the song's chords or key (FL Studio has no chord lane: they are kept in the Gridline
// project only). Scribe keeps the setting in its model (K-477 H5, "fromSong"), not in a parameter, so the parameter
// count missed it:
//  1. a Scribe channel (gl.scribe) whose model takes the song's key counts once; its own key counts nothing;
//  2. an audio clip whose Scribe link's model takes the song's key counts once; a link with its own key, nothing;
//  2b. a clip in an arrangement that is not the current one counts too (the export writes every arrangement);
//  3. together with a parameter that follows the song (Plasma "Key from"): one line, the total;
//  3b. (K-570 d) the line names only the settings that really follow the song, each once, in English and translated;
//  4. the line for one setting and the line for several are whole sentences, in English and in every shipped catalogue.
#include <cstdlib>
#include <string>
#include "Check.h"
#include "core/Arrangements.h"
#include "core/Document.h"
#include "core/I18n.h"
#include "core/Json.h"
#include "core/PluginInfo.h"
#include "core/flp/FlpExport.h"
#include "engine/pitch/ScribeLink.h"
#include "engine/pitch/ScribeModel.h"
#include "packs/modulation/modulation.h"
#include "packs/plasma/plasma.h"

using namespace gl;
namespace sm = gl::pitch::scribe;
namespace lk = gl::pitch::link;

namespace {

void expect(bool ok, const std::string& name) { ::expect(ok, name.c_str()); }

int followCount(const Song& s, std::string* line = nullptr) {
  flp::ExportReport rep;
  flp::reportSongFollow(s, rep);
  int lines = 0, n = 0;
  for (const auto& w : rep.warnings)
    if (w.find("the song's chords or key") != std::string::npos) {
      ++lines;
      n = std::atoi(w.c_str());
      if (line) *line = w;
    }
  expect(lines <= 1, "never more than one line about the settings that follow the song");
  return n;
}

std::string modelText(bool fromSong) {
  sm::Model m;
  m.g.fromSong = fromSong;
  return jsonCompact(sm::toJson(m));
}

}  // namespace

int main() {
  Document doc;
  doc.reset(makeEmptySong());
  const ObjectId scribe = doc.addChannel("vocal", "gl.scribe");
  const ObjectId sampler = doc.addChannel("guitar", "gl.sampler");
  Song s = doc.song();
  expect(s.channel(scribe) && s.channel(sampler), "setup: a Scribe channel and a sampler");
  expect(followCount(s) == 0, "0: nothing follows the song");

  // 1. the Scribe channel's own model
  s.channel(scribe)->plugin.model = modelText(false);
  expect(followCount(s) == 0, "1: a Scribe on its own key counts nothing");
  s.channel(scribe)->plugin.model = modelText(true);
  std::string line;
  int n = followCount(s, &line);
  expect(n == 1 && line.find("1 setting ") != std::string::npos, "1: a Scribe on the song's key counts once (" + line + ")");

  // 2. an audio clip's Scribe link
  Clip c;
  c.id = 9001;
  c.kind = ClipKind::Audio;
  c.source = sampler;
  sm::Model own;
  c.scribe = lk::clipLinkText(lk::ClipLink{}, own);
  s.playlist.push_back(c);
  expect(followCount(s) == 1, "2: a clip's Scribe on its own key counts nothing");
  sm::Model song;
  song.g.fromSong = true;
  s.playlist.back().scribe = lk::clipLinkText(lk::ClipLink{}, song);
  n = followCount(s, &line);
  expect(n == 2 && line.find("2 settings ") != std::string::npos, "2: a clip's Scribe on the song's key counts once (" + line + ")");

  // 2b. the same clip in a parked arrangement (the other one, now current, is empty)
  Song parked = s;
  const int other = addArrangement(parked, "Other", false);
  expect(selectArrangement(parked, other) && parked.playlist.empty(), "2b: setup: the clip's arrangement is not the current one");
  n = followCount(parked, &line);
  expect(n == 2 && line.find("2 settings ") != std::string::npos,
         "2b: the clip's Scribe in an arrangement that is not current counts too (" + line + ")");

  // 3. with a parameter that follows the song
  Song s3 = s;
  s3.channels.push_back(Channel{});
  Channel& pl = s3.channels.back();
  pl.plugin = defaultPluginState("gl.plasma");
  const int k = packs::plasma::tailP(packs::plasma::T_KeyFrom);
  if (pl.plugin.params.size() <= static_cast<size_t>(k)) pl.plugin.params.resize(static_cast<size_t>(k) + 1, 0.0f);
  pl.plugin.params[static_cast<size_t>(k)] = 1;
  n = followCount(s3, &line);
  expect(n == 3 && line.find("3 settings ") != std::string::npos, "3: with Plasma's Key from, one line: 3 settings (" + line + ")");

  // 3b. (K-570 d) only the names that apply: a Scribe alone does not list Key from, Notes from and Lane chord
  auto names = [](const std::string& l, bool key, bool notes, bool chord, bool scribeKey) {
    return (l.find("Key from") != std::string::npos) == key && (l.find("Notes from") != std::string::npos) == notes &&
           (l.find("Lane chord") != std::string::npos) == chord && (l.find("Scribe's key from the song") != std::string::npos) == scribeKey;
  };
  expect(names(line, true, false, false, true), "3b: Plasma's Key from and Scribe: those two names (" + line + ")");
  followCount(s, &line);
  expect(names(line, false, false, false, true) && line.find("Scribe's key") == line.rfind("Scribe's key"),
         "3b: two Scribes on the song's key: Scribe's name once, no other (" + line + ")");
  {
    Document d2;
    d2.reset(makeEmptySong());
    const ObjectId ch = d2.addChannel("arp", "gl.sampler");
    d2.addNoteFx(ch, "gl.arp");
    d2.addNoteFx(ch, "gl.chord");
    Song s4 = d2.song();
    for (PluginState& fx : s4.channel(ch)->noteFx) {
      const bool arp = fx.type == "gl.arp";
      fx.params[arp ? static_cast<size_t>(packs::modulation::ArNotesFrom) : static_cast<size_t>(packs::modulation::ChType)] = arp ? 1.0f : static_cast<float>(packs::modulation::kChLaneChord);
    }
    followCount(s4, &line);
    expect(names(line, false, true, true, false), "3b: an arpeggio and a lane chord: those two names (" + line + ")");
  }

  // 4. both forms are whole sentences, in English and in every shipped catalogue. The line's number is put back as %d:
  // that is the text the interface looks up.
  std::string forms[2];
  Song one = s;
  one.playlist.clear();
  expect(followCount(one, &forms[0]) == 1 && followCount(s, &forms[1]) == 2, "4: setup: a line for one setting and one for two");
  expect(forms[0].find("so it is kept in") != std::string::npos, "4: one setting: \"it is kept\" (" + forms[0] + ")");
  expect(forms[1].find("so they are kept in") != std::string::npos, "4: two settings: \"they are kept\" (" + forms[1] + ")");
  for (std::string& f : forms) {
    expect(!f.empty() && f.back() == '.', "4: the line ends as a sentence does (" + f + ")");
    if (!f.empty()) f.replace(0, 1, "%d");
    const size_t open = f.find('('), close = f.find(')');
    if (open != std::string::npos && close != std::string::npos) f.replace(open + 1, close - open - 1, "%s");  // (3b: the names)
  }
  for (const char* code : {"de", "es", "fr", "ja", "pt_BR"}) {
    std::string err;
    expect(i18n::setLanguage(code, K538_I18N_DIR, &err), std::string("4: ") + code + " loads " + err);
    std::string shown[2];
    for (int i = 0; i < 2; ++i) {
      shown[i] = i18n::tr(forms[i].c_str());
      const std::string& t = shown[i];
      const bool stop = !t.empty() && (t.back() == '.' || (t.size() >= 3 && t.compare(t.size() - 3, 3, "\xE3\x80\x82") == 0));
      expect(t != forms[i] && stop && t.find("%d") != std::string::npos && t.find("%s") != std::string::npos,
             std::string("4: ") + code + (i ? ", several settings" : ", one setting") + ": a whole translated sentence with the number (" + t + ")");
    }
    const std::string scribeName = i18n::tr("Scribe's key from the song");
    expect(scribeName != "Scribe's key from the song", std::string("4: ") + code + ": Scribe's name is translated (" + scribeName + ")");
    if (std::string(code) != "ja") expect(shown[0] != shown[1], std::string("4: ") + code + " words one setting and several apart");
  }
  i18n::setLanguage("en", K538_I18N_DIR);
  return finish();
}
