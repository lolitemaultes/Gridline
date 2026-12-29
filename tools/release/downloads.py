#!/usr/bin/env python3
"""Gridline release downloads: the machine list and the release page's download sections.

    downloads.py list  <files dir> --version V [--sums SHA256SUMS] --out Gridline-V-downloads.json
    downloads.py body  <downloads.json> [--notes notes.md] --out notes-with-downloads.md
    downloads.py --self-test

`list` reads every release file name (never the files' contents, except their size and the
checksum from SHA256SUMS) and says what each one is: product (app, suite, mini, extras), kind
(installer, all, app, portable, ...), system family and processor. `body` writes the release page: the release notes first, then a Downloads heading with
the four grouped sections in the approved order, each opened by a one-line note:

  1. Gridline (the app): one main download per system;
  2. Gridline Suite: the installer per system and the all-plugins zips per format;
  3. Gridline Suite Mini: the same two ways;
  4. Extras: media tools, crash symbols, source and checksums;

Names follow the plan's asset table; a name it cannot place fails the run,
but it is still listed (under Extras) with a warning, so a file is never left off the page. Public text only: no task numbers, no other products.

Every plugin is its own file. Gridline Suite's all-plugins downloads are one zip per format (and
processor or system; macOS: two, instruments and effects), Suite Mini's one zip per system family (macOS: one per
format). There are no single-plugin zips on the
page: a person who wants one plugin ticks it in the installer, so a single-plugin zip name is not placed.
"""
import argparse
import hashlib
import json
import os
import re
import sys

REPO = "https://github.com/lolitemaultes/Gridline/releases/download"

FAMILIES = ("macos", "windows", "linux", "bsd")
FAMILY_NAME = {"macos": "macOS", "windows": "Windows", "linux": "Linux", "bsd": "BSD"}

MAC_NOTE = ("The macOS files are not signed by Apple. The first time you open one, macOS blocks it: "
            "open System Settings > Privacy & Security, scroll down and click Open Anyway. On macOS 14 and "
            "older, right-click (or Control-click) the file and choose Open instead.")


def _family_of(system):
    if system.startswith("macos"):
        return "macos"
    if system.startswith("windows"):
        return "windows"
    if system.startswith("linux"):
        return "linux"
    if system.split("-")[0] in ("freebsd", "openbsd", "netbsd", "bsd"):
        return "bsd"
    return ""


def classify(name, version):
    """What a release file is, or None when the name is not one of ours."""
    v = re.escape(version)
    rules = [
        # ---- the plugins: Suite and Suite Mini
        (r"Gridline-Suite(-Mini)?-%s-(macos-universal)\.pkg" % v, "installer"),
        (r"Gridline-Suite(-Mini)?-%s-(windows)-setup\.exe" % v, "installer"),
        (r"Gridline-Suite(-Mini)?-%s-((?:linux|freebsd|openbsd|netbsd)-[a-z0-9_]+)-setup\.run" % v, "installer"),
        (r"Gridline-Suite(-Mini)?-%s-(macos|windows|linux|bsd)-all\.zip" % v, "all"),
        (r"Gridline-Suite(-Mini)?-%s-(macos|(?:windows|linux|freebsd|openbsd|netbsd)-[a-z0-9_]+)-(vst3|clap|au)(?:-(instruments|effects))?\.zip" % v, "all"),
        # ---- extras
        (r"Gridline-%s-media-tools-([a-z0-9_-]+)\.zip" % v, "media-tools"),
        (r"Gridline-%s-symbols-([a-z0-9_-]+)\.zip" % v, "symbols"),
        (r"Gridline-%s-source\.tar\.gz" % v, "source"),
        (r"Gridline-%s-SHA256SUMS" % v, "checksums"),
        (r"Gridline-%s-downloads\.json" % v, "list"),
        # ---- the app
        (r"Gridline-%s-(macos-universal)\.dmg" % v, "app"),
        (r"Gridline-%s-(windows-(?:x64|arm64))-installer\.exe" % v, "app"),
        (r"Gridline-%s-(windows-(?:x64|arm64))\.zip" % v, "portable"),
        (r"Gridline-%s-(linux-[a-z0-9_]+)\.(AppImage|deb|rpm|tar\.gz)" % v, "app"),
        (r"Gridline-%s-((?:freebsd|openbsd|netbsd)-[a-z0-9_]+)\.tar\.gz" % v, "app"),
    ]
    for pattern, kind in rules:
        m = re.fullmatch(pattern, name)
        if not m:
            continue
        g = m.groups()
        e = {"name": name, "kind": kind}
        if name.startswith("Gridline-Suite"):
            e["product"] = "mini" if g[0] else "suite"
            e["system"] = g[1]
            e["family"] = _family_of(g[1]) or g[1]
            if len(g) > 2 and g[2]:
                e["format"] = g[2]
            if len(g) > 3 and g[3]:
                e["part"] = g[3]
        elif kind in ("app", "portable"):
            e["product"] = "app"
            e["system"] = g[0]
            e["family"] = _family_of(g[0])
            e["format"] = g[1] if len(g) > 1 else name.rsplit(".", 1)[-1]
            if name.endswith(".tar.gz"):
                e["format"] = "tar.gz"
        else:
            e["product"] = "extras"
            if g:
                e["target"] = g[0]
        return e
    return None


