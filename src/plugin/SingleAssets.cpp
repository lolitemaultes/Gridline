// Gridline — K-484: a single-plugin file's embedded assets (SingleAssets.h).
#include "SingleAssets.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include "../core/Platform.h"

// stb_image's inflate (third_party/stb, built with the PNG reader).
extern "C" int stbi_zlib_decode_noheader_buffer(char* obuffer, int olen, const char* ibuffer, int ilen);

namespace fs = std::filesystem;

namespace gl::plugin {

std::string unpackAsset(const EmbeddedAsset& a) {
  if (!a.packed) return std::string(reinterpret_cast<const char*>(a.data), a.dataSize);
  // gzip (RFC 1952): a 10-byte header, optional fields, raw deflate, CRC-32 and size.
  const unsigned char* p = a.data;
  const size_t n = a.dataSize;
  if (n < 18 || p[0] != 0x1f || p[1] != 0x8b || p[2] != 8) return {};
  const unsigned flags = p[3];
  size_t at = 10;
  if (flags & 4) {  // FEXTRA
    if (at + 2 > n) return {};
    at += 2 + (p[at] | (p[at + 1] << 8));
  }
  for (unsigned bit : {8u, 16u})  // FNAME, FCOMMENT: zero-terminated
    if (flags & bit) {
      while (at < n && p[at]) ++at;
      ++at;
    }
  if (flags & 2) at += 2;  // FHCRC
  if (at + 8 > n) return {};
  std::string out(a.size, '\0');
  const int got = stbi_zlib_decode_noheader_buffer(out.data(), static_cast<int>(out.size()), reinterpret_cast<const char*>(p + at),
                                                   static_cast<int>(n - 8 - at));
  if (got != static_cast<int>(a.size)) return {};
  return out;
}

namespace {

bool writeFile(const fs::path& p, const std::string& bytes) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  return static_cast<bool>(f);
}

std::string unpackAll() {
  size_t count = 0;
  const EmbeddedAsset* all = embeddedAssets(count);
  const fs::path base = fs::u8path(platform::cacheRoot()) / "gridline" / "plugin-assets";
  const fs::path dir = base / embeddedAssetsTag();
  const fs::path done = dir / ".complete";
  std::error_code ec;
  if (fs::exists(done, ec)) return dir.u8string();
  // Unpacked beside it under a name of this process, then moved into place whole: another
  // process (another host, another single) never reads a half-written folder.
  const fs::path tmp = base / (std::string(embeddedAssetsTag()) + ".tmp-" + std::to_string(platform::processId()));
  fs::remove_all(tmp, ec);
  for (size_t i = 0; i < count; ++i) {
    const std::string bytes = unpackAsset(all[i]);
    if (bytes.size() != all[i].size || !writeFile(tmp / fs::u8path(all[i].path), bytes)) {
      fs::remove_all(tmp, ec);
      return {};
    }
  }
  if (!writeFile(tmp / ".complete", "")) {
    fs::remove_all(tmp, ec);
    return {};
  }
  fs::rename(tmp, dir, ec);
  if (ec) fs::remove_all(tmp, ec);  // (another process was first: its copy is the same)
  return fs::exists(done, ec) ? dir.u8string() : std::string();
}

}  // namespace

std::string embeddedAssetsDir() {
  static const std::string dir = unpackAll();
  return dir;
}

}  // namespace gl::plugin
