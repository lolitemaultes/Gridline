// Gridline - K-321e: the trail across computers. Collab stores every file by its hash
// ("Audio/<sha256>.wav"); the project remembers each one's original name (Saved::names), the receipt
// shows and reads files by that name (so the songs group as on the computer that added them), and a
// collected or zipped project keeps the fields of a file by its hash.
// Synthetic files, made-up artist / title names only.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include "../../src/core/Project.h"
#include "../../src/core/ProjectInterop.h"
#include "../../src/core/ReceiptHashes.h"
#include "../../src/core/ReceiptOrigin.h"
#include "../../src/core/Song.h"
#include "../../src/core/TrackReceipt.h"
#include "../../src/core/Update.h"
#include "../Check.h"
#ifdef _WIN32
namespace {
int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
}  // namespace
#endif

using namespace gl;
using namespace gl::receipt;
namespace fs = std::filesystem;

namespace {

void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }

const std::string kH1(64, '1'), kH2(64, '2'), kH3(64, '3');
const char* kDrums = "Neon Harbor - Paper Lanterns (drums).wav";
const char* kBass = "Neon Harbor - Paper Lanterns (bass).wav";

Use use(const std::string& file, Ranges r) {
  Use u;
  u.file = file;
  u.where = "Channel 1 (Sampler)";
  u.ranges = std::move(r);
  u.plays = 1;
  u.bar0 = 1, u.bar1 = 4;
  return u;
}

Measurement twoFiles(const std::string& a, const std::string& b) {
  Measurement m;
  m.mode = "song";
  m.files = {{a, 60, true, false, {}}, {b, 60, true, false, {}}};
  for (FileIn& f : m.files) f.hash = hashFromName(f.path);  // as the scan does
  m.uses.push_back(use(a, {{0, 2}}));
  m.uses.push_back(use(b, {{10, 13}}));
  return m;
}

const FileRow* rowOf(const Report& r, const std::string& path) {
  for (const FileRow& f : r.files)
    if (f.path == path) return &f;
  return nullptr;
}

void testBuildReadsNames() {
  // Plain names (not store downloads): the user ticked both files, and their names make them one song.
  const std::string pa = std::string("/p/") + kDrums, pb = std::string("/p/") + kBass;
  Saved mine;
  mine.files[pa].ticked = 1, mine.files[pb].ticked = 1;
  // On the computer that added them: the files' own names.
  const Report here = build(twoFiles(pa, pb), mine, "p");
  // On a collaborator's: the same files named by their hash, the names in the project's table (the
  // ticks travel by hash, as relinkReceipt keys them).
  const std::string a = "/c/Audio/" + kH1 + ".wav", b = "/c/Audio/" + kH2 + ".wav";
  Saved sv;
  sv.names[kH1] = kDrums;
  sv.names[kH2] = kBass;
  sv.files["sha256:" + kH1].ticked = 1, sv.files["sha256:" + kH2].ticked = 1;
  const Report there = build(twoFiles(a, b), sv, "p");
  const FileRow* ra = rowOf(there, a);
  check(ra && ra->name == kDrums, "names: a file named by its hash shows its original name (" + (ra ? ra->name : std::string("-")) + ")");
  check(here.songs.size() == 1 && there.songs.size() == here.songs.size() && there.songs[0].key == here.songs[0].key &&
            there.songs[0].title == here.songs[0].title,
        "names: the songs group as on the computer that added the files");
  check(!there.songs.empty() && there.songs[0].seconds == here.songs[0].seconds, "names: the same seconds counted");
  // Without the names: today's behaviour (each hash a song of its own).
  Saved noNames = sv;
  noNames.names.clear();
  const Report bare = build(twoFiles(a, b), noNames, "p");
  check(bare.songs.size() == 2 && rowOf(bare, a) && rowOf(bare, a)->name == kH1 + ".wav", "names: without the table a hash stays a hash");
  // A derived file whose source is named by its hash: the note says the original name.
  Measurement m = twoFiles(a, b);
  const std::string d = "/c/Audio/" + kH3 + ".wav";
  FileIn fd{d, 4, true, true, {}};
  fd.hash = kH3;
  Origin o;
  o.source = "sha256:" + kH1;
  o.kind = "render";
  o.start = 0, o.end = 2, o.rangeKnown = true;
  fd.chain = {o};
  m.files.push_back(fd);
  m.uses.push_back(use(d, {{0, 2}}));
  const Report der = build(m, sv, "p");
  const FileRow* rd = rowOf(der, d);
  check(rd && rd->originNote.find(std::string("derived from ") + kDrums) != std::string::npos,
        "names: 'derived from' names the source by its original name (" + (rd ? rd->originNote : std::string("-")) + ")");
}