def _sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def zip_members(path):
    """Every file in an all-plugins zip: its path, size and SHA-256. Gridline downloads the plugins a
    person ticks straight out of the zip (only those files' bytes) and checks each one against this
    list, which SHA256SUMS covers."""
    import zipfile
    out = []
    with zipfile.ZipFile(path) as z:
        for i in z.infolist():
            if i.filename.endswith("/"):
                continue
            h = hashlib.sha256()
            with z.open(i) as f:
                for chunk in iter(lambda: f.read(1 << 20), b""):
                    h.update(chunk)
            out.append({"path": i.filename, "size": i.file_size, "sha256": h.hexdigest()})
    return out


def refuse_old_setup_names(names):
    """Gridline 0.7.9 for Windows downloads a file of this name by itself, cannot start it and then
    never opens again (K-789). No release may carry the name, whatever its version."""
    bad = [n for n in names if re.search(r"^Gridline-(?!Suite).*-windows-(x64|arm64)-setup\.exe$", n, re.I)]
    if bad:
        raise SystemExit("downloads.py: %s: this name stops Gridline 0.7.9 on Windows from starting; "
                         "the app's Windows setup is called -installer.exe" % ", ".join(bad))


def build_list(files_dir, version, sums_path=None):
    """The list of every release file. Without `sums` each file's SHA-256 is computed here (the list
    is then written before SHA256SUMS, which covers it)."""
    sums = {}
    if sums_path and os.path.exists(sums_path):
        with open(sums_path, encoding="utf-8") as f:
            for line in f:
                parts = line.split()
                if len(parts) == 2:
                    sums[parts[1].lstrip("*")] = parts[0]
    refuse_old_setup_names(os.listdir(files_dir))
    out, unknown = [], []
    for name in sorted(os.listdir(files_dir)):
        if name == "Gridline-%s-downloads.json" % version:
            continue  # the list itself
        e = classify(name, version)
        if e is None:  # listed under Extras, and named in the log so the rules can learn it
            unknown.append(name)
            e = {"name": name, "kind": "other", "product": "extras"}
        path = os.path.join(files_dir, name)
        e["size"] = os.path.getsize(path)
        e["sha256"] = sums[name] if name in sums else _sha256_file(path)
        if e.get("product") in ("suite", "mini") and e.get("kind") == "all" and name.endswith(".zip"):
            e["members"] = zip_members(path)
        out.append(e)
    for name in unknown:
        print("::warning::downloads.py does not know the release file %s; it is listed under Extras" % name)
    return {"version": version, "files": out}


def _link(version, name, text=None):
    return "[%s](%s/v%s/%s)" % (text or name, REPO, version, name)


def _app_section(version, files):
    apps = [f for f in files if f["product"] == "app"]
    if not apps:
        return []
    rows = []
    order = [("macos", "macOS"), ("windows", "Windows"), ("linux", "Linux"), ("bsd", "FreeBSD, OpenBSD, NetBSD")]
    for fam, label in order:
        main = [f for f in apps if f["family"] == fam and f["kind"] == "app"]
        if main:
            rows.append("| %s | %s |" % (label, ", ".join(_link(version, f["name"]) for f in main)))
    lines = ["### Gridline", "", "Gridline itself, with every Gridline plugin included.", "", "| System | Download |", "| --- | --- |"]
    lines += rows
    portable = [f for f in apps if f["kind"] == "portable"]
    if portable:
        lines += ["", "More: portable Windows zips, no installer: " + ", ".join(_link(version, f["name"]) for f in portable) + "."]
    return lines + [""]


