// Gridline — K-396: plugin preset file formats (.fxp, .fxb, .vstpreset, .aupreset, .clap-preset).
#include "PresetFormats.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "../core/Json.h"
#include "../core/Plist.h"
#include "../core/Project.h"
#include "Backend.h"
#include "HostedPlugins.h"
#include "PluginIdentity.h"
#include "StateConvert.h"
#include "../core/ClampSafe.h"

namespace gl::host::presets {

namespace fs = std::filesystem;

namespace {

constexpr size_t kMaxPresetBytes = 64u * 1024u * 1024u;  // 64 MB cap against corrupt/huge files

std::string lowerStr(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string upperHex(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

uint32_t be32(const std::string& s, size_t at) {
  if (at + 4 > s.size()) return 0;
  return (static_cast<uint32_t>(static_cast<unsigned char>(s[at])) << 24) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[at + 1])) << 16) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[at + 2])) << 8) |
         static_cast<uint32_t>(static_cast<unsigned char>(s[at + 3]));
}

uint32_t le32(const std::string& s, size_t at) {
  if (at + 4 > s.size()) return 0;
  return static_cast<uint32_t>(static_cast<unsigned char>(s[at])) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[at + 1])) << 8) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[at + 2])) << 16) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[at + 3])) << 24);
}

int64_t le64(const std::string& s, size_t at) {
  if (at + 8 > s.size()) return 0;
  uint64_t v = 0;
  for (int i = 7; i >= 0; --i) v = (v << 8) | static_cast<unsigned char>(s[at + static_cast<size_t>(i)]);
  return static_cast<int64_t>(v);
}

float beFloat(const std::string& s, size_t at) {
  const uint32_t u = be32(s, at);
  float f = 0.f;
  std::memcpy(&f, &u, 4);
  return std::isfinite(f) ? f : 0.f;
}

void putBe32(std::string& s, uint32_t v) {
  s += static_cast<char>((v >> 24) & 0xFF);
  s += static_cast<char>((v >> 16) & 0xFF);
  s += static_cast<char>((v >> 8) & 0xFF);
  s += static_cast<char>(v & 0xFF);
}

void putBeFloat(std::string& s, float f) {
  uint32_t u = 0;
  std::memcpy(&u, &f, 4);
  putBe32(s, u);
}

void putLe32(std::string& s, uint32_t v) {
  s += static_cast<char>(v & 0xFF);
  s += static_cast<char>((v >> 8) & 0xFF);
  s += static_cast<char>((v >> 16) & 0xFF);
  s += static_cast<char>((v >> 24) & 0xFF);
}

void putLe64(std::string& s, int64_t v) {
  const uint64_t u = static_cast<uint64_t>(v);
  for (int i = 0; i < 8; ++i) s += static_cast<char>((u >> (8 * i)) & 0xFF);
}

constexpr uint32_t cc(const char (&s)[5]) {
  return (static_cast<uint32_t>(static_cast<unsigned char>(s[0])) << 24) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[1])) << 16) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[2])) << 8) |
         static_cast<uint32_t>(static_cast<unsigned char>(s[3]));
}

std::string cstrSlice(const std::string& s, size_t at, size_t maxLen) {
  if (at >= s.size()) return {};
  const size_t n = std::min(maxLen, s.size() - at);
  size_t len = 0;
  while (len < n && s[at + len] != '\0') ++len;
  return s.substr(at, len);
}

std::string vst2Hex(uint32_t id) {
  char b[16];
  std::snprintf(b, sizeof b, "vst2:%08X", id);
  return b;
}

std::string fourccStr(uint32_t v) {
  char s[5];
  bool printable = true;
  for (int i = 0; i < 4; ++i) {
    const unsigned char ch = static_cast<unsigned char>((v >> (24 - 8 * i)) & 0xFF);
    if (ch < 0x20 || ch > 0x7E || ch == '/') printable = false;
    s[i] = static_cast<char>(ch);
  }
  s[4] = '\0';
  if (printable) return s;
  char hex[16];
  std::snprintf(hex, sizeof hex, "0x%08X", v);
  return hex;
}

bool validHex32(const std::string& s) {
  if (s.size() != 32) return false;
  for (unsigned char c : s)
    if (!std::isxdigit(c)) return false;
  return true;
}

