#!/usr/bin/env python3
"""Gridline - K-534: the Studio / Tracker snapshot. Clips and Smooth leave 0.8.0; Studio and the Tracker
must stay exactly as they are (user, 2026-12-11). A snapshot taken before the removal is the baseline;
after every step a new one is taken and compared: the comparison must be empty.

  k534_snapshot.py snap <gridline-app> <k534 core dumper> <song> <out dir> [--jobs N] [--quick]
  k534_snapshot.py snap ... --identity <baseline dir>/identity.json   (a later snapshot: the baseline's identity)
  k534_snapshot.py snap ... --only <regex>   (those frames taken again into the existing snapshot)
  k534_snapshot.py merge <baseline dir> <second snapshot of the same build>   (its frames' hashes: accepted variants)
  k534_snapshot.py diff <baseline dir> <new dir> [--reshoot <app> <song>]   (exit 1 when anything differs)

A snapshot holds, for Studio and for the Tracker:
  frames/      the main window, every Studio window and dialog (--show), every Tracker page, the Settings
               pages, every menu and context menu (--menu) and the command palette, at Dark / Light x 1x / 2x
               (PNG, compared by their pixels' SHA-256; the app runs with a fixed frame time, no sound
               device and GRIDLINE_DEV_STILL, so a frame repeats byte for byte)
  text/        the menu tree, each menu's rows and tree, the command palette's rows, the i18n msgids the
               runs asked for (GRIDLINE_DEV_I18N_TRACE)
  core/        the key sets, the settings and their defaults (Clips / Smooth keys left out), the assistant
               tools and the layout tool's Studio / Tracker entries, each fixture project's saved bytes
               and render digest (tests/test_k534_snapshot.cpp)
--quick takes one variant (Dark 1x) and a few scenes: the ctest that checks the tool itself.
"""
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

STUDIO_SHOWS = ["history", "performance", "groove", "plugins", "piano", "playlist", "mixer", "master", "autoedit", "autolfo", "midi",
                "project-settings", "export", "shortcuts", "about", "stems", "rackgraph", "rackkeys", "chanmisc", "chanenv", "chords", "info",
                "newproject"]
SETTINGS_PAGES = list(range(0, 16))  # Audio .. Layouts
MENUS = ["file", "edit", "add", "patterns", "view", "options", "tools", "help", "channel", "chsample", "rack", "pattern", "track", "clip",
         "arrclip", "knob", "mixer", "piano", "playlist", "plugin", "record", "slot"]
TRACKER_PAGES = ["Pattern", "Song", "Roll", "Steps", "Mix", "Stage", "LFO", "Pads", "Audio"]
VARIANTS = [("dark", 1), ("light", 1), ("dark", 2), ("light", 2)]


HOMES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "core", "LayoutHomesTable.inc")
HOME_ROW = re.compile(r'^\{"([^"]+)", "([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)", \{(.*)\}\},?\s*$')


def home_scenes():
    """K-534 coverage: every row of the homes table with a window or a plugin editor and a home in Studio or the
    Tracker, opened there as the inventory opens it ("layout open <window>"; a plugin editor as --plugin opens
    it). Taken Dark and Light at 1x (variants_of)."""
    out = []
    with open(HOMES, encoding="utf-8") as f:
        for line in f:
            m = HOME_ROW.match(line.strip())
            if not m:
                continue
            rid, window, ptype = m.group(1), m.group(3), m.group(4)
            homes = re.findall(r'\{HomeKind::(\w+), "([^"]*)", (?:true|false)\}', m.group(6))
            for lay, (kind, region) in (("studio", homes[0]), ("tracker", homes[-1])):
                if kind == "Absent":
                    continue
                if ptype:
                    out.append((lay, "plugin_" + ptype, ["--plugin", ptype], [], (1440, 900)))
                elif window:
                    # (a page of the Tracker's centre comes to the front as its page strip brings it)
                    page = ["14 tracker page " + window] if region == "tracker.pages" else []
                    out.append((lay, "home_" + rid, [], ["10 layout open " + window] + page, (1440, 900)))
    return out


