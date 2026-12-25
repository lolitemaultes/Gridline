// Gridline - K-475 A9: Settings > Accessibility. Each item is plain and per person (never in a project, never synced):
// the keyboard model's hints and outline, the high-contrast theme and reduced motion (shortcuts to the same settings
// the Theme and Interface pages keep), and whether collaborators' edits are announced.
#include <algorithm>
#include "../core/I18n.h"
#include "../core/Settings.h"
#include "App.h"
#include "DialogLayout.h"
#include "DisplayConfirmUi.h"
#include "SettingsPages.h"
#include "SmoothScrollUi.h"
#include "Theme.h"
#include "ThemeSettings.h"
#include "Widgets.h"

namespace gl {

namespace {
void formLabel(const char* label, float x = 168.0f) { ui::FormLabelFit(i18n::tr(label), x, theme::pal().textDim); }
}  // namespace

void accessibilitySettingsPage(App& a, float fieldW) {
  (void)fieldW;
  Settings& st = a.settings;
  ui::BeginSection("KEYBOARD");
  {
    formLabel("Key hints");
    bool on = st.getBool("a11y.keyHints");
    if (ImGui::Checkbox(i18n::tr("Name the keys of the control that has focus"), &on)) st.set("a11y.keyHints", on);
    ui::Hint("While you move between controls with the keyboard (Ctrl+F6, then Tab), the hint bar says which keys work on the "
             "control that has focus");
    formLabel("Focus outline");
    static const char* const widths[] = {i18n::N_("2 px"), i18n::N_("3 px"), i18n::N_("4 px")};
    static const char* const widthHints[] = {i18n::N_("A thin outline round the focused pane and control"),
                                             i18n::N_("A wider outline, easier to find"), i18n::N_("The widest outline")};
    int w = std::clamp(static_cast<int>(st.getNumber("a11y.focusWidth")), 2, 4) - 2;
    if (ui::Segmented("a11yfocuswidth", widths, 3, &w, 0, 0, widthHints)) st.set("a11y.focusWidth", static_cast<double>(w + 2));
  }
  ui::EndSection();
  ui::BeginSection("SEEING");
  {
    formLabel("High contrast");
    const theme::Mode mode = theme::modeFromSettings(st);
    bool high = theme::isHigh(mode);
    if (ImGui::Checkbox(i18n::tr("Use the high-contrast theme"), &high)) {
      const dispconf::Snapshot before = dispconf::take(st, dispconf::themeKeys());
      const bool dark = theme::isDark();
      theme::modeToSettings(high ? (dark ? theme::Mode::HighDark : theme::Mode::HighLight) : (dark ? theme::Mode::Dark : theme::Mode::Light), st);
      theme::applyFromSettings(st, true);
      ui::confirmTheme(a, before, "Theme");
    }
    ui::Hint("Black or white faces, white or black text and outlined controls. Settings > Theme has its dark and light variants");
    formLabel("Motion");
    const bool system = scrollui::systemReducedMotion();
    ImGui::BeginDisabled(system);
    bool reduce = system || !st.getBool("ui.animations");
    if (ImGui::Checkbox(i18n::tr("Reduce motion"), &reduce)) st.set("ui.animations", !reduce);
    ImGui::EndDisabled();
    ui::Hint(system ? "The system asks for reduced motion, so Gridline keeps still (the same switch as Interface > Animations)"
                    : "Pulses, blinks, fades and glides keep still; meters and the playhead still move. The same switch as "
                      "Interface > Animations");
  }
  ui::EndSection();
  ui::BeginSection("ANNOUNCEMENTS");
  {
    formLabel("Collaborators");
    bool on = st.getBool("a11y.announceCollab");
    if (ImGui::Checkbox(i18n::tr("Announce collaborators' edits"), &on)) st.set("a11y.announceCollab", on);
    ui::Hint("A screen reader says who edited what in a shared project (\"Sam edited the playlist\"). Off by default: it can be "
             "a lot to listen to");
  }
  ui::EndSection();
}

}  // namespace gl