// ---- VST2 .fxp / .fxb decoder ------------------------------------------------------------------
bool decodeFxpFxb(const std::string& b, Decoded& out, int programIndex) {
  size_t at = 0;
  if (b.size() >= 12 && be32(b, 0) == cc("VstW")) {
    const uint32_t skip = be32(b, 4);
    if (skip > b.size() - 8) {
      out.error = "damaged VST2 wrapper header";
      return false;
    }
    at = 8 + skip;
  }
  if (at + 28 > b.size() || be32(b, at) != cc("CcnK")) {
    out.error = "not a VST2 preset or bank file";
    return false;
  }
  const uint32_t magic = be32(b, at + 8);
  const uint32_t fxId = be32(b, at + 16);
  const uint32_t count = be32(b, at + 24);
  out.vst2Id = fxId;
  if (fxId != 0) out.pluginType = vst2Hex(fxId);

  if (magic == cc("FPCh")) {  // chunk program (.fxp)
    out.format = Format::Fxp;
    if (at + 60 > b.size()) {
      out.error = "truncated .fxp chunk header";
      return false;
    }
    out.name = cstrSlice(b, at + 28, 28);
    const uint32_t chunkSize = be32(b, at + 56);
    if (chunkSize == 0 || chunkSize > b.size() - (at + 60)) {
      out.error = "truncated .fxp chunk payload";
      return false;
    }
    out.stateData = "vst2c1:" + base64Encode(b.substr(at + 60, chunkSize));
    return true;
  }
  if (magic == cc("FxCk")) {  // parameter-list program (.fxp)
    out.format = Format::Fxp;
    if (at + 56 > b.size()) {
      out.error = "truncated .fxp parameter header";
      return false;
    }
    if (count > 200000 || static_cast<size_t>(count) * 4 > b.size() - (at + 56)) {
      out.error = "truncated .fxp parameter values";
      return false;
    }
    out.name = cstrSlice(b, at + 28, 28);
    out.params.resize(count);
    std::string raw(4, '\xFF');  // program = -1 (keep current)
    for (uint32_t i = 0; i < count; ++i) {
      const float v = std::clamp(beFloat(b, at + 56 + static_cast<size_t>(i) * 4), 0.0f, 1.0f);
      out.params[i] = v;
      raw.append(reinterpret_cast<const char*>(&v), 4);
    }
    out.stateData = "vst2p1:" + base64Encode(raw);
    return true;
  }
  if (magic == cc("FBCh")) {  // chunk bank (.fxb)
    out.format = Format::Fxb;
    if (at + 160 > b.size()) {
      out.error = "truncated .fxb bank header";
      return false;
    }
    out.programCount = static_cast<int>(std::min<uint32_t>(count, 100000));
    const uint32_t chunkSize = be32(b, at + 156);
    if (chunkSize == 0 || chunkSize > b.size() - (at + 160)) {
      out.error = "truncated .fxb chunk payload";
      return false;
    }
    out.stateData = "vst2c1:" + base64Encode(b.substr(at + 160, chunkSize));
    return true;
  }
  if (magic == cc("FxBk")) {  // regular program bank (.fxb): 156-byte bank header + sequence of FxCk programs
    out.format = Format::Fxb;
    if (at + 156 > b.size()) {
      out.error = "truncated .fxb bank header";
      return false;
    }
    if (count == 0 || count > 4096) {
      out.error = "invalid .fxb program count";
      return false;
    }
    out.programCount = static_cast<int>(count);
    const int want = gl::clampSafe(programIndex, 0, static_cast<int>(count) - 1);
    size_t pos = at + 156;
    for (int i = 0; i < static_cast<int>(count); ++i) {
      if (pos + 56 > b.size() || be32(b, pos) != cc("CcnK") || be32(b, pos + 8) != cc("FxCk")) {
        out.error = "damaged program inside .fxb bank";
        return false;
      }
      const uint32_t byteSize = be32(b, pos + 4);
      const uint32_t nParams = be32(b, pos + 24);
      const size_t minProg = 56 + static_cast<size_t>(nParams) * 4;
      if (nParams > 200000 || minProg > b.size() - pos) {
        out.error = "truncated program inside .fxb bank";
        return false;
      }
      if (i == want) {
        out.name = cstrSlice(b, pos + 28, 28);
        out.params.resize(nParams);
        std::string raw(4, '\0');
        const int32_t prog = want;
        std::memcpy(&raw[0], &prog, 4);
        for (uint32_t k = 0; k < nParams; ++k) {
          const float v = std::clamp(beFloat(b, pos + 56 + static_cast<size_t>(k) * 4), 0.0f, 1.0f);
          out.params[k] = v;
          raw.append(reinterpret_cast<const char*>(&v), 4);
        }
        out.stateData = "vst2p1:" + base64Encode(raw);
        return true;
      }
      const size_t step = std::max(minProg, static_cast<size_t>(byteSize) + 8);
      if (step > b.size() - pos) {
        out.error = "truncated .fxb bank";
        return false;
      }
      pos += step;
    }
    out.error = "program not found in .fxb bank";
    return false;
  }
  out.error = "unsupported VST2 preset chunk type";
  return false;
}