void testRememberNames() {
  Song s;
  const auto nameIn = [](const Song& x, const std::string& h) {
    const Saved v = savedFromJson(x.trackReceipt);
    auto it = v.names.find(h);
    return it == v.names.end() ? std::string() : it->second;
  };
  check(rememberNames(s, {{kH1, kDrums}}) && nameIn(s, kH1) == kDrums, "names: remembered by hash");
  const std::string once = s.trackReceipt;
  check(!rememberNames(s, {{kH1, kDrums}}) && s.trackReceipt == once, "names: the same name again changes nothing");
  check(!rememberNames(s, {{kH1, "Other name.wav"}}) && nameIn(s, kH1) == kDrums,
        "names: the first name a file was added by stays");
  check(!rememberNames(s, {{"not a hash", "x.wav"}, {kH2, ""}}) && s.trackReceipt == once, "names: no entry for a key that is not a hash, or an empty name");
  // Two computers remembering in either order converge (the values come from the files themselves).
  Song x, y;
  rememberNames(x, {{kH1, kDrums}}), rememberNames(x, {{kH2, kBass}});
  rememberNames(y, {{kH2, kBass}}), rememberNames(y, {{kH1, kDrums}});
  check(x.trackReceipt == y.trackReceipt, "names: the table is the same whatever the order");
}

void writeTone(const std::string& path) {
  // A tiny valid 16-bit mono WAV (the bytes matter only for the hash).
  std::ofstream o(path, std::ios::binary);
  const int n = 4410, rate = 44100;
  auto u32 = [&](uint32_t v) { o.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&](uint16_t v) { o.write(reinterpret_cast<const char*>(&v), 2); };
  o.write("RIFF", 4), u32(36 + n * 2), o.write("WAVEfmt ", 8), u32(16), u16(1), u16(1), u32(rate), u32(rate * 2), u16(2), u16(16);
  o.write("data", 4), u32(n * 2);
  for (int i = 0; i < n; ++i) u16(static_cast<uint16_t>((i * 37) & 0x3fff));
}

void testRelinkByHash(const std::string& dir) {
  const std::string wav = dir + "/" + kDrums;
  writeTone(wav);
  const std::string hash = update::sha256File(wav);
  Song s;
  Channel c;
  c.id = s.allocateId();
  c.name = "Drums";
  c.plugin.type = "gl.sampler";
  c.plugin.data = wav;
  s.channels.push_back(c);
  s.trackReceipt = "{\"files\":{\"" + wav + "\":{\"ticked\":1,\"ranges\":\"0:00.0-0:00.1\"}},\"v\":1}";
  std::string err;
  const CollectReport rep = exportProjectDataFiles(s, dir + "/out", "Collected");
  check(rep.error.empty(), "relink: the project is collected " + rep.error);
  Song back;
  check(loadProject(dir + "/out/Collected.gridline", back, &err), "relink: the collected project loads " + err);
  const Saved saved = savedFromJson(back.trackReceipt);
  check(saved.files.count("sha256:" + hash) == 1, "relink: the file's fields are kept by its hash");
  check(saved.files.count("sha256:" + hash) == 1 && saved.files.find("sha256:" + hash)->second.ranges == "0:00.0-0:00.1", "relink: the typed fields come along");
  check(fileFields(saved, "/elsewhere/Audio/" + hash + ".wav", hash).ticked == 1, "relink: a collaborator's copy finds them by its hash");
}

}  // namespace

int main() {
  const fs::path dir = fs::temp_directory_path() / "gl_track_receipt_names";
  fs::remove_all(dir);
  fs::create_directories(dir / "cfg");
  // The shared hash cache lives in the config folder: a scratch one here.
  setenv("GRIDLINE_CONFIG_HOME", (dir / "cfg").u8string().c_str(), 1);
  testBuildReadsNames();
  testRememberNames();
  testRelinkByHash(dir.generic_string());
  fs::remove_all(dir);
  return finish();
}
