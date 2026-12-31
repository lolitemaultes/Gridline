// Gridline tests: K-475 accessibility.
//  A1 reduced motion: the motion:: gate (pulse, blink, sweep, dots, ease, clock)
//     holds every decorative clock still while animations are off, and a lint
//     over src/app and src/packs keeps sin/cos/fmod/% over ImGui::GetTime()
//     (directly or through a variable taken from it) out of the code unless it
//     goes through motion::.
//  A2 colour vision (core/ColourVision.h): simulation keeps white and greys, matches the published matrices on
//     known colours (values worked out independently), and reproduces the classic confusions: a red / green lamp
//     pair collapses for deutan (and less for protan) but not for tritan; blue / yellow and yellow / violet
//     collapse for tritan only. Delta E is CIE76 in CIELAB (sRGB red to black is 117.33).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <string>
#include <vector>
#include "Check.h"
#include "core/ColourVision.h"
#include "core/Motion.h"

using namespace gl;

namespace {

bool near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) <= eps; }

void motionGate() {
  motion::setAnimations(true);
  expect(motion::animationsOn(), "A1: animations on by default after set(true)");
  expect(near(motion::clock(3.25), 3.25), "A1: clock passes time through while on");
  expect(!near(motion::pulse(0.1, 4.0), motion::pulse(0.2, 4.0), 1e-3), "A1: pulse moves while on");
  expect(motion::blink(0.1, 1.0, 0.5) && !motion::blink(0.7, 1.0, 0.5), "A1: blink lit then dark while on");
  expect(near(motion::sweep(1.25, 1.0), 0.25), "A1: sweep is a sawtooth while on");
  expect(motion::dots(0.0, 3.0, 4) == 0 && motion::dots(0.4, 3.0, 4) == 1, "A1: dots count while on");
  expect(near(motion::ease(1.05, 1.0, 0.1), 0.5, 1e-4), "A1: ease runs while on");

  motion::setAnimations(false);
  expect(!motion::animationsOn(), "A1: gate off");
  expect(motion::clock(3.25) == 0.0 && motion::clock(9.0) == 0.0, "A1: clock frozen while off");
  expect(motion::pulse(0.1, 4.0) == 1.0f && motion::pulse(0.37, 4.0) == 1.0f, "A1: pulse at rest while off");
  expect(motion::pulse(0.37, 4.0, 0.25f) == 0.25f, "A1: pulse rest value honoured");
  bool lit = true;
  for (double t = 0; t < 3.0; t += 0.01) lit = lit && motion::blink(t, 1.0, 0.5);
  expect(lit, "A1: blink stays lit while off");
  expect(motion::sweep(0.3, 0.8, 0.35f) == 0.35f && motion::sweep(2.9, 0.8, 0.35f) == 0.35f, "A1: sweep still while off");
  expect(motion::dots(0.0, 3.0, 4) == 3 && motion::dots(5.1, 3.0, 4) == 3, "A1: dots full and still while off");
  expect(motion::ease(1.0, 1.0, 0.18) == 1.0f, "A1: ease jumps to its end while off");
  motion::setAnimations(true);

  // the master switch after the system's reduced-motion preference
  expect(!motion::effective(true, true, true, true, true, true).animations, "A1: reduced motion turns the gate off");
  expect(motion::effective(true, true, true, true, true, false).animations, "A1: default keeps animations");
  // non-finite input never yields a non-finite value
  expect(std::isfinite(motion::pulse(NAN, 4.0)) && std::isfinite(motion::sweep(INFINITY, 1.0)) &&
             std::isfinite(motion::ease(NAN, 0, 1)) && motion::dots(NAN, 3.0, 4) == 3,
         "A1: non-finite times stay finite");
}

// ---- A1 lint ---------------------------------------------------------------------------------
struct Hit {
  std::string file;
  int line;
  std::string text;
};