// ---- VST3 .vstpreset decoder -------------------------------------------------------------------
// Header (48 bytes): "VST3" (4) + version int32 LE (4) + classId ASCII hex (32) + listOffset int64 LE (8)
// Chunk list at listOffset: "List" (4) + entryCount int32 LE (4) + entries[id(4), offset(8), size(8)]
bool decodeVstPreset(const std::string& b, Decoded& out) {
  out.format = Format::VstPreset;
  if (b.size() < 48 || b.compare(0, 4, "VST3") != 0) {
    out.error = "not a .vstpreset file";
    return false;
  }
  const uint32_t ver = le32(b, 4);
  if (ver == 0 || ver > 16) {
    out.error = "unsupported .vstpreset version";
    return false;
  }
  const std::string cid = upperHex(b.substr(8, 32));
  if (!validHex32(cid)) {
    out.error = "invalid class id in .vstpreset";
    return false;
  }
  out.pluginType = "vst3:" + cid;
  const int64_t listOff = le64(b, 40);
  if (listOff < 48 || static_cast<uint64_t>(listOff) + 8 > b.size()) {
    out.error = "invalid chunk list offset in .vstpreset";
    return false;
  }
  const size_t lo = static_cast<size_t>(listOff);
  if (b.compare(lo, 4, "List") != 0) {
    out.error = "missing chunk list in .vstpreset";
    return false;
  }
  const uint32_t nEntries = le32(b, lo + 4);
  if (nEntries > 256 || static_cast<size_t>(nEntries) * 20 > b.size() - (lo + 8)) {
    out.error = "truncated chunk list in .vstpreset";
    return false;
  }
  std::string comp, ctrl, infoXml;
  for (uint32_t i = 0; i < nEntries; ++i) {
    const size_t eo = lo + 8 + static_cast<size_t>(i) * 20;
    const std::string id = b.substr(eo, 4);
    const int64_t off = le64(b, eo + 4);
    const int64_t sz = le64(b, eo + 12);
    if (off < 48 || sz < 0 || static_cast<uint64_t>(off) > b.size() || static_cast<uint64_t>(sz) > b.size() - static_cast<uint64_t>(off)) {
      out.error = "chunk out of bounds in .vstpreset";
      return false;
    }
    const std::string data = b.substr(static_cast<size_t>(off), static_cast<size_t>(sz));
    if (id == "Comp") comp = data;
    else if (id == "Cont") ctrl = data;
    else if (id == "Info") infoXml = data;
  }
  if (comp.empty() && ctrl.empty()) {
    out.error = ".vstpreset contains no component or controller state";
    return false;
  }
  // Optional metadata: <Attribute id="Name" value="..." .../>
  if (!infoXml.empty()) {
    const size_t at = infoXml.find("id=\"Name\"");
    if (at != std::string::npos) {
      const size_t va = infoXml.find("value=\"", at);
      if (va != std::string::npos) {
        const size_t ve = infoXml.find('"', va + 7);
        if (ve != std::string::npos && ve > va + 7) out.name = infoXml.substr(va + 7, ve - (va + 7));
      }
    }
  }
  out.stateData = encodeState(comp, ctrl);
  return true;
}

