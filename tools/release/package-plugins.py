#!/usr/bin/env python3
"""Gridline Suite and Suite Mini plugin downloads: the all-plugins zips.

    package-plugins.py --suite gridline|mini --family macos|windows|linux|bsd --version V
                       --catalogue members.json --input [LABEL=]DIR [--input ...]
                       --out DIR [--license LICENSE.txt] [--sign] [--singles | --singles-only]
    package-plugins.py --self-test

Every plugin is its own file per format and needs nothing beside it (Plasma.vst3, Plasma.clap,
Plasma.component). Each --input is the folder the build put them in for one processor or system,
<DIR>/VST3/<suite name>/, <DIR>/CLAP/<suite name>/ and, on macOS, <DIR>/Components/<suite name>/;
LABEL names the processor (x64, arm64, x86_64, aarch64) or, for BSD, the system (freebsd-x86_64).

The all-plugins downloads hold every plugin as its own file, under a folder named after the suite,
with README.txt (where each folder goes), PLUGINS.txt (every plugin and its file name) and
LICENSE.txt. Zips compress each file on its own, so Gridline Suite is split to stay well under the
2 GiB a release file may have (ZIPS):
  Gridline Suite       macOS: per format one zip of the instruments and one of the effects (each file holds
                       both processors), Gridline-Suite-<V>-macos-<vst3|clap|au>-<instruments|effects>.zip;
                       Windows, Linux: one per processor and format, Gridline-Suite-<V>-linux-x86_64-vst3.zip;
                       BSD: one per system and format, Gridline-Suite-<V>-freebsd-x86_64-clap.zip
  Gridline Suite Mini  one zip per family, Gridline-Suite-Mini-<V>-<family>-all.zip; macOS: one per format,
                       Gridline-Suite-Mini-<V>-macos-<vst3|clap|au>.zip
A zip over FILE_LIMIT stops the run right after it is written.
People who want some of the plugins use the installers (suite-installer.py).

--singles (or --singles-only) also writes one zip per plugin, Gridline-Suite[-Mini]-<Plugin>-<V>-<family>.zip,
for tests only: the release page does not place them.

On macOS --sign signs each bundle ad hoc (codesign --sign -). Zips are reproducible: sorted entries,
a fixed time (SOURCE_DATE_EPOCH, else 2000-01-01) and stored Unix modes, so Linux and BSD keep
execute bits and macOS bundles stay whole. Public text only: no task numbers, no other products.
"""
import argparse
import json
import os
import plistlib
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile

SUITES = {
    "gridline": {"name": "Gridline Suite", "asset": "Gridline-Suite", "bundle_id": "org.gridline.GridlineSuite"},
    "mini": {"name": "Gridline Suite Mini", "asset": "Gridline-Suite-Mini", "bundle_id": "org.gridline.GridlineSuiteMini"},
}
FAMILIES = ("macos", "windows", "linux", "bsd")
FORMAT_DIRS = {"vst3": "VST3", "clap": "CLAP", "component": "Components"}
FORMAT_WORD = {"vst3": "vst3", "clap": "clap", "component": "au"}  # in zip names
FORMAT_TITLE = {"vst3": "VST3", "clap": "CLAP", "component": "Audio Unit"}
# How each suite's all-plugins downloads are split: "format" (Gridline Suite: one zip per processor
# or system and format) or "family" (one zip per family). macOS files hold two processors, which
# makes them twice as large, so its zips are split once more (zip_plan).
ZIPS = {"gridline": "format", "mini": "family"}
KINDS = {"instruments": "instrument", "effects": "effect"}  # the parts of a macOS zip name, and the catalogue's kind
FILE_LIMIT = int(2 * 1024 ** 3 * 0.9)  # GitHub takes 2 GiB per release file; stop at 90 % of it

MAC_NOTE = ("These plugins are not signed by Apple. If a host says a plugin cannot be opened, open System\n"
            "Settings > Privacy & Security and click Open Anyway, or run once in Terminal:\n"
            "  xattr -dr com.apple.quarantine <the plugin file>\n")