# K-534 coverage: the dialogs, overlays and pages the homes table lists without a window of their own (its
# rows with a Studio or Tracker home), opened by the app's --show names; Studio's other --show names too.
COVER_SHOWS = ["about", "wizard", "tour", "launcher", "launcher-templates", "launcher-collab", "launcher-collab-demo", "shortcuts", "export",
               "info", "history", "history-timeline", "history-timeline-demo", "performance", "groove", "stage", "plugins", "piano",
               "playlist", "mixer", "open", "saveas", "prompt", "unsaved", "ppqwarn", "delsource", "presetprogress", "livepads", "master",
               "autoedit", "autolfo", "autolane", "midi", "midi-mpe", "project-settings", "backup", "flp-export-options", "collab",
               "collab-join", "collab-demo", "collab-review", "collab-demo-panel", "collab-cursors", "mcplog", "newproject", "loopstarter",
               "loopmade", "rendersampler", "savetemplate", "rackgraph", "rackkeys", "remote", "remote-action", "stems", "renderclip", "missing",
               "midiimport", "rendersummary", "importreport"]


# K-534 coverage: the app's other --menu names (the context menus MENUS leaves out)
COVER_MENUS = ["audioclip", "autoclip", "cliplevels", "device", "layouts", "marker", "markers", "patclip", "pianoselect", "pianotools", "typing"]


def cover_scenes():
    out = []
    # K-534: Studio and the Tracker with Clips' or Smooth's menu bar and key set ("Matching menus / shortcuts"
    # off in the Layouts chooser): the frame, the menu tree and the palette.
    for lay in ("studio", "tracker"):
        for menus, keys in (("logic", "logic"), ("live", "live"), ("logic", lay), (lay, "logic"), ("live", lay), (lay, "live")):
            out.append((lay, "mix_menus_%s_keys_%s" % (menus, keys), [], [], (1440, 900)))
    for lay in ("studio", "tracker"):
        for m in COVER_MENUS:
            out.append((lay, "cov_menu_" + m, ["--menu", m], [], (1440, 2600)))
        for w in COVER_SHOWS:
            if lay == "studio" and w in STUDIO_SHOWS:
                continue  # (taken already, in all four variants)
            out.append((lay, "cov_" + w, ["--show", w], [], (1440, 900)))
    # Notices held on screen (the frame clears them at 5, so these post theirs after it, with "notify"): two
    # one-liners stacked over a wrapped warning, an offer with two buttons, and errors (the Tracker shows only
    # errors as cards; its plain messages go to its own status line).
    for lay in ("studio", "tracker"):
        out.append((lay, "cov_notices_stack", [], ['8 notify plain "Saved song.gridline.json"', '9 notify plain "Exported song.wav"',
                                                    '10 notify warning "A notice that wraps onto a second line because it explains what happened '
                                                    'in a whole sentence or two, as some notices do."'], (1440, 900)))
        out.append((lay, "cov_notices_offer", [], ['8 notify plain "Opened test_song.gridline.json"',
                                                    '9 notify offer "3 samples are missing. Look for them in the project folder?"'], (1440, 900)))
        out.append((lay, "cov_notices_error", [], ['8 notify error "Could not open song.wav"',
                                                    '9 notify error "The plugin stopped responding and was taken out of the chain to keep the audio '
                                                    'running. Its settings are kept."'], (1440, 900)))
    return out


# K-534: scenes the base build draws differently from run to run (a wall-clock time or date, the free disk space,
# a render thread's progress, a random pick, an animation on its own clock). Their frames are compared outside
# their masks (mask); the strings they ask for are left out of the layout's i18n set (they vary with the timing).
VOLATILE = {"cov_collab-demo-panel", "cov_collab-demo", "cov_collab-review", "cov_history-timeline-demo", "cov_launcher-collab-demo",
            "cov_loopstarter", "cov_open", "cov_saveas", "cov_rendersummary", "cov_about", "plugin_gl.chater", "plugin_gl.formulactl",
            "plugin_gl.plasma", "plugin_gl.scratcher"}


