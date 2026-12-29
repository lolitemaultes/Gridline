#!/usr/bin/env python3
"""Gridline Suite and Suite Mini: the pick-your-plugins installers, one file per system.

    suite-installer.py --suite gridline|mini --family linux|bsd|macos|windows --version V
                       --catalogue members.json --input [LABEL=]DIR [--input ...] --out DIR
                       [--license LICENSE.txt]
    suite-installer.py --self-test
    suite-installer.py --print-names V        every installer file name of a release, one per line
    suite-installer.py --real-test SUITE SINGLES_DIR GRIDLINE_CLI   (macOS: the .pkg from this build's plugin files)
    suite-installer.py --real-run-test SINGLES_DIR GRIDLINE_CLI [ALONE_TEST]   (the .run from this build's plugin files)

Every plugin is its own file per format and needs nothing beside it (Plasma.vst3, Plasma.clap,
Plasma.component). An installer carries the files of every plugin of its suite and installs exactly
the plugins and formats picked: one file per picked plugin per picked format, in a folder named
after the suite (VST3/Gridline Suite/Plasma.vst3). Running it again changes the picks: the files of
plugins or formats no longer picked are removed. An older form of the suite (every plugin in one
bundle, "Gridline Suite.vst3") that this installer or Gridline put there is replaced. Suite and
Mini go through the same code; only the catalogue and the suite id differ. --input folders are
where the build put the plugin files (<DIR>/VST3/<suite name>/, <DIR>/CLAP/<suite name>/,
<DIR>/Components/<suite name>/).

  linux, bsd  Gridline-Suite[-Mini]-<V>-<label>-setup.run, one per processor or system (LABEL is
              "linux-x86_64", "freebsd-x86_64", ...): a shell script with an xz tar appended. It
              unpacks to a temporary folder and runs suite-setup/setup.sh (text picker, scripted
              options, receipt, uninstall; see that file).
  macos       Gridline-Suite[-Mini]-<V>-macos-universal.pkg (productbuild): a choice per format
              and per plugin (Instruments and Effects, by category), for everyone or for this user
              only. One package carries every plugin file as a solid xz tar; the format and plugin
              choices record the picks; a last package (suite-setup/mac-finish.sh) unpacks exactly
              the picked files, removes the ones no longer picked, signs each ad hoc and leaves an
              uninstall script in Application Support/Gridline/<suite name>.
  windows     Gridline-Suite[-Mini]-<V>-windows.iss and its files beside it, compiled in CI by Inno
              Setup into Gridline-Suite[-Mini]-<V>-windows-setup.exe: one setup for x64 and ARM64
              (the processor's CLAP is installed; each VST3 bundle carries both), a component per
              format and per plugin, per-user or all-users install, its own entry in installed apps.
              --input labels: x64, arm64.

Public text only: no task numbers, no other products.
"""
import argparse
import hashlib
import io
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
SUITES = {
    "gridline": {"name": "Gridline Suite", "asset": "Gridline-Suite"},
    "mini": {"name": "Gridline Suite Mini", "asset": "Gridline-Suite-Mini"},
}
OWNER = "suite-installer"


def installer_name(suite, version, family, label=""):
    a = SUITES[suite]["asset"]
    if family == "macos":
        return "%s-%s-macos-universal.pkg" % (a, version)
    if family == "windows":
        return "%s-%s-windows.iss" % (a, version)
    return "%s-%s-%s-setup.run" % (a, version, label)


def _fixed_mtime():
    try:
        return int(os.environ.get("SOURCE_DATE_EPOCH", ""))
    except ValueError:
        return 946684800


# ------------------------------------------------------------ linux, bsd ----

# The payload is xz (solid: the plugins share most of their bytes, so the whole suite packs to a
# small part of its files). Every Linux and BSD system the release targets has xz except OpenBSD,
# where it is one package (pkg_add xz); the header says so instead of failing in the middle.
RUN_HEADER = """#!/bin/sh
# %(title)s installer. Run it with: sh %(file)s   (options: sh %(file)s --help)
# It unpacks into a temporary folder, lets you pick plugins and formats, and installs them.
command -v xz >/dev/null 2>&1 || { echo "Error: this installer needs xz to unpack (OpenBSD: pkg_add xz; others: install the xz or xz-utils package)." >&2; exit 1; }
T=$(mktemp -d "${TMPDIR:-/tmp}/gridline-suite.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT INT TERM
L=$(awk '/^__GRIDLINE_PAYLOAD__$/ { print NR + 1; exit }' "$0")
tail -n +"$L" "$0" | xz -dc | (cd "$T" && tar -xf -) || { echo "Error: this installer file is damaged; download it again." >&2; exit 1; }
sh "$T/setup.sh" "$@"
exit $?
__GRIDLINE_PAYLOAD__
"""
FORMAT_DIRS = {"vst3": "VST3", "clap": "CLAP", "component": "Components"}


def file_of(member):
    """A plugin's file name without extension (the manifest's "file"; "Hi-hat" -> "HiHat")."""
    if member.get("file"):
        return member["file"]
    return "".join(w[:1].upper() + w[1:] for w in re.findall(r"[A-Za-z0-9]+", member["name"]))


def single_path(folder, sname, fmt, member):
    """Where the build puts a plugin's own file: <folder>/<VST3|CLAP|Components>/<suite name>/<file>.<ext>."""
    return os.path.join(folder, FORMAT_DIRS[fmt], sname, "%s.%s" % (file_of(member), fmt))


def single_formats(folder, sname, catalogue, fmts=("vst3", "clap")):
    """The formats `folder` holds a file of every plugin for (a format with some files missing is an error)."""
    out = []
    for fmt in fmts:
        have = [os.path.exists(single_path(folder, sname, fmt, m)) for m in catalogue]
        if any(have) and not all(have):
            missing = [file_of(m) for m, h in zip(catalogue, have) if not h]
            raise SystemExit("%s: %d plugins have no %s file in %s (%s...)" % (sname, len(missing), fmt, folder, ", ".join(missing[:5])))
        if have and all(have):
            out.append(fmt)
    return out


def catalogue_tsv(catalogue):
    clean = lambda s: str(s).replace("\t", " ").replace("\n", " ")
    return "".join("%s\t%s\t%s\t%s\t%s\n" % (clean(m["type"]), clean(m["name"]), clean(m.get("kind", "effect")), clean(m.get("category", "")),
                                             clean(file_of(m)))
                   for m in catalogue)


def _tar_add(tar, path, arcname, mtime):
    st = os.lstat(path)
    ti = tarfile.TarInfo(arcname)
    ti.mtime = mtime
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = ""
    if stat.S_ISDIR(st.st_mode):
        ti.type = tarfile.DIRTYPE
        ti.mode = 0o755
        tar.addfile(ti)
        for name in sorted(os.listdir(path)):
            _tar_add(tar, os.path.join(path, name), arcname + "/" + name, mtime)
    elif stat.S_ISLNK(st.st_mode):
        ti.type = tarfile.SYMTYPE
        ti.linkname = os.readlink(path)
        ti.mode = 0o777
        tar.addfile(ti)
    else:
        ti.size = st.st_size
        ti.mode = 0o755 if st.st_mode & 0o111 else 0o644
        with open(path, "rb") as f:
            tar.addfile(ti, f)


# xz settings: a dictionary several plugins long and large blocks, because the plugins share most of
# their bytes. Measured on Suite Mini's 70 files (1.25 GB, 4 cores): -9 gives 45 MB in 186 s; a
# 192 MiB dictionary 13.8 MB in 480 s with the default match finder, 14.1 MB in 46 s with hc4 (these).
# Unpacking needs about 200 MB of memory. The tool uses the threads the memory allows.
XZ_ARGS = ["-T0", "--memlimit-compress=70%", "--lzma2=preset=6,dict=192MiB,mf=hc4,nice=64", "--block-size=1GiB"]


def _xz(src, dst):
    """xz of a file, the same bytes on every run (fixed block size; the xz tool when there, for threads)."""
    if shutil.which("xz"):
        with open(src, "rb") as i, open(dst, "wb") as o:
            subprocess.run(["xz", "-q", "-c"] + XZ_ARGS, stdin=i, stdout=o, check=True)
        return
    import lzma
    filters = [{"id": lzma.FILTER_LZMA2, "preset": 6, "dict_size": 192 << 20, "mf": lzma.MF_HC4, "nice_len": 64}]
    with open(src, "rb") as i, lzma.open(dst, "wb", format=lzma.FORMAT_XZ, filters=filters) as o:
        shutil.copyfileobj(i, o, 1 << 20)


