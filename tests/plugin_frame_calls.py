#!/usr/bin/env python3
"""K-621: every call the application makes once a frame (src/app/main.cpp) is made by the plugin window's
frame or its housekeeping (src/plugin/PluginFrame.cpp, PluginCore.cpp), or stands in tests/plugin_frame_left_out.tsv with the reason.

    plugin_frame_calls.py <gridline source folder>            the check
    plugin_frame_calls.py <gridline source folder> --list     the calls that are missing in the plugin
    plugin_frame_calls.py --self-test                         the check on made-up sources

Compared by name, not by place or order. A line of the list fails as well once it is out of date: the
plugin makes the call, or the application no longer does. Calls that only a developer switch makes
(their statement names a dev variable) are not looked for.
"""
import re
import sys
from pathlib import Path

CALL = re.compile(r"(?<![\w.>:])((?:[a-z]\w*::)+\w+|app\.(?:\w+\.)*\w+|(?:draw|handle|pump|poll|publish|pointer|release|arm|install|open)[A-Z]\w*)\s*\(")
OTHERS = ("std::", "fs::", "gl::", "prof::", "fstats::", "theme::", "alignaudit::", "idsweep::", "devstress::", "i18n::", "platform::")
FRAME = ("app.tick(now)", "ImGui::Render()")


def clean(text):
    """The text without comments; strings emptied; line breaks kept."""
    def one(m):
        s = m.group(0)
        if s.startswith("/"):
            return "\n" * s.count("\n") or " "
        return '""' if s.startswith('"') else "' '"
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'', one, text, flags=re.S)


def calls(code):
    return {m.group(1) for m in CALL.finditer(code) if not m.group(1).startswith(OTHERS)}


def without_dev(code):
    """Drops every `if (…dev…)` with its statement or block."""
    out, i = [], 0
    for m in iter(lambda: re.compile(r"\bif (?:constexpr )?\(").search(code, i), None):
        out.append(code[i:m.start()])
        j = close(code, m.end() - 1, "()")
        cond = code[m.end():j]
        if not re.search(r"\b(?:g?[dD]ev[A-Z]\w*|crashForce\w*|crashTest\w*|shotPath|auditStillClock|alignFrame|stillClock)\b", cond):
            out.append(code[m.start():m.end()])
            i = m.end()
            continue
        k = j + 1
        while code[k].isspace():
            k += 1
        i = close(code, k, "{}") + 1 if code[k] == "{" else code.index(";", k) + 1
    return "".join(out) + code[i:]


def close(code, at, pair):
    depth = 0
    for k in range(at, len(code)):
        if code[k] == pair[0]:
            depth += 1
        elif code[k] == pair[1]:
            depth -= 1
            if not depth:
                return k
    raise SystemExit("plugin_frame_calls: unbalanced " + pair)


def app_calls(main_cpp):
    code = clean(main_cpp)
    a = code.index(FRAME[0])
    return calls(without_dev(code[a:code.index(FRAME[1], a)]))


def plugin_calls(frame_cpp):
    return calls(re.sub(r"\ba\.(?=\w)", "app.", clean(frame_cpp)))  # (PluginCore.cpp's name for the App)


def read_list(text):
    rows, bad = {}, []
    for n, line in enumerate(text.splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        name, _, why = line.partition("\t")
        if len(why.strip()) < 8:
            bad.append(f"line {n}: {name}: no reason given")
        if name in rows:
            bad.append(f"line {n}: {name}: listed twice")
        rows[name] = why.strip()
    return rows, bad


def check(app, plugin, rows):
    out = [f"{n}: the application calls it every frame, the plugin window does not "
           f"(add the call to src/plugin/PluginFrame.cpp, or a reason to tests/plugin_frame_left_out.tsv)"
           for n in sorted(app - plugin - rows.keys())]
    out += [f"{n}: listed as left out, but the plugin window calls it: remove the line" for n in sorted(rows.keys() & plugin)]
    out += [f"{n}: listed as left out, but the application no longer calls it: remove the line" for n in sorted(rows.keys() - app - plugin)]
    return out


def self_test():
    main = '''app.tick(now); a::one(); // b::comment()
      if (devX > 0) { c::dev(); } if (gDevY) d::dev(); if (x) { e::two(); } f("g::text()"); drawIt(app); app.home.show(); std::move(q); ImGui::Render(); h::after();'''
    app = app_calls(main)
    ok = [(app == {"app.tick", "a::one", "e::two", "drawIt", "app.home.show"}, "the calls of the frame, without comments, texts and dev switches"),
          (len(check(app, {"app.tick", "a::one", "drawIt", "app.home.show"}, {})) == 1, "a missing call fails"),
          (not check(app, {"app.tick", "a::one", "drawIt", "app.home.show"}, {"e::two": "x"}), "a missing call with a reason passes"),
          (len(check(app, app, {"e::two": "x"})) == 1, "a reason for a call that is made fails"),
          (len(check(app, app, {"z::gone": "x"})) == 1, "a reason for a call that is gone fails"),
          (len(read_list("# c\na::b\t\nc::d\tlong enough\nc::d\tlong enough\n")[1]) == 2, "an empty reason and a double line fail")]
    for good, name in ok:
        print(("ok - " if good else "not ok - ") + name)
    return 0 if all(g for g, _ in ok) else 1


def main():
    if sys.argv[1:] == ["--self-test"]:
        return self_test()
    root = Path(sys.argv[1])
    app = app_calls((root / "src/app/main.cpp").read_text(encoding="utf-8"))
    plugin = plugin_calls("\n".join((root / f).read_text(encoding="utf-8") for f in ("src/plugin/PluginFrame.cpp", "src/plugin/PluginCore.cpp")))
    if "--list" in sys.argv:
        print("\n".join(sorted(app - plugin)))
        return 0
    rows, bad = read_list((root / "tests/plugin_frame_left_out.tsv").read_text(encoding="utf-8"))
    bad += check(app, plugin, rows)
    print("\n".join(bad) if bad else f"plugin_frame_calls: {len(app)} calls a frame, {len(app & plugin)} in the plugin window too, {len(rows)} left out with a reason")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