def _suite_section(version, files, product):
    title = "Gridline Suite" if product == "suite" else "Gridline Suite Mini"
    note = ("Only the plugins, for other music programs." if product == "suite"
            else "The small effects set, for other music programs.")
    mine = [f for f in files if f["product"] == product]
    if not mine:
        return []
    lines = ["### " + title, "", note, ""]
    inst = [f for f in mine if f["kind"] == "installer"]
    if inst:
        lines += ["**Installer**: one file per system; tick the plugins and the formats you want, even just one.", ""]
        for fam in FAMILIES:
            these = [f for f in inst if f["family"] == fam]
            if these:
                lines.append("- %s: %s" % (FAMILY_NAME[fam], ", ".join(_link(version, f["name"]) for f in these)))
        lines.append("")
    alls = [f for f in mine if f["kind"] == "all"]
    if alls:
        lines += ["**All plugins**: every plugin as its own file, no installer (a README inside says where each folder goes).", ""]
        if any("format" not in f for f in alls):  # one zip per system family (macOS: one per format)
            lines.append("- " + ", ".join(_link(version, f["name"], FAMILY_NAME[f["family"]] + (" " + _all_text(f) if "format" in f else ""))
                                           for fam in FAMILIES for f in alls if f["family"] == fam))
        else:  # one zip per format (and processor or system)
            for fam in FAMILIES:
                these = [f for f in alls if f["family"] == fam]
                if these:
                    lines.append("- %s: %s" % (FAMILY_NAME[fam], ", ".join(_link(version, f["name"], _all_text(f)) for f in these)))
        lines.append("")
    return lines


FORMAT_TEXT = {"vst3": "VST3", "clap": "CLAP", "au": "Audio Unit"}


def _all_text(f):
    """The link text of an all-plugins zip: its format, and its processor or system ("x86_64 VST3")."""
    if "format" not in f:
        return "every format"
    system = f["system"]
    where = "" if system == "macos" else (system if f["family"] == "bsd" else system.split("-", 1)[1]) + " "
    return where + FORMAT_TEXT.get(f["format"], f["format"]) + (" " + f["part"] if f.get("part") else "")


def _extras_section(version, files):
    ex = [f for f in files if f["product"] == "extras"]
    if not ex:
        return []
    labels = {"media-tools": "Media tools", "symbols": "Crash symbol files", "source": "Source code",
              "checksums": "Checksums", "list": "List of every file (for scripts and package channels)", "other": "Other files"}
    lines = ["### Extras", "", "Not needed to make music.", ""]
    for kind in ("media-tools", "symbols", "source", "checksums", "list", "other"):
        these = [f for f in ex if f["kind"] == kind]
        if these:
            lines.append("- %s: %s" % (labels[kind], ", ".join(_link(version, f["name"]) for f in these)))
    return lines + [""]


def render_body(data, notes=""):
    version, files = data["version"], data["files"]
    # The page opens on the release notes (their banner and summary), as every release page has;
    # the grouped download sections follow under Downloads (user 2026-11-20, after 0.7.7 opened on
    # the tables).
    lines = [notes.strip(), ""] if notes.strip() else ["# Gridline %s" % version, ""]
    lines += ["## Downloads", ""]
    if any(f.get("family") == "macos" for f in files):
        lines += [MAC_NOTE, ""]
    lines += _app_section(version, files)
    lines += _suite_section(version, files, "suite")
    lines += _suite_section(version, files, "mini")
    lines += _extras_section(version, files)
    text = "\n".join(lines)
    for bad in ("—", "–"):
        if bad in text:
            raise SystemExit("downloads.py: a dash character in the release body")
    return text