def variants_of(sc):
    """The variants a scene is taken in: the K-534 coverage scenes Dark and Light at 1x, the others all four."""
    return VARIANTS[:2] if sc[1].startswith(("home_", "plugin_", "cov_", "mix_")) else VARIANTS


def scenes(quick):
    """(layout, name, extra args, dev-input lines before the shot, size)"""
    out = []
    for lay in ("studio", "tracker"):
        out.append((lay, "main", [], [], (1440, 900)))
        out.append((lay, "palette", [], ["20 palette open"], (1440, 900)))
        for m in MENUS:
            out.append((lay, "menu_" + m, ["--menu", m], [], (1440, 2600)))
        for n in SETTINGS_PAGES:  # (the Tracker docks Settings as one of its pages: brought to the front)
            out.append((lay, "settings_%d" % n, ["--show", "settings:%d" % n], ["20 tracker page Settings"] if lay == "tracker" else [], (1440, 900)))
    for w in STUDIO_SHOWS:
        out.append(("studio", "show_" + w, ["--show", w], [], (1440, 900)))
    for p in TRACKER_PAGES:
        out.append(("tracker", "page_" + p, [], ["20 tracker page " + p], (1440, 900)))
    out += home_scenes() + cover_scenes()
    if quick:
        keep = {"main", "palette", "menu_file", "menu_rack", "settings_0", "show_piano", "page_Steps"}
        out = [s for s in out if s[1] in keep]
    return out


def png_and_hash(ppm, png):
    from PIL import Image
    im = Image.open(ppm).convert("RGB")
    im.save(png, optimize=False, compress_level=6)
    return hashlib.sha256(im.tobytes()).hexdigest(), im.size


def section(out, begin, end):
    b = out.find(begin)
    if b < 0:
        return None
    e = out.find(end, b)
    return out[b + len(begin):e if e >= 0 else len(out)]


def run_scene(app, song, work, scene, theme, scale, identity=None):
    lay, name, extra, lines, size = scene
    tag = "%s_%s_%s_%dx" % (lay, name, theme, scale)
    d = os.path.join(work, tag)
    shutil.rmtree(d, ignore_errors=True)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    values = {"ui.layoutChosen": True, "theme.mode": theme, "ui.darkTheme": theme == "dark"}
    if lay != "studio":
        values.update({"ui.layoutDev": True, "ui.layout": lay, "keys.profile": lay, "ui.menuStyle": lay})
    mix = re.match(r"mix_menus_(\w+?)_keys_(\w+)$", name)
    if mix:  # K-534: the layout with another layout's menus and keys ("Matching menus / shortcuts" off)
        values.update({"ui.layoutDev": True, "ui.menuStyle": mix.group(1), "keys.profile": mix.group(2)})
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": values}, f)
    if identity:  # one throwaway collaboration identity for every run (a new profile makes a random one)
        os.makedirs(os.path.join(cfg, "gridline", "collab"))
        shutil.copyfile(identity, os.path.join(cfg, "gridline", "collab", "identity.json"))
    sp = os.path.join(d, "song.gridline.json")
    shutil.copyfile(song, sp)
    ppm = os.path.join(d, "x.ppm")
    script = ["5 toasts clear"] + lines + ["40 shot \"%s\"" % ppm, "42 quit discard"]
    if name == "main" or name.startswith("mix_"):
        script.insert(1, "30 menutree dump")
        script.insert(2, "31 palette dump")
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(script) + "\n")
    trace = os.path.join(d, "i18n.txt")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_DEV_STILL="1", GRIDLINE_DEV_I18N_TRACE=trace, GRIDLINE_DEV_KEY_TEXT="1")
    if name in VOLATILE:
        del env["GRIDLINE_DEV_I18N_TRACE"]
    args = [app, sp, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % (size[0] * scale, size[1] * scale),
            "--ui-scale", str(scale), "--dev-input", os.path.join(d, "in.txt"), "--frames", "46"]
    if lay != "studio":
        args += ["--layout-dev", "--layout", lay]
    r = subprocess.run(args + extra, env=env, capture_output=True, text=True, timeout=600, stdin=subprocess.DEVNULL)
    res = {"tag": tag, "rc": r.returncode, "texts": {}}
    if os.path.exists(ppm):
        res["png"] = os.path.join(d, "x.png")
        res["sha"], res["size"] = png_and_hash(ppm, res["png"])
        os.remove(ppm)
    if theme == "dark" and scale == 1:  # the text parts once per scene (the run's own folder reads <run>)
        o = r.stdout.replace(d, "<run>")
        for key, b, e in (("menudump", "MENUDUMP BEGIN", "MENUDUMP END"), ("menutree", "MENUTREE BEGIN", "MENUTREE END")):
            t = section(o, b, e)
            if t is not None:
                res["texts"][key] = t
        t = section(o, "PALETTE BEGIN", "PALETTE END")
        if t is not None and (name == "main" or name.startswith("mix_")):
            res["texts"]["palette"] = re.sub(r"^ frame \d+", "", t)
    if os.path.exists(trace):
        with open(trace, encoding="utf-8", errors="replace") as f:
            res["i18n"] = f.read().replace(d, "<run>").splitlines()
    return res


