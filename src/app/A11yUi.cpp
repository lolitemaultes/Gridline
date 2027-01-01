// Gridline - K-475: accessibility in the interface (see A11yUi.h).
#include "A11yUi.h"
#include "../core/A11y.h"
#include "../core/I18n.h"
#include "App.h"
#include "DisplayConfirmUi.h"
#include "ThemeSettings.h"

namespace gl::a11yui {

void offerHighContrast(App& a, bool automated) {
  const bool high = theme::isHigh(theme::modeFromSettings(a.settings));
  if (!a11y::shouldOfferHighContrast(theme::systemPrefersHighContrast(), high, a.settings.getBool("a11y.highContrastOffered"), automated))
    return;
  a.settings.set("a11y.highContrastOffered", true);  // offered once, whatever the answer
  std::vector<Toast::Action> acts{{i18n::N_("Use high contrast"),
                                   [&a] {
                                     const dispconf::Snapshot before = dispconf::take(a.settings, dispconf::themeKeys());
                                     theme::modeToSettings(theme::isDark() ? theme::Mode::HighDark : theme::Mode::HighLight, a.settings);
                                     theme::applyFromSettings(a.settings);
                                     ui::confirmTheme(a, before, "Theme");
                                   }},
                                  {i18n::N_("Not now"), [] {}}};
  a.notifyAction(i18n::N_("Your system asks for high contrast. Gridline has a high-contrast theme: use it now? "
                          "(Settings > Appearance > Theme)"),
                 std::move(acts), 60.0);
}

}  // namespace gl::a11yui