# Where each folder of a zip goes, per family and format ({s}: the suite's folder name).
WHERE = {
    "macos": {"vst3": "  VST3/{s}        ->  ~/Library/Audio/Plug-Ins/VST3/\n",
              "clap": "  CLAP/{s}        ->  ~/Library/Audio/Plug-Ins/CLAP/\n",
              "component": "  the files in Components/{s}, not the folder itself (macOS does not look inside it)\n"
                           "                  ->  ~/Library/Audio/Plug-Ins/Components/   (Audio Unit)\n"},
    "windows": {"vst3": "  VST3/{s}           ->  C:\\Program Files\\Common Files\\VST3\\\n",
                "clap": "  CLAP/<processor>/{s} ->  C:\\Program Files\\Common Files\\CLAP\\   (x64 for Intel and AMD, arm64 for ARM)\n"},
    "linux": {"vst3": "  VST3/{s}             ->  ~/.vst3/\n",
              "clap": "  CLAP/<processor>/{s} ->  ~/.clap/   (x86_64 for Intel and AMD, aarch64 for ARM)\n"},
    "bsd": {"vst3": "  <system>/VST3/{s}  ->  ~/.vst3/\n",
            "clap": "  <system>/CLAP/{s}  ->  ~/.clap/\n"},
}


def slug(name):
    """The plugin's name in file names: words kept, capitalised, joined ("Hi-hat" -> "HiHat")."""
    words = re.findall(r"[A-Za-z0-9]+", name)
    return "".join(w[:1].upper() + w[1:] for w in words)


def file_of(member):
    """A plugin's file name without extension (the catalogue's "file", else from its name)."""
    return member.get("file") or slug(member["name"])


def single_path(folder, sname, fmt, member):
    """Where the build puts a plugin's own file: <folder>/<VST3|CLAP|Components>/<suite name>/<file>.<ext>."""
    return os.path.join(folder, FORMAT_DIRS[fmt], sname, "%s.%s" % (file_of(member), fmt))


def formats_in(folder, sname, catalogue, family):
    """The formats `folder` holds a file of every plugin for (a format with only some is an error)."""
    out = []
    for fmt in (("vst3", "clap", "component") if family == "macos" else ("vst3", "clap")):
        have = [os.path.exists(single_path(folder, sname, fmt, m)) for m in catalogue]
        if any(have) and not all(have):
            missing = [file_of(m) for m, h in zip(catalogue, have) if not h]
            raise SystemExit("%s: %d plugins have no %s file in %s (%s...)" % (sname, len(missing), fmt, folder, ", ".join(missing[:5])))
        if have and all(have):
            out.append(fmt)
    return out


def single_name(suite, plugin_slug, version, family):
    return "%s-%s-%s-%s.zip" % (SUITES[suite]["asset"], plugin_slug, version, family)


def all_name(suite, version, family):
    return "%s-%s-%s-all.zip" % (SUITES[suite]["asset"], version, family)


def format_name(suite, version, family, label, fmt, part=None):
    """A suite's zip of one format (and processor or system): -linux-x86_64-vst3.zip, -macos-au-effects.zip."""
    system = "macos" if family == "macos" else (label if family == "bsd" else "%s-%s" % (family, label))
    return "%s-%s-%s-%s%s.zip" % (SUITES[suite]["asset"], version, system, FORMAT_WORD[fmt], "-" + part if part else "")


def zip_plan(suite, family, version, groups):
    """The release zips of one suite and family: [(name, [(label, fmt), ...], part)], groups = [(label, fmts)].
    part: "instruments" or "effects" (KINDS), or None for every plugin of the suite."""
    if family == "macos":
        label, fmts = groups[0]
        return [(format_name(suite, version, family, label, f, part), [(label, f)], part) for f in fmts
                for part in (KINDS if ZIPS[suite] == "format" else (None,))]
    if ZIPS[suite] == "family":
        return [(all_name(suite, version, family), [(l, f) for l, fmts in groups for f in fmts], None)]
    return [(format_name(suite, version, family, l, f), [(l, f)], None) for l, fmts in groups for f in fmts]


def part_of(members, part):
    """The plugins a zip's part holds."""
    return [m for m in members if part is None or m.get("kind") == KINDS[part]]


def check_size(path):
    """A release file GitHub would refuse stops the job that writes it, not the last job hours later."""
    size = os.path.getsize(path)
    if size > FILE_LIMIT:
        raise SystemExit("%s is %.0f MB: over the %.0f MB a release file may have (GitHub takes 2 GiB)" % (
            os.path.basename(path), size / 1e6, FILE_LIMIT / 1e6))
    print("%s: %.1f MB" % (os.path.basename(path), size / 1e6), flush=True)


