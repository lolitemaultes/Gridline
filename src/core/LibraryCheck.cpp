// Gridline — K-478 L6: the headless index run (LibraryCheck.h).
#include "LibraryCheck.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>
#include "BrowserIndex.h"
#include "SoundFacts.h"
#if !defined(_WIN32)
#include <sys/resource.h>
#endif

namespace gl::libcheck {

namespace fs = std::filesystem;

namespace {

bool inside(const fs::path& p, const fs::path& root) {
  auto pi = p.begin();
  for (auto ri = root.begin(); ri != root.end(); ++ri, ++pi) {
    if (ri->empty()) continue;
    if (pi == p.end() || *pi != *ri) return false;
  }
  return true;
}

std::string clean(std::string s) {  // one TSV field
  for (char& c : s)
    if (c == '\t' || c == '\n' || c == '\r') c = ' ';
  return s;
}

std::string relTo(const std::string& path, const fs::path& root) {
  const fs::path r = fs::u8path(path).lexically_relative(root);
  return clean(r.empty() ? path : r.generic_u8string());
}

long peakKb() {
#if !defined(_WIN32)
  rusage u{};
  if (getrusage(RUSAGE_SELF, &u) != 0) return -1;
#if defined(__APPLE__)
  return static_cast<long>(u.ru_maxrss / 1024);  // bytes on macOS
#else
  return static_cast<long>(u.ru_maxrss);  // kilobytes on Linux
#endif
#else
  return -1;
#endif
}

long long sizeOf(const std::string& p) {
  std::error_code ec;
  const auto n = fs::file_size(fs::u8path(p), ec);
  return ec ? -1 : static_cast<long long>(n);
}

int usage(const char* why) {
  std::fprintf(stderr,
               "%s\nusage: gridline-app --headless-index <root> --out <dir> [--listen N] [--seed S]\n"
               "  indexes <root> (read only) with its cache in <dir>/config and writes entries.tsv, run.json\n"
               "  (and listen.tsv with --listen) into <dir>, which must lie outside <root>\n",
               why);
  return 2;
}

}  // namespace

int headlessIndexMain(int argc, char** argv) {
  std::string rootArg, outArg;
  int listen = 0;
  unsigned seed = 478;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--out" && i + 1 < argc) outArg = argv[++i];
    else if (a == "--listen" && i + 1 < argc) listen = std::max(0, std::min(1000, std::atoi(argv[++i])));
    else if (a == "--seed" && i + 1 < argc) seed = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
    else if (rootArg.empty() && !a.empty() && a[0] != '-') rootArg = a;
    else return usage(("unknown argument: " + a).c_str());
  }
  if (rootArg.empty() || outArg.empty()) return usage("a root folder and --out are needed");
  std::error_code ec;
  const fs::path root = fs::canonical(fs::u8path(rootArg), ec);
  if (ec || !fs::is_directory(root, ec)) return usage(("not a folder: " + rootArg).c_str());
  fs::create_directories(fs::u8path(outArg) / "config", ec);
  const fs::path out = fs::canonical(fs::u8path(outArg), ec);
  if (ec) return usage(("cannot make the output folder: " + outArg).c_str());
  if (inside(out, root)) return usage("--out must lie outside the folder it checks (nothing is written there)");

  browse::Index ix;
  ix.setCacheFile((out / "config" / "browser-index.json").u8string());
  ix.load();
  ix.setRoots({{root.u8string(), true}});
  const auto t0 = std::chrono::steady_clock::now();
  const std::clock_t c0 = std::clock();
  ix.start();
  ix.waitIdle();
  const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  const double cpu = static_cast<double>(std::clock() - c0) / CLOCKS_PER_SEC;
  ix.save();