def build_run(suite, version, label, catalogue, folder, out_dir, license_text=None):
    """One .run for one processor (linux) or system (bsd). `folder` is where the build put the
    plugins' own files (<folder>/VST3/<suite name>/Plasma.vst3, <folder>/CLAP/<suite name>/Plasma.clap)."""
    sname = SUITES[suite]["name"]
    fmts = single_formats(folder, sname, catalogue)
    if not fmts:
        raise SystemExit("no %s plugin files in %s" % (sname, folder))
    name = installer_name(suite, version, "linux", label)
    mtime = _fixed_mtime()
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, name)
    with tempfile.TemporaryDirectory() as tmp:
        root = os.path.join(tmp, "p")
        os.makedirs(root)
        shutil.copy(os.path.join(HERE, "suite-setup", "setup.sh"), os.path.join(root, "setup.sh"))
        os.chmod(os.path.join(root, "setup.sh"), 0o755)
        with open(os.path.join(root, "suite.txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write("%s\t%s\t%s\n" % (suite, sname, version))
        with open(os.path.join(root, "catalogue.tsv"), "w", encoding="utf-8", newline="\n") as f:
            f.write(catalogue_tsv(catalogue))
        if license_text is not None:
            with open(os.path.join(root, "LICENSE.txt"), "w", encoding="utf-8", newline="\n") as f:
                f.write(license_text)
        tar_path = os.path.join(tmp, "payload.tar")
        with tarfile.open(tar_path, mode="w", format=tarfile.USTAR_FORMAT) as tar:
            for entry in sorted(os.listdir(root)):
                _tar_add(tar, os.path.join(root, entry), entry, mtime)
            ti = tarfile.TarInfo("plugins")
            ti.type, ti.mode, ti.mtime = tarfile.DIRTYPE, 0o755, mtime
            tar.addfile(ti)
            for fmt in fmts:
                ti = tarfile.TarInfo("plugins/" + fmt)
                ti.type, ti.mode, ti.mtime = tarfile.DIRTYPE, 0o755, mtime
                tar.addfile(ti)
                # Sorted by file name, so the same plugins always pack the same way.
                for m in sorted(catalogue, key=file_of):
                    _tar_add(tar, single_path(folder, sname, fmt, m), "plugins/%s/%s.%s" % (fmt, file_of(m), fmt), mtime)
        _xz(tar_path, tar_path + ".xz")
        with open(out, "wb") as f:
            f.write((RUN_HEADER % {"title": "%s %s" % (sname, version), "file": name}).encode("utf-8"))
            with open(tar_path + ".xz", "rb") as x:
                shutil.copyfileobj(x, f, 1 << 20)
    os.chmod(out, 0o755)
    return name


def _load_package_plugins():
    import importlib.util
    spec = importlib.util.spec_from_file_location("package_plugins", os.path.join(HERE, "package-plugins.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


# ----------------------------------------------------------------- macos ----

# Where the Audio Unit files go inside Components: straight in it as "Gridline <file>.component", because
# macOS does not find components in a subfolder there (tools/ci/check-au-folder.sh asks it), or, with True,
# in the suite's folder like VST3 and CLAP. The build and the zips keep Components/<suite name>/. The app
# does the same (placeIn in src/core/SuiteDownload.cpp).
MAC_AU_IN_FOLDER = False


def mac_target(sname, fmt, file):
    """Where a plugin's file goes, relative to the Plug-Ins folder."""
    if fmt == "component" and not MAC_AU_IN_FOLDER:
        return "Components/Gridline %s.component" % file
    return "%s/%s/%s.%s" % (FORMAT_DIRS[fmt], sname, file, fmt)


# Run by the last package, after the payload, the format choices and the plugin choices. $2 is the
# install location (/Library/Audio/Plug-Ins, or ~/Library/Audio/Plug-Ins for "this user only").
with open(os.path.join(HERE, "suite-setup", "mac-finish.sh"), encoding="utf-8") as _f:
    MAC_FINISH = _f.read()
# Both shell installers decide what is theirs with the same lines, kept in setup.sh.
with open(os.path.join(HERE, "suite-setup", "setup.sh"), encoding="utf-8") as _f:
    SH_OWN = re.search(r"# >>> own files[^\n]*\n(.*?)# <<< own files\n", _f.read(), re.S).group(1).rstrip("\n")

MAC_PICK = """#!/bin/sh
echo "%(value)s" >> "%(file)s"
exit 0
"""

MAC_BEGIN = """#!/bin/sh
rm -f "${GRIDLINE_SUITE_PICKS:-/tmp/%(pkgid)s.picks}" "${GRIDLINE_SUITE_FORMATS:-/tmp/%(pkgid)s.formats}"
exit 0
"""


def _xml(s):
    return str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")


def _choice_id(t):
    return "p." + re.sub(r"[^A-Za-z0-9]", "_", t)


def mac_distribution(suite, version, catalogue, fmts, pkgid, refs):
    """The Distribution file: refs maps a package id to its file name."""
    sname = SUITES[suite]["name"]
    fmt_titles = {"vst3": "VST3", "clap": "CLAP", "component": "Audio Unit"}
    lines = ['<?xml version="1.0" encoding="utf-8"?>', '<installer-gui-script minSpecVersion="2">',
             "  <title>%s %s</title>" % (_xml(sname), _xml(version)),
             '  <welcome file="welcome.txt" mime-type="text/plain"/>',
             '  <license file="LICENSE.txt" mime-type="text/plain"/>' if "license" in refs.get("_res", ()) else "",
             '  <domains enable_localSystem="true" enable_currentUserHome="true" enable_anywhere="false"/>',
             '  <options customize="always" require-scripts="false" hostArchitectures="x86_64,arm64"/>',
             "  <choices-outline>", '    <line choice="begin"/>', '    <line choice="payload"/>', '    <line choice="formats">']
    lines = [l for l in lines if l]
    for f in fmts:
        lines.append('      <line choice="fmt.%s"/>' % f)
    lines.append("    </line>")
    groups = []
    for kind, title in (("instrument", "Instruments"), ("effect", "Effects")):
        ms = [m for m in catalogue if m.get("kind") == kind]
        if not ms:
            continue
        cats = []
        for m in ms:
            c = m.get("category") or "Other"
            if c not in cats:
                cats.append(c)
        lines.append('    <line choice="%s">' % kind)
        for c in cats:
            cid = "%s.%s" % (kind, re.sub(r"[^A-Za-z0-9]", "_", c))
            lines.append('      <line choice="%s">' % cid)
            for m in ms:
                if (m.get("category") or "Other") == c:
                    lines.append('        <line choice="%s"/>' % _choice_id(m["type"]))
            lines.append("      </line>")
            groups.append((cid, c, ""))
        lines.append("    </line>")
        groups.append((kind, title, "Pick the %s to install." % title.lower()))
    lines += ['    <line choice="finish"/>', "  </choices-outline>",
              '  <choice id="begin" visible="false"><pkg-ref id="%s.begin"/></choice>' % pkgid,
              '  <choice id="payload" visible="false"><pkg-ref id="%s.payload"/></choice>' % pkgid,
              '  <choice id="formats" title="Formats" description="Each plugin you pick is one file in each format you pick."/>']
    for f in fmts:
        lines.append('  <choice id="fmt.%s" title="%s" description="%s"><pkg-ref id="%s.%s"/></choice>' % (
            f, fmt_titles[f], "Installed in Library/Audio/Plug-Ins/%s." % (os.path.dirname(mac_target(sname, f, "x"))), pkgid, f))
    for cid, title, desc in groups:
        lines.append('  <choice id="%s" title="%s" description="%s"/>' % (_xml(cid), _xml(title), _xml(desc)))
    for m in catalogue:
        lines.append('  <choice id="%s" title="%s" description="%s"><pkg-ref id="%s.%s"/></choice>' % (
            _choice_id(m["type"]), _xml(m["name"]), _xml("%s, %s" % (m.get("kind", ""), m.get("category", ""))), pkgid, _choice_id(m["type"])))
    lines.append('  <choice id="finish" visible="false"><pkg-ref id="%s.finish"/></choice>' % pkgid)
    for ident, fname in sorted(refs.items()):
        if ident == "_res":
            continue
        lines.append('  <pkg-ref id="%s" version="%s" onConclusion="none">%s</pkg-ref>' % (ident, _xml(version), _xml(fname)))
    lines.append("</installer-gui-script>")
    return "\n".join(lines) + "\n"


def _pkgbuild(args):
    subprocess.run(["pkgbuild", "--quiet"] + args, check=True, stdout=subprocess.DEVNULL)


def _script_dir(tmp, name, text, extra=None):
    d = os.path.join(tmp, "scripts", name)
    os.makedirs(d)
    p = os.path.join(d, "postinstall")
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.chmod(p, 0o755)
    for fname, content in (extra or {}).items():
        with open(os.path.join(d, fname), "w", encoding="utf-8", newline="\n") as f:
            f.write(content)
    return d


def mac_scripts(suite, version, catalogue, fmts=("vst3", "clap", "component")):
    """The finish script and its file list (also used by the self-test without pkgbuild)."""
    sname = SUITES[suite]["name"]
    pkgid = "org.gridline.suite.%s" % suite
    finish = MAC_FINISH % {"sname": sname, "pkgid": pkgid, "own": SH_OWN}
    files = "".join("%s\t%s\t%s/%s/%s.%s\t%s\n" % (m["type"], f, FORMAT_DIRS[f], sname, file_of(m), f, mac_target(sname, f, file_of(m)))
                    for m in catalogue for f in fmts)
    return pkgid, finish, files


def mac_payload(suite, catalogue, folder, out):
    """Every plugin's file of every format in one solid xz tar (they share most of their bytes)."""
    sname = SUITES[suite]["name"]
    fmts = single_formats(folder, sname, catalogue, ("vst3", "clap", "component"))
    with tempfile.TemporaryDirectory() as tmp:
        tar_path = os.path.join(tmp, "singles.tar")
        mtime = _fixed_mtime()
        with tarfile.open(tar_path, mode="w", format=tarfile.PAX_FORMAT) as tar:
            for f in fmts:  # one format after another: neighbours in the stream are alike
                for m in sorted(catalogue, key=file_of):
                    _tar_add(tar, single_path(folder, sname, f, m), "%s/%s/%s.%s" % (FORMAT_DIRS[f], sname, file_of(m), f), mtime)
        _xz(tar_path, out)
    return fmts


def build_pkg(suite, version, catalogue, folder, out_dir, license_text=None):
    """macOS .pkg. `folder` is where the build put the plugins' own files (VST3/, CLAP/, Components/)."""
    sname = SUITES[suite]["name"]
    name = installer_name(suite, version, "macos")
    pkgid = "org.gridline.suite.%s" % suite
    with tempfile.TemporaryDirectory() as tmp:
        comp = os.path.join(tmp, "pkgs")
        os.makedirs(comp)
        refs = {}
        root = os.path.join(tmp, "root", "payload")
        os.makedirs(root)
        fmts = mac_payload(suite, catalogue, folder, os.path.join(root, "singles.tar.xz"))
        if not fmts:
            raise SystemExit("no %s plugin files in %s" % (sname, folder))
        _, finish, files = mac_scripts(suite, version, catalogue, fmts)
        _pkgbuild(["--root", os.path.join(tmp, "root"), "--identifier", pkgid + ".payload", "--version", version,
                   "--install-location", "/Library/Application Support/Gridline/" + sname, os.path.join(comp, "payload.pkg")])
        refs[pkgid + ".payload"] = "payload.pkg"
        formats_file = "${GRIDLINE_SUITE_FORMATS:-/tmp/%s.formats}" % pkgid
        picks_file = "${GRIDLINE_SUITE_PICKS:-/tmp/%s.picks}" % pkgid
        for f in fmts:
            fname = "fmt-%s.pkg" % f
            _pkgbuild(["--nopayload", "--scripts", _script_dir(tmp, "fmt-" + f, MAC_PICK % {"value": f, "file": formats_file}),
                       "--identifier", "%s.%s" % (pkgid, f), "--version", version, os.path.join(comp, fname)])
            refs["%s.%s" % (pkgid, f)] = fname
        _pkgbuild(["--nopayload", "--scripts", _script_dir(tmp, "begin", MAC_BEGIN % {"pkgid": pkgid}), "--identifier", pkgid + ".begin",
                   "--version", version, os.path.join(comp, "begin.pkg")])
        refs[pkgid + ".begin"] = "begin.pkg"
        for m in catalogue:
            cid = _choice_id(m["type"])
            fname = "%s.pkg" % cid
            _pkgbuild(["--nopayload", "--scripts", _script_dir(tmp, cid, MAC_PICK % {"value": m["type"], "file": picks_file}),
                       "--identifier", "%s.%s" % (pkgid, cid), "--version", version, os.path.join(comp, fname)])
            refs["%s.%s" % (pkgid, cid)] = fname
        _pkgbuild(["--nopayload", "--scripts", _script_dir(tmp, "finish", finish, {"files.tsv": files}), "--identifier", pkgid + ".finish",
                   "--version", version, "--install-location", "/Library/Audio/Plug-Ins", os.path.join(comp, "finish.pkg")])
        refs[pkgid + ".finish"] = "finish.pkg"
        res = os.path.join(tmp, "res")
        os.makedirs(res)
        with open(os.path.join(res, "welcome.txt"), "w", encoding="utf-8") as f:
            f.write(mac_welcome(suite, version))
        if license_text is not None:
            with open(os.path.join(res, "LICENSE.txt"), "w", encoding="utf-8") as f:
                f.write(license_text)
            refs["_res"] = ("license",)
        dist = os.path.join(tmp, "Distribution.xml")
        with open(dist, "w", encoding="utf-8") as f:
            f.write(mac_distribution(suite, version, catalogue, fmts, pkgid, refs))
        os.makedirs(out_dir, exist_ok=True)
        subprocess.run(["productbuild", "--quiet", "--distribution", dist, "--package-path", comp, "--resources", res,
                        os.path.join(out_dir, name)], check=True, stdout=subprocess.DEVNULL)
    return name


def mac_welcome(suite, version):
    sname = SUITES[suite]["name"]
    return ("%s %s\n\nThis installs the %s plugins for other music programs. On the next pages, pick the\n"
            "formats (VST3, CLAP, Audio Unit) and the plugins you want: each plugin you pick is one file\n"
            "in each format you pick: VST3 and CLAP in a %s folder, Audio Units as\n"
            "\"Gridline <plugin>\" in Components. Run the installer again to change your\n"
            "picks; plugins you no longer pick are removed. An older %s with every plugin in\n"
            "one file is set aside: renamed to end in .gridline-old, so it does not show twice in your\n"
            "music program. Delete it when you no longer need it.\n\n"
            "The installer is not signed by Apple. If macOS says it cannot verify it, open System Settings >\n"
            "Privacy & Security, scroll down and click Open Anyway, then open the installer again.\n\n"
            "The plugins look for a new version once a day (no personal data; you can turn it off in any\n"
            "plugin's menu) and never install anything by themselves.\n\n"
            "To remove: Library/Application Support/Gridline/%s/Uninstall %s.command\n" % (sname, version, sname, sname, sname, sname, sname))


# --------------------------------------------------------------- windows ----

def _iss_name(t):
    return re.sub(r"[^A-Za-z0-9_]", "_", t)


def _iss_str(s):
    return str(s).replace('"', "'")


WIN_LABELS = (("x64", "not IsArm64"), ("arm64", "IsArm64"))


def _link_or_copy(src, dst, **kw):
    """The same file once more (the compiler only reads it): 11 GB of plugins need no second copy on a release runner's disk."""
    try:
        os.link(src, dst, **kw)
    except OSError:  # (another disk, or one without hard links)
        shutil.copy2(src, dst, **kw)
    return dst


def windows_payload(suite, catalogue, inputs, work):
    """The setup's files beside its script: vst3\\<file>.vst3 (one bundle carrying every processor) and
    clap\\<label>\\<file>.clap per processor. inputs: [(label, folder the build put the plugin files in)]."""
    sname = SUITES[suite]["name"]
    pp = _load_package_plugins()
    for label, folder in inputs:
        for fmt in single_formats(folder, sname, catalogue):
            for m in catalogue:
                src = single_path(folder, sname, fmt, m)
                if fmt == "vst3":
                    dst = os.path.join(work, "vst3", file_of(m) + ".vst3")
                    if os.path.isdir(dst):
                        pp.add_vst3_processors(dst, src, _link_or_copy)
                    else:
                        shutil.copytree(src, dst, symlinks=True, copy_function=_link_or_copy)
                else:
                    dst = os.path.join(work, "clap", label, file_of(m) + ".clap")
                    os.makedirs(os.path.dirname(dst), exist_ok=True)
                    _link_or_copy(src, dst)
    return work


def _component(m):
    kind = m.get("kind", "effect")
    return "%s\\c_%s\\p_%s" % (kind, _iss_name(m.get("category") or "Other"), _iss_name(m["type"]))


WIN_OWN = r"""{ Only what this setup can prove is its own is replaced or removed: placed.txt holds a line
  "<SHA-256><tab><path>" for every plugin it placed, and the file there must still match it. }
function PrintsFile(): String;
begin
  Result := ExpandConstant('{app}\placed.txt');
end;

function FolderLines(Dir, Inside: String): String;
var F: TFindRec;
begin
  Result := '';
  if FindFirst(Dir + '\*', F) then try
    repeat
      if (F.Name <> '.') and (F.Name <> '..') then begin
        if (F.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0 then
          Result := Result + FolderLines(Dir + '\' + F.Name, Inside + F.Name + '\')
        else
          Result := Result + GetSHA256OfFile(Dir + '\' + F.Name) + ' ' + Inside + F.Name + #10;
      end;
    until not FindNext(F);
  finally
    FindClose(F);
  end;
end;

function PrintOf(P: String): String;
begin
  Result := '';
  try
    if DirExists(P) then Result := GetSHA256OfUnicodeString(FolderLines(P, ''))
    else if FileExists(P) then Result := GetSHA256OfFile(P);
  except
    Result := '';
  end;
end;

function Proven(Path: String): Boolean;
var P, H: String; Known: TArrayOfString; I: Integer;
begin
  Result := False;
  P := ExpandConstant(Path);
  if not LoadStringsFromFile(PrintsFile(), Known) then Exit;
  H := PrintOf(P);
  if H = '' then Exit;
  for I := 0 to GetArrayLength(Known) - 1 do
    if CompareText(Known[I], H + #9 + P) = 0 then Result := True;
end;

function MoveAside(P: String): Boolean;
var T: String; N: Integer;
begin
  T := P + '.gridline-old';
  N := 2;
  while Present(T) do begin
    T := P + '.gridline-old-' + IntToStr(N);
    N := N + 1;
  end;
  Result := RenameFile(P, T);
  if not Result then Exit;
  Log('Set aside ' + P + ' as ' + T);
  N := GetArrayLength(MovedFrom);
  SetArrayLength(MovedFrom, N + 1);
  SetArrayLength(MovedTo, N + 1);
  MovedFrom[N] := P;
  MovedTo[N] := T;
end;

{ A setup that stops before it is done: the files set aside get their own names back. }
procedure PutBack();
var I: Integer;
begin
  for I := GetArrayLength(MovedFrom) - 1 downto 0 do
    if not Present(MovedFrom[I]) then RenameFile(MovedTo[I], MovedFrom[I]);
  SetArrayLength(MovedFrom, 0);
  SetArrayLength(MovedTo, 0);
end;

{ One plugin in one format. StepAside: before the install, a ticked plugin's place is freed of anything
  that is not this setup's. StepNote: after it, what was placed is noted. StepHide, StepShow: while
  uninstalling, a file that is not this setup's has another name, so it is not deleted. }
procedure One(Step: Integer; Fmt, Comp, Path: String);
var P: String;
begin
  P := ExpandConstant(Path);
  if Step = StepAside then begin
    if (Trouble = '') and WizardIsComponentSelected(Fmt) and WizardIsComponentSelected(Comp) and Present(P) and not Proven(P) then
      if not MoveAside(P) then Trouble := P;
  end else if Step = StepNote then begin
    if WizardIsComponentSelected(Fmt) and WizardIsComponentSelected(Comp) and Present(P) then begin
      SetArrayLength(Placed, GetArrayLength(Placed) + 1);
      Placed[GetArrayLength(Placed) - 1] := PrintOf(P) + #9 + P;
    end;
  end else if Step = StepHide then begin
    if Present(P) and not Proven(P) then RenameFile(P, P + '.gridline-keep');
  end else if Step = StepShow then begin
    if Present(P + '.gridline-keep') and not Present(P) then RenameFile(P + '.gridline-keep', P);
  end;
end;
"""


def windows_iss(suite, version, catalogue, payload):
    """The Inno Setup script for the files windows_payload put in `payload`: a component per format
    and per plugin; each plugin's file of each format is installed when both are ticked, and removed
    again on a later run that unticks either."""
    sname = SUITES[suite]["name"]
    app_id = str(uuid.UUID(hashlib.md5(("gridline-suite-installer:" + suite).encode()).hexdigest()))
    asset = SUITES[suite]["asset"]
    L = []
    L += ["; %s %s: the pick-your-plugins installer (written by tools/release/suite-installer.py)." % (sname, version),
          "; Every plugin is its own file per format. Compile with Inno Setup 6: iscc this-file.iss", "",
          "[Setup]",
          "AppId={{%s}" % app_id.upper(),
          "AppName=%s" % sname, "AppVersion=%s" % version, "AppVerName=%s %s" % (sname, version),
          "AppPublisher=Gridline", "AppPublisherURL=https://github.com/lolitemaultes/Gridline",
          "DefaultDirName={autopf}\\Gridline\\%s" % sname, "DisableDirPage=yes", "DisableProgramGroupPage=yes",
          "PrivilegesRequired=admin", "PrivilegesRequiredOverridesAllowed=commandline dialog",
          "ArchitecturesAllowed=x64compatible or arm64", "ArchitecturesInstallIn64BitMode=x64compatible or arm64",
          "OutputBaseFilename=%s-%s-windows-setup" % (asset, version), "OutputDir=.",
          # The plugins share most of their bytes: one solid stream with a dictionary several plugins long.
          # That needs over 2 GB of memory: in a 64-bit process of its own, as Inno Setup 6's compiler is a
          # 32-bit program and stops ("LZMA_Encode failed"). "fast": both processors' plugins are about 11 GB,
          # which the ultra settings pack at 1.3 MB a second (over two hours); this is some 8 times faster on
          # plugins that share their bytes, for a file about 5 % larger.
          "Compression=lzma2/fast", "SolidCompression=yes", "LZMADictionarySize=196608", "LZMANumFastBytes=64",
          "LZMAUseSeparateProcess=yes",
          "WizardStyle=modern", "UninstallDisplayName=%s" % sname, "Uninstallable=yes", "",
          "[Types]",
          'Name: "full"; Description: "Every plugin, every format"',
          'Name: "custom"; Description: "Pick plugins and formats"; Flags: iscustom', "",
          "[Components]",
          'Name: "fmt"; Description: "Formats"; Types: full custom; Flags: fixed',
          'Name: "fmt\\vst3"; Description: "VST3"; Types: full custom',
          'Name: "fmt\\clap"; Description: "CLAP"; Types: full custom']
    for kind, title in (("instrument", "Instruments"), ("effect", "Effects")):
        ms = [m for m in catalogue if m.get("kind") == kind]
        if not ms:
            continue
        L.append('Name: "%s"; Description: "%s"; Types: full custom' % (kind, title))
        cats = []
        for m in ms:
            c = m.get("category") or "Other"
            if c not in cats:
                cats.append(c)
        for c in cats:
            cn = "%s\\c_%s" % (kind, _iss_name(c))
            L.append('Name: "%s"; Description: "%s"; Types: full custom' % (cn, _iss_str(c)))
            for m in ms:
                if (m.get("category") or "Other") == c:
                    L.append('Name: "%s"; Description: "%s"; Types: full custom' % (_component(m), _iss_str(m["name"])))
    vst3_dir = "{autocf}\\VST3\\%s" % sname
    clap_dir = "{autocf}\\CLAP\\%s" % sname
    have_vst3 = bool(payload) and os.path.isdir(os.path.join(payload, "vst3"))
    claps = [(label, chk) for label, chk in WIN_LABELS if payload and os.path.isdir(os.path.join(payload, "clap", label))]
    L += ["", "[Tasks]",
          'Name: "updatecheck"; Description: "Let the plugins check for updates (once a day, no personal data)"', "",
          "[InstallDelete]",
          "; The older form of the suite (every plugin in one file), when this installer put it there. Any",
          "; other copy is set aside before the install (SetAsideOld), never deleted.",
          'Type: filesandordirs; Name: "{autocf}\\VST3\\%s.vst3"; Check: OursOld(\'{autocf}\\VST3\\%s.vst3\\Contents\\Resources\')' % (sname, sname),
          'Type: files; Name: "{autocf}\\CLAP\\%s.clap"; Check: OursOld(\'{autocf}\\CLAP\\%s-assets\')' % (sname, sname),
          'Type: filesandordirs; Name: "{autocf}\\CLAP\\%s-assets"; Check: OursOld(\'{autocf}\\CLAP\\%s-assets\')' % (sname, sname),
          "; Plugins and formats ticked before but not now."]
    for m in catalogue:
        f, comp = file_of(m), _component(m)
        if have_vst3:
            L.append('Type: filesandordirs; Name: "%s\\%s.vst3"; Components: not (fmt\\vst3 and %s); Check: Proven(\'%s\\%s.vst3\')' % (vst3_dir, f, comp, vst3_dir, f))
        if claps:
            L.append('Type: files; Name: "%s\\%s.clap"; Components: not (fmt\\clap and %s); Check: Proven(\'%s\\%s.clap\')' % (clap_dir, f, comp, clap_dir, f))
    L += ["", "[Files]"]
    flags = "Flags: ignoreversion recursesubdirs createallsubdirs"
    # Grouped by format and processor, so similar files sit next to each other in the solid stream.
    if have_vst3:
        for m in catalogue:
            f = file_of(m)
            L.append('Source: "vst3\\%s.vst3\\*"; DestDir: "%s\\%s.vst3"; Components: fmt\\vst3 and %s; %s' % (f, vst3_dir, f, _component(m), flags))
    for label, chk in claps:
        for m in catalogue:
            L.append('Source: "clap\\%s\\%s.clap"; DestDir: "%s"; Components: fmt\\clap and %s; Check: %s; Flags: ignoreversion' % (
                label, file_of(m), clap_dir, _component(m), chk))
    L += ["", "[UninstallDelete]",
          'Type: files; Name: "{app}\\placed.txt"',
          'Type: dirifempty; Name: "%s"' % vst3_dir,
          'Type: dirifempty; Name: "%s"' % clap_dir, "",
          "[Code]",
          "const StepAside = 1; StepNote = 2; StepHide = 3; StepShow = 4;",
          "var MovedFrom, MovedTo, Placed: TArrayOfString; Trouble: String; Done: Boolean;", "",
          "function OursOld(Meta: String): Boolean;",
          "var S: AnsiString;",
          "begin",
          "  Result := LoadStringFromFile(ExpandConstant(Meta) + '\\installed-by.txt', S) and (Pos('%s', S) = 1);" % OWNER,
          "end;", "",
          "function Present(P: String): Boolean;",
          "begin",
          "  Result := FileExists(P) or DirExists(P);",
          "end;", "",
          "{ An older copy this installer did not put there: renamed to end in .gridline-old, which music",
          "  programs do not load. Never deleted. Meta: where its marks are ('' when it cannot be ours). }",
          "procedure SetAsideOld(Path, Meta: String);",
          "var P, T: String; N: Integer;",
          "begin",
          "  P := ExpandConstant(Path);",
          "  if not Present(P) then Exit;",
          "  if (Meta <> '') and OursOld(Meta) then Exit;",
          "  T := P + '.gridline-old';",
          "  N := 2;",
          "  while Present(T) do begin",
          "    T := P + '.gridline-old-' + IntToStr(N);",
          "    N := N + 1;",
          "  end;",
          "  if RenameFile(P, T) then Log('Set aside ' + P + ' as ' + T)",
          "  else SuppressibleMsgBox('Could not set aside ' + P + '. Its plugins will show twice in your music program until you move it.', mbError, MB_OK, IDOK);",
          "end;", "",
          WIN_OWN, "procedure EachPlugin(Step: Integer);", "begin"]
    for fmt, d, have in (("vst3", vst3_dir, have_vst3), ("clap", clap_dir, bool(claps))):
        L += ["  One(Step, 'fmt\\%s', '%s', '%s\\%s.%s');" % (fmt, _component(m), d, file_of(m), fmt) for m in catalogue if have]
    L += ["end;", "",
          "function PrepareToInstall(var NeedsRestart: Boolean): String;",
          "begin",
          "  Result := '';",
          "  Trouble := '';",
          "  EachPlugin(StepAside);",
          "  if Trouble <> '' then begin",
          "    PutBack();",
          "    Result := 'Setup did not put ' + Trouble + ' there and cannot rename it to set it aside. Close your music program, or move that file, then try again.';",
          "  end;",
          "end;", "",
          "procedure DeinitializeSetup();",
          "begin",
          "  if not Done then PutBack();",
          "end;", "",
          "procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);",
          "begin",
          "  if CurUninstallStep = usUninstall then EachPlugin(StepHide);",
          "  if CurUninstallStep = usPostUninstall then EachPlugin(StepShow);",
          "end;", "",
          "procedure TurnOffUpdateCheck();",
          "var Dir, F, S: String; A: AnsiString;",  # LoadStringFromFile reads into an AnsiString
          "begin",
          "  Dir := ExpandConstant('{userappdata}\\gridline');",
          "  F := Dir + '\\update-check.json';",
          "  ForceDirectories(Dir);",
          "  S := '';",
          "  if LoadStringFromFile(F, A) then S := Trim(String(A));",
          "  if Pos('\"pluginsAuto\"', S) > 0 then begin",
          "    StringChangeEx(S, '\"pluginsAuto\":true', '\"pluginsAuto\":false', True);",
          "    SaveStringToFile(F, S, False);",
          "  end else if (Pos('{', S) = 1) and (Length(S) > 2) then begin",
          "    Insert('\"pluginsAuto\":false,', S, 2);",
          "    SaveStringToFile(F, S, False);",
          "  end else",
          "    SaveStringToFile(F, '{\"pluginsAuto\":false}' + #13#10, False);",
          "end;", "",
          "procedure CurStepChanged(CurStep: TSetupStep);",
          "begin",
          "  if CurStep = ssInstall then begin"]
    for path, meta in (("{autocf}\\VST3\\%s.vst3", "{autocf}\\VST3\\%s.vst3\\Contents\\Resources"),
                       ("{autocf}\\CLAP\\%s.clap", "{autocf}\\CLAP\\%s-assets"),
                       ("{autocf}\\CLAP\\%s-assets", "{autocf}\\CLAP\\%s-assets"),
                       (vst3_dir + "\\%s.vst3", ""), (clap_dir + "\\%s.clap", ""), (clap_dir + "\\%s-assets", "")):
        L.append("    SetAsideOld('%s', '%s');" % (path.replace("%s", sname), meta.replace("%s", sname)))
    L += ["  end;",
          "  if CurStep = ssPostInstall then begin",
          "    Done := True;",
          "    EachPlugin(StepNote);",
          "    SaveStringsToUTF8File(PrintsFile(), Placed, False);",  # paths may hold any user name
          "  end;",
          "  if (CurStep = ssPostInstall) and not WizardIsTaskSelected('updatecheck') then TurnOffUpdateCheck();",
          "end;"]
    return "\n".join(L) + "\n"


def build_iss(suite, version, catalogue, inputs, out_dir):
    """The script and its payload in out_dir (compile there with iscc). inputs: [(label, folder)]."""
    name = installer_name(suite, version, "windows")
    os.makedirs(out_dir, exist_ok=True)
    windows_payload(suite, catalogue, inputs, out_dir)
    with open(os.path.join(out_dir, name), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(windows_iss(suite, version, catalogue, out_dir))
    return name


# ------------------------------------------------------------- self test ----

def _write_file(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def _fake_single(folder, sname, fmt, member, arch):
    """A small stand-in for a plugin's own file as the build makes it (the layout matters, not the code)."""
    p = single_path(folder, sname, fmt, member)
    if fmt == "clap":
        _write_file(p, "single " + member["type"])
        os.chmod(p, 0o755)
    else:
        exe = os.path.join(p, "Contents", arch, file_of(member) + ".so")
        _write_file(exe, "single " + member["type"])
        os.chmod(exe, 0o755)
    return p


def lines(p):
    try:
        with open(p, encoding="utf-8") as f:
            return [l for l in f.read().splitlines() if l and not l.startswith("#")]
    except OSError:
        return []


def _own_files_test(check, what, install, uninstall, folder, share, tmp):
    """Only files the installer can prove are its own (place and content) are replaced or removed.
    install(plugins, extra_env) and uninstall() run one installer for CLAP and return (status, text)."""
    at = lambda n: os.path.join(folder, n)

    def put(p, text):
        if os.path.isdir(p) and not os.path.islink(p):
            shutil.rmtree(p)
        elif os.path.lexists(p):
            os.remove(p)
        _write_file(p, text)

    def backups():
        return lines(os.path.join(share, "backups.txt"))
    real = lambda p: os.path.exists(p) and lines(p) != ["theirs"]
    plasma, reverb = at("Plasma.clap"), at("Reverb.clap")
    put(plasma, "theirs")
    rc, text = install(["gl.plasma", "gl.reverb"])
    check(rc == 0 and real(plasma) and lines(plasma + ".gridline-old") == ["theirs"] and backups() == [plasma + ".gridline-old"] and plasma + ".gridline-old" in text,
          what + ": another maker's file in a plugin's place is set aside, listed and named: " + text)
    rc, text = install(["gl.plasma", "gl.reverb"])
    check(rc == 0 and real(plasma) and len(backups()) == 1 and not os.path.lexists(plasma + ".gridline-old-2"), what + ": its own file is simply replaced: " + text)
    put(plasma, "changed")
    rc, text = install(["gl.plasma", "gl.reverb"])
    check(rc == 0 and lines(plasma + ".gridline-old-2") == ["changed"] and lines(plasma + ".gridline-old") == ["theirs"],
          what + ": one changed since is set aside under the next number: " + text)
    # The move into place fails: what was there is back under its own name, and nothing claims otherwise.
    shim = os.path.join(tmp, "shim-" + what.split()[0])
    os.makedirs(shim, exist_ok=True)
    with open(os.path.join(shim, "mv"), "w") as f:
        f.write('#!/bin/sh\nfor a; do last=$a; done\nfor a; do case "$a" in *.gridline-old*|*.gridline-replaced) exec %s "$@" ;; esac; done\n'
                'case "$last" in */Plasma.clap) echo "mv: no space" >&2; exit 1 ;; esac\nexec %s "$@"\n' % (shutil.which("mv"), shutil.which("mv")))
    os.chmod(os.path.join(shim, "mv"), 0o755)
    path = {"PATH": shim + os.pathsep + os.environ.get("PATH", "")}
    before = open(plasma).read()
    rc, text = install(["gl.plasma", "gl.reverb"], path)
    check(rc != 0 and os.path.isfile(plasma) and open(plasma).read() == before, what + ": when the move fails, the installed plugin is still there: " + text)
    put(plasma, "theirs again")
    rc, text = install(["gl.plasma", "gl.reverb"], path)
    check(rc != 0 and lines(plasma) == ["theirs again"] and not os.path.lexists(plasma + ".gridline-old-3") and len(backups()) == 2,
          what + ": and another maker's file is back in its place: %r %s" % (backups(), text))
    # No longer picked, but not ours: left alone.
    rc, text = install(["gl.reverb"])
    check(rc == 0 and lines(plasma) == ["theirs again"] and real(reverb) and plasma in text, what + ": one no longer picked that is not its own stays, and is named: " + text)
    # A link in a plugin's place; a folder beside a plugin.
    rc, text = install(["gl.plasma", "gl.reverb"])
    _write_file(os.path.join(at("Reverb-assets"), "note.txt"), "keep")
    linked = os.path.join(tmp, "linked-" + what.split()[0], "their.clap")
    _write_file(linked, "linked")
    put(plasma, "")
    os.remove(plasma)
    os.symlink(linked, plasma)
    rc, text = uninstall()
    check(os.path.islink(plasma) and lines(linked) == ["linked"] and not os.path.lexists(reverb) and plasma in text,
          what + ": uninstall removes its own files, and leaves and names a link: " + text)
    check(os.path.isfile(os.path.join(at("Reverb-assets"), "note.txt")), what + ": a folder beside a plugin is not touched")
    put(plasma, "")
    os.remove(plasma)
    # A list cut off part-way proves nothing about the lines it lost.
    rc, text = install(["gl.plasma"])
    prints = os.path.join(share, "prints.txt")
    whole = open(prints).read() if os.path.exists(prints) else ""
    with open(prints, "w") as f:
        f.write(whole[:len(whole) // 2])
    rc, text = uninstall()
    check(rc == 0 and real(plasma) and plasma in text, what + ": with a cut-off list uninstall deletes nothing: " + text)


def _tar_reads_xz(tmp):
    """Whether this system's tar unpacks a .tar.xz as the macOS finish script asks it to (tar -xJf)."""
    d = os.path.join(tmp, "tar-xz")
    os.makedirs(d)
    path = os.path.join(d, "probe.tar.xz")
    with tarfile.open(os.path.join(d, "probe.tar"), "w") as t:
        ti = tarfile.TarInfo("probe")
        ti.size = 1
        t.addfile(ti, io.BytesIO(b"x"))
    _xz(os.path.join(d, "probe.tar"), path)
    r = subprocess.run(["tar", "-xJf", path, "-C", d], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return r.returncode == 0 and os.path.isfile(os.path.join(d, "probe"))


def self_test():
    fails = []

    def check(ok, what):
        if not ok:
            fails.append(what)

    pp = _load_package_plugins()
    cat = [{"type": "gl.plasma", "name": "Plasma", "kind": "instrument", "category": "Synth", "au": "aumu/plas/GrLn"},
           {"type": "gl.reverb", "name": "Reverb", "kind": "effect", "category": "Reverb", "au": "aufx/revb/GrLn"},
           {"type": "gl.hihat", "name": "Hi-hat", "kind": "instrument", "category": "Drums", "au": "aumu/hiht/GrLn"},
           {"type": "gl.edison", "name": "Loupe", "kind": "effect", "category": "Misc", "au": "aufx/edsn/GrLn"}]
    sys.path.insert(0, HERE)
    import downloads
    with tempfile.TemporaryDirectory() as tmp:
        # ---- linux .run: every plugin its own file; install, change picks, migrate, uninstall
        src = os.path.join(tmp, "in", "linux")
        for m in cat:
            _fake_single(src, "Gridline Suite", "vst3", m, "x86_64-linux")
            _fake_single(src, "Gridline Suite", "clap", m, "x86_64-linux")
        out = os.path.join(tmp, "out")
        name = build_run("gridline", "0.8.0", "linux-x86_64", cat, src, out, "licence\n")
        check(name == "Gridline-Suite-0.8.0-linux-x86_64-setup.run", "linux installer name")
        e = downloads.classify(name, "0.8.0")
        check(e is not None and e.get("kind") == "installer" and e.get("product") == "suite", "the release page places the .run")
        run = os.path.join(out, name)
        with open(run, "rb") as f:
            first = f.read()
        check(b"| xz -dc |" in first[:2000] and b"pkg_add xz" in first[:2000], "the .run unpacks with xz and says how to get it")
        again = os.path.join(tmp, "out2")
        build_run("gridline", "0.8.0", "linux-x86_64", cat, src, again, "licence\n")
        with open(os.path.join(again, name), "rb") as f:
            check(f.read() == first, "the .run is the same bytes when built again")
        # A shell script for Linux and the BSDs: what follows installs with it, so not on Windows (its paths and marks are others).
        if os.name != "nt":
            dest = os.path.join(tmp, "dest")
            home = os.path.join(tmp, "home")
            os.makedirs(home)
            env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=os.path.join(home, "cfg"), XDG_DATA_HOME=os.path.join(home, "data"), TMPDIR=tmp)
            for k in ("GRIDLINE_CONFIG_HOME", "GRIDLINE_SUITE_SYSLIB"):
                env.pop(k, None)

            def sh(*args, extra=None):
                r = subprocess.run(["sh", run] + list(args), env=dict(env, **(extra or {})), stdin=subprocess.DEVNULL,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                return r.returncode, r.stdout

            def tree(root):
                """Every file and bundle under root, relative ("vst3/Gridline Suite/Plasma.vst3"); bundles count as one."""
                got = []
                for d, dirs, files in os.walk(root):
                    rel = os.path.relpath(d, root)
                    for n in list(dirs):
                        if n.endswith((".vst3", ".component", ".clap")):
                            got.append(os.path.normpath(os.path.join(rel, n)))
                            dirs.remove(n)
                    got += [os.path.normpath(os.path.join(rel, n)) for n in files]
                return sorted(got)

            def plugins(root):
                return [p for p in tree(root) if not p.startswith("share" + os.sep)]

            rc, text = sh("--list")
            check(rc == 0 and "Plasma" in text and "4 plugins" in text, "the .run lists the plugins: " + text[:200])
            rc, text = sh("--dest", dest, "--yes", "--plugins", "Plasma", "--formats", "clap", "--no-update-check")
            check(rc == 0 and plugins(dest) == [os.path.join("clap", "Gridline Suite", "Plasma.clap")],
                  "Plasma as CLAP installs exactly one file: %r %s" % (plugins(dest), text))
            pclap = os.path.join(dest, "clap", "Gridline Suite", "Plasma.clap")
            check(os.access(pclap, os.X_OK), "the CLAP keeps its execute bit")
            with open(single_path(src, "Gridline Suite", "clap", cat[0]), "rb") as b2:
                check(os.path.isfile(pclap) and open(pclap, "rb").read() == b2.read(), "the installed file is the plugin's own file")
            check(lines(os.path.join(home, "cfg", "gridline", "update-check.json")) == ['{"pluginsAuto":false}'], "the update check opt-out is written")
            rc, text = sh("--dest", dest, "--yes", "--plugins", "Plasma,gl.reverb", "--formats", "vst3,clap")
            want = sorted(os.path.join(f, "Gridline Suite", n) for f, n in
                          (("vst3", "Plasma.vst3"), ("vst3", "Reverb.vst3"), ("clap", "Plasma.clap"), ("clap", "Reverb.clap")))
            check(rc == 0 and plugins(dest) == want, "two plugins in two formats: four files: %r" % plugins(dest))
            check(os.path.exists(os.path.join(dest, "vst3", "Gridline Suite", "Reverb.vst3", "Contents", "x86_64-linux", "Reverb.so")),
                  "a VST3 is copied whole")
            receipt = os.path.join(dest, "share", "gridline", "suite", "gridline", "receipt.txt")
            check(sorted(os.path.relpath(p, dest) for p in lines(receipt)) == want, "the receipt lists each file: %r" % lines(receipt))
            rc, text = sh("--dest", dest, "--yes", "--plugins", "instruments", "--formats", "vst3")
            check(rc == 0 and plugins(dest) == [os.path.join("vst3", "Gridline Suite", "HiHat.vst3"), os.path.join("vst3", "Gridline Suite", "Plasma.vst3")],
                  "running it again changes the picks and drops what is no longer picked: %r" % plugins(dest))
            check(not os.path.exists(os.path.join(dest, "clap", "Gridline Suite")), "an emptied suite folder is removed")
            rc, text = sh("--dest", dest, "--yes", "--plugins", "nothing-like-it")
            check(rc != 0 and "no plugin called" in text, "an unknown plugin is refused")
            rc, text = sh("--dest", dest, "--yes", "--plugins", "HiHat", "--formats", "vst3")
            check(rc == 0 and plugins(dest) == [os.path.join("vst3", "Gridline Suite", "HiHat.vst3")], "a plugin is found by its file name too")
            # Another vendor's plugins in the same folders are never touched.
            _write_file(os.path.join(dest, "vst3", "Other.vst3", "Contents", "x86_64-linux", "Other.so"), "x")
            _write_file(os.path.join(dest, "clap", "Other.clap"), "x")
            uninstall = os.path.join(dest, "share", "gridline", "suite", "gridline", "uninstall")
            r = subprocess.run(["sh", uninstall], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            check(r.returncode == 0 and plugins(dest) == [os.path.join("clap", "Other.clap"), os.path.join("vst3", "Other.vst3")],
                  "uninstall removes exactly what it installed: %r %s" % (plugins(dest), r.stdout))
            check(not os.path.exists(os.path.join(dest, "share", "gridline", "suite", "gridline")), "uninstall removes its receipt")

            # The older all-in-one bundles: this installer's own is removed; the app's or a hand copy is set aside.
            def legacy(root, where, owner):
                b = os.path.join(root, where)
                meta = (b[:-5] + "-assets") if b.endswith(".clap") else os.path.join(b, "Contents", "Resources")
                if b.endswith(".clap"):
                    _write_file(b, "engine")
                else:
                    _write_file(os.path.join(b, "Contents", "x86_64-linux", "Gridline Suite.so"), "engine")
                if owner == "ours":
                    _write_file(os.path.join(meta, "installed-by.txt"), "suite-installer 0.7.9\n")
                if owner in ("ours", "app"):
                    _write_file(os.path.join(meta, "gridline-suite.txt"), "Gridline Suite 0.7.9 1\n")
                return b
            old = os.path.join(tmp, "old")
            ours_v = legacy(old, os.path.join("vst3", "Gridline Suite.vst3"), "ours")
            app_c = legacy(old, os.path.join("clap", "Gridline Suite.clap"), "app")
            hand_v = legacy(old, os.path.join("vst3", "Gridline Suite", "Gridline Suite.vst3"), "app")  # zips carried the version file too
            rc, text = sh("--dest", old, "--yes", "--plugins", "Reverb")
            check(rc == 0 and not os.path.exists(ours_v), "the installer's own older bundle is removed: " + text)
            def aside_list(root):
                return lines(os.path.join(root, "share", "gridline", "suite", "gridline", "backups.txt"))
            kept = [app_c + ".gridline-old", app_c[:-5] + "-assets.gridline-old", hand_v + ".gridline-old"]
            check(not os.path.exists(app_c) and lines(kept[0]) == ["engine"] and os.path.isfile(os.path.join(kept[1], "gridline-suite.txt")),
                  "the app's older bundle is set aside whole, with its assets: " + text)
            check(not os.path.exists(hand_v) and lines(os.path.join(kept[2], "Contents", "x86_64-linux", "Gridline Suite.so")) == ["engine"],
                  "a hand-copied older bundle is set aside whole, never deleted")
            check(all(k in text for k in (kept[0], kept[2])) and sorted(aside_list(old)) == sorted(kept), "the installer says so and lists them: %r" % aside_list(old))
            # Again, with a hand copy without any mark of ours, and --replace (an older option, still accepted).
            hand_c = legacy(old, os.path.join("clap", "Gridline Suite.clap"), "nobody")
            rc, text = sh("--dest", old, "--yes", "--plugins", "Reverb", "--replace")
            again = [q for q in aside_list(old) if q.startswith(hand_c + ".gridline-old-")]
            check(rc == 0 and not os.path.exists(hand_c) and len(again) == 1 and lines(again[0]) == ["engine"] and all(os.path.exists(k) for k in kept),
                  "another one is set aside beside the first, also with --replace: %r %s" % (aside_list(old), text))
            r = subprocess.run(["sh", os.path.join(old, "share", "gridline", "suite", "gridline", "uninstall")], env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            check(r.returncode == 0 and all(os.path.exists(k) for k in kept + again) and all(k in r.stdout for k in kept + again)
                  and not [q for q in plugins(old) if q.endswith((".clap", ".vst3")) and "Reverb" in q],
                  "uninstall leaves the set-aside copies and names them: " + r.stdout)
            # A plugin the Linux package provides in /usr/lib is skipped per plugin and format; /usr/lib is never written.
            syslib = os.path.join(tmp, "usrlib")
            _write_file(os.path.join(syslib, "vst3", "Gridline Suite", "Plasma.vst3", "Contents", "x86_64-linux", "Plasma.so"), "pkg")
            _write_file(os.path.join(syslib, "clap", "Gridline Suite.clap"), "pkg")
            before = tree(syslib)
            pdest = os.path.join(tmp, "pdest")
            rc, text = sh("--dest", pdest, "--yes", "--plugins", "Plasma,Reverb", extra={"GRIDLINE_SUITE_SYSLIB": syslib})
            check(rc == 0 and plugins(pdest) == [os.path.join("vst3", "Gridline Suite", "Reverb.vst3")],
                  "plugins a package provides are skipped: %r %s" % (plugins(pdest), text))
            check("Skipped Plasma (vst3)" in text and "Skipped clap" in text, "the installer says what it skipped")
            check(tree(syslib) == before, "the package's folder is untouched")
            # Only its own files.
            odest = os.path.join(tmp, "own")
            oshare = os.path.join(odest, "share", "gridline", "suite", "gridline")

            def own_uninstall():
                r = subprocess.run(["sh", os.path.join(oshare, "uninstall")], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                return r.returncode, r.stdout
            _own_files_test(check, "linux", lambda ps, extra=None: sh("--dest", odest, "--yes", "--plugins", ",".join(ps), "--formats", "clap", extra=extra),
                            own_uninstall, os.path.join(odest, "clap", "Gridline Suite"), oshare, tmp)

        # Mini through the same code
        msrc = os.path.join(tmp, "in", "mini")
        mcat = [{"type": "gl.minitrim", "name": "Trim", "kind": "effect", "category": "Utility", "au": "aufx/mtrm/GrLn"}]
        for fmt in ("vst3", "clap"):
            _fake_single(msrc, "Gridline Suite Mini", fmt, mcat[0], "x86_64-linux")
        mname = build_run("mini", "0.8.0", "freebsd-x86_64", mcat, msrc, out)
        check(mname == "Gridline-Suite-Mini-0.8.0-freebsd-x86_64-setup.run", "Mini BSD installer name")
        e = downloads.classify(mname, "0.8.0")
        check(e is not None and e.get("product") == "mini" and e.get("family") == "bsd", "the release page places the Mini .run")
        run = os.path.join(out, mname)
        if os.name != "nt":
            rc, text = sh("--dest", os.path.join(tmp, "mdest"), "--yes")
            check(rc == 0 and plugins(os.path.join(tmp, "mdest")) == [os.path.join("clap", "Gridline Suite Mini", "Trim.clap"),
                                                                      os.path.join("vst3", "Gridline Suite Mini", "Trim.vst3")],
                  "the Mini installer installs: " + text)

        # A plugin missing from one format is an error when building, not a broken installer.
        os.remove(single_path(msrc, "Gridline Suite Mini", "clap", mcat[0]))
        mcat2 = mcat + [{"type": "gl.miniecho", "name": "Echo", "kind": "effect", "category": "Delay"}]
        _fake_single(msrc, "Gridline Suite Mini", "clap", mcat2[1], "x86_64-linux")
        try:
            build_run("mini", "0.8.0", "freebsd-x86_64", mcat2, msrc, os.path.join(tmp, "bad"))
            refused = False
        except SystemExit as ex:
            refused = "have no" in str(ex)
        check(refused, "a format missing some plugins is refused")
        run = os.path.join(out, name)

        # ---- macos: the Distribution, the payload and the finish script (run here on a scratch folder)
        pkgid, finish, files = mac_scripts("gridline", "0.8.0", cat)
        refs = {pkgid + ".vst3": "fmt-vst3.pkg", pkgid + ".begin": "begin.pkg", pkgid + ".finish": "finish.pkg", pkgid + ".payload": "payload.pkg"}
        refs.update({"%s.%s" % (pkgid, _choice_id(m["type"])): _choice_id(m["type"]) + ".pkg" for m in cat})
        dist = mac_distribution("gridline", "0.8.0", cat, ["vst3", "clap", "component"], pkgid, refs)
        import xml.dom.minidom
        try:
            xml.dom.minidom.parseString(dist)
            parsed = True
        except Exception:
            parsed = False
        check(parsed, "the Distribution file is well formed")
        check('enable_currentUserHome="true"' in dist and 'choice id="p.gl_plasma" title="Plasma"' in dist and "Audio Unit" in dist,
              "the Distribution offers this-user installs, plugins and formats")
        check(dist.index('line choice="begin"') < dist.index('line choice="payload"') < dist.index('line choice="formats"')
              < dist.index('line choice="finish"'), "begin first, then the payload, finish last")
        # (a shell script for macOS; as the .run above it cannot run on Windows, nor with a tar that reads no
        # .tar.xz: OpenBSD's; a Mac's does)
        if os.name != "nt" and not _tar_reads_xz(tmp):
            print("suite-installer self-test: skipped: the macOS finish script (this system's tar has no -J)")
        elif os.name != "nt":
            mac_src = os.path.join(tmp, "in", "macos")
            for m in cat:
                for fmt in ("vst3", "clap", "component"):
                    pp.fake_single(mac_src, "Gridline Suite", fmt, m, "macos", "")
            home_lib = os.path.join(tmp, "machome", "Library")
            plug = os.path.join(home_lib, "Audio", "Plug-Ins")
            sup = os.path.join(home_lib, "Application Support", "Gridline", "Gridline Suite")
            os.makedirs(os.path.join(sup, "payload"))
            fmts = mac_payload("gridline", cat, mac_src, os.path.join(sup, "payload", "singles.tar.xz"))
            check(fmts == ["vst3", "clap", "component"], "macos: the payload holds every format: %r" % fmts)
            sdir = os.path.join(tmp, "finish")
            os.makedirs(sdir)
            with open(os.path.join(sdir, "postinstall"), "w") as f:
                f.write(finish)
            with open(os.path.join(sdir, "files.tsv"), "w") as f:
                f.write(files)
            picks, formats = os.path.join(tmp, "picks"), os.path.join(tmp, "formats")
            fenv = dict(env, GRIDLINE_SUITE_PICKS=picks, GRIDLINE_SUITE_FORMATS=formats, GRIDLINE_SUITE_NO_SIGN="1")

            def finish_run(types, fmts_, extra=None):
                with open(picks, "w") as f:
                    f.write("".join(t + "\n" for t in types))
                with open(formats, "w") as f:
                    f.write("".join(x + "\n" for x in fmts_))
                if not os.path.exists(os.path.join(sup, "payload", "singles.tar.xz")):  # each install brings the payload again
                    os.makedirs(os.path.join(sup, "payload"), exist_ok=True)
                    mac_payload("gridline", cat, mac_src, os.path.join(sup, "payload", "singles.tar.xz"))
                return subprocess.run(["sh", os.path.join(sdir, "postinstall"), "x", plug, "/"], env=dict(fenv, **(extra or {})), stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, text=True)
            # The older one-bundle suite: this installer's own is removed; the app's and a hand copy are
            # set aside as .gridline-old (nothing the user put there is deleted).
            _write_file(os.path.join(plug, "Components", "Gridline Suite.component", "Contents", "Resources", "gridline-suite.txt"), "app")
            _write_file(os.path.join(plug, "CLAP", "Gridline Suite.clap", "Contents", "Resources", "installed-by.txt"), "suite-installer 0.7.9\n")
            _write_file(os.path.join(plug, "VST3", "Gridline Suite", "Gridline Suite.vst3", "Contents", "MacOS", "Gridline Suite"), "hand")
            r = finish_run(["gl.reverb", "gl.plasma"], ["component", "clap"])
            check(r.returncode == 0, "macos: the finish script runs: " + r.stdout)
            aside = lambda *p: os.path.join(plug, *p)
            backups = [aside("Components", "Gridline Suite.component.gridline-old"), aside("VST3", "Gridline Suite", "Gridline Suite.vst3.gridline-old")]
            bundles = [p for p in plugins(plug) if ".gridline-old" not in p]
            check(bundles == sorted([os.path.join("CLAP", "Gridline Suite", "Plasma.clap"), os.path.join("CLAP", "Gridline Suite", "Reverb.clap"),
                                     mac_target("Gridline Suite", "component", "Plasma"),
                                     mac_target("Gridline Suite", "component", "Reverb")]),
                  "macos: two plugins in two formats are four bundles: %r" % bundles)
            check(not os.path.exists(aside("CLAP", "Gridline Suite.clap")), "macos: this installer's older bundle is removed")
            check(not os.path.exists(aside("Components", "Gridline Suite.component")) and
                  lines(os.path.join(backups[0], "Contents", "Resources", "gridline-suite.txt")) == ["app"], "macos: the app's older bundle is set aside, whole")
            check(not os.path.exists(aside("VST3", "Gridline Suite", "Gridline Suite.vst3")) and
                  lines(os.path.join(backups[1], "Contents", "MacOS", "Gridline Suite")) == ["hand"], "macos: a hand copy is set aside, whole")
            check(sorted(lines(os.path.join(sup, "backups.txt"))) == sorted(backups), "macos: the receipt folder lists the copies set aside")
            check(os.path.isfile(os.path.join(plug, mac_target("Gridline Suite", "component", "Plasma"), "Contents", "MacOS", "Plasma")),
                  "macos: a bundle is unpacked whole")
            check(not os.path.exists(os.path.join(sup, "payload")) and not os.path.exists(picks), "macos: the payload and the picks are cleared")
            r = finish_run(["gl.hihat"], ["vst3"])
            bundles = [p for p in plugins(plug) if ".gridline-old" not in p]
            check(r.returncode == 0 and bundles == [os.path.join("VST3", "Gridline Suite", "HiHat.vst3")],
                  "macos: running it again changes the picks: %r %s" % (bundles, r.stdout))
            unin = os.path.join(sup, "Uninstall Gridline Suite.command")
            check(os.access(unin, os.X_OK), "macos: the uninstall command is left in Application Support")
            _write_file(os.path.join(plug, "VST3", "Other.vst3", "Contents", "MacOS", "Other"), "x")
            r = subprocess.run(["sh", unin], env=dict(env, PATH=os.environ.get("PATH", "")), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            bundles = [p for p in plugins(plug) if ".gridline-old" not in p]
            check(bundles == [os.path.join("VST3", "Other.vst3")] and not os.path.exists(sup),
                  "macos: uninstall removes exactly what it installed: %r" % bundles)
            check(all(os.path.isdir(b) for b in backups) and "stay where they are" in r.stdout, "macos: uninstall leaves the copies set aside, and says so")
            # Audio Units an earlier installer put in the other place (MAC_AU_IN_FOLDER): the next one moves them.
            global MAC_AU_IN_FOLDER
            here = MAC_AU_IN_FOLDER
            places = []
            for MAC_AU_IN_FOLDER in (not here, here):
                with open(os.path.join(sdir, "files.tsv"), "w") as f:
                    f.write(mac_scripts("gridline", "0.8.0", cat)[2])
                r = finish_run(["gl.plasma"], ["component"])
                places.append(mac_target("Gridline Suite", "component", "Plasma"))
                bundles = [p for p in plugins(plug) if ".gridline-old" not in p and "Other" not in p]
                check(r.returncode == 0 and bundles == [places[-1]], "macos: an Audio Unit is in one place, %s: %r %s" % (places[-1], bundles, r.stdout))
            check(places[0] != places[1], "macos: the two places differ")
            subprocess.run(["sh", unin], env=dict(env, PATH=os.environ.get("PATH", "")), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            check(not any("Plasma.component" in p for p in plugins(plug)), "macos: uninstall takes it from there")
            # Components itself a link (plug-ins kept on another disk): the Audio Units straight in it are still
            # this installer's. A link in the place of the suite's own folder proves nothing.
            def uninstall_text():
                r = subprocess.run(["sh", os.path.join(sup, "Uninstall Gridline Suite.command")], env=dict(env, PATH=os.environ.get("PATH", "")),
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                return r.stdout
            usual = plug, sup
            lib = os.path.join(tmp, "linked", "Library")
            plug, sup = os.path.join(lib, "Audio", "Plug-Ins"), os.path.join(lib, "Application Support", "Gridline", "Gridline Suite")
            disk = os.path.join(tmp, "other disk")
            os.makedirs(plug)
            os.makedirs(os.path.join(disk, "Components"))
            os.symlink(os.path.join(disk, "Components"), os.path.join(plug, "Components"))
            foreign = os.path.join(disk, "Components", "Gridline Reverb.component", "Contents", "x")
            _write_file(foreign, "theirs")
            units = lambda: sorted(os.listdir(os.path.join(disk, "Components")))
            for turn in ("placed", "replaced"):
                r = finish_run(["gl.plasma"], ["component"])
                check(r.returncode == 0 and units() == ["Gridline Plasma.component", "Gridline Reverb.component"] and "aside" not in r.stdout,
                      "macos: Components is a link: its own Audio Unit is %s, nothing set aside: %r %s" % (turn, units(), r.stdout))
            text = uninstall_text()
            check(units() == ["Gridline Reverb.component"] and lines(foreign) == ["theirs"] and "Left alone" not in text,
                  "macos: Components is a link: uninstall takes its own, another maker's stays: %r %s" % (units(), text))
            r = finish_run(["gl.plasma"], ["vst3"])
            suite_dir = os.path.join(plug, "VST3", "Gridline Suite")
            os.rename(suite_dir, os.path.join(disk, "Suite"))
            os.symlink(os.path.join(disk, "Suite"), suite_dir)
            text = uninstall_text()
            check(r.returncode == 0 and os.path.isdir(os.path.join(disk, "Suite", "Plasma.vst3")) and "Left alone" in text,
                  "macos: nothing is deleted through a link in the place of the suite's folder: " + text)
            plug, sup = usual

            def mac_install(ps, extra=None):
                r = finish_run(ps, ["clap"], extra)
                return r.returncode, r.stdout

            def mac_uninstall():
                r = subprocess.run(["sh", unin], env=dict(env, PATH=os.environ.get("PATH", "")), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                return r.returncode, r.stdout
            # The payload's CLAPs are bundles there; plain files take the same way and are easier to compare.
            flat = os.path.join(tmp, "in", "macflat")
            for m in cat:
                _fake_single(flat, "Gridline Suite", "clap", m, "")
            bundles_src, mac_src = mac_src, flat
            shutil.rmtree(sup, ignore_errors=True)
            _own_files_test(check, "macos", mac_install, mac_uninstall, os.path.join(plug, "CLAP", "Gridline Suite"), sup, tmp)
            mac_src = bundles_src
            if shutil.which("pkgbuild") and shutil.which("productbuild") and shutil.which("pkgutil"):
                pname = build_pkg("gridline", "0.8.0", cat, mac_src, out, "licence\n")
                check(pname == "Gridline-Suite-0.8.0-macos-universal.pkg", "macOS installer name")
                e = downloads.classify(pname, "0.8.0")
                check(e is not None and e.get("kind") == "installer", "the release page places the .pkg")
                ex = os.path.join(tmp, "expanded")
                subprocess.run(["pkgutil", "--expand", os.path.join(out, pname), ex], check=True)
                parts = sorted(os.listdir(ex))
                check("Distribution" in parts and "payload.pkg" in parts and "fmt-vst3.pkg" in parts and "finish.pkg" in parts and "p.gl_plasma.pkg" in parts,
                      "the .pkg holds the payload, format, plugin and finish packages: %r" % parts)

        # ---- windows: the payload and the Inno script
        wsrc = os.path.join(tmp, "in", "windows")
        for label, arch in (("x64", "x86_64-win"), ("arm64", "arm64-win")):
            for m in cat:
                for fmt in ("vst3", "clap"):
                    pp.fake_single(os.path.join(wsrc, label), "Gridline Suite", fmt, m, "windows", arch)
        wout = os.path.join(tmp, "wout")
        build_iss("gridline", "0.8.0", cat, [("x64", os.path.join(wsrc, "x64")), ("arm64", os.path.join(wsrc, "arm64"))], wout)
        with open(os.path.join(wout, "Gridline-Suite-0.8.0-windows.iss"), encoding="utf-8") as f:
            iss = f.read()
        check(os.path.isdir(os.path.join(wout, "vst3", "Plasma.vst3", "Contents", "x86_64-win")) and
              os.path.isdir(os.path.join(wout, "vst3", "Plasma.vst3", "Contents", "arm64-win")), "the setup's VST3 bundle carries both processors")
        check(os.path.isfile(os.path.join(wout, "clap", "x64", "HiHat.clap")) and os.path.isfile(os.path.join(wout, "clap", "arm64", "HiHat.clap")),
              "the setup carries each processor's CLAP")
        check("AppName=Gridline Suite" in iss and 'Name: "instrument\\c_Synth\\p_gl_plasma"; Description: "Plasma"' in iss, "the Inno script names components")
        comp = "instrument\\c_Synth\\p_gl_plasma"
        check('Source: "vst3\\Plasma.vst3\\*"; DestDir: "{autocf}\\VST3\\Gridline Suite\\Plasma.vst3"; Components: fmt\\vst3 and %s;' % comp in iss,
              "one VST3 entry per plugin, installed when the plugin and the format are ticked")
        check('Source: "clap\\arm64\\Plasma.clap"; DestDir: "{autocf}\\CLAP\\Gridline Suite"; Components: fmt\\clap and %s; Check: IsArm64;' % comp in iss
              and 'Source: "clap\\x64\\Plasma.clap"; DestDir: "{autocf}\\CLAP\\Gridline Suite"; Components: fmt\\clap and %s; Check: not IsArm64;' % comp in iss,
              "one CLAP entry per plugin and processor")
        check('Type: filesandordirs; Name: "{autocf}\\VST3\\Gridline Suite\\Plasma.vst3"; Components: not (fmt\\vst3 and %s)' % comp in iss and
              'Type: files; Name: "{autocf}\\CLAP\\Gridline Suite\\Plasma.clap"; Components: not (fmt\\clap and %s)' % comp in iss,
              "a later run that unticks a plugin or format removes its file")
        nfiles = len(re.findall(r"^Source: ", iss, re.M))
        ndel = len(re.findall(r"; Components: not \(", iss, re.M))
        check(nfiles == 3 * len(cat) and ndel == 2 * len(cat), "every plugin: 1 VST3 + 2 CLAP files, 2 removals (%d, %d)" % (nfiles, ndel))
        deleted = [l for l in iss.split("[InstallDelete]")[1].split("[Files]")[0].splitlines() if l.startswith("Type:") and "Components:" not in l]
        check(len(deleted) == 3 and all("; Check: OursOld('" in l for l in deleted), "windows: only this setup's own older bundle is deleted: %r" % deleted)
        for where in ("VST3\\Gridline Suite.vst3", "CLAP\\Gridline Suite.clap", "VST3\\Gridline Suite\\Gridline Suite.vst3", "CLAP\\Gridline Suite\\Gridline Suite.clap"):
            check("SetAsideOld('{autocf}\\%s'" % where in iss, "windows: any other older bundle is set aside: " + where)
        check("RenameFile(P, T)" in iss and ".gridline-old" in iss and "RemoveHandCopy" not in iss and "gridline-suite.txt" not in iss,
              "windows: set aside by renaming, whatever marks it carries")
        # Only its own files are replaced or removed (the script is only read here, not compiled or run).
        body = lambda what: iss.split(what, 1)[1].split("\nend;", 1)[0] if what in iss else ""
        each = body("procedure EachPlugin(Step: Integer);")
        check(all("One(Step, 'fmt\\%s', '%s', '{autocf}\\%s\\Gridline Suite\\%s.%s');" % (f, _component(m), f.upper(), file_of(m), f) in each
                  for m in cat for f in ("vst3", "clap")), "windows: every plugin's place is looked at")
        check("not Proven(P)" in body("procedure One(") and "MoveAside(P" in body("procedure One("), "windows: a file not proven its own is set aside first")
        check("EachPlugin(StepAside)" in body("function PrepareToInstall(") and "PutBack()" in body("function PrepareToInstall("),
              "windows: before anything is installed; put back when that fails")
        check("PutBack()" in body("procedure DeinitializeSetup("), "windows: and when the setup stops before it is done")
        check("GetSHA256OfFile" in body("function PrintOf(") and "EachPlugin(StepNote)" in body("procedure CurStepChanged("), "windows: what it placed is noted with its print")
        check("SaveStringsToUTF8File(PrintsFile()" in iss and "SaveStringToFile(PrintsFile()" not in iss, "windows: that list holds any user name")
        check(all("; Check: Proven('" in l for l in iss.splitlines() if "; Components: not (" in l), "windows: one no longer ticked is removed only when proven its own")
        check("EachPlugin(StepHide)" in body("procedure CurUninstallStepChanged(") and "EachPlugin(StepShow)" in body("procedure CurUninstallStepChanged("),
              "windows: uninstall leaves the others where they are")
        check("gridline-members" not in iss and "-assets\\*" not in iss, "no member lists, no assets folders")
        check("Check: IsArm64" in iss and "Check: not IsArm64" in iss, "one setup for both processors")
        check("PrivilegesRequiredOverridesAllowed=commandline dialog" in iss and "{autocf}" in iss, "per-user or all-users install")
        check("LZMAUseSeparateProcess=yes" in iss, "windows: compressed outside the compiler (Inno Setup 6 is a 32-bit program)")
        check("Compression=lzma2/fast" in iss, "windows: 11 GB of plugins pack within the release job's time")
        ids = re.findall(r"^AppId=\{\{([0-9A-F-]+)\}$", iss, re.M)
        mini_iss = windows_iss("mini", "0.8.0", mcat, wout)
        check(ids and ids != re.findall(r"^AppId=\{\{([0-9A-F-]+)\}$", mini_iss, re.M), "Suite and Mini have their own installed-apps entries")
        app_iss = os.path.join(HERE, "..", "windows", "gridline.iss")
        if os.path.exists(app_iss):
            with open(app_iss, encoding="utf-8", errors="replace") as f:
                app = f.read()
            check(ids[0] not in app.upper(), "the suite setup's id is not the app's")
            dele = app.split("[InstallDelete]")[1].split("\n[")[0] if "[InstallDelete]" in app else ""
            check("Gridline Suite" not in dele and "UninstallDelete" not in app, "windows: the app's installer deletes no older suite copy")
            for sname in ("Gridline Suite", "Gridline Suite Mini"):
                for where in ("VST3\\%s.vst3", "CLAP\\%s.clap", "CLAP\\%s-assets"):
                    check("SetAsideOld('{commoncf64}\\%s');" % (where % sname) in app, "windows: the app's installer sets it aside: " + where % sname)
            check("RenameFile(P, T)" in app and ".gridline-old-" in app and "CurStep = ssInstall" in app, "windows: by renaming, numbered, before the install")
        for text in (iss, dist, finish, mac_welcome("gridline", "0.8.0")):
            check(not re.search("[–—]", text), "no dashes in public text")
    for f in fails:
        print("FAIL", f)
    print("suite-installer self-test: %s" % ("ok" if not fails else "%d failed" % len(fails)))
    return 1 if fails else 0


# The systems the release builds installers for (labels of the .run files).
RUN_LABELS = ("linux-x86_64", "linux-aarch64", "freebsd-x86_64", "openbsd-x86_64", "netbsd-x86_64")


def release_installer_names(version):
    out = []
    for suite in SUITES:
        out.append(installer_name(suite, version, "macos"))
        out.append("%s-%s-windows-setup.exe" % (SUITES[suite]["asset"], version))
        out += [installer_name(suite, version, "linux", l) for l in RUN_LABELS]
    return out


def _mac_built(bundle, file):
    """Whether the build made this macOS bundle: its program and its Info.plist are there. (Configuring already
    writes every plugin's folder; the default build fills only those of gridline_singles_sample.)"""
    exe, plist = os.path.join(bundle, "Contents", "MacOS", file), os.path.join(bundle, "Contents", "Info.plist")
    return all(os.path.isfile(p) and os.path.getsize(p) > 0 for p in (exe, plist))


def _show_bundle(bundle):
    """What is in a bundle that failed: every file with its size, its Info.plist, codesign's own words."""
    print("# %s" % bundle)
    for d, _, ns in sorted(os.walk(bundle)):
        for n in sorted(ns):
            p = os.path.join(d, n)
            print("#   %o %10d %s" % (os.lstat(p).st_mode & 0o777, os.lstat(p).st_size, os.path.relpath(p, bundle)))
    plist = os.path.join(bundle, "Contents", "Info.plist")
    if os.path.isfile(plist):
        with open(plist, encoding="utf-8", errors="replace") as f:
            print("#   Info.plist: " + f.read().replace("\n", " ")[:3000])
    else:
        print("#   no Info.plist")
    with tempfile.TemporaryDirectory() as tmp:  # (signed in a copy: the installer's print is of what it placed)
        copy = os.path.join(tmp, os.path.basename(bundle))
        shutil.copytree(bundle, copy, symlinks=True)
        for args in (["-dvvv"], ["--force", "--sign", "-"]):
            r = subprocess.run(["codesign"] + args + [copy], capture_output=True, text=True)
            print("#   codesign %s: exit %d: %s" % (" ".join(args), r.returncode, (r.stdout + r.stderr).strip().replace("\n", " | ")))


def real_test(suite, singles_dir, cli):
    """macOS: the real .pkg made from this build's own plugin files (the plugins the build made in every
    format). The .pkg is built and taken apart; its finish step runs on a scratch Plug-Ins folder with
    two plugins picked, and every bundle it put there is signed ad hoc and verifies."""
    fails = []

    def check(ok, what):
        print("%s - %s" % ("ok" if ok else "not ok", what))
        if not ok:
            fails.append(what)

    sname = SUITES[suite]["name"]
    catalogue = json.loads(subprocess.run([cli, "suite-info", suite, "--json"], check=True, capture_output=True, text=True).stdout)
    fmts = ("vst3", "clap", "component")
    built = [m for m in catalogue if all(_mac_built(single_path(singles_dir, sname, f, m), file_of(m)) for f in fmts)]
    check(len(built) > 0, "%s: %d of %d plugins built in every format" % (sname, len(built), len(catalogue)))
    if not built:
        return 1
    built = sorted(built, key=file_of)[:REAL_RUN_PLUGINS]
    picks = [built[0]["type"], built[-1]["type"]]
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "out")
        name = build_pkg(suite, "0.0.0", built, singles_dir, out)
        size = os.path.getsize(os.path.join(out, name))
        check(size > 100000, "%s built from %s (%d bytes)" % (name, ", ".join(file_of(m) for m in built), size))
        ex = os.path.join(tmp, "expanded")
        subprocess.run(["pkgutil", "--expand", os.path.join(out, name), ex], check=True)
        parts = os.listdir(ex)
        check(sum(1 for p in parts if p.startswith("p.")) == len(built), "one choice package per plugin")
        check(all(("fmt-%s.pkg" % f) in parts for f in fmts) and "payload.pkg" in parts, "one package per format and the payload")
        lib = os.path.join(tmp, "Library")
        plug = os.path.join(lib, "Audio", "Plug-Ins")
        sup = os.path.join(lib, "Application Support", "Gridline", sname)
        os.makedirs(os.path.join(sup, "payload"))
        mac_payload(suite, built, singles_dir, os.path.join(sup, "payload", "singles.tar.xz"))
        pkgid, finish, files = mac_scripts(suite, "0.0.0", built)
        sdir = os.path.join(tmp, "finish")
        os.makedirs(sdir)
        with open(os.path.join(sdir, "postinstall"), "w") as f:
            f.write(finish)
        with open(os.path.join(sdir, "files.tsv"), "w") as f:
            f.write(files)
        pf, ff = os.path.join(tmp, "picks"), os.path.join(tmp, "formats")
        with open(pf, "w") as f:
            f.write("\n".join(picks) + "\n")
        with open(ff, "w") as f:
            f.write("vst3\nclap\ncomponent\n")
        env = dict(os.environ, GRIDLINE_SUITE_PICKS=pf, GRIDLINE_SUITE_FORMATS=ff)
        r = subprocess.run(["sh", os.path.join(sdir, "postinstall"), "x", plug, "/"], env=env, capture_output=True, text=True)
        check(r.returncode == 0 and "could not" not in r.stdout, "the finish step runs and signs: " + r.stdout.strip())
        for m in built:
            for f in fmts:
                b = os.path.join(plug, mac_target(sname, f, file_of(m)))
                if m["type"] not in picks:
                    check(not os.path.exists(b), "%s is not installed (not picked)" % os.path.relpath(b, plug))
                    continue
                check(os.path.isdir(b), "%s is installed" % os.path.relpath(b, plug))
                v = subprocess.run(["codesign", "--verify", "--deep", "--strict", b], capture_output=True, text=True)
                check(v.returncode == 0, "%s: its ad-hoc signature verifies %s" % (os.path.relpath(b, plug), v.stderr.strip()))
                check(_mac_built(b, file_of(m)), "%s: its program and Info.plist are in it" % os.path.relpath(b, plug))
                if v.returncode != 0:
                    _show_bundle(b)
        unin = os.path.join(sup, "Uninstall %s.command" % sname)
        subprocess.run(["sh", unin], capture_output=True, text=True)
        left = [os.path.join(d, n) for d, _, ns in os.walk(plug) for n in ns]
        check(not left, "the uninstall command leaves nothing: %r" % left[:3])
    print("%s real installers: %s" % (sname, "ok" if not fails else "%d failed" % len(fails)))
    return 1 if fails else 0


REAL_RUN_PLUGINS = 6


def real_run_test(singles_dir, cli, alone):
    """Linux and BSD: the .run made from this build's own plugin files (up to six plugins of each suite
    that the build made in both formats). Two picked plugins are installed into a scratch folder, are
    the built files byte for byte, then load and play from there with only system libraries
    (`alone`: the k484_singles_alone test program); a change of picks and the uninstall leave exactly
    what they should."""
    fails = []
    global XZ_ARGS
    XZ_ARGS = ["-T0", "-1"]  # what is tested here is the installer, not how small it packs

    def check(ok, what):
        print("%s - %s" % ("ok" if ok else "not ok", what))
        if not ok:
            fails.append(what)

    with tempfile.TemporaryDirectory() as tmp:
        home = os.path.join(tmp, "home")
        os.makedirs(home)
        env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=os.path.join(home, "cfg"), XDG_DATA_HOME=os.path.join(home, "data"), TMPDIR=tmp)
        for k in ("GRIDLINE_CONFIG_HOME", "GRIDLINE_SUITE_SYSLIB"):
            env.pop(k, None)
        for suite in ("gridline", "mini"):
            sname = SUITES[suite]["name"]
            catalogue = json.loads(subprocess.run([cli, "suite-info", suite, "--json"], check=True, capture_output=True, text=True).stdout)
            built = [m for m in catalogue if all(os.path.exists(single_path(singles_dir, sname, f, m)) for f in ("vst3", "clap"))]
            check(len(built) > 0, "%s: %d of %d plugins built as files of their own" % (sname, len(built), len(catalogue)))
            # A few are enough to prove the installer (the release check packs every plugin).
            built = sorted(built, key=file_of)[:REAL_RUN_PLUGINS]
            if not built:
                continue
            out = os.path.join(tmp, "out")
            name = build_run(suite, "0.0.0", "test", built, singles_dir, out)
            run = os.path.join(out, name)
            raw = sum(os.path.getsize(os.path.join(d, n)) for f in ("vst3", "clap") for m in built
                      for d, _, ns in os.walk(single_path(singles_dir, sname, f, m)) for n in ns) + \
                sum(os.path.getsize(single_path(singles_dir, sname, "clap", m)) for m in built)
            check(os.path.getsize(run) < raw / 2, "%s: %s packs %d files of %.1f MB into %.1f MB" % (
                sname, name, 2 * len(built), raw / 1e6, os.path.getsize(run) / 1e6))
            dest = os.path.join(tmp, "dest-" + suite)
            first, last = built[0], built[-1]

            def sh(*args):
                r = subprocess.run(["sh", run] + list(args), env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True)
                return r.returncode, r.stdout + r.stderr
            rc, text = sh("--dest", dest, "--yes", "--plugins", "%s,%s" % (first["type"], last["type"]), "--formats", "vst3,clap")
            check(rc == 0, "%s: the .run installs two plugins: %s" % (sname, text.strip()[-300:]))
            placed = []
            for m in {first["type"]: first, last["type"]: last}.values():
                for f in ("vst3", "clap"):
                    there = os.path.join(dest, f, sname, "%s.%s" % (file_of(m), f))
                    src = single_path(singles_dir, sname, f, m)
                    same = os.path.exists(there)
                    if same and f == "clap":
                        same = open(there, "rb").read() == open(src, "rb").read() and os.access(there, os.X_OK)
                    elif same:
                        for d, _, ns in os.walk(src):
                            for n in ns:
                                q = os.path.join(there, os.path.relpath(os.path.join(d, n), src))
                                same = same and os.path.isfile(q) and open(q, "rb").read() == open(os.path.join(d, n), "rb").read()
                    check(same, "%s: %s is the built file" % (sname, os.path.relpath(there, dest)))
                    placed.append(there)
            n_files = sum(1 for f in ("vst3", "clap") for x in os.listdir(os.path.join(dest, f, sname)))
            check(n_files == len(placed), "%s: exactly the picked files, nothing else (%d)" % (sname, n_files))
            if alone:
                r = subprocess.run([alone], env=dict(env, GRIDLINE_SINGLES_ALONE_FILES="|".join(placed)), capture_output=True, text=True)
                bad = [l for l in r.stdout.splitlines() if l.startswith("not ok")]
                check(r.returncode == 0 and not bad, "%s: the installed files load and play on their own%s" % (sname, (": " + "; ".join(bad[:3])) if bad else ""))
            rc, text = sh("--dest", dest, "--yes", "--plugins", first["type"], "--formats", "clap")
            check(rc == 0 and sorted(os.listdir(os.path.join(dest, "clap", sname))) == [file_of(first) + ".clap"]
                  and not os.path.exists(os.path.join(dest, "vst3", sname)), "%s: fewer picks remove the others" % sname)
            r = subprocess.run(["sh", os.path.join(dest, "share", "gridline", "suite", suite, "uninstall")], env=env, capture_output=True, text=True)
            left = [os.path.join(d, n) for d, _, ns in os.walk(dest) for n in ns]
            check(r.returncode == 0 and not left, "%s: uninstall leaves nothing: %r" % (sname, left[:5]))
            shutil.rmtree(out)
    print("real .run installers: %s" % ("ok" if not fails else "%d failed" % len(fails)))
    return 1 if fails else 0


def _parse_inputs(values):
    out = []
    for v in values:
        label, sep, folder = v.partition("=")
        out.append((label, folder) if sep else ("", v))
    return out


def main(argv):
    if argv[1:] == ["--self-test"]:
        return self_test()
    if len(argv) == 3 and argv[1] == "--print-names":
        print("\n".join(release_installer_names(argv[2])))
        return 0
    if len(argv) in (4, 5) and argv[1] == "--real-run-test":
        return real_run_test(argv[2], argv[3], argv[4] if len(argv) == 5 else "")
    if len(argv) == 5 and argv[1] == "--real-test":
        return real_test(argv[2], argv[3], argv[4])
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--suite", choices=sorted(SUITES), required=True)
    ap.add_argument("--family", choices=("linux", "bsd", "macos", "windows"), required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--catalogue", required=True)
    ap.add_argument("--input", action="append", required=True, help="[LABEL=]folder with the suite's bundles")
    ap.add_argument("--out", required=True)
    ap.add_argument("--license")
    a = ap.parse_args(argv[1:])
    with open(a.catalogue, encoding="utf-8") as f:
        catalogue = json.load(f)
    lic = None
    if a.license:
        with open(a.license, encoding="utf-8") as f:
            lic = f.read()
    inputs = _parse_inputs(a.input)
    names = []
    if a.family in ("linux", "bsd"):
        for label, folder in inputs:
            if not label:
                raise SystemExit("--input needs a label for %s (linux-x86_64, freebsd-x86_64, ...)" % a.family)
            names.append(build_run(a.suite, a.version, label, catalogue, folder, a.out, lic))
    elif a.family == "macos":
        names.append(build_pkg(a.suite, a.version, catalogue, inputs[0][1], a.out, lic))
    else:
        names.append(build_iss(a.suite, a.version, catalogue, inputs, a.out))
    for n in names:
        print(n)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