def make_identity(app, song, work, path):
    """A throwaway collaboration identity: the one a fresh profile makes on its first start."""
    res_dir = os.path.join(work, "studio_identity_run_dark_1x")
    run_scene(app, song, work, ("studio", "identity_run", ["--show", "settings:11"], [], (640, 480)), "dark", 1)  # (made when Collaboration shows)
    made = os.path.join(res_dir, "cfg", "gridline", "collab", "identity.json")
    shutil.copyfile(made, path)


def snap(app, core, song, out, jobs, quick, identity=None, only=None):
    """only: a regex on the frame tags; those scenes are taken again into the existing snapshot `out`
    (its manifest entries replaced, the rest kept)."""
    if only:
        return snap_only(app, song, out, jobs, only)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "frames"))
    os.makedirs(os.path.join(out, "text"))
    # The runs' folders show in the app (recording folder, recent files): one fixed place for every snapshot,
    # so a baseline and a later snapshot draw the same paths.
    work = os.environ.get("GRIDLINE_K534_WORK", os.path.join(tempfile.gettempdir(), "gl_k534_work"))
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    # The identity: given (a later snapshot takes its baseline's), else made once and kept with this snapshot.
    ident = os.path.join(out, "identity.json")
    if identity:
        shutil.copyfile(identity, ident)
    else:
        make_identity(app, song, work, ident)
    r = subprocess.run([core, os.path.join(out, "core")], capture_output=True, text=True)
    print(r.stdout.strip())
    todo = [(s, t, k) for s in scenes(quick) for t, k in (VARIANTS[:1] if quick else variants_of(s))]
    manifest, i18n, fails = {}, {"studio": set(), "tracker": set()}, []
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        futs = {ex.submit(run_scene, app, song, work, s, t, k, ident): (s, t, k) for s, t, k in todo}
        for n, fu in enumerate(concurrent.futures.as_completed(futs)):
            s, t, k = futs[fu]
            res = fu.result()
            if res["rc"] != 0 or "png" not in res:
                fails.append("%s rc %d" % (res["tag"], res["rc"]))
                continue
            shutil.move(res["png"], os.path.join(out, "frames", res["tag"] + ".png"))
            manifest[res["tag"]] = {"sha256": res["sha"], "size": list(res["size"])}
            for key, txt in res["texts"].items():
                with open(os.path.join(out, "text", "%s_%s_%s.txt" % (s[0], s[1], key)), "w") as f:
                    f.write(txt)
            i18n[s[0]].update(res.get("i18n", []))
            if (n + 1) % 20 == 0:
                print("  %d / %d" % (n + 1, len(todo)), flush=True)
            shutil.rmtree(os.path.join(work, res["tag"]), ignore_errors=True)
    for lay, ids in i18n.items():
        with open(os.path.join(out, "text", "%s_i18n.txt" % lay), "w") as f:
            f.write("\n".join(sorted(ids)) + "\n")
    with open(os.path.join(out, "manifest.json"), "w") as f:
        json.dump(manifest, f, indent=1, sort_keys=True)
    shutil.rmtree(work, ignore_errors=True)
    print("snapshot: %d frames, %d failed runs -> %s" % (len(manifest), len(fails), out))
    for x in fails:
        print("  FAILED RUN: " + x)
    return 0 if not fails else 1


