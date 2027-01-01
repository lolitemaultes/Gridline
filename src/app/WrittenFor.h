// Gridline — K-560: how a part can be written: higher or lower than it sounds, as the players of these instruments read it.
// The Score's menu and the Sheet music window offer the same.
#pragma once
#include "../core/I18n.h"

namespace gl {

struct WrittenFor {
  const char* name;
  const char* brief;
  const char* title;  // a part's name on its page; empty: the name alone
  int semitones;
};
inline constexpr WrittenFor kWrittenFor[] = {  // the first: as it sounds
    {i18n::N_("As it sounds"), i18n::N_("As it sounds"), "", 0},
    {i18n::N_("In B\xE2\x99\xAD: clarinet, trumpet"), i18n::N_("B\xE2\x99\xAD instrument"), i18n::N_("%s in B\xE2\x99\xAD"), 2},
    {i18n::N_("In F: horn"), i18n::N_("F instrument"), i18n::N_("%s in F"), 7},
    {i18n::N_("In E\xE2\x99\xAD: alto saxophone"), i18n::N_("E\xE2\x99\xAD instrument"), i18n::N_("%s in E\xE2\x99\xAD"), 9},
    {i18n::N_("In low B\xE2\x99\xAD: tenor saxophone, bass clarinet"), i18n::N_("Low B\xE2\x99\xAD instrument"), i18n::N_("%s in B\xE2\x99\xAD"), 14},
    {i18n::N_("In low E\xE2\x99\xAD: baritone saxophone"), i18n::N_("Low E\xE2\x99\xAD instrument"), i18n::N_("%s in E\xE2\x99\xAD"), 21},
    {i18n::N_("An octave higher: guitar, bass"), i18n::N_("An octave higher"), "", 12},
    {i18n::N_("An octave lower: piccolo, xylophone"), i18n::N_("An octave lower"), "", -12}};

}  // namespace gl
