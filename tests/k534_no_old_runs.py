# Gridline - K-534: no test runs the app in the retired Clips or Smooth layout. Every test script
# (tests/**/*.cmake, *.py, *.sh, *.txt, *.json), the tools the tests run (tools/**) and the CMake
# registrations are read line by line for the forms a layout run takes:
#   - a layout loop or list naming live / logic (foreach(... live ...), ("studio", "live"), "clips;live");
#   - a dev command choosing one: "layout live", "recmore layout logic";
#   - a layout option: -DLAYOUT=live, -DPART=logic, --layout clips, --switch-layout smooth@10;
#   - a run helper given the layout as a bare word: run(<tag> logic ...), settings(<dir> live);
#   - a settings value: "ui.layout" / "keys.profile" / "ui.menuStyle" set to live, logic, clips, smooth,
#     performance or tracks.
# The tests that store an old value on purpose (the K-534 redirect tests, keycaps_app's stored Clips
# shortcut set) are allowed by name below; the C++ unit tests of the Clips/Smooth code itself are not
# runs and go with that code.
#   python3 k534_no_old_runs.py <gridline source dir>
import os
import re
import sys

OLD = r"(?:live|logic|clips|smooth|performance|tracks)"
LAYOUT2 = r"(?:live|logic)"
LAYOUT4 = r"(?:live|logic|clips|smooth)"
FORMS = [
    ("a layout loop", re.compile(r"\bforeach\s*\(\s*\w+\s+(?:IN\s+ITEMS\s+)?[^)]*(?<![\w.-])" + LAYOUT4 + r"(?![\w.-])")),
    # (a quoted "live" that keys a JSON object is the song's own Clips data, not a layout)
    # (nor is a folder of that name: case_dir / "live")
    ("a layout pair", re.compile(r"(?<!/ )(?<!/)[\"'](?:\w+;)*" + LAYOUT2 + r"(?:;[\w.x]+)*[\"'](?!\s*:\s*\{)")),
    ("a layout list", re.compile(r"[\(\[,]\s*[\"']" + LAYOUT2 + r"[\"']\s*[,\)\]]")),
    ("a layout option", re.compile(r"-D(?:LAYOUT|PART)=" + LAYOUT2 + r"\b|--(?:switch-)?layout[\s=\"',]+" + OLD + r"\b")),
    ("a run in the layout", re.compile(r"\b(?:run\w*|settings|cfg\w*|App)\s*\(\s*(?:\S+\s+)?" + LAYOUT2 + r"(?:\s|\))")),
    ("a layout command", re.compile(r"\blayout\s+" + LAYOUT4 + r"\b")),
    ("a layout setting", re.compile(r"(?:ui\.layout|keys\.profile|ui\.menuStyle)\\?[\"']\s*:\s*\\?[\"']" + OLD + r"\\?[\"']")),
]
# (file, why): stores an old value on purpose
ALLOWED = {
    "tests/keycaps_app.cmake": "a stored Clips shortcut set resolves to Studio's (the stored value stays)",
    "tools/k534_snapshot.py": "stores the old values to prove Studio and the Tracker see them the same",
    "tests/fixtures/k616_settings_079_clips.json": "settings as 0.7.9 stored them; read by test_k534_redirect, never run",
    "tests/fixtures/k616_settings_079_smooth.json": "settings as 0.7.9 stored them; read by test_k534_redirect, never run",
}
SKIP_PREFIX = ("tests/k534_", "tests/test_k534_")
EXTS = (".cmake", ".py", ".sh", ".txt", ".json")


def scan(root):
    files = [os.path.join(root, "CMakeLists.txt")]
    for top in ("tests", "tools"):
        for dirpath, dirnames, filenames in os.walk(os.path.join(root, top)):
            dirnames[:] = [d for d in dirnames if not d.startswith(".") and d != "__pycache__"]
            files += [os.path.join(dirpath, n) for n in filenames if n.endswith(EXTS)]
    hits = []
    for path in files:
        rel = os.path.relpath(path, root).replace(os.sep, "/")
        if rel.startswith(SKIP_PREFIX) or rel in ALLOWED:
            continue
        try:
            text = open(path, encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        for n, line in enumerate(text.splitlines(), 1):
            code = line.split("#", 1)[0] if path.endswith((".cmake", ".txt", ".py", ".sh")) else line
            for what, rx in FORMS:
                if rx.search(code):
                    hits.append("%s:%d: %s: %s" % (rel, n, what, line.strip()[:160]))
                    break
    return len(files), hits


def main(root):
    count, hits = scan(root)
    if count < 100:
        print("FAIL: only %d files found under %s (wrong folder?)" % (count, root))
        return 1
    for h in hits:
        print("FAIL: a Clips/Smooth run: " + h)
    print("%d files read, %d lines name a Clips/Smooth run" % (count, len(hits)))
    return 1 if hits else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
