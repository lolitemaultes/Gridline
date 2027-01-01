// Gridline - the "Keep this change?" dialog (J-77) and the settings that use
// it. See DisplayConfirm.h for the flow.
#pragma once
#include <string>
#include "DisplayConfirm.h"

struct ImFont;
namespace gl {
class App;
}

namespace gl::ui {

// Starts confirming a change (Keep / Revert, before / after, countdown).
void confirmDisplayChange(App& a, dispconf::Change c);
// Per frame (drawDialogs): the dialog and its countdown.
void drawDisplayConfirm(App& a);

// The wired settings.
void confirmScale(App& a, double to);                                   // interface size (preview first)
void confirmLayoutReset(App& a);                                        // default window layout (preview first)
// Theme: `before` taken with dispconf::take(settings, themeKeys()) before the edit;
// the edit is already in the settings (and on screen).
void confirmTheme(App& a, const dispconf::Snapshot& before, const char* what);
void confirmLanguage(App& a, const std::string& code);                  // applied at once, bilingual buttons
// K-545i: a language's name as the interface can draw it: its own script ("日本語") when the current font has every
// glyph of it, else its English name ("Japanese"), never "???" (a computer without a CJK font).
std::string languageShown(const std::string& code, const std::string& name, ImFont* font = nullptr);  // (null: the current font)
// True when `font` (null: the current one) has a glyph for every character of `text`.
bool drawsWhole(const std::string& text, ImFont* font = nullptr);
// Audio output: sample rate / buffer (`before` = take(settings, audioKeys()), edit already written)
void confirmAudio(App& a, const dispconf::Snapshot& before);
void confirmAudioDevice(App& a, const std::string& device);             // "" = system default

}  // namespace gl::ui