// ---- AU .aupreset decoder ----------------------------------------------------------------------
bool decodeAuPreset(const std::string& b, Decoded& out) {
  out.format = Format::AuPreset;
  if (!plist::isPlist(b)) {
    out.error = "not an .aupreset property list";
    return false;
  }
  int64_t type = 0, subtype = 0, mfr = 0;
  const bool hasType = plist::topInt(b, "type", type);
  const bool hasSub = plist::topInt(b, "subtype", subtype);
  const bool hasMfr = plist::topInt(b, "manufacturer", mfr);
  if (!hasType || !hasSub || !hasMfr) {
    out.error = ".aupreset is missing Audio Unit type/subtype/manufacturer";
    return false;
  }
  out.pluginType = "au:" + fourccStr(static_cast<uint32_t>(type)) + "/" + fourccStr(static_cast<uint32_t>(subtype)) + "/" +
                   fourccStr(static_cast<uint32_t>(mfr));
  plist::topValue(b, "name", out.name);
  out.stateData = "au1:" + base64Encode(b);
  return true;
}

// ---- CLAP .clap-preset decoder -----------------------------------------------------------------
bool decodeClapPreset(const std::string& b, Decoded& out) {
  out.format = Format::ClapPreset;
  size_t i = 0;
  while (i < b.size() && std::isspace(static_cast<unsigned char>(b[i]))) ++i;
  if (i < b.size() && b[i] == '{') {
    Json j;
    if (!jsonParse(b, j) || !j.is(Json::Type::Object)) {
      out.error = "damaged .clap-preset JSON";
      return false;
    }
    const std::string fmt = j.text("format");
    const std::string cid = j.text("clapId", j.text("pluginId"));
    const std::string state = j.text("state");
    if (fmt != "gridline-clap-preset" && cid.empty()) {
      out.error = "not a CLAP preset file";
      return false;
    }
    if (state.empty()) {
      out.error = ".clap-preset has no state";
      return false;
    }
    if (state.compare(0, 6, "clap1:") == 0) {
      std::string decoded;
      if (!base64Decode(state.substr(6), decoded)) {
        out.error = "damaged base64 state in .clap-preset";
        return false;
      }
      out.stateData = state;
    } else {
      out.stateData = "clap1:" + state;
    }
    if (!cid.empty()) out.pluginType = cid.compare(0, 5, "clap:") == 0 ? cid : "clap:" + cid;
    out.name = j.text("name");
    return true;
  }
  out.error = "not a CLAP preset file";
  return false;
}

std::string formatPrefix(const std::string& type) {
  const size_t c = type.find(':');
  return c == std::string::npos ? std::string() : type.substr(0, c);
}

std::string typeUid(const std::string& type) {
  const size_t c = type.find(':');
  return c == std::string::npos ? std::string() : type.substr(c + 1);
}

}  // namespace

const char* formatName(Format f) {
  switch (f) {
    case Format::Fxp: return "VST2 preset (.fxp)";
    case Format::Fxb: return "VST2 bank (.fxb)";
    case Format::VstPreset: return "VST3 preset (.vstpreset)";
    case Format::AuPreset: return "Audio Unit preset (.aupreset)";
    case Format::ClapPreset: return "CLAP preset (.clap-preset)";
    default: return "Unknown preset";
  }
}

const char* formatExtension(Format f) {
  switch (f) {
    case Format::Fxp: return ".fxp";
    case Format::Fxb: return ".fxb";
    case Format::VstPreset: return ".vstpreset";
    case Format::AuPreset: return ".aupreset";
    case Format::ClapPreset: return ".clap-preset";
    default: return "";
  }
}

Format formatFromExtension(const std::string& path) {
  const std::string e = lowerStr(fs::u8path(path).extension().u8string());
  if (e == ".fxp") return Format::Fxp;
  if (e == ".fxb") return Format::Fxb;
  if (e == ".vstpreset") return Format::VstPreset;
  if (e == ".aupreset") return Format::AuPreset;
  if (e == ".clap-preset" || e == ".clappreset") return Format::ClapPreset;
  return Format::Unknown;
}

