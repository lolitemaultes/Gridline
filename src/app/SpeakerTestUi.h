// Gridline - the Test speakers row of Settings > Audio (GitHub #114).
#pragma once

namespace gl {
class App;
}

namespace gl::speakertestui {

void row(App& a);
// Once per frame, after the settings: the tone ends when its buttons are no longer on screen.
void tick(App& a);
// "speakertest state": what plays and the buttons' centres, to stdout.
void devCommand(App& a, int frame);

}  // namespace gl::speakertestui
