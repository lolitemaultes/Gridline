// Gridline — the credits: the README's Credits section and the About window (app/Credits.h) name the same people.
// Run from the source folder (ctest sets it).
#include <fstream>
#include <sstream>
#include <string>
#include "Check.h"
#include "app/Credits.h"

int main() {
  using namespace gl;
  std::ifstream in("README.md", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  const std::string all = ss.str();
  const size_t at = all.find("\n## Credits\n"), end = all.find("\n## ", at == std::string::npos ? 0 : at + 5);
  expect(at != std::string::npos && end != std::string::npos, "the README has a Credits section");
  const std::string sec = at == std::string::npos ? "" : all.substr(at, end - at);
  expect(sec.find("https://github.com/lolitemaultes/Gridline/graphs/contributors") != std::string::npos, "it links to the contributors");
  size_t last = 0;
  for (const credits::Person& c : credits::kContributors) {
    const std::string row = c.github ? std::string("- [") + c.name + "](https://github.com/" + c.handle + ")"
                                     : std::string("- ") + c.name + " (" + c.handle + ")";
    const size_t p = sec.find(row);
    expect(p != std::string::npos && p > last, (std::string("contributor, in order: ") + c.handle).c_str());
    if (p != std::string::npos) last = p;
  }
  size_t people = 0;
  for (size_t p = sec.find("\n- "); p != std::string::npos; p = sec.find("\n- ", p + 1)) ++people;
  expect(people == std::size(credits::kContributors), "the README lists the About window's contributors and no others");
  expect(sec.find(credits::kTestersTitle) != std::string::npos, "the testers' heading reads the same");
  size_t rows = 0;
  for (size_t p = sec.find("\n| "); p != std::string::npos; p = sec.find("\n| ", p + 1)) ++rows;
  expect(rows == 1 + std::size(credits::kTesters), "the README's table has the About window's testers and no others");
  for (const credits::Person& t : credits::kTesters) {
    const size_t p = sec.find(std::string("| ") + t.name + " | " + t.handle + " |");
    expect(p != std::string::npos && p > last, (std::string("tester, in order: ") + t.handle).c_str());
    if (p != std::string::npos) last = p;
  }
  return finish();
}
