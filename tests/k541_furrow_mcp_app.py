# Gridline - K-541: Furrow's window as an assistant sees it: over MCP (ui_controls, ui_set), in the real app.
#   1. each page lists its switches, choices and knobs by path, with name, value, text and range or options, and no two
#      share a path;
#   2. ui_set sets a knob, a choice by the name of its option and a switch, and each is one undo step: three undos bring
#      the plugin back to where it was, and each reads back by its path;
#   3. a path the page does not show is refused.
# (Every setting, also those behind the window's menus, is reached by set_parameter: test_furrow_mcp.)
#   python3 -I k541_furrow_mcp_app.py <gridline-app> <song.gridline.json> <out dir>
import json, os, shutil, subprocess, sys

APP, SONG, OUT = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, "home")), os.makedirs(os.path.join(OUT, "cfg", "gridline"))
failures = 0


def check(ok, what):
    global failures
    print(("ok - " if ok else "FAIL - ") + what)
    failures += 0 if ok else 1


song = json.load(open(SONG, encoding="utf-8"))
slots = song["mixer"][0]["slots"]
while len(slots) < 7:
    slots.append({"enabled": True, "mix": 1, "plugin": {"type": "", "params": []}})
slots[6] = {"enabled": True, "mix": 1, "plugin": {"type": "gl.furrow", "params": []}}
start = os.path.join(OUT, "start.gridline.json")
json.dump(song, open(start, "w", encoding="utf-8"))
json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True}}, open(os.path.join(OUT, "cfg", "gridline", "settings.json"), "w"))
at = "fxEditor[#mixer:%s/slot:7]/furrow" % song["mixer"][0]["id"]


def call(frame, tool, **args):
    return "%d mcp call %s %s\n" % (frame, tool, json.dumps(args).replace('"', "'"))


def page(frame, k):
    return "%d atpath %s/page[#option:%d]\n%d down 0\n%d up 0\n" % (frame, at, k, frame + 2, frame + 4)


saved = [os.path.join(OUT, "s%d.gridline.json" % k) for k in range(3)]
script = "5 typing off\n" + call(20, "ui_controls", path=at)
script += call(40, "ui_controls", path=at) + page(44, 1) + call(60, "ui_controls", path=at) + page(64, 2) + call(80, "ui_controls", path=at) + page(84, 0)
script += "100 save \"%s\"\n" % saved[0]
script += call(110, "ui_set", path=at + "/focus", value=440) + call(114, "ui_set", path=at + "/motion", option="Shift") + call(118, "ui_set", path=at + "/feedback", value=True)
script += call(124, "ui_controls", path=at) + "128 save \"%s\"\n" % saved[1]
script += call(134, "ui_set", path=at + "/effects/drive/amount", value=12)  # (the other page's)
script += "140 undo\n142 undo\n144 undo\n150 save \"%s\"\n" % saved[2]
open(os.path.join(OUT, "in.txt"), "w").write(script)
env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
p = subprocess.run([APP, start, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--fx", "0", "6", "--size", "1500x1000", "--frames", "160", "--dev-input", os.path.join(OUT, "in.txt")],
                   env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
open(os.path.join(OUT, "run.log"), "w").write(p.stdout)
check(p.returncode == 0 and "not shown" not in p.stdout, "the app ran its script (%d)" % p.returncode)
answers = {"ui_controls": [], "ui_set": []}
for line in p.stdout.splitlines():
    for tool, got in answers.items():
        if line.startswith("MCP RESULT %s " % tool):
            got.append(json.loads(line.split(" ", 3)[3]).get("result", {}))
lists = [{c["path"][len(at) + 1:]: c for c in r.get("structuredContent", {}).get("controls", [])} for r in answers["ui_controls"][-4:]]
total = [r.get("structuredContent", {}).get("total") for r in answers["ui_controls"][-4:]]
check(len(lists) == 4 and len(answers["ui_set"]) == 4, "every call was answered (%d, %d)" % (len(answers["ui_controls"]), len(answers["ui_set"])))
if len(lists) == 4 and len(answers["ui_set"]) == 4:
    for name, k, some in (("Notches", 0, ("motion", "focus", "pinch", "layers", "feedback", "keepLows", "mix", "output")),
                          ("Effects", 1, ("effects/filter/on", "effects/drive/amount", "effects/span/depth", "effects/eq/bell")),
                          ("Trigger", 2, ("trigger/source", "trigger/sensitivity", "trigger/follow"))):
        lost = [s for s in some if s not in lists[k]]
        bad = [q for q, c in lists[k].items() if not c.get("name") or not c.get("text") or "value" not in c or not (c.get("options") if c["kind"] == "choice" else c.get("max", 0) > c.get("min", 0))]
        check(not lost and not bad and total[k] == len(lists[k]), "%s: its %s controls have a path of their own, a name, a value and a range (missing %s, incomplete %s)" % (name, total[k], lost, bad))
    after = lists[3]
    sets = [not r.get("isError") for r in answers["ui_set"]]
    check(sets[:3] == [True] * 3 and abs(after["focus"]["value"] - 440) < 0.01 and after["motion"]["text"] == "Shift" and after["feedback"]["value"] == 1,
          "Focus, Glide / Shift and Feedback are set and read back (%s, %s, %s)" % (after["focus"]["text"], after["motion"]["text"], after["feedback"]["text"]))
    check(not sets[3], "a knob of the page that is not open is refused")
plugins = [json.load(open(s, encoding="utf-8"))["mixer"][0]["slots"][6]["plugin"] if os.path.exists(s) else None for s in saved]
check(None not in plugins and plugins[1] != plugins[0] and plugins[2] == plugins[0], "three undos take the three back")
print("%d failed" % failures)
sys.exit(1 if failures else 0)