std::vector<Hit> motionLint(const std::filesystem::path& root) {
  std::vector<Hit> hits;
  const std::regex osc(R"(\b(?:std::)?(?:sin|cos|fmod|sinf|cosf|fmodf)\s*\(|\)\s*%\s*\d)");
  const std::regex asg(R"((\w+)\s*=\s*([^;=][^;]*))");
  const std::regex ident(R"(\b[A-Za-z_]\w*\b)");
  for (const char* sub : {"src/app", "src/packs"}) {
    for (const auto& e : std::filesystem::recursive_directory_iterator(root / sub)) {
      if (!e.is_regular_file()) continue;
      const std::string ext = e.path().extension().string();
      if (ext != ".cpp" && ext != ".h" && ext != ".inc" && ext != ".mm") continue;
      std::ifstream in(e.path());
      std::vector<std::string> lines;
      for (std::string l; std::getline(in, l);) lines.push_back(l);
      std::map<std::string, int> tainted;  // variable -> line it took the clock (a window of 80 lines)
      for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        const std::string& l = lines[static_cast<size_t>(i)];
        const size_t cmt = l.find("//");
        const std::string code = cmt == std::string::npos ? l : l.substr(0, cmt);
        if (code.empty()) continue;
        const bool gated = code.find("motion::") != std::string::npos;
        auto usesClock = [&](const std::string& s) {
          if (s.find("GetTime()") != std::string::npos) return true;
          for (std::sregex_iterator it(s.begin(), s.end(), ident), end; it != end; ++it) {
            auto t = tainted.find(it->str());
            if (t != tainted.end() && i - t->second <= 80) return true;
          }
          return false;
        };
        if (!gated && std::regex_search(code, osc) && usesClock(code))
          hits.push_back({std::filesystem::relative(e.path(), root).generic_string(), i + 1, l});
        std::smatch m;
        if (std::regex_search(code, m, asg) && code.find("==") == std::string::npos) {
          const std::string var = m[1].str(), rhs = m[2].str();
          if (!gated && usesClock(rhs)) tainted[var] = i;
          else tainted.erase(var);  // assigned from something else (a new scope reusing the name)
        }
      }
    }
  }
  return hits;
}

void lintSelfTest() {
  // the lint finds what it is meant to find (a scratch tree)
  const auto dir = std::filesystem::temp_directory_path() / "gl_k475_lint";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir / "src/app");
  std::filesystem::create_directories(dir / "src/packs/x");
  std::ofstream(dir / "src/app/a.cpp") << "float k = std::sin(ImGui::GetTime() * 4.0);\n"
                                          "const double t = ImGui::GetTime();\n"
                                          "const float x = std::fmod(t * 6.0, 1.0);\n"
                                          "const float an = x + 1;\n"
                                          "draw(std::cos(an));\n"
                                          "const float ok = motion::pulse(ImGui::GetTime(), 4.0);\n"
                                          "const double c = motion::clock(ImGui::GetTime());\n"
                                          "draw(std::sin(c));\n"
                                          "if (ImGui::GetTime() - since < 0.5) wait();\n";
  std::ofstream(dir / "src/packs/x/b.cpp") << "int d = static_cast<int>(ImGui::GetTime() * 3.0) % 4;\n";
  const auto hits = motionLint(dir);
  std::vector<int> lines;
  for (const auto& h : hits) lines.push_back(h.line);
  expect(hits.size() == 4, "A1 lint self-test: four ungated clocks found");
  expect(lines.size() == 4 && lines[0] + lines[1] + lines[2] + lines[3] == 1 + 3 + 5 + 1, "A1 lint self-test: the right lines");
  std::filesystem::remove_all(dir);
}

void lintTree() {
  const auto hits = motionLint(GL_SOURCE_DIR);
  for (const auto& h : hits) std::printf("# ungated motion: %s:%d: %s\n", h.file.c_str(), h.line, h.text.c_str());
  expect(hits.empty(), "A1 lint: every clock-driven pulse, blink and sweep goes through motion::");
}