bool isPluginPresetExtension(const std::string& path) { return formatFromExtension(path) != Format::Unknown; }

Format nativeFormatForType(const std::string& type) {
  const std::string f = formatPrefix(type);
  if (f == "vst3") return Format::VstPreset;
  if (f == "au") return Format::AuPreset;
  if (f == "vst2") return Format::Fxp;
  if (f == "clap") return Format::ClapPreset;
  return Format::Unknown;
}

bool decodeBytes(const std::string& bytes, const std::string& fileName, Decoded& out, int programIndex) {
  out = Decoded{};
  if (bytes.empty()) {
    out.error = "preset file is empty";
    return false;
  }
  if (bytes.size() > kMaxPresetBytes) {
    out.error = "preset file is too large";
    return false;
  }
  const Format ext = formatFromExtension(fileName);
  bool ok = false;
  if (bytes.size() >= 4 && bytes.compare(0, 4, "VST3") == 0) {
    ok = decodeVstPreset(bytes, out);
  } else if (bytes.size() >= 4 && (bytes.compare(0, 4, "CcnK") == 0 || bytes.compare(0, 4, "VstW") == 0)) {
    ok = decodeFxpFxb(bytes, out, programIndex);
  } else if (plist::isPlist(bytes)) {
    ok = decodeAuPreset(bytes, out);
  } else if (ext == Format::ClapPreset) {
    ok = decodeClapPreset(bytes, out);
  } else {
    // Fallback: try CLAP JSON envelope if it starts with '{'
    size_t i = 0;
    while (i < bytes.size() && std::isspace(static_cast<unsigned char>(bytes[i]))) ++i;
    if (i < bytes.size() && bytes[i] == '{') ok = decodeClapPreset(bytes, out);
    else out.error = "unrecognized preset format";
  }
  if (ok && out.name.empty() && !fileName.empty()) out.name = fs::u8path(fileName).stem().u8string();
  return ok;
}

bool decodeFile(const std::string& path, Decoded& out, int programIndex) {
  out = Decoded{};
  std::error_code ec;
  const auto sz = fs::file_size(fs::u8path(path), ec);
  if (ec) {
    out.error = "cannot open preset file";
    return false;
  }
  if (sz == 0) {
    out.error = "preset file is empty";
    return false;
  }
  if (sz > kMaxPresetBytes) {
    out.error = "preset file is too large";
    return false;
  }
  std::ifstream in(fs::u8path(path), std::ios::binary);
  if (!in) {
    out.error = "cannot read preset file";
    return false;
  }
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return decodeBytes(bytes, fs::u8path(path).filename().u8string(), out, programIndex);
}

bool importBytesForPlugin(const std::string& bytes, const std::string& fileName, const std::string& targetType, PluginState& out,
                          std::string* presetName, std::string* err) {
  Decoded d;
  if (!decodeBytes(bytes, fileName, d)) {
    if (err) *err = d.error;
    return false;
  }
  const std::string type = targetType.empty() ? d.pluginType : targetType;
  if (type.empty()) {
    if (err) *err = "preset does not identify a plugin";
    return false;
  }
  out = defaultPluginState(type);
  if (out.type.empty()) out.type = type;

  const std::string srcFmt = formatPrefix(d.pluginType);
  const std::string dstFmt = formatPrefix(type);

  // If the preset targets the exact same format (or no source plugin type was embedded): use state directly.
  if (srcFmt.empty() || srcFmt == dstFmt) {
    out.data = d.stateData;
    if (!d.params.empty()) {
      if (auto cls = hostedClass(type)) {
        out.params.resize(cls->params.size());
        for (size_t i = 0; i < d.params.size() && i < cls->params.size(); ++i)
          out.params[i] = static_cast<float>(cls->fromNormalized(i, d.params[i]));
      } else {
        out.params = d.params;
      }
    }
    if (presetName) *presetName = d.name;
    return true;
  }

  // Cross-format import: unwrap core state and rewrap for `targetType`.
  xstate::Core core;
  if (!xstate::unwrap(d.stateData, core)) {
    if (err) *err = "cannot convert " + std::string(formatName(d.format)) + " to " + dstFmt;
    return false;
  }
  if (core.vst2Id == 0 && d.vst2Id != 0) core.vst2Id = d.vst2Id;
  std::string targetName = d.name;
  int targetParams = 0;
  if (auto cls = hostedClass(type)) {
    targetName = cls->name;
    targetParams = static_cast<int>(cls->params.size());
  }
  const std::string moved = xstate::rewrap(core, type, targetName, nullptr, targetParams);
  if (moved.empty()) {
    if (err) *err = "cannot convert " + std::string(formatName(d.format)) + " to " + dstFmt;
    return false;
  }
  out.data = moved;
  if (presetName) *presetName = d.name;
  return true;
}

