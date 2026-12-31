// Gridline - K-781: files an earlier Gridline (up to 0.7.9) damaged itself are read again. It wrote the names of fields as
// they were: a project whose Track Receipt knew something about  12" kick.wav  could not be opened, and a Browser index
// with such a file lost every star and tag. Only the names are put right, only after the normal reader refused the text,
// and only when that is all that is wrong with it.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "../fixtures/TestSong.h"
#include "core/BrowserIndex.h"
#include "core/Json.h"
#include "core/JsonMend.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/TrackReceipt.h"
#include "core/VersionBlobs.h"
#include "core/WavWriter.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {
// The writer as it was up to 0.7.9: lists and objects as today, a name between quote marks just as it is.
void old(const Json& v, std::string& out, int indent, int depth) {
  const auto pad = [&](int n) { out.append(static_cast<size_t>(n * indent), ' '); };
  if (v.is(Json::Type::Array) && !v.array.empty()) {
    out += "[\n";
    for (size_t k = 0; k < v.array.size(); ++k) {
      pad(depth + 1), old(v.array[k], out, indent, depth + 1);
      out += k + 1 < v.array.size() ? ",\n" : "\n";
    }
    pad(depth), out += "]";
  } else if (v.is(Json::Type::Object) && !v.object.empty()) {
    out += "{\n";
    size_t k = 0;
    for (const auto& [key, val] : v.object) {
      pad(depth + 1);
      out += '"', out += key, out += "\": ";
      old(val, out, indent, depth + 1);
      out += ++k < v.object.size() ? ",\n" : "\n";
    }
    pad(depth), out += "}";
  } else {
    out += jsonCompact(v);
  }
}
std::string oldStringify(const Json& v, int indent = 2) {
  std::string out;
  old(v, out, indent, 0);
  return out + "\n";
}
std::string oldProject(const Song& s) { return oldStringify(songToJson(s)) + "\n"; }

void write(const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; }
std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
double msOf(const std::function<void()>& f) {
  const auto t = std::chrono::steady_clock::now();
  f();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}
}  // namespace