def snap_only(app, song, out, jobs, only):
    work = os.environ.get("GRIDLINE_K534_WORK", os.path.join(tempfile.gettempdir(), "gl_k534_work"))
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    with open(os.path.join(out, "manifest.json")) as f:
        man = json.load(f)
    todo = [(sc, t, k) for sc in scenes(False) for t, k in variants_of(sc) if re.search(only, "%s_%s_%s_%dx" % (sc[0], sc[1], t, k))]
    fails, i18n = [], {"studio": set(), "tracker": set()}
    sc_of = {"%s_%s_%s_%dx" % (sc[0], sc[1], t, k): sc for sc, t, k in todo}
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        futs = [ex.submit(run_scene, app, song, work, sc, t, k, os.path.join(out, "identity.json")) for sc, t, k in todo]
        for fu in futs:
            res = fu.result()
            if res["rc"] != 0 or "png" not in res:
                fails.append(res["tag"])
                continue
            shutil.move(res["png"], os.path.join(out, "frames", res["tag"] + ".png"))
            man[res["tag"]] = {"sha256": res["sha"], "size": list(res["size"])}
            i18n[res["tag"].split("_", 1)[0]].update(res.get("i18n", []))
            for key, txt in res["texts"].items():  # (a scene's menu tree and palette, as the full snapshot writes them)
                with open(os.path.join(out, "text", "%s_%s_%s.txt" % (sc_of[res["tag"]][0], sc_of[res["tag"]][1], key)), "w") as f:
                    f.write(txt)
    # (the strings the retaken scenes ask for join the layout's set: a scene new to the snapshot adds its own)
    for lay, ids in i18n.items():
        tp = os.path.join(out, "text", "%s_i18n.txt" % lay)
        with open(tp, encoding="utf-8") as f:
            ids |= set(x for x in f.read().splitlines() if x)
        with open(tp, "w", encoding="utf-8") as f:
            f.write("\n".join(sorted(ids)) + "\n")
    with open(os.path.join(out, "manifest.json"), "w") as f:
        json.dump(man, f, indent=1, sort_keys=True)
    shutil.rmtree(work, ignore_errors=True)
    print("snapshot update: %d frames taken again, %d failed -> %s" % (len(todo) - len(fails), len(fails), out))
    return 0 if not fails else 1


def files(d):
    out = {}
    for sub in ("text", "core"):
        p = os.path.join(d, sub)
        if os.path.isdir(p):
            for n in sorted(os.listdir(p)):
                out[sub + "/" + n] = os.path.join(p, n)
    return out


def accepted(entry):
    return {entry["sha256"]} | set(entry.get("variants", []))


def scene_of(tag):
    """The scene and variant a frame tag names (<layout>_<scene>_<theme>_<N>x)."""
    for sc in scenes(False):
        for t, k in variants_of(sc):
            if "%s_%s_%s_%dx" % (sc[0], sc[1], t, k) == tag:
                return sc, t, k
    return None