  // entries.tsv: everything the index knows, paths relative to the root.
  const std::vector<browse::FileMeta> all = ix.search(browse::Query{}, browse::Index::kMaxFiles);
  {
    std::ofstream f(out / "entries.tsv");
    f << "path\tkind\tseconds\tbpm\tbpm_heard\tkey\tminor\tkey_heard\tsound\ttype\ttype_conf\tshot\troot\tpc_mask\ttone\tlufs\tpeak\t"
         "attack_ms\tdecay_ms\tfacts\tlike\n";
    for (const browse::FileMeta& m : all) {
      char num[320];
      std::snprintf(num, sizeof num, "%.3f\t%.2f\t%d\t%d\t%d\t%d", m.seconds, m.bpm, m.bpmHeard ? 1 : 0, m.key, m.minor ? 1 : 0, m.keyHeard ? 1 : 0);
      char facts[320];
      std::snprintf(facts, sizeof facts, "%.2f\t%s\t%d\t%d\t%.3f\t%.1f\t%.1f\t%.1f\t%.1f\t%d\t%d", static_cast<double>(m.typeConf),
                    sound::shotName(m.shot), m.root, static_cast<int>(m.pcMask), static_cast<double>(m.tone), static_cast<double>(m.lufs),
                    static_cast<double>(m.peakDb), static_cast<double>(m.attackMs), static_cast<double>(m.decayMs), m.factsVersion,
                    m.hasLike ? 1 : 0);
      f << relTo(m.path, root) << '\t' << browse::kindName(m.kind) << '\t' << num << '\t' << clean(m.sound) << '\t' << clean(m.type) << '\t'
        << facts << '\n';
    }
  }

  // listen.tsv: random sources and their five nearest.
  size_t sources = 0;
  if (listen > 0) {
    const auto snap = ix.snapshot(0.0);
    std::vector<size_t> pool;
    for (size_t i = 0; i < snap->files.size(); ++i)
      if (snap->hasLike[i]) pool.push_back(i);
    std::mt19937 rng(seed);
    std::shuffle(pool.begin(), pool.end(), rng);
    std::ofstream f(out / "listen.tsv");
    f << "source\tsource_type\trank\tneighbour\tneighbour_type\tsame_pack\n";
    for (size_t k = 0; k < pool.size() && k < static_cast<size_t>(listen); ++k, ++sources) {
      const auto& src = snap->files[pool[k]];
      browse::LikeOptions o;
      o.limit = 5;
      const std::vector<size_t> near = browse::similar(*snap, src.path, o);
      for (size_t r = 0; r < near.size(); ++r) {
        const auto& n = snap->files[near[r]];
        f << relTo(src.path, root) << '\t' << clean(src.type) << '\t' << (r + 1) << '\t' << relTo(n.path, root) << '\t' << clean(n.type) << '\t'
          << (browse::packOf(src.path) == browse::packOf(n.path) ? 1 : 0) << '\n';
      }
    }
  }

  const browse::Index::Status st = ix.status();
  const std::string cache = (out / "config" / "browser-index.json").u8string();
  {
    std::ofstream f(out / "run.json");
    char b[1024];
    std::snprintf(b, sizeof b,
                  "{\n  \"files\": %zu,\n  \"audio\": %zu,\n  \"analysed\": %zu,\n  \"waiting\": %zu,\n  \"cap_reached\": %s,\n"
                  "  \"wall_seconds\": %.2f,\n  \"cpu_seconds\": %.2f,\n  \"peak_memory_kb\": %ld,\n  \"cache_bytes\": %lld,\n"
                  "  \"likeness_bytes\": %lld,\n  \"facts_version\": %d,\n  \"listen_sources\": %zu\n}\n",
                  st.files, st.audio, st.analysed, st.waiting, st.capReached ? "true" : "false", wall, cpu, peakKb(), sizeOf(cache),
                  sizeOf(ix.likenessFile()), sound::kFactsVersion, sources);
    f << b;
  }
  std::printf("indexed %zu files (%zu audio, %zu analysed) in %.1f s; wrote %s\n", st.files, st.audio, st.analysed, wall, out.u8string().c_str());
  return 0;
}

}  // namespace gl::libcheck
