// Gridline - K-771: a field's name is written like a text, with its quote marks, backslashes and control characters
// escaped. The browser's index keeps its files under their paths: one file called  12" kick.wav  made the whole index
// unreadable at the next start, and every star and tag with it. A project keeps what Track Receipt knows about a file under
// the file's path too: such a project could not be opened again.
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "../fixtures/TestSong.h"
#include "core/BrowserIndex.h"
#include "core/Json.h"
#include "core/Project.h"
#include "core/TrackReceipt.h"
#include "core/WavWriter.h"

using namespace gl;
namespace fs = std::filesystem;

int main() {
  gl::test::hermeticTestEnv("k771_json_names");
  // 1. Any name comes back as it was, from both writers.
  const std::vector<std::string> names = {"plain", "12\" kick.wav", "C:\\users\\new\\table.wav", "ends with \\", "two\nlines", "tab\there", std::string("bell\x07"), "caf\xC3\xA9 \xE2\x99\xAF", "\"", ""};
  Json all = Json::makeObject();
  for (const auto& n : names) {
    Json one = Json::makeObject();
    one.object[n] = Json::makeString(n);
    all.object[n] = one;
    for (int indent : {0, 1, 2}) {
      Json back;
      const bool ok = jsonParse(jsonStringify(one, indent), back) && back.object.size() == 1 && back.object.begin()->first == n && back.object.begin()->second.str == n;
      expect(ok, ("name kept, indent " + std::to_string(indent) + ": " + jsonCompact(Json::makeString(n))).c_str());
    }
  }
  Json back;
  expect(jsonParse(jsonStringify(all, 1), back) && jsonCompact(back) == jsonCompact(all), "all of them in one object");
  // 2. A name without such characters is written as before, to the byte.
  Json o = Json::makeObject();
  o.object["/lib/Caf\xC3\xA9 'n' co/kick #1 (100%).wav"] = Json::makeNumber(1);
  expect(jsonStringify(o, 1) == "{\n \"/lib/Caf\xC3\xA9 'n' co/kick #1 (100%).wav\": 1\n}\n", "an ordinary name: the same bytes");

  // 3. A project whose Track Receipt has something for a file with such a path (Windows: a folder after a backslash that
  // begins with u reads as a character code), or for a song with such a name: opens again, with every entry.
  for (const std::string path : {"/lib/plain.wav", "/lib/12\" kick.wav", "C:\\Users\\me\\kick.wav", "D:\\music\\unreleased\\new\\take.wav"}) {
    Song song = makeTestSong();
    receipt::Saved r;
    r.files[path].ticked = 1;
    r.files[path].song = "the \"one\"";
    r.songs["the \"one\""].artist = "somebody";
    song.trackReceipt = receipt::savedToJson(r);
    const std::string file = (fs::temp_directory_path() / "k771.gridline").string();
    std::string err;
    Song again;
    expect(saveProject(file, song, &err), "project saved");
    const bool opened = loadProject(file, again, &err);
    expect(opened, ("project opens again: " + path + " " + err).c_str());
    expect(opened && again.trackReceipt == song.trackReceipt, "with everything its Track Receipt had");
  }

#if !defined(_WIN32)  // (Windows allows neither character in a file's name)
  // 4. The index of a library with such files: read again, every star and tag there.
  const fs::path dir = fs::temp_directory_path() / "k771", lib = dir / "lib";
  fs::create_directories(lib);
  AudioBuffer b(1, 4410);
  for (size_t i = 0; i < 4410; ++i) b.at(0, i) = static_cast<float>(i % 50) / 50.0f;
  std::vector<std::string> files;
  for (const char* n : {"plain.wav", "12\" kick.wav", "back\\slash.wav"}) {
    files.push_back((lib / n).string());
    writeWav(files.back(), b, 44100, 16);
  }
  const std::string cache = (dir / "browser-index.json").string();
  {
    browse::Index ix;
    ix.setCacheFile(cache);
    ix.setRoots({{lib.string(), true}});
    ix.start();
    ix.waitIdle();
    for (const auto& f : files) ix.setTags(f, {"starred"});
    expect(ix.save(), "index saved");
  }
  browse::Index ix;
  ix.setCacheFile(cache);
  expect(ix.load(), "index with a quote mark in a file's name: read at the next start");
  for (const auto& f : files) {
    browse::FileMeta m;
    expect(ix.lookup(f, m) && m.analysed && m.tags == std::vector<std::string>{"starred"}, ("its analysis and star are there: " + fs::path(f).filename().string()).c_str());
  }
  expect(ix.size() == files.size(), "and nothing else");
#endif
  return finish();
}