def _place(family, label, fmt, sname, file):
    """Where a plugin's file goes inside a zip's top folder."""
    name = "%s.%s" % (file, fmt)
    if family == "macos":
        return [FORMAT_DIRS[fmt], sname, name]
    if family == "bsd":
        return [label or "bsd", FORMAT_DIRS[fmt], sname, name]
    if fmt == "vst3":
        return ["VST3", sname, name]
    return ["CLAP"] + ([label] if label else []) + [sname, name]


def _copy(src, dst):
    if os.path.isdir(src):
        shutil.copytree(src, dst, symlinks=True)
    else:
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)


def _write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def _sign(bundle):
    subprocess.run(["codesign", "--force", "--sign", "-", bundle], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def add_vst3_processors(target, src, copy=shutil.copy2):
    """Adds src's per-processor folders (Contents/<arch>) to the VST3 bundle at target (one bundle, every processor)."""
    contents = os.path.join(src, "Contents")
    for arch in sorted(os.listdir(contents)):
        s = os.path.join(contents, arch)
        t = os.path.join(target, "Contents", arch)
        if os.path.isdir(s) and not os.path.exists(t):
            shutil.copytree(s, t, symlinks=True, copy_function=copy)


# ------------------------------------------------------------- archives ----

def _fixed_time():
    try:
        t = int(os.environ.get("SOURCE_DATE_EPOCH", ""))
    except ValueError:
        t = 946684800
    import time
    g = time.gmtime(max(t, 315532800))
    return (g.tm_year, g.tm_mon, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec)


# Where the file system keeps no Unix execute bit (Windows: os.stat reports 0o666 for any file that
# is not .exe/.bat/.cmd/.com), the zip's mode is inferred from what the file is instead: plugin
# binaries by name or by their place in a bundle, other programs by their magic bytes.
_EXEC_EXTS = (".clap", ".so", ".dll", ".dylib", ".exe", ".vst3")
_EXEC_MAGIC = (b"\x7fELF", b"MZ", b"#!", b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe", b"\xca\xfe\xba\xbe")


def _executable(p, st):
    if os.name != "nt":
        return bool(st.st_mode & 0o111)
    if p.lower().endswith(_EXEC_EXTS):
        return True
    parent = os.path.basename(os.path.dirname(p))
    if parent == "MacOS" or parent.endswith(("-win", "-linux", "-freebsd", "-netbsd", "-openbsd")):
        return True  # a VST3 / macOS bundle's binary folder
    try:
        with open(p, "rb") as f:
            head = f.read(4)
    except OSError:
        return False
    return head.startswith(_EXEC_MAGIC)


def write_zip(root, out_path):
    """Zips the folder `root` (its own name is the top entry), sorted, fixed times, Unix modes kept."""
    when = _fixed_time()
    base = os.path.dirname(root)
    entries = []
    for d, dirs, files in os.walk(root):
        dirs.sort()
        for name in dirs:
            p = os.path.join(d, name)
            if os.path.islink(p):
                entries.append(p)
        entries.append(d)
        for name in sorted(files):
            entries.append(os.path.join(d, name))
    entries = sorted(set(entries), key=lambda p: os.path.relpath(p, base).replace(os.sep, "/"))
    # Level 6: the plugins are over 10 GB per family; level 9 takes 2.5 times as long for a file 0.35 % smaller.
    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for p in entries:
            rel = os.path.relpath(p, base).replace(os.sep, "/")
            st = os.lstat(p)
            if stat.S_ISLNK(st.st_mode):
                zi = zipfile.ZipInfo(rel, when)
                zi.create_system = 3
                zi.external_attr = (stat.S_IFLNK | 0o777) << 16
                z.writestr(zi, os.readlink(p))
            elif stat.S_ISDIR(st.st_mode):
                zi = zipfile.ZipInfo(rel + "/", when)
                zi.create_system = 3
                zi.external_attr = ((stat.S_IFDIR | 0o755) << 16) | 0x10
                z.writestr(zi, b"")
            else:
                zi = zipfile.ZipInfo(rel, when)
                zi.create_system = 3
                mode = 0o755 if _executable(p, st) else 0o644
                zi.external_attr = (stat.S_IFREG | mode) << 16
                zi.compress_type = zipfile.ZIP_DEFLATED
                with open(p, "rb") as f:
                    z.writestr(zi, f.read())


def readme(suite, family, version, what, fmts):
    sname = SUITES[suite]["name"]
    where = "".join(WHERE[family][f].format(s=sname) for f in fmts if f in WHERE[family])
    lead = "Pick the folder for your system (freebsd, openbsd or netbsd), then copy" if family == "bsd" else "Copy"
    text = ("%s %s, %s\n\n%s each folder to the place shown (create the place if it is missing):\n%s\n"
            "Every plugin is one file (a folder on macOS and for VST3) and needs nothing beside it,\n"
            "so you can copy only the plugins you want. If an older %s.vst3 or .clap\n"
            "(every plugin in one file) is still in those places, remove it so plugins do not show twice.\n\n"
            "Then rescan plugins in your host. The plugins look for updates once a day (you can turn that\n"
            "off in any plugin's menu) and never install anything themselves.\n" % (sname, version, what, lead, where, sname))
    if family == "macos":
        text += "\n" + MAC_NOTE
    return text


def plugins_txt(suite, version, members, fmts):
    sname = SUITES[suite]["name"]
    exts = ", ".join("." + f for f in fmts)
    lines = ["%s %s: %d plugins, each its own file (%s)" % (sname, version, len(members), exts), ""]
    for kind, title in (("instrument", "Instruments"), ("effect", "Effects")):
        ms = [m for m in members if m.get("kind") == kind]
        if ms:
            lines.append("%s (%d)" % (title, len(ms)))
            lines += ["  %-24s %-22s %s" % (m["name"], m.get("category", ""), file_of(m)) for m in ms]
            lines.append("")
    return "\n".join(lines)


# ----------------------------------------------------------------- main ----

def package(suite, family, version, catalogue, inputs, out_dir, license_path=None, sign=False, only=None, singles=False,
            singles_only=False):
    """Writes the all-plugins zips (and, for tests only, single-plugin zips); returns the file names written."""
    singles = singles or singles_only
    sname = SUITES[suite]["name"]
    members = catalogue
    seen = {}
    for m in members:
        f = file_of(m)
        if not f or f in seen:
            raise SystemExit("plugin %r has an empty or repeated file name %r" % (m["name"], f))
        seen[f] = m["type"]
    groups = []  # (label, [fmt, ...]) per processor or system
    for label, folder in inputs:
        fmts = formats_in(folder, sname, members, family)
        if not fmts:
            raise SystemExit("no %s plugin files in %s" % (sname, folder))
        groups.append((label, fmts))
    folders = dict(inputs)
    os.makedirs(out_dir, exist_ok=True)
    written = []
    license_text = None
    if license_path:
        with open(license_path, encoding="utf-8") as f:
            license_text = f.read()

    def fill(top, ms, pairs):
        for m in ms:
            vst3 = {}  # one VST3 bundle per plugin carries every processor of the zip (not on BSD: one per system)
            for label, fmt in pairs:
                src = single_path(folders[label], sname, fmt, m)
                dst = os.path.join(top, *_place(family, label, fmt, sname, file_of(m)))
                key = label if family == "bsd" else ""
                if fmt == "vst3" and family in ("windows", "linux") and key in vst3:
                    add_vst3_processors(vst3[key], src)
                    continue
                _copy(src, dst)
                if fmt == "vst3":
                    vst3[key] = dst
                if family == "macos" and sign:
                    _sign(dst)
        if license_text is not None:
            _write(os.path.join(top, "LICENSE.txt"), license_text)

    with tempfile.TemporaryDirectory() as tmp:
        every = [(l, f) for l, fmts in groups for f in fmts]
        for m in members:
            if not singles or (only and m["type"] not in only):
                continue
            top = os.path.join(tmp, "single", file_of(m), m["name"])
            fill(top, [m], every)
            _write(os.path.join(top, "README.txt"), readme(suite, family, version, m["name"] + " on its own",
                                                          sorted({f for _, f in every}, key=list(FORMAT_DIRS).index)))
            name = single_name(suite, file_of(m), version, family)
            write_zip(top, os.path.join(out_dir, name))
            written.append(name)
            shutil.rmtree(os.path.dirname(top))
        if singles_only:
            return written
        for name, pairs, part in zip_plan(suite, family, version, groups):
            top = os.path.join(tmp, "all", name, sname)
            here = part_of(members, part)
            fill(top, here, pairs)
            fmts = sorted({f for _, f in pairs}, key=list(FORMAT_DIRS).index)
            what = "every " + (KINDS[part] if part else "plugin")
            if family == "macos" or ZIPS[suite] != "family":
                what += ", " + " and ".join(FORMAT_TITLE[f] for f in fmts) + (
                    "" if family == "macos" else " (%s)" % pairs[0][0] if family == "bsd" else " for " + pairs[0][0])
            _write(os.path.join(top, "README.txt"), readme(suite, family, version, what, fmts))
            _write(os.path.join(top, "PLUGINS.txt"), plugins_txt(suite, version, here, fmts))
            write_zip(top, os.path.join(out_dir, name))
            check_size(os.path.join(out_dir, name))
            written.append(name)
            shutil.rmtree(os.path.dirname(top))
    return written


def _parse_inputs(values):
    out = []
    for v in values:
        label, sep, folder = v.partition("=")
        if not sep:
            label, folder = "", v
        out.append((label, folder))
    return out


# ------------------------------------------------------------ self test ----

def fake_single(folder, sname, fmt, member, family, arch):
    """A small stand-in for a plugin's own file as the build makes it (the layout matters, not the code)."""
    p = single_path(folder, sname, fmt, member)
    f = file_of(member)
    if family == "macos" or fmt == "vst3":
        exe = os.path.join(p, "Contents", "MacOS" if family == "macos" else arch, f + ("" if family == "macos" else ".so"))
        _write(exe, "single %s %s" % (member["type"], arch))
        os.chmod(exe, 0o755)
        if family == "macos":
            pl = {"CFBundleIdentifier": "%s.%s.%s" % (SUITES["mini" if "Mini" in sname else "gridline"]["bundle_id"], f, fmt),
                  "CFBundleExecutable": f}
            if fmt == "component":
                t, s, _ = (member.get("au") or "aufx/xxxx/GrLn").split("/")
                pl["AudioComponents"] = [{"type": t, "subtype": s, "manufacturer": "GrLn"}]
            with open(os.path.join(p, "Contents", "Info.plist"), "wb") as fh:
                plistlib.dump(pl, fh)
    else:
        _write(p, "single %s %s" % (member["type"], arch))
        os.chmod(p, 0o755)
    return p


def self_test():
    fails = []

    def check(ok, what):
        if not ok:
            fails.append(what)

    check(slug("Hi-hat") == "HiHat" and slug("Turntable FX (old)") == "TurntableFXOld" and slug("FM Synth") == "FMSynth", "slugs")
    check(slug("Acid Bass") == "AcidBass" and slug("Plasma") == "Plasma", "plain slugs")
    cat = [{"type": "gl.plasma", "name": "Plasma", "kind": "instrument", "category": "Synth", "au": "aumu/plas/GrLn", "file": "Plasma"},
           {"type": "gl.reverb", "name": "Reverb", "kind": "effect", "category": "Reverb", "au": "aufx/revb/GrLn"},
           {"type": "gl.hihat", "name": "Hi-hat", "kind": "instrument", "category": "Drums", "au": "aufx/hiht/GrLn"},
           {"type": "gl.edison", "name": "Loupe", "kind": "effect", "category": "Misc", "au": "aufx/edsn/GrLn"}]
    here = os.path.dirname(os.path.abspath(__file__))
    sys.path.insert(0, here)
    import downloads  # the release page reads these names
    with tempfile.TemporaryDirectory() as tmp:
        layouts = {"macos": [("", "")], "windows": [("x64", "x86_64-win"), ("arm64", "arm64-win")],
                   "linux": [("x86_64", "x86_64-linux"), ("aarch64", "aarch64-linux")],
                   "bsd": [("freebsd-x86_64", "x86_64-linux"), ("netbsd-x86_64", "x86_64-linux")]}  # (the Linux folder name)
        lic = os.path.join(tmp, "LICENSE")
        _write(lic, "licence text\n")
        for family, procs in layouts.items():
            inputs = []
            fmts = ("vst3", "clap", "component") if family == "macos" else ("vst3", "clap")
            for label, arch in procs:
                folder = os.path.join(tmp, "in", family, label or "universal")
                for sname in ("Gridline Suite", "Gridline Suite Mini"):
                    for m in cat:
                        for fmt in fmts:
                            fake_single(folder, sname, fmt, m, family, arch)
                inputs.append((label, folder))
            out = os.path.join(tmp, "release", family)
            release = package("gridline", family, "0.8.0", cat, inputs, out, lic)
            if family == "macos":
                want = ["Gridline-Suite-0.8.0-macos-%s-%s.zip" % (w, p) for w in ("vst3", "clap", "au") for p in ("instruments", "effects")]
            elif family == "bsd":
                want = ["Gridline-Suite-0.8.0-%s-%s.zip" % (l, w) for l, _ in procs for w in ("vst3", "clap")]
            else:
                want = ["Gridline-Suite-0.8.0-%s-%s-%s.zip" % (family, l, w) for l, _ in procs for w in ("vst3", "clap")]
            check(release == want, family + ": Gridline Suite has one zip per format (and processor or system): %s" % release)
            for n in release:
                e = downloads.classify(n, "0.8.0")
                check(e is not None and e.get("product") == "suite" and e.get("kind") == "all" and e.get("family") == family,
                      family + ": the release page places " + n)
            mini = package("mini", family, "0.8.0", cat, inputs, out, lic)
            check(mini == (["Gridline-Suite-Mini-0.8.0-macos-%s.zip" % w for w in ("vst3", "clap", "au")] if family == "macos" else
                           ["Gridline-Suite-Mini-0.8.0-%s-all.zip" % family]), family + ": Suite Mini's zips: %s" % mini)
            e = downloads.classify(mini[0], "0.8.0")
            check(e is not None and e.get("product") == "mini" and e.get("kind") == "all", family + ": the release page places the Mini zip")
            # Every zip: each plugin its own file, nothing else but the three texts; no member lists, no assets folders.
            for n in release + mini:
                sname = "Gridline Suite Mini" if "Mini" in n else "Gridline Suite"
                with zipfile.ZipFile(os.path.join(out, n)) as z:
                    listing = z.namelist()
                    check(all(x.startswith(sname + "/") for x in listing), n + ": one top folder")
                    for t in ("README.txt", "PLUGINS.txt", "LICENSE.txt"):
                        check("%s/%s" % (sname, t) in listing, n + ": " + t)
                    check(not any("gridline-members" in x or "-assets/" in x for x in listing), n + ": no member lists, no assets folders")
                    bins = [x for x in listing if not x.endswith("/") and not x.endswith(".txt") and not x.endswith("Info.plist")]
                    for x in bins:
                        mode = (z.getinfo(x).external_attr >> 16) & 0o777
                        check(mode == 0o755, n + ": " + x + " keeps its execute bit")
                    plugins = z.read(sname + "/PLUGINS.txt").decode()
                    part = n.rpartition("-")[2][:-4]  # the plugins this zip holds, each one listed
                    held = [file_of(m) for m in part_of(cat, part if part in KINDS else None)]
                    check(all(f in plugins for f in held) and "%d plugins" % len(held) in plugins, n + ": PLUGINS.txt names each plugin's file")
                    got = {re.split(r"[./]", x.split("/%s/" % sname, 1)[1])[0] for x in bins}
                    check(got == set(held), n + ": holds %s" % sorted(got))
                    readme_text = z.read(sname + "/README.txt").decode()
                    check(not re.search("[\u2013\u2014]", readme_text) and "-assets" not in readme_text, n + ": README wording")
            with zipfile.ZipFile(os.path.join(out, release[0])) as z:
                listing = z.namelist()
                if family == "macos":
                    check("Gridline Suite/VST3/Gridline Suite/Plasma.vst3/Contents/MacOS/Plasma" in listing, "macos: VST3/<suite>/Plasma.vst3")
                    check("Plasma.vst3" not in str([x for x in listing if "/CLAP/" in x]), "macos: the VST3 zip holds VST3 only")
                elif family == "bsd":
                    check("Gridline Suite/freebsd-x86_64/VST3/Gridline Suite/Plasma.vst3/Contents/x86_64-linux/Plasma.so" in listing
                          and not any("netbsd" in x for x in listing), "bsd: one system per zip")
                else:
                    a = procs[0][1]
                    check("Gridline Suite/VST3/Gridline Suite/HiHat.vst3/Contents/%s/HiHat.so" % a in listing
                          and not any(procs[1][1] in x for x in listing), family + ": a per-processor VST3 zip holds that processor")
            if family in ("windows", "linux"):
                with zipfile.ZipFile(os.path.join(out, mini[0])) as z:
                    listing = z.namelist()
                    for _, arch in procs:
                        check("Gridline Suite Mini/VST3/Gridline Suite Mini/Plasma.vst3/Contents/%s/Plasma.so" % arch in listing,
                              family + ": the Mini zip's VST3 bundle carries " + arch)
                    for label, _ in procs:
                        check("Gridline Suite Mini/CLAP/%s/Gridline Suite Mini/Plasma.clap" % label in listing,
                              family + ": the Mini zip's CLAP for " + label)
            if family == "macos":
                with zipfile.ZipFile(os.path.join(out, "Gridline-Suite-0.8.0-macos-au-instruments.zip")) as z:
                    pl = plistlib.loads(z.read("Gridline Suite/Components/Gridline Suite/Plasma.component/Contents/Info.plist"))
                    check([c["subtype"] for c in pl["AudioComponents"]] == ["plas"], "macos: the AU file is the built one, as it is")
            # Single-plugin zips stay for tests; the release page does not place them.
            names = package("gridline", family, "0.8.0", cat, inputs, os.path.join(tmp, "singles", family), lic, singles_only=True)
            check(len(names) == 4 and "Gridline-Suite-HiHat-0.8.0-%s.zip" % family in names, family + ": single names %s" % names)
            for n in names:
                check(downloads.classify(n, "0.8.0") is None, family + ": the release page does not place " + n)
            # reproducible
            again = os.path.join(tmp, "again", family)
            package("gridline", family, "0.8.0", cat, inputs, again, lic)
            for n in release:
                with open(os.path.join(out, n), "rb") as f1, open(os.path.join(again, n), "rb") as f2:
                    check(f1.read() == f2.read(), family + ": the same zip twice: " + n)
        # A zip GitHub would refuse stops the run that writes it, with its size.
        global FILE_LIMIT
        keep, FILE_LIMIT, said = FILE_LIMIT, 1000, ""
        try:
            package("gridline", "bsd", "0.8.0", cat, inputs, os.path.join(tmp, "large"), lic)
        except SystemExit as ex:
            said = str(ex)
        FILE_LIMIT = keep
        check("Gridline-Suite-0.8.0-freebsd-x86_64-vst3.zip is" in said and os.listdir(os.path.join(tmp, "large")) ==
              ["Gridline-Suite-0.8.0-freebsd-x86_64-vst3.zip"], "a zip over the limit stops the run at once: " + said)
        # A format missing some plugins is refused.
        bad = os.path.join(tmp, "in", "bad")
        fake_single(bad, "Gridline Suite", "clap", cat[0], "linux", "x86_64-linux")
        try:
            package("gridline", "linux", "0.8.0", cat, [("x86_64", bad)], os.path.join(tmp, "bad-out"))
            refused = False
        except SystemExit as ex:
            refused = "have no clap file" in str(ex)
        check(refused, "a format missing some plugins is refused")
        check(single_name("mini", "Trim", "0.8.0", "macos") == "Gridline-Suite-Mini-Trim-0.8.0-macos.zip", "mini single name")
        check(all_name("mini", "0.8.0", "bsd") == "Gridline-Suite-Mini-0.8.0-bsd-all.zip", "mini all name")
    for f in fails:
        print("FAIL", f)
    print("package-plugins self-test: %s" % ("ok" if not fails else "%d failed" % len(fails)))
    return 1 if fails else 0


def main(argv):
    if argv[1:] == ["--self-test"]:
        return self_test()
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--suite", choices=sorted(SUITES), required=True)
    ap.add_argument("--family", choices=FAMILIES, required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--catalogue", required=True, help="gridline suite-info <suite> --json")
    ap.add_argument("--input", action="append", required=True, help="[LABEL=]folder the build put the plugin files in")
    ap.add_argument("--out", required=True)
    ap.add_argument("--license")
    ap.add_argument("--sign", action="store_true", help="macOS: sign each bundle ad hoc")
    ap.add_argument("--only", action="append", help="only these plugin types (testing)")
    ap.add_argument("--singles", action="store_true", help="also single-plugin zips (tests only, never released)")
    ap.add_argument("--singles-only", action="store_true", help="single-plugin zips and no all-plugins zip (tests only)")
    a = ap.parse_args(argv[1:])
    with open(a.catalogue, encoding="utf-8") as f:
        catalogue = json.load(f)
    names = package(a.suite, a.family, a.version, catalogue, _parse_inputs(a.input), a.out, a.license, a.sign, set(a.only or []), a.singles, a.singles_only)
    for n in names:
        print(n)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
