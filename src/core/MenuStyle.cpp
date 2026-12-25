// Gridline - menu bar styles of the layout presets (K-79). See MenuStyle.h.
#include "MenuStyle.h"
#include "I18n.h"

namespace gl::menustyle {

using i18n::N_;

const std::vector<Menu>& menus(layout::Preset style) {
  using B = Block;
  static const std::vector<Menu> studio = {
      {N_("File"), {{B::File}}},       {N_("Edit"), {{B::Edit}}},       {N_("Add"), {{B::Add}}},   {N_("Patterns"), {{B::Patterns}}},
      {N_("View"), {{B::View}}},       {N_("Options"), {{B::Options}}}, {N_("Tools"), {{B::Tools}}}, {N_("Help"), {{B::Help}}},
  };
  // Tracker: File, Edit, View (the pages and header screens first, as the header names them; the
  // other windows and panels in a submenu), Pattern, Song (where the song plays, its modes, what
  // can be added), Options (with recording and the metronome), Tools, Help.
  static const std::vector<Menu> tracker = {
      {N_("File"), {{B::File}}},
      {N_("Edit"), {{B::TrackerEdit}}},
      {N_("View"), {{B::Pages}, {B::TrackerView, N_("Windows and panels")}}},
      {N_("Pattern"), {{B::TrackerPattern}, {B::Patterns}}},
      {N_("Song"), {{B::Navigate}, {B::Add, N_("Add")}}},
      {N_("Options"), {{B::Options}, {B::Record, N_("Recording and metronome")}}},
      {N_("Tools"), {{B::Tools}}},
      {N_("Help"), {{B::Help}}},
  };
  switch (style) {
    case layout::Preset::Tracker: return tracker;
    default: return studio;
  }
}

const std::vector<Block>& studioBlocks() {
  static const std::vector<Block> b = {Block::File, Block::Edit, Block::Add, Block::Patterns, Block::View, Block::Options, Block::Tools, Block::Help};
  return b;
}

bool reaches(layout::Preset style, Block block) {
  for (const Menu& m : menus(style))
    for (const Item& i : m.items)
      if (i.block == block || (i.block == Block::TrackerEdit && block == Block::Edit) ||  // K-106: Studio's Edit and View commands, regrouped
          (i.block == Block::TrackerView && block == Block::View))
        return true;
  return false;
}

}  // namespace gl::menustyle