def merge(a, other):
    """A second snapshot of the same build: its frames' hashes become accepted variants of `a`'s (a frame
    that a build draws two ways, e.g. from timing, is still that build's)."""
    with open(os.path.join(a, "manifest.json")) as f:
        ma = json.load(f)
    with open(os.path.join(other, "manifest.json")) as f:
        mo = json.load(f)
    added = 0
    for k, e in mo.items():
        if k in ma and e["sha256"] not in accepted(ma[k]):
            ma[k].setdefault("variants", []).append(e["sha256"])
            added += 1
    with open(os.path.join(a, "manifest.json"), "w") as f:
        json.dump(ma, f, indent=1, sort_keys=True)
    print("merged: %d variant frames added" % added)
    return 0


def png_bbox_diff(p1, p2):
    from PIL import Image, ImageChops
    a, b = Image.open(p1).convert("RGB"), Image.open(p2).convert("RGB")
    if a.size != b.size:
        return (0, 0) + a.size
    return ImageChops.difference(a, b).getbbox()


def mask(a, others, pad=4):
    """K-534: a frame the base build draws differently from run to run for reasons the frame clock does not hold
    (a wall-clock time or date, the free disk space, a render thread's progress, a random pick): the rectangle(s)
    where its runs differ are kept as its masks (padded), and a later frame passes when every pixel outside them
    equals the baseline frame's."""
    with open(os.path.join(a, "manifest.json")) as f:
        ma = json.load(f)
    added = 0
    for o in others:
        with open(os.path.join(o, "manifest.json")) as f:
            mo = json.load(f)
        for k, e in sorted(mo.items()):
            if k not in ma or e["sha256"] in accepted(ma[k]):
                continue
            bb = png_bbox_diff(os.path.join(a, "frames", k + ".png"), os.path.join(o, "frames", k + ".png"))
            if not bb:
                continue
            w, h = ma[k]["size"]
            r = [max(0, bb[0] - pad), max(0, bb[1] - pad), min(w, bb[2] + pad), min(h, bb[3] + pad)]
            ma[k].setdefault("masks", []).append(r)
            added += 1
            print("  mask %s %s" % (k, r))
    with open(os.path.join(a, "manifest.json"), "w") as f:
        json.dump(ma, f, indent=1, sort_keys=True)
    print("masked: %d rectangles added" % added)
    return 0


def hull(a, rx):
    """K-534: for a frame whose moving part sweeps an area (the turntable's arm), its masks (all from base runs)
    become their one bounding rectangle: the area the base build was seen to change."""
    with open(os.path.join(a, "manifest.json")) as f:
        ma = json.load(f)
    for k, e in sorted(ma.items()):
        if re.search(rx, k) and e.get("masks"):
            m = e["masks"]
            e["masks"] = [[min(r[0] for r in m), min(r[1] for r in m), max(r[2] for r in m), max(r[3] for r in m)]]
            print("  hull %s %s" % (k, e["masks"][0]))
    with open(os.path.join(a, "manifest.json"), "w") as f:
        json.dump(ma, f, indent=1, sort_keys=True)
    return 0


def outside_masks_equal(entry, p_base, p_new):
    from PIL import Image, ImageDraw, ImageChops
    a, b = Image.open(p_base).convert("RGB"), Image.open(p_new).convert("RGB")
    if a.size != b.size:
        return False
    d = ImageChops.difference(a, b).convert("L").point(lambda v: 255 if v else 0)
    dr = ImageDraw.Draw(d)
    for r in entry.get("masks", []):
        dr.rectangle([r[0], r[1], r[2] - 1, r[3] - 1], fill=0)
    return d.getbbox() is None


