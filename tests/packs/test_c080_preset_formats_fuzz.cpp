// Gridline tests: plugin preset files (.fxp, .fxb, .vstpreset, .aupreset, .clap-preset) that are cut short,
// damaged or lie about their sizes are refused cleanly: no crash, no read past the end, no huge
// allocation, and whatever is accepted is finite and bounded by the file. Every valid file is cut at every
// length and has every byte flipped in turn; hostile headers claim huge counts and sizes.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/host/PresetFormats.h"

namespace pf = gl::host::presets;

namespace {
void be32(std::string& s, uint32_t v) {
  for (int i = 3; i >= 0; --i) s += static_cast<char>((v >> (8 * i)) & 0xFF);
}
void le32(std::string& s, uint32_t v) {
  for (int i = 0; i < 4; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF);
}
void le64(std::string& s, uint64_t v) {
  for (int i = 0; i < 8; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF);
}
std::string name28(const char* n) {
  std::string s(n);
  s.resize(28, '\0');
  return s;
}
// a parameter program (FxCk) of n values
std::string fxck(uint32_t n, uint32_t claimedCount) {
  std::string body;
  body += "FxCk";
  be32(body, 1);
  be32(body, 0x41424344);
  be32(body, 1);
  be32(body, claimedCount);
  body += name28("Test");
  for (uint32_t i = 0; i < n; ++i) be32(body, 0x3F000000);  // 0.5
  std::string s = "CcnK";
  be32(s, static_cast<uint32_t>(body.size()));
  return s + body;
}
// a chunk program (FPCh) with a payload of n bytes, claiming `claimed`
std::string fpch(uint32_t n, uint32_t claimed) {
  std::string body;
  body += "FPCh";
  be32(body, 1);
  be32(body, 0x41424344);
  be32(body, 1);
  be32(body, 8);
  body += name28("Chunk");
  be32(body, claimed);
  body += std::string(n, 'x');
  std::string s = "CcnK";
  be32(s, static_cast<uint32_t>(body.size()));
  return s + body;
}
// a parameter bank (FxBk) of `programs` programs, claiming `claimed`
std::string fxbk(uint32_t programs, uint32_t claimed) {
  std::string body;
  body += "FxBk";
  be32(body, 2);
  be32(body, 0x41424344);
  be32(body, 1);
  be32(body, claimed);
  body += std::string(128, '\0');
  for (uint32_t i = 0; i < programs; ++i) body += fxck(4, 4);
  std::string s = "CcnK";
  be32(s, static_cast<uint32_t>(body.size()));
  return s + body;
}
// a .vstpreset with a component chunk of n bytes; entry size/offset/count may lie
std::string vst3(uint32_t n, uint64_t claimedSize, uint32_t claimedEntries) {
  std::string s = "VST3";
  le32(s, 1);
  s += "0123456789ABCDEF0123456789ABCDEF";
  const uint64_t listOff = 48 + n;
  le64(s, listOff);
  s += std::string(n, 'c');
  s += "List";
  le32(s, claimedEntries);
  s += "Comp";
  le64(s, 48);
  le64(s, claimedSize);
  return s;
}
const char* kAu =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>"
    "<key>type</key><integer>1635085670</integer><key>subtype</key><integer>1094992451</integer>"
    "<key>manufacturer</key><integer>1195657549</integer><key>name</key><string>Room</string>"
    "<key>data</key><data>AAEC</data></dict></plist>\n";
const char* kClap = "{\"format\":\"gridline-clap-preset\",\"clapId\":\"org.example.synth\",\"name\":\"Lead\",\"state\":\"clap1:AAECAw==\"}\n";

int crashes = 0;  // (a crash ends the test; this counts accepted results that are not sane)
// decodes, and when accepted checks the result is bounded by the input and finite
void probe(const std::string& bytes, const std::string& name) {
  pf::Decoded d;
  const bool ok = pf::decodeBytes(bytes, name, d);
  if (!ok) {
    if (d.error.empty()) ++crashes;  // a refusal always says why
    return;
  }
  if (d.params.size() * 4 > bytes.size() || d.stateData.size() > bytes.size() * 2 + 64 || d.name.size() > bytes.size()) ++crashes;
  for (float v : d.params)
    if (!std::isfinite(v) || v < 0.f || v > 1.f) ++crashes;
  // what was accepted can be written back without failing badly
  gl::PluginState st;
  st.type = d.pluginType.empty() ? "vst2:41424344" : d.pluginType;
  st.data = d.stateData;
  std::string out;
  pf::encodeBytes(st, d.format, d.name, out);
  if (out.size() > bytes.size() * 4 + 4096) ++crashes;
}

int cutsAndFlips(const std::string& valid, const std::string& name) {
  int n = 0;
  for (size_t len = 0; len <= valid.size(); ++len, ++n) probe(valid.substr(0, len), name);
  for (size_t i = 0; i < valid.size(); ++i, ++n) {
    std::string b = valid;
    b[i] = static_cast<char>(b[i] ^ 0xFF);
    probe(b, name);
    b[i] = static_cast<char>(0x7F);
    probe(b, name);
  }
  return n;
}
}  // namespace