def self_test():
    v = "0.8.0"
    names = [
        "Gridline-0.8.0-macos-universal.dmg", "Gridline-0.8.0-windows-x64-installer.exe", "Gridline-0.8.0-windows-arm64-installer.exe",
        "Gridline-0.8.0-windows-x64.zip", "Gridline-0.8.0-linux-amd64.deb", "Gridline-0.8.0-linux-x86_64.rpm",
        "Gridline-0.8.0-linux-x86_64.AppImage", "Gridline-0.8.0-linux-aarch64.tar.gz", "Gridline-0.8.0-freebsd-x86_64.tar.gz",
        "Gridline-Suite-0.8.0-macos-universal.pkg", "Gridline-Suite-0.8.0-windows-setup.exe",
        "Gridline-Suite-0.8.0-linux-x86_64-setup.run", "Gridline-Suite-0.8.0-netbsd-x86_64-setup.run",
        "Gridline-Suite-0.8.0-macos-vst3-instruments.zip", "Gridline-Suite-0.8.0-macos-au-effects.zip",
        "Gridline-Suite-Mini-0.8.0-macos-clap.zip", "Gridline-Suite-0.8.0-linux-x86_64-clap.zip",
        "Gridline-Suite-0.8.0-linux-aarch64-vst3.zip", "Gridline-Suite-0.8.0-windows-arm64-clap.zip", "Gridline-Suite-0.8.0-freebsd-x86_64-vst3.zip",
        "Gridline-Suite-Mini-0.8.0-windows-setup.exe", "Gridline-Suite-Mini-0.8.0-linux-all.zip",
        "Gridline-0.8.0-media-tools-linux-x86_64.zip", "Gridline-0.8.0-symbols-macos-universal.zip",
        "Gridline-0.8.0-source.tar.gz", "Gridline-0.8.0-SHA256SUMS",
    ]
    fails = []

    def check(ok, what):
        if not ok:
            fails.append(what)

    got = {n: classify(n, v) for n in names}
    for n, e in got.items():
        check(e is not None, "placed: " + n)
    check(got["Gridline-0.8.0-linux-amd64.deb"]["format"] == "deb", "deb format")
    check(got["Gridline-0.8.0-linux-aarch64.tar.gz"]["format"] == "tar.gz", "tar.gz format")
    check(got["Gridline-0.8.0-freebsd-x86_64.tar.gz"]["family"] == "bsd", "freebsd is bsd")
    check(got["Gridline-0.8.0-windows-x64.zip"]["kind"] == "portable", "portable zip")
    # No single-plugin zips for release (each would be as large as the suite): such a name is not placed.
    for single in ("Gridline-Suite-Plasma-0.8.0-macos.zip", "Gridline-Suite-Mini-Compressor-0.8.0-linux.zip"):
        check(classify(single, v) is None, "a single-plugin zip is not a release file: " + single)
    check(got["Gridline-Suite-Mini-0.8.0-linux-all.zip"]["kind"] == "all" and got["Gridline-Suite-Mini-0.8.0-linux-all.zip"]["product"] == "mini",
          "Mini all zip")
    check(got["Gridline-Suite-0.8.0-netbsd-x86_64-setup.run"]["family"] == "bsd", "BSD installer")
    for n, fam, fmt in (("Gridline-Suite-0.8.0-macos-au-effects.zip", "macos", "au"), ("Gridline-Suite-0.8.0-linux-x86_64-clap.zip", "linux", "clap"),
                        ("Gridline-Suite-0.8.0-freebsd-x86_64-vst3.zip", "bsd", "vst3"), ("Gridline-Suite-0.8.0-windows-arm64-clap.zip", "windows", "clap")):
        e = got[n] or {}
        check(e.get("kind") == "all" and e.get("product") == "suite" and e.get("family") == fam and e.get("format") == fmt, "a zip of one format: " + n)
    check(classify("Gridline-Suite-0.8.0-linux-x86_64-lv2.zip", v) is None, "an unknown format is not placed")
    check(got["Gridline-Suite-0.8.0-windows-setup.exe"]["product"] == "suite", "the suite setup is not the app's")
    check(classify("Gridline-0.7.9-macos-universal.dmg", v) is None, "another version is not placed")
    check(classify("notes.md", v) is None, "a stray file is not placed")
    import tempfile
    import zipfile
    with tempfile.TemporaryDirectory() as tmp:
        zp = os.path.join(tmp, "Gridline-Suite-0.8.0-linux-x86_64-clap.zip")
        with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("Gridline Suite/", b"")
            z.writestr("Gridline Suite/CLAP/x86_64/Gridline Suite/Plasma.clap", b"plasma" * 100)
            z.writestr("Gridline Suite/README.txt", b"readme")
        with open(os.path.join(tmp, "Gridline-0.8.0-source.tar.gz"), "wb") as f:
            f.write(b"src")
        with open(os.path.join(tmp, "Gridline-0.8.0-downloads.json"), "w") as f:
            f.write("{}")
        lst = build_list(tmp, v)
        byname = {e["name"]: e for e in lst["files"]}
        check("Gridline-0.8.0-downloads.json" not in byname, "the list does not list itself")
        check(byname["Gridline-0.8.0-source.tar.gz"].get("sha256") == hashlib.sha256(b"src").hexdigest(), "without SHA256SUMS each file is hashed here")
        mem = byname[os.path.basename(zp)].get("members", [])
        check([m["path"] for m in mem] == ["Gridline Suite/CLAP/x86_64/Gridline Suite/Plasma.clap", "Gridline Suite/README.txt"],
              "an all-plugins zip lists its files (no folders): %r" % mem)
        check(mem and mem[0]["size"] == 600 and mem[0]["sha256"] == hashlib.sha256(b"plasma" * 100).hexdigest(), "each with its size and SHA-256")
        check("members" not in byname["Gridline-0.8.0-source.tar.gz"], "other files have no member list")
        for old in ("Gridline-0.8.0-windows-x64-setup.exe", "Gridline-1.2.0-windows-arm64-setup.exe"):
            with open(os.path.join(tmp, old), "wb") as f:
                f.write(b"x")
            said = ""
            try:
                build_list(tmp, v)
            except SystemExit as e:
                said = str(e)
            check(old in said and "0.7.9" in said, "a release with the old Windows setup name is refused: " + old)
            os.remove(os.path.join(tmp, old))
        check(refuse_old_setup_names(names) is None, "today's names pass")
    data = {"version": v, "files": [dict(got[n], size=1) for n in names]}
    body = render_body(data, "- Something new.")
    check(body.startswith("- Something new."), "the page opens on the release notes")
    check([l for l in body.splitlines() if l.startswith("## ")] == ["## Downloads"], "one Downloads heading after the notes")
    sections = [l for l in body.splitlines() if l.startswith("### ")]
    check(sections == ["### Gridline", "### Gridline Suite", "### Gridline Suite Mini", "### Extras"],
          "four grouped sections in order: %s" % sections)
    check("right-click" in body.split("### Gridline")[0].split("## Downloads")[1], "the macOS note opens Downloads")
    check("single" not in body.lower(), "no single-plugin downloads on the page")
    check("Gridline-Suite-Mini-0.8.0-windows-setup.exe" not in body.split("### Gridline Suite Mini")[0], "Mini files stay in their section")
    check(body.count("**Installer**") == 2 and body.count("**All plugins**") == 2, "each suite: installer and all zip")
    check("portable Windows zips" in body, "portable zips listed under More")
    suite_part = body.split("### Gridline Suite\n")[1].split("### Gridline Suite Mini")[0]
    check("- Linux: [x86_64 CLAP](" in suite_part and "[aarch64 VST3](" in suite_part and "- macOS: " in suite_part and "[VST3 instruments](" in suite_part
          and "[Audio Unit effects](" in suite_part and "[freebsd-x86_64 VST3](" in suite_part and "[arm64 CLAP](" in suite_part,
          "the Suite's zips per format: " + suite_part)
    mini_part = body.split("### Gridline Suite Mini")[1].split("### Extras")[0]
    check("- [macOS CLAP](" in mini_part and ", [Linux](" in mini_part, "the Mini zip per family: " + mini_part)
    for line in body.splitlines():
        if line.startswith("### "):
            nxt = body.splitlines()[body.splitlines().index(line) + 2]
            check(nxt and not nxt.startswith("|"), "a one-line note opens " + line)
    if fails:
        print("downloads.py self-test FAILED:\n  " + "\n  ".join(fails))
        return 1
    print("downloads.py self-test: ok (%d names)" % len(names))
    return 0


def main(argv):
    if argv[1:] == ["--self-test"]:
        return self_test()
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("list")
    a.add_argument("dir")
    a.add_argument("--version", required=True)
    a.add_argument("--sums")
    a.add_argument("--out", required=True)
    b = sub.add_parser("body")
    b.add_argument("list")
    b.add_argument("--notes")
    b.add_argument("--out", required=True)
    args = ap.parse_args(argv[1:])
    if args.cmd == "list":
        data = build_list(args.dir, args.version, args.sums)
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=1, sort_keys=True)
            f.write("\n")
    else:
        with open(args.list, encoding="utf-8") as f:
            data = json.load(f)
        notes = ""
        if args.notes:
            with open(args.notes, encoding="utf-8") as f:
                notes = f.read()
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(render_body(data, notes))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
