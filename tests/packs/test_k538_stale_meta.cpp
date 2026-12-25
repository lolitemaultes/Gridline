// Gridline - K-472 V3: a version's meta names the hosted plugins whose stored state was older than their last
// change when it was written ("stalePlugins"), so a recovery can name them; a meta from before V3 has none and
// still reads. The live copy's sidecar carries the same list.
#include <filesystem>
#include <fstream>
#include <string>
#include "../Check.h"
#include "core/SessionView.h"
#include "core/Versions.h"

using namespace gl;
using namespace gl::versions;
namespace fs = std::filesystem;

int main() {
  const fs::path root = fs::temp_directory_path() / "gl_k538_stale_meta";
  fs::remove_all(root);
  Store st((root / "s").u8string());
  Limits lim;
  lim.freeFloorBytes = 0;
  WriteRequest r;
  r.text = "{\"a\":1}\n";
  r.undoPos = 3;
  r.stalePlugins = {{"Big Reverb", 1765881000}, {"Old Synth", 1765880990}};
  expect(st.write(r, 1765881100, lim).ok, "a version with two plugins behind is written");
  WriteRequest plain;
  plain.text = "{\"a\":2}\n";
  expect(st.write(plain, 1765881200, lim).ok, "a version with none");
  const auto v = st.list();
  expect(v.size() == 2, "both listed");
  if (v.size() == 2) {
    expect(v[0].stalePlugins.size() == 2 && v[0].stalePlugins[0].name == "Big Reverb" && v[0].stalePlugins[1].since == 1765880990,
           "the meta names them and since when");
    expect(v[1].stalePlugins.empty(), "none named when none were behind");
    std::ifstream in(fs::u8path((root / "s" / "v" / (v[1].id + ".meta.json")).u8string()));
    const std::string meta((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    expect(!meta.empty() && meta.find("stalePlugins") == std::string::npos, "an empty list writes nothing (metas stay as before)");
  }
  // A meta from before V3 (no "stalePlugins"): reads, with none.
  const std::string oldMeta = R"({"format":"gridline-version","reason":"timed","label":"x","undoPos":2,"schema":5,"app":"0.7.9"})";
  // (read through the store: a file written by hand beside a version)
  fs::create_directories(root / "o" / "v");
  {
    std::ofstream f(fs::u8path((root / "o" / "v" / "20261201T100000Z-000001-1.gridline").u8string()));
    f << "{\"a\":3}\n";
  }
  {
    std::ofstream f(fs::u8path((root / "o" / "v" / "20261201T100000Z-000001-1.meta.json").u8string()));
    f << oldMeta << "\n";
  }
  Store ost((root / "o").u8string());
  const auto ov = ost.list();
  expect(ov.size() == 1 && ov[0].undoPos == 2 && ov[0].stalePlugins.empty(), "a 0.7.9 meta lists with no plugins named");

  // The sidecar carries the list too.
  sessionview::SessionView sv;
  sv.stalePlugins = {{"Big Reverb", 1765881000}};
  sessionview::SessionView back;
  expect(sessionview::fromJson(sessionview::toJson(sv), back) && back.stalePlugins.size() == 1 && back.stalePlugins[0].name == "Big Reverb" &&
             back.stalePlugins[0].since == 1765881000,
         "the sidecar round-trips the plugins behind");
  sessionview::SessionView none;
  expect(sessionview::fromJson(R"({"format":1})", none) && none.stalePlugins.empty(), "a sidecar without the list has none");
  fs::remove_all(root);
  return finish();
}