int main() {
  struct Case {
    std::string bytes, name;
  };
  const std::vector<Case> valid = {
      {fxck(6, 6), "p.fxp"}, {fpch(40, 40), "c.fxp"}, {fxbk(3, 3), "b.fxb"}, {vst3(32, 32, 1), "v.vstpreset"},
      {kAu, "a.aupreset"}, {kClap, "l.clap-preset"},
  };
  for (const auto& c : valid) {
    pf::Decoded d;
    const bool ok = pf::decodeBytes(c.bytes, c.name, d);
    expect(ok, ("the valid " + c.name + " decodes" + (ok ? "" : ": " + d.error)).c_str());
  }
  int probes = 0;
  for (const auto& c : valid) probes += cutsAndFlips(c.bytes, c.name);
  std::printf("  %d cut or damaged files probed\n", probes);
  expect(crashes == 0, "every cut or damaged file is refused with a reason, or decodes to a bounded, finite result");

  // hostile headers: sizes and counts that point far past the end of the file
  auto refused = [](const std::string& b, const char* n) {
    pf::Decoded d;
    return !pf::decodeBytes(b, n, d) && !d.error.empty();
  };
  expect(refused(fxck(2, 0xFFFFFFFFu), "x.fxp"), "a program claiming 4 billion values is refused");
  expect(refused(fxck(2, 200001), "x.fxp"), "a program claiming more values than it holds is refused");
  expect(refused(fpch(8, 0xFFFFFFFFu), "x.fxp"), "a chunk claiming 4 GB is refused");
  expect(refused(fpch(8, 0), "x.fxp"), "an empty chunk is refused");
  expect(refused(fxbk(2, 0xFFFFFFFFu), "x.fxb"), "a bank claiming 4 billion programs is refused");
  {
    // a bank claiming 5 programs that holds 2: the ones it holds open, one past its end is refused
    pf::Decoded d;
    expect(pf::decodeBytes(fxbk(2, 5), "x.fxb", d, 1) && d.params.size() == 4, "a short bank still opens the programs it holds");
    expect(!pf::decodeBytes(fxbk(2, 5), "x.fxb", d, 4) && !d.error.empty(), "a program past a short bank's end is refused");
  }
  expect(refused(vst3(8, 0xFFFFFFFFFFFFull, 1), "x.vstpreset"), "a .vstpreset chunk claiming a huge size is refused");
  expect(refused(vst3(8, 8, 0xFFFFFFFFu), "x.vstpreset"), "a .vstpreset list claiming 4 billion entries is refused");
  {
    std::string b = vst3(8, 8, 1);
    for (int i = 0; i < 8; ++i) b[40 + static_cast<size_t>(i)] = '\xFF';  // the list offset: -1
    expect(refused(b, "x.vstpreset"), "a .vstpreset with a negative list offset is refused");
  }
  {
    std::string b = "VstW";
    be32(b, 0xFFFFFFF0u);
    b += fxck(2, 2);
    expect(refused(b, "x.fxp"), "a wrapper header skipping past the end is refused");
  }
  expect(refused("{\"format\":\"gridline-clap-preset\",\"state\":\"clap1:###\"}", "x.clap-preset"), "a .clap-preset with damaged state is refused");
  expect(refused("{\"format\":", "x.clap-preset"), "a cut .clap-preset is refused");
  expect(refused("<?xml version=\"1.0\"?><plist><dict><key>type</key>", "x.aupreset"), "a cut .aupreset is refused");
  expect(refused(std::string(), "x.fxp"), "an empty file is refused");
  expect(refused(std::string(64, '\0'), "x.fxp"), "a file of zeros is refused");
  return finish();
}