void colourVision() {
  using cvd::Kind;
  using cvd::Rgb;
  const Kind kinds[3] = {Kind::Protan, Kind::Deutan, Kind::Tritan};
  expect(near(cvd::deltaE(Rgb{1, 0, 0}, Rgb{0, 0, 0}), 117.33, 0.05), "A2: delta E is CIE76 in CIELAB (sRGB red to black 117.33)");
  expect(near(cvd::deltaE(Rgb{1, 1, 1}, Rgb{0, 0, 0}), 100.0, 0.05), "A2: white to black is 100");
  for (Kind k : kinds) {
    for (float v : {0.0f, 0.25f, 0.5f, 1.0f}) {
      const Rgb s = cvd::simulate(Rgb{v, v, v}, k);
      expect(near(s.r, v, 0.002) && near(s.g, v, 0.002) && near(s.b, v, 0.002),
             (std::string("A2: ") + cvd::kindName(k) + " keeps a grey of " + std::to_string(v)).c_str());
    }
  }
  struct Known {
    Kind k;
    Rgb in, out;
  };
  const Known known[] = {
      {Kind::Protan, {0.85f, 0.2f, 0.2f}, {0.4008f, 0.3633f, 0.1916f}}, {Kind::Deutan, {0.85f, 0.2f, 0.2f}, {0.5612f, 0.5039f, 0.1730f}},
      {Kind::Tritan, {0.85f, 0.2f, 0.2f}, {0.9360f, 0.0f, 0.2097f}},    {Kind::Protan, {0.2f, 0.3f, 0.9f}, {0.0f, 0.4093f, 0.9186f}},
      {Kind::Deutan, {0.2f, 0.3f, 0.9f}, {0.0f, 0.3421f, 0.8889f}},    {Kind::Tritan, {0.2f, 0.3f, 0.9f}, {0.0f, 0.4635f, 0.5749f}},
  };
  for (const Known& c : known) {
    const Rgb s = cvd::simulate(c.in, c.k);
    expect(near(s.r, c.out.r, 0.0015) && near(s.g, c.out.g, 0.0015) && near(s.b, c.out.b, 0.0015),
           (std::string("A2: ") + cvd::kindName(c.k) + " of (" + std::to_string(c.in.r) + ", " + std::to_string(c.in.g) + ", " +
               std::to_string(c.in.b) + ") is the published matrix's (" + std::to_string(s.r) + ", " + std::to_string(s.g) + ", " +
               std::to_string(s.b) + ")").c_str());
  }
  const Rgb red{0.85f, 0.2f, 0.2f}, green{0.3f, 0.7f, 0.2f}, blue{0.2f, 0.3f, 0.9f}, yellow{0.95f, 0.85f, 0.2f}, ylw{0.95f, 0.9f, 0.3f},
      violet{0.7f, 0.5f, 0.9f};
  const float rg = cvd::deltaE(red, green), by = cvd::deltaE(blue, yellow), yv = cvd::deltaE(ylw, violet);
  expect(cvd::deltaEFor(red, green, Kind::Deutan) < 0.15f * rg, "A2: a red / green lamp pair collapses for deutan");
  expect(cvd::deltaEFor(red, green, Kind::Protan) < 0.5f * rg, "A2: and comes close for protan");
  expect(cvd::deltaEFor(red, green, Kind::Tritan) > 0.9f * rg, "A2: but stays apart for tritan");
  expect(cvd::deltaEFor(blue, yellow, Kind::Tritan) < 0.5f * by && cvd::deltaEFor(ylw, violet, Kind::Tritan) < 0.5f * yv,
         "A2: blue / yellow and yellow / violet collapse for tritan");
  expect(cvd::deltaEFor(blue, yellow, Kind::Deutan) > 0.8f * by && cvd::deltaEFor(ylw, violet, Kind::Deutan) > 0.8f * yv,
         "A2: and stay apart for deutan");
  const Rgb fromImU32 = cvd::fromU32(0xFF3366CCu);  // IM_COL32(0xCC, 0x66, 0x33, 0xFF)
  expect(near(fromImU32.r, 0xCC / 255.0, 1e-6) && near(fromImU32.g, 0x66 / 255.0, 1e-6) && near(fromImU32.b, 0x33 / 255.0, 1e-6),
         "A2: an ImU32 reads as R, G, B from its low bytes");
}

}  // namespace

int main() {
  colourVision();
  motionGate();
  lintSelfTest();
  lintTree();
  return finish();
}
