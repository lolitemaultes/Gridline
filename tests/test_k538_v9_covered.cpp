// Gridline - K-472 V9: after a crash, a version kept before the crash covers its step in "Before the crash", also
// when it was kept after the last recovery copy and nothing changed after it (the copy is not rewritten then).
#include "Check.h"
#include "core/SessionView.h"

using namespace gl;
using sessionview::KeptVersion;
using sessionview::Step;

int main() {
  const std::vector<Step> steps = {{"Add note", 1000}, {"Move clip", 1002}};
  // The live copy written at 1003 (after the last edit); the crash at 1600.
  {
    auto c = sessionview::coveredSteps(steps, 1003, 1600, {{"v1", 1003, 2}});
    expect(c.size() == 2 && c[1] == "v1" && c[0].empty(), "a version kept with the copy covers its step");
  }
  {
    auto c = sessionview::coveredSteps(steps, 1003, 1600, {{"v2", 1010, 2}});
    expect(c.size() == 2 && c[1] == "v2", "a version kept after the last copy, before the crash, covers its step");
  }
  {
    auto c = sessionview::coveredSteps(steps, 1003, 1600, {{"v3", 1700, 2}});
    expect(c.size() == 2 && c[1].empty(), "a version kept after the crash (another session) covers nothing");
  }
  {
    auto c = sessionview::coveredSteps(steps, 1003, 1600, {{"v4", 900, 1}});
    expect(c.size() == 2 && c[0].empty(), "a version kept before the first step covers nothing");
  }
  {
    auto c = sessionview::coveredSteps(steps, 1003, 1600, {{"v5", 1010, 3}, {"v6", 1010, 0}, {"v7", 1010, -1}});
    expect(c.size() == 2 && c[0].empty() && c[1].empty(), "an undo position outside the list covers nothing");
  }
  {
    auto c = sessionview::coveredSteps(steps, 1003, 1600, {{"a", 1001, 1}, {"b", 1500, 1}});
    expect(c.size() == 2 && c[0] == "b", "a later version wins");
  }
  {
    auto c = sessionview::coveredSteps(steps, 1003, 0, {{"v8", 1004, 2}, {"v9", 1010, 2}});
    expect(c.size() == 2 && c[1] == "v8", "crash time unknown: up to a second past the copy, as before");
  }
  {
    auto c = sessionview::coveredSteps({}, 1003, 1600, {{"v", 1010, 1}});
    expect(c.empty(), "no steps: nothing covered");
  }
  return finish();
}
