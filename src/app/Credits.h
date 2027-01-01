#pragma once
// The people named in the About window and in the README's Credits section (tests/test_credits.cpp keeps the two the same).
namespace gl {
namespace credits {

struct Person {
  const char* name;    // as they write it
  const char* handle;  // their handle, as given
  bool github = true;  // the handle is a GitHub name, so the README links to it
};

inline constexpr Person kContributors[] = {
    {"Leslie Moulatt", "lolitemaultes"},
    {"Claude", "claude"},
    {"donmakarona", "donmakarona"},
    {"PopcornPanda", "PopcornPanda"},
    {"990x", "990x4445", false},
    {"Renfeld", "secretghost1911", false},
};

inline constexpr const char* kTestersTitle = "Active beta testers and bug fixers on the Gridline committee";
inline constexpr Person kTesters[] = {
    {"nyzx!", "nyzinux"},
    {"\xE7\x89\x9B\xE7\x89\x9B", "westley87"},
    {"IcedQuinn", "icedquinn"},
    {"Alexander Timothy", "alexanderthegreatless"},
    {"DigiCak3\xE2\x9A\x93", "digicak3"},
    {"d.j\xC3\xA4ger", "theaussiecommie"},
};

}  // namespace credits
}  // namespace gl
