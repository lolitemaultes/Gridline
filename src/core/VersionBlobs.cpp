// Gridline: K-472 V8, shared blobs in the versions store (see VersionBlobs.h).
#include "VersionBlobs.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include "Sha256.h"

namespace gl::versions::blobs {

namespace fs = std::filesystem;

namespace {

constexpr const char* kPrefix = "gl-blob:";
constexpr size_t kPrefixLen = 8;
constexpr const char* kPlainTag = "gridline-project";

// One string literal of a JSON text: [begin, end) is its content (between the quotes); depth is the object/array
// nesting it sits in; key: it is an object key.
struct Lit {
  size_t begin = 0, end = 0;
  int depth = 0;
  bool key = false;
};

// Where the string literal whose content starts at `j` ends: its closing quote, or n when the text ends inside it. Short
// ones byte by byte, long ones (a plugin's state) with memchr, which is quick whatever the compiler makes of the loop.
size_t literalEnd(const std::string& t, size_t j) {
  const size_t n = t.size();
  for (const size_t near = std::min(n, j + 32); j < near; j += t[j] == '\\' ? 2 : 1)
    if (t[j] == '"') return j;
  const char* const s = t.data();
  size_t quote = 0;  // the next quote at or after j, once looked for
  while (j < n) {
    if (quote < j) {
      const void* const q = std::memchr(s + j, '"', n - j);
      if (!q) return n;
      quote = static_cast<size_t>(static_cast<const char*>(q) - s);
    }
    const void* const slash = std::memchr(s + j, '\\', quote - j);
    if (!slash) return quote;
    j = static_cast<size_t>(static_cast<const char*>(slash) - s) + 2;
  }
  return n;
}

// Every string literal of `t`, in order. false when the text ends inside a string.
template <class F>
bool forEachLiteral(const std::string& t, F&& f) {
  int depth = 0;
  std::vector<char> stack;  // '{' or '['
  bool expectKey = false;
  const size_t n = t.size();
  for (size_t i = 0; i < n; ++i) {
    const char c = t[i];
    if (c == '"') {
      const size_t b = i + 1;
      const size_t j = literalEnd(t, b);
      if (j >= n) return false;
      Lit l;
      l.begin = b;
      l.end = j;
      l.depth = depth;
      l.key = expectKey && !stack.empty() && stack.back() == '{';
      if (!f(l)) return true;
      expectKey = false;
      i = j;
    } else if (c == '{' || c == '[') {
      stack.push_back(c);
      ++depth;
      expectKey = c == '{';
    } else if (c == '}' || c == ']') {
      if (!stack.empty()) stack.pop_back();
      --depth;
      expectKey = false;
    } else if (c == ',') {
      expectKey = !stack.empty() && stack.back() == '{';
    }
  }
  return true;
}

bool isHex64(const char* p, size_t n) {
  if (n != 64) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = p[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

// A reference's content "gl-blob:<sha>:<size>" -> ref.
bool parseRef(const char* p, size_t n, Ref& r) {
  if (n < kPrefixLen + 64 + 2 || std::memcmp(p, kPrefix, kPrefixLen) != 0) return false;
  if (!isHex64(p + kPrefixLen, 64) || p[kPrefixLen + 64] != ':') return false;
  const size_t d0 = kPrefixLen + 65;
  if (n - d0 > 15) return false;
  int64_t v = 0;
  for (size_t i = d0; i < n; ++i) {
    if (p[i] < '0' || p[i] > '9') return false;
    v = v * 10 + (p[i] - '0');
  }
  r.sha.assign(p + kPrefixLen, 64);
  r.size = v;
  return true;
}

// The literal holding the top-level "format" value: [begin, end) of its content, or false.
bool formatValue(const std::string& t, size_t& b, size_t& e) {
  bool afterKey = false, found = false;
  int count = 0;
  forEachLiteral(t, [&](const Lit& l) {
    if (afterKey && !l.key && l.depth == 1) {
      b = l.begin, e = l.end, found = true, ++count;
      afterKey = false;
      return true;
    }
    afterKey = l.key && l.depth == 1 && l.end - l.begin == 6 && t.compare(l.begin, 6, "format") == 0;
    return true;
  });
  return found && count == 1;
}

bool readAll(const fs::path& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return static_cast<bool>(f) || f.eof();
}

bool fail(std::string* err, const std::string& why) {
  if (err) *err = why;
  return false;
}

}  // namespace

bool validSha(const std::string& sha) { return isHex64(sha.data(), sha.size()); }

std::string pathOf(const std::string& blobsDir, const std::string& sha) { return (fs::u8path(blobsDir) / fs::u8path(sha)).u8string(); }

std::string folderForVersionFile(const std::string& versionFile) {
  return (fs::u8path(versionFile).parent_path().parent_path() / kFolder).u8string();
}

bool split(const std::string& text, size_t minBytes, std::string& compact, std::vector<Part>& parts) {
  compact.clear();
  parts.clear();
  if (text.find(kPrefix) != std::string::npos) return false;  // something already reads like a reference: kept whole
  size_t fb = 0, fe = 0;
  if (!formatValue(text, fb, fe) || text.compare(fb, fe - fb, kPlainTag) != 0) return false;
  std::vector<Lit> big;
  const bool closed = forEachLiteral(text, [&](const Lit& l) {
    if (!l.key && l.end - l.begin >= minBytes) big.push_back(l);
    return true;
  });
  if (!closed || big.empty()) return false;
  std::map<std::string, size_t> seen;  // sha -> index in parts
  std::string out;
  out.reserve(text.size() / 4 + big.size() * 96);
  size_t at = 0;
  for (const Lit& l : big) {
    if (fb >= at && fb < l.begin) {  // the format tag comes before this literal
      out.append(text, at, fb - at);
      out += kTag;
      at = fe;
    }
    out.append(text, at, l.begin - at);
    const std::string sha = sha256Hex(text.data() + l.begin, l.end - l.begin);
    if (!seen.count(sha)) {
      seen[sha] = parts.size();
      parts.push_back({sha, text.substr(l.begin, l.end - l.begin)});
    }
    out += kPrefix;
    out += sha;
    out += ':';
    out += std::to_string(l.end - l.begin);
    at = l.end;
  }
  if (fb >= at) {
    out.append(text, at, fb - at);
    out += kTag;
    at = fe;
  }
  out.append(text, at, std::string::npos);
  compact = std::move(out);
  return true;
}

bool isCompact(const std::string& text) {
  size_t b = 0, e = 0;
  return formatValue(text, b, e) && text.compare(b, e - b, kTag) == 0;
}

std::vector<Ref> refsIn(const std::string& compact) {
  std::set<Ref> s;
  forEachLiteral(compact, [&](const Lit& l) {
    Ref r;
    if (!l.key && parseRef(compact.data() + l.begin, l.end - l.begin, r)) s.insert(r);
    return true;
  });
  return {s.begin(), s.end()};
}

bool join(const std::string& compact, const std::string& blobsDir, std::string& full, std::string* err, std::string* badSha) {
  size_t fb = 0, fe = 0;
  if (!formatValue(compact, fb, fe) || compact.compare(fb, fe - fb, kTag) != 0) return fail(err, "not a version with shared parts");
  struct Piece {
    size_t b, e;
    Ref r;
  };
  std::vector<Piece> pieces;
  forEachLiteral(compact, [&](const Lit& l) {
    Ref r;
    if (!l.key && parseRef(compact.data() + l.begin, l.end - l.begin, r)) pieces.push_back({l.begin, l.end, r});
    return true;
  });
  std::map<std::string, std::string> loaded;
  size_t total = compact.size();
  for (const Piece& p : pieces) {
    if (loaded.count(p.r.sha)) continue;
    std::string bytes;
    const fs::path file = fs::u8path(blobsDir) / fs::u8path(p.r.sha);
    if (!readAll(file, bytes)) {
      if (badSha) *badSha = p.r.sha;
      return fail(err, "a shared part of this version is missing");
    }
    if (static_cast<int64_t>(bytes.size()) != p.r.size || sha256Hex(bytes.data(), bytes.size()) != p.r.sha) {
      if (badSha) *badSha = p.r.sha;
      return fail(err, "a shared part of this version is damaged (it no longer matches what was written)");
    }
    total += bytes.size();
    loaded.emplace(p.r.sha, std::move(bytes));
  }
  std::string out;
  out.reserve(total);
  size_t at = 0;
  bool tagDone = false;
  for (const Piece& p : pieces) {
    if (!tagDone && fb >= at && fb < p.b) {
      out.append(compact, at, fb - at);
      out += kPlainTag;
      at = fe;
      tagDone = true;
    }
    out.append(compact, at, p.b - at);
    out += loaded[p.r.sha];
    at = p.e;
  }
  if (!tagDone && fb >= at) {
    out.append(compact, at, fb - at);
    out += kPlainTag;
    at = fe;
  }
  out.append(compact, at, std::string::npos);
  full = std::move(out);
  return true;
}

}  // namespace gl::versions::blobs
