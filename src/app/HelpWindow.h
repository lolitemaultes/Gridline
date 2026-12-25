// Gridline — K-482 H6: the Help window (HELP_PLAN §5.4). Search every help topic (words, #tags, >commands,
// paths), browse by window, read a topic beside the list. It only reads: it never changes the song.
#pragma once
#include <string>

namespace gl {
class App;
namespace helpwindow {

void open(const std::string& topicId = {});  // opens it (on that topic, when given)
void close();
bool isOpen();
void windowGone();  // K-621: a plugin window closes (its ImGui context is current): its Help window goes with it
void setQuery(const std::string& q);
// Where a topic lives, as the window's list shows it ("Mixer", "Command", "Control type"); the palette's Help rows.
std::string placeName(const std::string& topicId);  // the search field's text
// Its longer form ("Mixer > Inspector > Sends"), for topics whose name and place are the same as another's; a page's own
// topic: what it is ("Window").
std::string longPlaceName(const std::string& topicId, const char* separator);
void frameBegin();  // after keys::escapeFrameBegin: Esc goes Back, then clears the search
void draw(App& a);

void setSize(float w, float h);
void toggleTags();  // dev: "+N more" (every tag shown, wrapped) or back  // dev: the window's size (the narrow column, the minimum width)
// Dev (tests): "open query \"…\" results N topic <id>" or "closed".
std::string describe();

}  // namespace helpwindow
}  // namespace gl
