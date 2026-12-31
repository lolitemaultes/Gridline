// Gridline - K-472 V4: the History window's Versions data (core/VersionRows.h): the row icon of each kind of version,
// the scrubber marks of this session's versions, and the diff cache (worked out on a worker, kept by version id,
// asked again only when the project changes; an older answer never replaces a newer one).
#include <atomic>
#include <memory>
#include <string>
#include "../Check.h"
#include "core/VersionRows.h"

using namespace gl;
using namespace gl::versions;

int main() {
  const int64_t now = 2000000000;
  auto ver = [](const char* reason, int64_t t, int64_t undo, bool pinned = false) {
    Version v;
    v.id = std::string(reason) + std::to_string(t);
    v.reason = reason, v.time = t, v.undoPos = undo, v.pinned = pinned;
    return v;
  };
  expect(iconFor(ver(kTimed, 1, 0), now) == RowIcon::Clock && iconFor(ver(kAutosave, 1, 0), now) == RowIcon::Clock, "while you worked: clock");
  expect(iconFor(ver(kSave, 1, 0), now) == RowIcon::Save, "saved: save");
  expect(iconFor(ver(kBefore, 1, 0), now) == RowIcon::Shield && iconFor(ver(kPreRestore, 1, 0), now) == RowIcon::Shield &&
             iconFor(ver(kPreUpgrade, 1, 0), now) == RowIcon::Shield,
         "kept before a change: shield");
  expect(iconFor(ver(kManual, 1, 0), now) == RowIcon::Flag && iconFor(ver(kManual, 1, 0, true), now) == RowIcon::Flag, "kept by hand: flag, pinned or not");
  expect(iconFor(ver(kTimed, 1, 0, true), now) == RowIcon::Clock && iconFor(ver(kPreUpgrade, 1, 0, true), now) == RowIcon::Shield,
         "the glyph says why it was written, never whether it is kept (the row's keep toggle says that)");
  expect(iconFor(ver(kRecovered, 1, 0, true), now) == RowIcon::Warning, "found after a crash: warning (even pinned)");

  const std::vector<Version> v = {ver(kTimed, 100, 2), ver(kSave, 200, 5), ver(kTimed, 300, 9), ver(kTimed, 50, 1)};
  const auto marks = sessionMarks(v, 90, 6, now);
  expect(marks.size() == 2 && marks[0].undoPos == 2 && marks[1].undoPos == 5 && marks[1].icon == RowIcon::Save,
         "scrubber marks: this session's versions within the history");

  std::atomic<int> calls{0};
  DiffCache dc([&](const std::string& id, const Song& cur) {
    ++calls;
    return id + " vs " + std::to_string(cur.tempo);
  });
  int copies = 0;
  auto song = [&](double tempo) {
    return [&copies, tempo] {
      ++copies;
      auto s = std::make_shared<Song>();
      s->tempo = tempo;
      return std::shared_ptr<const Song>(s);
    };
  };
  expect(dc.get("a", 1, song(120)).empty(), "first ask: nothing yet");
  expect(dc.get("b", 1, song(120)).empty(), "a second id the same revision");
  dc.drain(2000);
  expect(dc.ready("a", 1) && dc.get("a", 1, song(120)) == "a vs 120.000000", "worked out on the worker");
  expect(copies == 1, "one song copy per revision, shared by the ids");
  const int before = calls.load();
  dc.get("a", 1, song(120));
  dc.drain(2000);
  expect(calls.load() == before, "kept: not worked out again for the same revision");
  expect(dc.get("a", 2, song(130)) == "a vs 120.000000", "a new revision: the old summary shows meanwhile");
  dc.drain(2000);
  expect(dc.get("a", 2, song(130)) == "a vs 130.000000", "then the new one");
  dc.forget("a");
  expect(!dc.ready("a", 2), "a deleted version is forgotten");
  // The protection glyph.
  expect(guardState(false, 0, "") == Guard::Hidden, "guard: hidden while the project is untouched");
  expect(guardState(true, 0, "") == Guard::Protected, "guard: protected once touched");
  expect(guardState(false, 1, "") == Guard::Failed && guardState(true, 0, "disk full") == Guard::Failed,
         "guard: a failed version or recovery copy shows even untouched");
  // The collaborators named in "Restore for everyone".
  expect(nameList({}, "and", "%d others").empty(), "names: none");
  expect(nameList({"Sam"}, "and", "%d others") == "Sam", "names: one");
  expect(nameList({"Sam", "Kai"}, "and", "%d others") == "Sam and Kai", "names: two");
  expect(nameList({"Sam", "Kai", "Ana"}, "and", "%d others") == "Sam, Kai and Ana", "names: three");
  expect(nameList({"Sam", "Kai", "Ana", "Bo"}, "and", "%d others") == "Sam, Kai, Ana and Bo", "names: four (the most named)");
  expect(nameList({"Sam", "Kai", "Ana", "Bo", "Cy", "Di"}, "and", "%d others") == "Sam, Kai, Ana and 3 others", "names: past four, the rest counted");
  // A version as a line of words.
  expect(summaryLine("Kept by hand", "kept by hand", true, true, "kept") == "Kept by hand", "line: kept by hand says it once (no repeated label, no kept tag)");
  expect(summaryLine("Saved", "change parameter", false, false, "kept") == "Saved \xC2\xB7 change parameter", "line: why and the last edit");
  expect(summaryLine("Before the format upgrade", "the file as it was", true, false, "kept") == "Before the format upgrade \xC2\xB7 the file as it was \xC2\xB7 kept",
         "line: another reason, kept: the kept tag stays");
  // A row's last edit, written as the other lists write it.
  expect(lastEditText("Kept by hand", "kept by hand") == "Kept by hand", "last edit: kept by hand is written as its reason (capital K)");
  expect(lastEditText("Saved", "") == "Saved", "last edit: none, the reason");
  expect(lastEditText("Saved", "change parameter") == "change parameter", "last edit: the edit's label");
  expect(iconFor(ver(kCollabLeave, 1, 0), now) == RowIcon::Shield, "kept before leaving a shared project: shield");
  return finish();
}