def diff(a, b, reshoot=None):
    with open(os.path.join(a, "manifest.json")) as f:
        ma = json.load(f)
    with open(os.path.join(b, "manifest.json")) as f:
        mb = json.load(f)
    problems, masked = [], []
    for k in sorted(set(ma) | set(mb)):
        if k not in mb:
            problems.append("frame missing after: " + k)
        elif k not in ma:
            problems.append("frame only after: " + k)
        elif mb[k]["sha256"] not in accepted(ma[k]) and ma[k].get("masks") and outside_masks_equal(
                ma[k], os.path.join(a, "frames", k + ".png"), os.path.join(b, "frames", k + ".png")):
            masked.append(k)
        elif mb[k]["sha256"] not in accepted(ma[k]):
            # (--reshoot: the scene is taken again, up to three times, before it counts as a difference)
            same = False
            found = scene_of(k)
            if reshoot and found:
                app, song = reshoot
                work = os.environ.get("GRIDLINE_K534_WORK", os.path.join(tempfile.gettempdir(), "gl_k534_work"))
                for _ in range(3):
                    res = run_scene(app, song, work, found[0], found[1], found[2], os.path.join(b, "identity.json"))
                    if res.get("sha") in accepted(ma[k]) or (ma[k].get("masks") and "png" in res and outside_masks_equal(
                            ma[k], os.path.join(a, "frames", k + ".png"), res["png"])):
                        same = True
                        break
            if same:
                print("  (reshot, now as the baseline: %s)" % k)
            else:
                problems.append("frame differs: %s (frames/%s.png)" % (k, k))
    fa, fb = files(a), files(b)
    for k in sorted(set(fa) | set(fb)):
        if k not in fb or k not in fa:
            problems.append("text %s: %s" % ("missing after" if k not in fb else "only after", k))
            continue
        with open(fa[k], "rb") as f1, open(fb[k], "rb") as f2:
            if f1.read() != f2.read():
                problems.append("text differs: " + k)
    print("compared %d frames and %d text parts: %d differences" % (len(ma), len(fa), len(problems)))
    if masked:
        print("  (%d frames equal outside their masks: %s)" % (len(masked), " ".join(masked)))
    for p in problems:
        print("  " + p)
    return 1 if problems else 0


def fixed_app(app):
    """The app runs from one fixed path in every snapshot: it shows its own path (Settings > Integrations)."""
    d = os.path.join(tempfile.gettempdir(), "gl_k534_bin")
    os.makedirs(d, exist_ok=True)
    dst = os.path.join(d, "gridline")
    if os.path.abspath(app) != dst:
        shutil.copyfile(app, dst + ".tmp")
        os.chmod(dst + ".tmp", 0o755)
        os.replace(dst + ".tmp", dst)
    return dst


def main(argv):
    if len(argv) >= 3 and argv[1] in ("snap",):
        argv = argv[:2] + [fixed_app(argv[2])] + argv[3:]
    if "--reshoot" in argv:
        i = argv.index("--reshoot") + 1
        argv = argv[:i] + [fixed_app(argv[i])] + argv[i + 1:]
    if len(argv) >= 6 and argv[1] == "snap":
        jobs = int(argv[argv.index("--jobs") + 1]) if "--jobs" in argv else 3
        ident = argv[argv.index("--identity") + 1] if "--identity" in argv else None
        only = argv[argv.index("--only") + 1] if "--only" in argv else None
        return snap(argv[2], argv[3], argv[4], argv[5], jobs, "--quick" in argv, ident, only)
    if len(argv) >= 4 and argv[1] == "diff":
        rs = (argv[argv.index("--reshoot") + 1], argv[argv.index("--reshoot") + 2]) if "--reshoot" in argv else None
        return diff(argv[2], argv[3], rs)
    if len(argv) >= 4 and argv[1] == "hull":  # hull <base> <tag regex>: a frame's masks become their bounding box
        return hull(argv[2], argv[3])
    if len(argv) >= 4 and argv[1] == "mask":
        return mask(argv[2], argv[3:])
    if len(argv) == 4 and argv[1] == "merge":
        return merge(argv[2], argv[3])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