int main() {
  gl::test::hermeticTestEnv("k781_json_mend");
  const fs::path dir = fs::temp_directory_path();
  std::string err;

  // The old writer above is the old writer: ordinary names, the same bytes as today's.
  expect(oldProject(makeTestSong()) == projectToText(makeTestSong()), "a song without such names: old and new writer give the same bytes");

  // 1. Projects as 0.7.9 saved them.
  const std::vector<std::string> paths = {"/lib/12\" kick.wav", "D:\\music\\unreleased\\new\\take.wav", "/lib/ends with \\", "/lib/a\": \"b\", {\"c\": 1.wav", "C:\\Users\\user\\kick.wav"};
  for (const std::string& path : paths) {
    Song song = makeTestSong();
    receipt::Saved r;
    r.files[path].ticked = 1;
    r.files[path].song = "the \"one\"";
    r.songs["the \"one\""].artist = "a\": \"b";
    song.trackReceipt = receipt::savedToJson(r);
    const std::string file = (dir / "damaged.gridline").string(), text = oldProject(song);
    write(file, text);
    Json j;
    expect(!jsonParse(text, j), ("the plain reader refuses it: " + path).c_str());
    Song again;
    const bool opened = loadProject(file, again, &err);
    expect(opened, ("the project opens again: " + path + " " + err).c_str());
    expect(opened && again == song, "and everything in it is as it was saved");
    expect(read(file) == text, "opening does not write the file");
    expect(opened && saveProject(file, again, &err) && read(file) == projectToText(song) && jsonParse(read(file), j), "the next save writes it right");
  }

  // 2. Every instrument and effect in one song, their settings beside such names; and as a version whose large texts are
  // kept once beside it.
  {
    Song song = makeTestSong();
    for (const PluginInfo& info : pluginCatalog()) {
      if (info.kind != PluginKind::Generator) continue;
      Channel c = song.channels[0];
      c.id = song.nextId++;
      c.name = "\"" + info.name + "\": 1,\\";
      c.plugin = defaultPluginState(info.type);
      song.channels.push_back(c);
    }
    size_t slot = 0;
    for (const PluginInfo& info : pluginCatalog()) {
      if (info.kind != PluginKind::Effect) continue;
      MixerTrack& m = song.mixer[1 + slot / 10];
      if (m.slots.size() <= slot % 10) m.slots.resize(slot % 10 + 1);
      m.slots[slot % 10].plugin = defaultPluginState(info.type);
      if (++slot / 10 + 1 >= song.mixer.size()) break;
    }
    Song clean;
    expect(loadProjectText(projectToText(song), "", clean, &err), ("the song of every plugin opens: " + err).c_str());
    receipt::Saved r;
    for (const std::string& p : paths) r.files[p].ticked = 1, r.files[p].ranges = p;
    clean.trackReceipt = receipt::savedToJson(r);
    Song again;
    expect(loadProjectText(oldProject(clean), "", again, &err) && again == clean, ("every plugin's settings come through: " + err).c_str());

    clean.channels[0].plugin.data = std::string(200000, 'x') + "\"\\\": \"y";
    std::string compact;
    std::vector<versions::blobs::Part> parts;
    expect(!versions::blobs::split(oldProject(clean), versions::blobs::kMinBytes, compact, parts), "a damaged version whose quote marks do not pair up was kept whole");
    receipt::Saved win;
    win.files[paths[1]].ticked = 1;
    clean.trackReceipt = receipt::savedToJson(win);
    expect(versions::blobs::split(oldProject(clean), versions::blobs::kMinBytes, compact, parts) && parts.size() == 1, "another one, with a shared part");
    fs::create_directories(dir / "store" / "v");
    fs::create_directories(dir / "store" / versions::blobs::kFolder);
    for (const auto& p : parts) write(dir / "store" / versions::blobs::kFolder / p.sha, p.bytes);
    write(dir / "store" / "v" / "1.gridline", compact);
    expect(loadProject((dir / "store" / "v" / "1.gridline").string(), again, &err) && again == clean, ("opens too, with its shared part: " + err).c_str());
  }

  // 3. Any names and values: put right, the text is byte for byte what the writer gives today.
  {
    std::mt19937 rng(781);
    const char* bits[] = {"\"", "\\", "\": ", "\",", ",", ": ", "{", "}", "[", "]", "u12", "u", "n", "1", "true", " ", "a", "\t", "\x07", "\xC3\xA9", "\": \"", "\": {", "\\\""};
    const auto word = [&] {
      std::string s;
      for (int n = static_cast<int>(rng() % 7); n > 0; --n) s += bits[rng() % (sizeof bits / sizeof *bits)];
      return s;
    };
    std::function<Json(int)> any = [&](int depth) {
      Json v;
      switch (rng() % (depth > 3 ? 4 : 6)) {
        case 0: return Json::makeString(word() + (rng() % 4 ? "" : "\n") + word());
        case 1: return Json::makeNumber((static_cast<double>(rng()) - 2e9) / (rng() % 2 ? 1.0 : 1e12));
        case 2: v.type = Json::Type::Bool, v.boolean = rng() % 2; return v;
        case 3: return v;
        case 4: v = Json::makeArray(); for (int n = static_cast<int>(rng() % 5); n > 0; --n) v.array.push_back(any(depth + 1)); return v;
        default: v = Json::makeObject(); for (int n = static_cast<int>(rng() % 5); n > 0; --n) v.object[word()] = any(depth + 1); return v;
      }
    };
    int wrong = 0, damaged = 0;
    for (int i = 0; i < 20000; ++i) {
      Json v = Json::makeObject();
      v.object[word()] = any(0), v.object[word()] = any(0);
      const int indent = static_cast<int>(rng() % 3);
      const std::string was = oldStringify(v, indent);
      std::string out;
      if (!jsonMendNames(was, out) || out != jsonStringify(v, indent)) ++wrong;
      Json j;
      if (!jsonParse(was, j)) ++damaged;
    }
    std::printf("# 20000 random texts, %d of them unreadable before; put right otherwise than written: %d\n", damaged, wrong);
    expect(damaged > 5000 && wrong == 0, "random names and values: every one as the writer gives it today");
  }

  // 4. What the reader reads never comes here, and stays as it reads today: also an old name that is by chance a valid
  // escape (it lost its backslash when it was read, before this and now).
  {
    const long before = jsonMendTries();
    int read1 = 0;
    for (const auto& e : fs::recursive_directory_iterator(fs::path("tests") / "fixtures")) {
      const std::string name = e.path().filename().string();
      if (!e.is_regular_file() || (e.path().extension() != ".json" && name.find(".gridline") == std::string::npos)) continue;
      const std::string text = read(e.path());
      Json a, b;
      std::string mended;
      if (!jsonParse(text, a)) continue;
      if (!jsonParseOrMend(text, b, "project", nullptr, &mended) || jsonCompact(a) != jsonCompact(b) || !mended.empty()) expect(false, name.c_str());
      ++read1;
    }
    Json j;
    expect(jsonParseOrMend("{\n  \"C:\\Users\\me\": 1,\n  \"\\u0041\": 2\n}\n", j, "project") && j.find("C:Usersme") && j.find("A"), "a name that is by chance readable stays as it reads today");
    std::printf("# %d files of the fixtures read\n", read1);
    expect(read1 >= 20 && jsonMendTries() == before, "a text the reader takes never comes to the mending");
  }

  // 5. Anything else wrong: refused, with the reader's own words.
  {
    Song song = makeTestSong(), again;
    receipt::Saved r;
    for (const std::string& p : paths) r.files[p].ticked = 1;
    song.trackReceipt = receipt::savedToJson(r);
    const std::string whole = oldProject(song);
    const auto refused = [&](const std::string& text) {
      Json j;
      size_t pos = 0;
      if (jsonParse(text, j, &pos)) return true;  // (still a good text)
      err.clear();
      return !loadProjectText(text, "", again, &err) && err == "JSON syntax error at byte " + std::to_string(pos);
    };
    int let = 0;
    for (size_t n = 0; n + 3 < whole.size(); n += 97) let += !refused(whole.substr(0, n));
    expect(let == 0, "cut off anywhere: refused as before");
    const size_t at = whole.find("\n  \"trackReceipt\"");
    expect(refused(whole.substr(0, at) + "\n  \"x\" 1," + whole.substr(at)), "a line that is no field");
    expect(refused(whole.substr(0, at) + "\n  \"x\": tru," + whole.substr(at)), "a value that is none");
    expect(refused(whole.substr(0, at) + "\n  ]," + whole.substr(at)), "a wrong bracket");
    expect(refused(whole.substr(0, at) + "\n  \"x\": 1" + whole.substr(at)), "a missing comma");
    expect(refused(whole + "{}\n"), "something after the end");
    expect(refused(std::string(5000, '[') + "\n") && refused("\n") && refused(""), "nothing but brackets, and nothing");
    std::string out;
    expect(!jsonMendNames("{\n \"two\nlines\": 1\n}\n", out) && out.empty(), "a name with a line break in it: not put right");
  }

  // 6. A big project: a small part of the time it takes to open.
  {
    Song song = makeTestSong();
    song.channels[0].plugin.data = std::string(40u << 20, '"');
    receipt::Saved r;
    for (int i = 0; i < 20000; ++i) r.files["/lib/" + std::to_string(i) + "\" kick.wav"].ticked = 1;
    song.trackReceipt = receipt::savedToJson(r);
    const std::string text = oldProject(song), good = projectToText(song);
    std::string out;
    Song again;
    const double mend = msOf([&] { jsonMendNames(text, out); }), open = msOf([&] { loadProjectText(good, "", again, &err); });
    std::printf("# %.0f MB: putting right %.0f ms, opening %.0f ms\n", static_cast<double>(text.size()) / 1048576.0, mend, open);
    expect(out == good, "a big project comes out right");
    expect(mend < 2 * open, "in less than twice the time of opening it");
  }

#if !defined(_WIN32)  // (no " in a file's name there)
  // 7. The Browser's index as 0.7.9 left it: the stars and tags are back.
  {
    const std::string lib = (dir / "lib").string(), cache = (dir / "browser-index.json").string(), kick = lib + "/12\" kick.wav";
    fs::create_directories(lib);
    AudioBuffer b(1, 4410);
    for (size_t i = 0; i < 4410; ++i) b.at(0, i) = static_cast<float>(i % 50) / 50.0f;
    writeWav(kick, b, 44100, 16);
    {
      browse::Index ix;
      ix.setCacheFile(cache);
      ix.setRoots({{lib, true}});
      ix.start();
      ix.waitIdle();
      ix.setTags(kick, {"mine", "starred"});
      expect(ix.save(), "index saved");
    }
    Json j;
    expect(jsonParse(read(cache), j) && j.find("tags") && j.find("tags")->object.size() == 1, "an index with a star");
    const std::string was = oldStringify(j, 0);
    write(cache, was);
    expect(!jsonParse(was, j), "as 0.7.9 wrote it the plain reader refuses it");
    browse::Index ix;
    ix.setCacheFile(cache);
    browse::FileMeta m;
    expect(ix.load() && ix.lookup(kick, m) && m.analysed && m.tags == std::vector<std::string>{"mine", "starred"}, "analysis, star and tag are back");
    expect(ix.save() && jsonParse(read(cache), j), "the next save writes it right");
  }
#endif
  return finish();
}