bool importForPlugin(const std::string& path, const std::string& targetType, PluginState& out, std::string* presetName, std::string* err) {
  std::error_code ec;
  const auto sz = fs::file_size(fs::u8path(path), ec);
  if (ec || sz == 0 || sz > kMaxPresetBytes) {
    if (err) *err = ec ? "cannot open preset file" : sz == 0 ? "preset file is empty" : "preset file is too large";
    return false;
  }
  std::ifstream in(fs::u8path(path), std::ios::binary);
  if (!in) {
    if (err) *err = "cannot read preset file";
    return false;
  }
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return importBytesForPlugin(bytes, fs::u8path(path).filename().u8string(), targetType, out, presetName, err);
}

bool encodeBytes(const PluginState& st, Format fmt, const std::string& presetName, std::string& outBytes, std::string* err) {
  outBytes.clear();
  if (fmt == Format::Unknown) fmt = nativeFormatForType(st.type);
  const std::string srcFmt = formatPrefix(st.type);
  const std::string uid = typeUid(st.type);
  const std::string name = presetName.empty() ? "Preset" : presetName;

  if (fmt == Format::VstPreset) {
    std::string comp, ctrl;
    if (srcFmt == "vst3") {
      if (!decodeState(st.data, comp, ctrl)) {
        if (err) *err = "missing VST3 state";
        return false;
      }
    } else {
      xstate::Core core;
      if (!xstate::unwrap(st.data, core)) {
        if (err) *err = "cannot convert plugin state to .vstpreset";
        return false;
      }
      comp = core.bytes;
    }
    std::string cid = validHex32(uid) ? upperHex(uid) : std::string(32, '0');
    outBytes.reserve(48 + comp.size() + ctrl.size() + 64);
    outBytes += "VST3";
    putLe32(outBytes, 1);
    outBytes += cid;
    const size_t listOffPos = outBytes.size();
    putLe64(outBytes, 0);  // patched below
    struct Chunk {
      const char* id;
      int64_t off, sz;
    };
    std::vector<Chunk> chunks;
    if (!comp.empty()) {
      chunks.push_back({"Comp", static_cast<int64_t>(outBytes.size()), static_cast<int64_t>(comp.size())});
      outBytes += comp;
    }
    if (!ctrl.empty()) {
      chunks.push_back({"Cont", static_cast<int64_t>(outBytes.size()), static_cast<int64_t>(ctrl.size())});
      outBytes += ctrl;
    }
    const int64_t listOff = static_cast<int64_t>(outBytes.size());
    std::string patch;
    putLe64(patch, listOff);
    outBytes.replace(listOffPos, 8, patch);
    outBytes += "List";
    putLe32(outBytes, static_cast<uint32_t>(chunks.size()));
    for (const auto& c : chunks) {
      outBytes.append(c.id, 4);
      putLe64(outBytes, c.off);
      putLe64(outBytes, c.sz);
    }
    return true;
  }

  if (fmt == Format::Fxp || fmt == Format::Fxb) {
    uint32_t fxId = 0;
    if (srcFmt == "vst2" && uid.size() == 8) fxId = static_cast<uint32_t>(std::strtoul(uid.c_str(), nullptr, 16));
    else if (srcFmt == "vst3") ident::vst2IdOfVst3Uid(uid, fxId);

    if (st.data.compare(0, 7, "vst2p1:") == 0) {
      std::string raw;
      if (!base64Decode(st.data.substr(7), raw) || raw.size() < 4) {
        if (err) *err = "damaged VST2 parameter state";
        return false;
      }
      const size_t nParams = (raw.size() - 4) / 4;
      std::string progBody;
      putBe32(progBody, cc("FxCk"));
      putBe32(progBody, 1);
      putBe32(progBody, fxId);
      putBe32(progBody, 1);
      putBe32(progBody, static_cast<uint32_t>(nParams));
      std::string nm = name.substr(0, 27);
      nm.resize(28, '\0');
      progBody += nm;
      for (size_t i = 0; i < nParams; ++i) {
        float v = 0.f;
        std::memcpy(&v, raw.data() + 4 + i * 4, 4);
        putBeFloat(progBody, v);
      }
      std::string prog;
      putBe32(prog, cc("CcnK"));
      putBe32(prog, static_cast<uint32_t>(progBody.size()));
      prog += progBody;
      if (fmt == Format::Fxp) {
        outBytes = std::move(prog);
        return true;
      }
      // Wrap single FxCk program in FxBk bank
      std::string bankBody;
      putBe32(bankBody, cc("FxBk"));
      putBe32(bankBody, 2);
      putBe32(bankBody, fxId);
      putBe32(bankBody, 1);
      putBe32(bankBody, 1);  // 1 program
      bankBody.append(128, '\0');
      bankBody += prog;
      putBe32(outBytes, cc("CcnK"));
      putBe32(outBytes, static_cast<uint32_t>(bankBody.size()));
      outBytes += bankBody;
      return true;
    }

    xstate::Core core;
    if (!xstate::unwrap(st.data, core) || core.bytes.empty()) {
      if (err) *err = "missing plugin chunk state";
      return false;
    }
    if (fxId == 0 && core.vst2Id != 0) fxId = core.vst2Id;
    if (fmt == Format::Fxp) outBytes = xstate::fxProgramChunk(fxId, 1, static_cast<int>(st.params.size()), name, core.bytes);
    else outBytes = xstate::fxBankChunk(fxId, 1, core.bytes, false);
    return true;
  }

  if (fmt == Format::AuPreset) {
    if (st.data.compare(0, 4, "au1:") == 0) {
      if (!base64Decode(st.data.substr(4), outBytes) || outBytes.empty()) {
        if (err) *err = "damaged Audio Unit state";
        return false;
      }
      return true;
    }
    xstate::Core core;
    if (!xstate::unwrap(st.data, core) || core.bytes.empty()) {
      if (err) *err = "missing plugin state for .aupreset";
      return false;
    }
    uint32_t t = 0, s = 0, m = 0;
    if (srcFmt == "au") ident::parseAuKey(uid, t, s, m);
    if (!t) t = cc("aufx"), s = cc("NONE"), m = cc("GRID");
    outBytes = xstate::auClassInfoXml(t, s, m, name, core.bytes);
    return true;
  }

  if (fmt == Format::ClapPreset) {
    std::string state = st.data;
    if (state.compare(0, 6, "clap1:") != 0) {
      xstate::Core core;
      if (!xstate::unwrap(st.data, core) || core.bytes.empty()) {
        if (err) *err = "missing plugin state for .clap-preset";
        return false;
      }
      state = "clap1:" + base64Encode(core.bytes);
    }
    Json j = Json::makeObject();
    j.object["format"] = Json::makeString("gridline-clap-preset");
    if (!uid.empty()) j.object["clapId"] = Json::makeString(uid);
    j.object["name"] = Json::makeString(name);
    j.object["state"] = Json::makeString(state);
    outBytes = jsonStringify(j) + "\n";
    return true;
  }

  if (err) *err = "unsupported preset export format";
  return false;
}

bool exportToFile(const PluginState& st, const std::string& path, const std::string& presetName, std::string* err) {
  Format fmt = formatFromExtension(path);
  if (fmt == Format::Unknown) fmt = nativeFormatForType(st.type);
  const std::string name = presetName.empty() ? fs::u8path(path).stem().u8string() : presetName;
  std::string bytes;
  if (!encodeBytes(st, fmt, name, bytes, err)) return false;
  std::error_code ec;
  fs::create_directories(fs::u8path(path).parent_path(), ec);
  if (!writeFileAtomic(path, bytes)) {
    if (err) *err = "cannot write preset file";
    return false;
  }
  return true;
}

}  // namespace gl::host::presets
