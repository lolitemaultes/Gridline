// Gridline - Q-16 guard: no std::clamp with computed bounds in src/. std::clamp(v, lo, hi) is undefined
// when hi < lo, and hardened standard libraries (libstdc++ with _GLIBCXX_ASSERTIONS, as Fedora and Arch
// build packages; libc++ hardening, as on FreeBSD and macOS) abort there. A tiny panel easily gives
// hi < lo, so every call whose bounds are not both constant uses gl::clampSafe (src/core/ClampSafe.h).
// The classifier lives in q16_clamp_scan.h; the self-check runs it over tests/fixtures/q16_clamp first.
//
// tests/q16_clamp_allowlist.tsv (path<TAB>max count<TAB>reason) lists files that may still have risky
// calls. It only shrinks: the test fails when a file has more than its line allows or a file that is
// not listed has any, and prints a note to lower the count when a file has fewer.
//   gridline_tests_q16_clamp_audit <source root> <allowlist.tsv>     the guard (ctest q16_clamp_audit)
//   gridline_tests_q16_clamp_audit --emit <source root> [dir...]     risky calls as path<TAB>offset<TAB>line
//                                                                    (read by tools/q16_clamp_sweep.py)
//   gridline_tests_q16_clamp_audit --counts <source root>            an allowlist of today's counts
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "q16_clamp_scan.h"

namespace fs = std::filesystem;

namespace {

std::string readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

bool sourceFile(const fs::path& p) {
  const std::string ext = p.extension().string();
  return ext == ".cpp" || ext == ".h" || ext == ".inc" || ext == ".mm" || ext == ".hpp";
}

struct FileScan {
  std::string rel;
  q16::Result result;
  int risky = 0;
};

std::vector<FileScan> scanTree(const fs::path& root, const std::vector<std::string>& dirs) {
  std::vector<FileScan> out;
  for (const std::string& d : dirs) {
    if (!fs::exists(root / d)) continue;
    std::vector<fs::path> files;
    if (fs::is_regular_file(root / d)) {
      files.push_back(root / d);
    } else {
      for (const auto& e : fs::recursive_directory_iterator(root / d))
        if (e.is_regular_file() && sourceFile(e.path())) files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& p : files) {
      FileScan f;
      f.rel = fs::relative(p, root).generic_string();
      f.result = q16::scan(readFile(p));
      for (const q16::Call& c : f.result.calls) f.risky += c.risky;
      out.push_back(std::move(f));
    }
  }
  return out;
}

// The scanner against the fixture: every call tagged "expect: const|risky|inverted" on its first line.
void selfCheck(const fs::path& fixture) {
  const std::string src = readFile(fixture);
  expect(!src.empty(), "self-check: fixture readable");
  std::map<int, std::string> want;
  {
    std::istringstream in(src);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
      ++n;
      const size_t t = line.find("// expect: ");
      if (t != std::string::npos) want[n] = q16::trim(line.substr(t + 11));
    }
  }
  const q16::Result r = q16::scan(src);
  expect(r.errors.empty(), "self-check: no parse errors in the fixture");
  for (const std::string& e : r.errors) std::printf("#   %s\n", e.c_str());
  expect(r.calls.size() == want.size(), ("self-check: " + std::to_string(want.size()) + " calls found (got " + std::to_string(r.calls.size()) + ")").c_str());
  for (const q16::Call& c : r.calls) {
    const std::string got = c.inverted ? "inverted" : c.risky ? "risky" : "const";
    const auto w = want.find(c.line);
    expect(w != want.end() && w->second == got,
           ("self-check line " + std::to_string(c.line) + ": " + c.text + " is " + got + (w != want.end() ? ", want " + w->second : ", not tagged")).c_str());
  }
  // The guard bans using-declarations that would let an unqualified clamp slip past the scan.
  expect(q16::scan("using std::clamp;\n").errors.size() == 1, "self-check: 'using std::clamp' is reported");
  expect(q16::scan("using namespace std;\n").errors.size() == 1, "self-check: 'using namespace std' is reported");
  expect(q16::scan("// using namespace std;\n").errors.empty(), "self-check: a comment is not reported");
  expect(sourceFile("a/b.inc") && sourceFile("a/b.mm") && sourceFile("a/b.h") && !sourceFile("a/b.txt"), "self-check: .cpp .h .inc .mm are scanned");
}

const std::vector<std::string> kDirs = {"src"};

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 3 && std::strcmp(argv[1], "--emit") == 0) {
    std::vector<std::string> dirs(argv + 3, argv + argc);
    if (dirs.empty()) dirs = kDirs;
    int bad = 0;
    for (const FileScan& f : scanTree(argv[2], dirs)) {
      for (const std::string& e : f.result.errors) std::fprintf(stderr, "%s: %s\n", f.rel.c_str(), e.c_str()), ++bad;
      for (const q16::Call& c : f.result.calls)
        if (c.risky) std::printf("%s\t%zu\t%d\n", f.rel.c_str(), c.pos, c.line);
    }
    return bad ? 1 : 0;
  }
  if (argc >= 3 && std::strcmp(argv[1], "--counts") == 0) {
    std::printf("# Q-16: files that may still call std::clamp with computed bounds (path<TAB>max<TAB>reason). Shrink only.\n");
    for (const FileScan& f : scanTree(argv[2], kDirs))
      if (f.risky) std::printf("%s\t%d\tnot swept yet (Q-16 slices Q2/Q3)\n", f.rel.c_str(), f.risky);
    return 0;
  }
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <source root> <allowlist.tsv> | --emit <source root> [dir...] | --counts <source root>\n", argv[0]);
    return 2;
  }
  const fs::path root = argv[1];
  selfCheck(root / "tests/fixtures/q16_clamp/cases.txt");

  std::map<std::string, std::pair<int, std::string>> allow;
  {
    std::ifstream in(argv[2]);
    expect(static_cast<bool>(in), "allowlist readable");
    std::string line;
    while (std::getline(in, line)) {
      if (line.empty() || line[0] == '#') continue;
      std::istringstream ls(line);
      std::string path, max, why;
      if (!std::getline(ls, path, '\t') || !std::getline(ls, max, '\t')) continue;
      std::getline(ls, why);
      expect(!why.empty(), ("allowlist gives a reason: " + path).c_str());
      allow[path] = {std::atoi(max.c_str()), why};
    }
  }

  const std::vector<FileScan> files = scanTree(root, kDirs);
  expect(files.size() > 500, "scanned the sources");
  int total = 0, risky = 0, overFiles = 0;
  for (const FileScan& f : files) {
    total += static_cast<int>(f.result.calls.size());
    risky += f.risky;
    for (const std::string& e : f.result.errors) expect(false, (f.rel + " " + e).c_str());
    for (const q16::Call& c : f.result.calls)
      if (c.inverted) expect(false, (f.rel + ":" + std::to_string(c.line) + ": constant bounds cross: " + c.text).c_str());
    if (!f.risky) continue;
    const auto a = allow.find(f.rel);
    const int max = a == allow.end() ? 0 : a->second.first;
    if (f.risky > max) {
      ++overFiles;
      std::printf("# %s: %d std::clamp calls with computed bounds, the allowlist allows %d. Use gl::clampSafe (core/ClampSafe.h):\n", f.rel.c_str(),
                  f.risky, max);
      for (const q16::Call& c : f.result.calls)
        if (c.risky) std::printf("#   %s:%d: %s\n", f.rel.c_str(), c.line, c.text.c_str());
    } else if (f.risky < max) {
      std::printf("note: tighten q16_clamp_allowlist.tsv: %s now %d (listed %d)\n", f.rel.c_str(), f.risky, max);
    }
  }
  for (const auto& [rel, a] : allow) {
    bool seen = false;
    for (const FileScan& f : files) seen = seen || (f.rel == rel && f.risky);
    if (!seen) std::printf("note: tighten q16_clamp_allowlist.tsv: %s has none left, drop its line\n", rel.c_str());
  }
  expect(overFiles == 0, ("no new std::clamp with computed bounds (" + std::to_string(overFiles) + " files over their allowance)").c_str());
  std::printf("%d std::clamp calls in %zu files, %d with computed bounds\n", total, files.size(), risky);
  return finish();
}
