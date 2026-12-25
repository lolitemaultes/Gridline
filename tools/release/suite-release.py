#!/usr/bin/env python3
"""Gridline Suite and Suite Mini release files, as the release and packaging workflows make them.

    suite-release.py stage SRC OUT [--cli GRIDLINE] [--tar FILE.tar[.xz]]
    suite-release.py unpack FILE.tar[.xz] OUT
    suite-release.py build --family F --version V --input [LABEL=]DIR [--input ...] --out DIR
                           [--license FILE] [--sign] [--iscc ISCC]
    suite-release.py check --family F --version V --dir DIR [--catalogues DIR] [--install]
    suite-release.py --print-names V   every Gridline Suite and Suite Mini file of a release, one per line
    suite-release.py --self-test

One script for every system, so the release run and the packaging test run do the same thing.

stage   copies both suites' plugin files (every plugin its own file per format) out of a build
        (SRC/plugins/singles/VST3/<suite name>/...) or an installed tree (SRC/lib/vst3/<suite name>/,
        SRC/lib/clap/<suite name>/) into OUT/VST3/<suite name>/, OUT/CLAP/<suite name>/ and, on macOS,
        OUT/Components/<suite name>/. With --cli, the built `gridline` writes each suite's member
        catalogue next to them (catalogue-gridline.json, catalogue-mini.json). --tar packs OUT into
        one tar (.tar.xz: compressed), which keeps the execute bits through a workflow artifact;
        unpack opens it again.
build   writes, for Gridline Suite and Suite Mini, the all-plugins zips (package-plugins.py) and the
        pick-your-plugins installers (suite-installer.py) of one system family:
          macos    LABEL empty: Gridline-Suite[-Mini]-V-macos-universal.pkg; zips -macos-<vst3|clap|au>-<instruments|effects>.zip
                   (Suite), -macos-<vst3|clap|au>.zip (Mini)
          windows  LABEL x64 / arm64: Gridline-Suite[-Mini]-V-windows-setup.exe (with --iscc; each VST3
                   bundle carries both processors); zips -windows-<x64|arm64>-<vst3|clap>.zip (Suite),
                   -windows-all.zip (Mini)
          linux    LABEL x86_64 / aarch64: Gridline-Suite[-Mini]-V-linux-LABEL-setup.run; zips
                   -linux-LABEL-<vst3|clap>.zip (Suite), -linux-all.zip (Mini)
          bsd      LABEL freebsd-x86_64, ...: Gridline-Suite[-Mini]-V-LABEL-setup.run; zips
                   -LABEL-<vst3|clap>.zip (Suite), -bsd-all.zip (Mini)
        The catalogues come from the first input folder that has them.
check   the files of one family are all there and sound: every zip holds every plugin of its suite
        as its own file in each of its formats and processors, every plugin binary keeps its execute
        bit, and no zip carries member lists or assets folders; a .pkg holds one choice per plugin
        and the system installer reads its choices; a .run lists the plugins. --install also
        installs the first .run (two plugins) into a scratch folder and removes it again. Prints
        each file's size; fails if one comes near GitHub's 2 GiB limit per release file.
Public text only: no task numbers, no other products.
"""
import argparse
import ctypes
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
SUITES = {"gridline": "Gridline Suite", "mini": "Gridline Suite Mini"}
ASSET = {"gridline": "Gridline-Suite", "mini": "Gridline-Suite-Mini"}
FAMILIES = ("macos", "windows", "linux", "bsd")


def _load(name, file):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, file))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _rmtree(p):
    if os.path.isdir(p) and not os.path.islink(p):
        shutil.rmtree(p)
    elif os.path.lexists(p):
        os.remove(p)


# ------------------------------------------------------------------ stage ----

FORMAT_DIRS = {"vst3": "VST3", "clap": "CLAP", "component": "Components"}


def _single_roots(src, sname):
    """{format: folder holding <suite name>'s plugin files} in a build or an installed tree."""
    out = {}
    for fmt, d in FORMAT_DIRS.items():
        for cand in (os.path.join(src, "plugins", "singles", d, sname), os.path.join(src, d, sname),
                     os.path.join(src, "lib", fmt, sname)):
            if os.path.isdir(cand) and any(n.endswith("." + fmt) for n in os.listdir(cand)):
                out[fmt] = cand
                break
    return out


def _link_or_copy(src, dst, **kw):
    try:
        os.link(src, dst, **kw)
    except OSError:  # (another disk, or one without hard links)
        shutil.copy2(src, dst, **kw)
    return dst


def _clone_or_copy(src, dst, **kw):
    """A copy; on a Mac's own disk one that takes no space until it is changed (161 plugins in three formats, several GB)."""
    if sys.platform == "darwin" and not os.path.islink(src):
        try:
            if ctypes.CDLL(None).clonefile(os.fsencode(src), os.fsencode(dst), 0) == 0:
                return dst
        except AttributeError:
            pass
    return shutil.copy2(src, dst, **kw)


def stage(src, out, cli=None, tar=None):
    os.makedirs(out, exist_ok=True)
    found = []
    for sid, sname in SUITES.items():
        roots = _single_roots(src, sname)
        if not roots:
            raise SystemExit("no %s plugin files under %s" % (sname, src))
        for fmt, root in sorted(roots.items()):
            dst_dir = os.path.join(out, FORMAT_DIRS[fmt], sname)
            os.makedirs(dst_dir, exist_ok=True)
            n = 0
            for name in sorted(os.listdir(root)):
                if not name.endswith("." + fmt):
                    continue
                p, dst = os.path.join(root, name), os.path.join(dst_dir, name)
                # (only packed: several GB of files need no second copy on a release runner's disk)
                copy = _link_or_copy if tar else _clone_or_copy
                if os.path.isdir(p):
                    shutil.copytree(p, dst, symlinks=True, copy_function=copy)
                else:
                    copy(p, dst)
                    os.chmod(dst, os.stat(dst).st_mode | 0o755)  # a CLAP is one shared object; an installed tree may carry it as 644
                n += 1
            entries = [("/%s/" % n, 0) for n in os.listdir(dst_dir) if n.endswith("." + fmt)]
            for dp, _, fs in os.walk(dst_dir):
                rel = os.path.relpath(dp, dst_dir).replace(os.sep, "/")
                entries += [("/%s/" % rel, 0)] + [("/%s/%s" % (rel, f), os.path.getsize(os.path.join(dp, f))) for f in fs]
            hollow = _hollow(entries)
            if hollow:  # (a build of gridline_singles_sample leaves the other plugins' folders empty)
                raise SystemExit("%s %s: %d of %d plugins without a program (%s); build the target gridline_singles" % (
                    sname, fmt, len(hollow), n, "; ".join(hollow[:3])))
            found.append("%s %s: %d files" % (sname, fmt, n))
        if cli:
            r = subprocess.run([cli, "suite-info", sid, "--json"], check=True, capture_output=True, text=True)
            cat = json.loads(r.stdout)
            if not cat:
                raise SystemExit("%s suite-info %s --json lists no plugins" % (cli, sid))
            with open(os.path.join(out, "catalogue-%s.json" % sid), "w", encoding="utf-8") as f:
                json.dump(cat, f, indent=1)
    for f in found:
        print("staged", f)
    if tar:
        pack(out, tar)
    return found


def pack(folder, tar):
    """One tar of a folder's contents: a workflow artifact keeps no execute bits, a tar does. A name
    ending in .tar.xz is compressed (fast xz with a large dictionary: the plugin files share most of
    their bytes, so several GB of them travel between jobs as a small part of that)."""
    if not tar.endswith(".xz"):
        with tarfile.open(tar, "w") as t:
            _add_all(t, folder)
    elif shutil.which("xz"):  # straight into xz: the uncompressed tar never stands on the disk
        with open(tar, "wb") as o:
            x = subprocess.Popen(["xz", "-q", "-c", "-T0", "--memlimit-compress=70%", "--lzma2=preset=3,dict=192MiB", "--block-size=1GiB"],
                                 stdin=subprocess.PIPE, stdout=o)
            try:
                with tarfile.open(fileobj=x.stdin, mode="w|") as t:
                    _add_all(t, folder)
            finally:
                x.stdin.close()
                rc = x.wait()
        if rc:
            raise SystemExit("xz failed on %s (%d)" % (tar, rc))
    else:
        import lzma
        with lzma.open(tar, "wb", preset=1) as o, tarfile.open(fileobj=o, mode="w|") as t:
            _add_all(t, folder)


def _add_all(t, folder):
    for name in sorted(os.listdir(folder)):
        t.add(os.path.join(folder, name), arcname=name)


def unpack(tar, folder):
    """The other end of pack (a .tar or .tar.xz)."""
    os.makedirs(folder, exist_ok=True)
    with tarfile.open(tar, "r:xz" if tar.endswith(".xz") else "r") as t:
        t.extractall(folder)


# ------------------------------------------------------------------ build ----

def _parse_inputs(values):
    out = []
    for v in values:
        label, sep, folder = v.partition("=")
        out.append((label, folder) if sep else ("", v))
    return out


def _catalogue(inputs, sid):
    for _, folder in inputs:
        p = os.path.join(folder, "catalogue-%s.json" % sid)
        if os.path.isfile(p):
            with open(p, encoding="utf-8") as f:
                return json.load(f)
    raise SystemExit("no catalogue-%s.json in the input folders (stage it with --cli)" % sid)


def _license_text(path):
    if not path:
        return None
    with open(path, encoding="utf-8") as f:
        return f.read()


def _windows_setup(sid, version, catalogue, inputs, out, iscc, si):
    """The Inno Setup script with its files beside it (each VST3 bundle carrying both processors,
    each processor's CLAP), compiled when iscc is given."""
    work = os.path.join(out, "_setup-" + sid)
    _rmtree(work)
    iss = si.build_iss(sid, version, catalogue, inputs, work)
    exe = "%s-%s-windows-setup.exe" % (ASSET[sid], version)
    if not iscc:
        print("no Inno Setup compiler given: %s stays a script in %s" % (iss, work))
        return None
    subprocess.run([iscc, "/Q", iss], cwd=work, check=True)
    shutil.move(os.path.join(work, exe), os.path.join(out, exe))
    shutil.rmtree(work)
    return exe


def build(family, version, inputs, out, license_path=None, sign=False, iscc=None, only=None):
    """Builds a family's zips and installers. `only` (CI splits a release over runners) limits it to
    parts: "zips" (every suite's all-plugins zips), "installers" (every installer) or
    "run:<suite>:<label>" (one .run); None builds everything."""
    pp = _load("package_plugins", "package-plugins.py")
    si = _load("suite_installer", "suite-installer.py")
    lic = _license_text(license_path)
    labels = [label for label, _ in inputs]
    for token in only or []:
        parts = token.split(":")
        ok = token in ("zips", "installers") or (len(parts) == 3 and parts[0] == "run" and parts[1] in SUITES and parts[2] in labels
                                                 and family in ("linux", "bsd"))
        if not ok:
            raise SystemExit("--only %s: not a part of this build (zips, installers or run:<suite>:<one of %s>)" % (token, ", ".join(labels)))
    want = lambda token: only is None or token in only or (token.startswith("run:") and "installers" in only)
    os.makedirs(out, exist_ok=True)
    written = []
    for sid in SUITES:
        cat = _catalogue(inputs, sid)
        # The all-plugins zips.
        if want("zips"):
            written += pp.package(sid, family, version, cat, inputs, out, license_path, sign=sign and family == "macos")
        if not (want("installers") or any(want("run:%s:%s" % (sid, l)) for l in labels)):
            continue
        # The installers.
        if family == "macos":
            written.append(si.build_pkg(sid, version, cat, inputs[0][1], out, lic))
            pp.check_size(os.path.join(out, written[-1]))
        elif family == "windows":
            exe = _windows_setup(sid, version, cat, inputs, out, iscc, si)
            if exe:
                written.append(exe)
                pp.check_size(os.path.join(out, exe))
        else:
            for label, folder in inputs:
                if not want("run:%s:%s" % (sid, label)):
                    continue
                written.append(si.build_run(sid, version, ("linux-" + label) if family == "linux" else label, cat, folder, out, lic))
                pp.check_size(os.path.join(out, written[-1]))
    for n in written:
        print(n)
    return written


# ------------------------------------------------------------------ check ----

_BIN_DIR = re.compile(r"/Contents/(MacOS|[a-z0-9_]+-(win|linux|freebsd|openbsd|netbsd))/[^/]+$")
_PLUGIN = re.compile(r"^(.*/(VST3|CLAP|Components)(?:/[^/]+)?/(Gridline Suite(?: Mini)?))/([^/]+)\.(vst3|clap|component)(/|$)")
_FORMAT_ZIP = re.compile(r"^Gridline-Suite-[0-9][^-]*(?:-[a-z0-9.]+)?-(macos|(?:windows|linux|freebsd|openbsd|netbsd)-[a-z0-9_]+)-(vst3|clap|au)(?:-(?:instruments|effects))?\.zip$")


_BUNDLE = re.compile(r"^(.*/([^/]+\.(?:vst3|component)))/Contents/(?:(MacOS|[a-z0-9_]+-(?:win|linux|freebsd|openbsd|netbsd))(?:/([^/]*))?)?(?:/|$)")


def _hollow(entries):
    """The bundles without a program, as "<bundle>: no program for <folder>". entries: (path with /, its
    size). Every bundle beside another (same folder) has a program in each folder that one of them has:
    a bundle that lacks a processor is as broken there as an empty one."""
    have, where = {}, {}
    for name, size in entries:
        m = _BUNDLE.match(name) or re.match(r"^(.*/([^/]+\.(?:vst3|component)))/?$", name)
        if not m:
            continue
        got = have.setdefault(m.group(1), set())
        parent = m.group(1).rpartition("/")[0]
        dirs = where.setdefault(parent, set())
        if m.re is _BUNDLE and m.group(3):
            dirs.add(m.group(3))
            if m.group(4) and size > 0:
                got.add(m.group(3))
    bad = []
    for b, got in sorted(have.items()):
        parent, _, n = b.rpartition("/")
        gone = sorted(where[parent] - got) or ([] if got else ["any system"])
        if gone:
            bad.append("%s: no program for %s" % (n, ", ".join(gone)))
    return bad


def _zip_problems(path, files_by_suite):
    """What is wrong with an all-plugins zip (an empty list: nothing). files_by_suite: the plugin file
    names without extension per suite, and per (suite, "instruments" or "effects") for a zip of only
    those (from the catalogue), or nothing to skip that comparison."""
    bad = []
    sid = "mini" if os.path.basename(path).startswith("Gridline-Suite-Mini-") else "gridline"
    part = os.path.basename(path)[:-4].rpartition("-")[2]
    want = files_by_suite.get((sid, part)) if part in ("instruments", "effects") else files_by_suite.get(sid)
    want = set(want) if want else None
    with zipfile.ZipFile(path) as z:
        infos = z.infolist()
        groups = {}  # (folder, extension) -> plugin files in it
        for i in infos:
            m = _PLUGIN.match(i.filename)
            if m:
                if m.group(3) != SUITES[sid]:
                    bad.append("%s is in another suite's folder" % i.filename)
                groups.setdefault((m.group(1), m.group(5)), set()).add(m.group(4))
        if not groups:
            bad.append("no plugin files")
        for (folder, ext), got in sorted(groups.items()):
            if want is not None and got != want:
                missing, extra = sorted(want - got), sorted(got - want)
                bad.append("%s holds %d .%s files, the suite has %d (missing %s, extra %s)" % (
                    folder, len(got), ext, len(want), ", ".join(missing[:3]) or "none", ", ".join(extra[:3]) or "none"))
        for i in infos:
            if i.filename.endswith("/gridline-members.txt") or "-assets/" in i.filename:
                bad.append("%s: no member lists or assets folders belong in a zip of single files" % i.filename)
                break
        binaries = [i for i in infos if not i.filename.endswith("/") and
                    (_BIN_DIR.search(i.filename) or i.filename.endswith(".clap"))]
        if not binaries:
            bad.append("no plugin binaries")
        hollow = _hollow((i.filename, i.file_size) for i in infos)
        hollow += ["%s: no program in the file" % i.filename for i in infos if i.filename.endswith(".clap") and not i.file_size]
        if hollow:
            bad.append("%d plugins without a program: %s" % (len(hollow), "; ".join(hollow[:3])))
        for i in binaries:
            mode = (i.external_attr >> 16) & 0o777
            if mode & 0o111 != 0o111:
                bad.append("%s has mode %o, not executable" % (i.filename, mode))
        for top in ("README.txt", "PLUGINS.txt"):
            if not any(i.filename.endswith("/" + top) and i.filename.count("/") == 1 for i in infos):
                bad.append("no " + top)
    return bad, len(binaries), sum(len(g) for g in groups.values())


def check(family, version, folder, catalogues=None, install=False):
    fails = []
    types, files = {}, {}
    pp = _load("package_plugins", "package-plugins.py")
    for sid in SUITES:
        p = os.path.join(catalogues, "catalogue-%s.json" % sid) if catalogues else None
        if p and os.path.isfile(p):
            with open(p, encoding="utf-8") as f:
                cat = json.load(f)
            types[sid] = [m["type"] for m in cat]
            files[sid] = [pp.file_of(m) for m in cat]
            for part in pp.KINDS:
                files[(sid, part)] = [pp.file_of(m) for m in pp.part_of(cat, part)]
    dl = _load("downloads", "downloads.py")
    names = sorted(n for n in os.listdir(folder) if n.startswith("Gridline-Suite-") and os.path.isfile(os.path.join(folder, n)))
    for sid in SUITES:
        if family == "macos":
            expect = [z[0] for z in pp.zip_plan(sid, family, version, [("", ["vst3", "clap", "component"])])]
        elif pp.ZIPS[sid] == "family":
            expect = [pp.all_name(sid, version, family)]
        else:  # every system of the family has a zip of each format
            systems = {}
            for n in names:
                m = _FORMAT_ZIP.match(n)
                if m and n.startswith(ASSET[sid] + "-" + version + "-") and dl._family_of(m.group(1)) == family:
                    systems.setdefault(m.group(1), set()).add(m.group(2))
            if not systems:
                fails.append("no %s zips for %s" % (SUITES[sid], family))
            expect = ["%s-%s-%s-%s.zip" % (ASSET[sid], version, system, w) for system in sorted(systems) for w in ("vst3", "clap")]
        if family == "macos":
            expect.append("%s-%s-macos-universal.pkg" % (ASSET[sid], version))
        elif family == "windows":
            expect.append("%s-%s-windows-setup.exe" % (ASSET[sid], version))
        for e in expect:
            if e not in names:
                fails.append("missing " + e)
        runs = [n for n in names if n.startswith(ASSET[sid] + "-" + version + "-") and n.endswith("-setup.run")]
        if family in ("linux", "bsd") and not runs:
            fails.append("no %s .run installers" % SUITES[sid])
    print("%-62s %12s" % ("file", "bytes"))
    total = 0
    for n in names:
        p = os.path.join(folder, n)
        size = os.path.getsize(p)
        total += size
        print("%-62s %12d  (%.1f MB)" % (n, size, size / 1e6))
        e = dl.classify(n, version)
        if e is None or e.get("product") not in ("suite", "mini"):
            fails.append("the release page cannot place " + n)
        if size > pp.FILE_LIMIT:
            fails.append("%s is %.0f MB, near GitHub's 2 GiB limit per release file" % (n, size / 1e6))
        if n.endswith(".zip"):
            bad, nbin, nfiles = _zip_problems(p, files)
            print("    %d plugin files, %d binaries%s" % (nfiles, nbin, "" if not bad else ": " + "; ".join(bad[:5])))
            fails += [n + ": " + b for b in bad]
        elif n.endswith(".pkg"):
            fails += [n + ": " + b for b in _pkg_problems(p, n, types)]
        elif n.endswith(".run"):
            r = subprocess.run(["sh", p, "--list"], stdin=subprocess.DEVNULL, capture_output=True, text=True,
                               env=dict(os.environ, TMPDIR=tempfile.gettempdir()))
            sid = "mini" if n.startswith("Gridline-Suite-Mini-") else "gridline"
            m = re.search(r"(\d+) plugins", r.stdout)
            if r.returncode != 0 or not m:
                fails.append("%s --list: %s" % (n, (r.stdout + r.stderr).strip()[-200:]))
            elif sid in types and int(m.group(1)) != len(types[sid]):
                fails.append("%s lists %s plugins, the suite has %d" % (n, m.group(1), len(types[sid])))
    print("%-62s %12d  (%.1f MB)" % ("total", total, total / 1e6))
    if install:
        runs = [n for n in names if n.endswith("-setup.run")]
        if runs:
            sid = "mini" if runs[0].startswith("Gridline-Suite-Mini-") else "gridline"
            if sid in types:
                cat = [{"type": t, "file": f} for t, f in zip(types[sid], files[sid])]
                fails += _run_install(os.path.join(folder, runs[0]), SUITES[sid], [cat[0], cat[-1]])
            else:
                fails.append("--install needs --catalogues")
        for n in names:
            if n.endswith("-windows-setup.exe") and os.name == "nt":
                sid = "mini" if n.startswith("Gridline-Suite-Mini-") else "gridline"
                fails += _setup_install(os.path.join(folder, n), SUITES[sid], files.get(sid))
    for f in fails:
        print("FAIL", f)
    print("suite release files (%s): %s" % (family, "ok" if not fails else "%d problems" % len(fails)))
    return 1 if fails else 0


def _pkg_problems(path, name, types):
    bad = []
    if not shutil.which("pkgutil"):
        return bad
    sid = "mini" if name.startswith("Gridline-Suite-Mini-") else "gridline"
    with tempfile.TemporaryDirectory() as tmp:
        ex = os.path.join(tmp, "x")
        subprocess.run(["pkgutil", "--expand", path, ex], check=True)
        parts = os.listdir(ex)
        choices = sum(1 for p in parts if p.startswith("p.") and p.endswith(".pkg"))
        if sid in types and choices != len(types[sid]):
            bad.append("%d plugin choices, the suite has %d" % (choices, len(types[sid])))
        for f in ("vst3", "clap", "component"):
            if "fmt-%s.pkg" % f not in parts:
                bad.append("no %s package" % f)
    # The system installer reads the package and lists its choices (nothing is installed).
    r = subprocess.run(["installer", "-showChoicesXML", "-pkg", path, "-target", "CurrentUserHomeDirectory"],
                       capture_output=True, text=True)
    if r.returncode != 0 or "<plist" not in r.stdout:
        bad.append("installer -showChoicesXML: " + (r.stdout + r.stderr).strip()[-200:])
    else:
        n = r.stdout.count("<string>p.gl_")
        print("    the system installer reads %d plugin choices" % n)
        if sid in types and n < len(types[sid]):
            bad.append("the system installer shows %d plugin choices, the suite has %d" % (n, len(types[sid])))
    return bad


def _run_install(run, sname, picks):
    """Installs two plugins from a .run into a scratch folder (scratch home too): exactly their files
    in each format, binaries executable; then uninstalls and checks nothing is left."""
    bad = []
    with tempfile.TemporaryDirectory() as tmp:
        home = os.path.join(tmp, "home")
        dest = os.path.join(tmp, "dest")
        os.makedirs(home)
        env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=os.path.join(home, ".config"),
                   XDG_DATA_HOME=os.path.join(home, ".local", "share"), TMPDIR=tmp)
        for k in ("GRIDLINE_CONFIG_HOME", "GRIDLINE_SUITE_SYSLIB"):
            env.pop(k, None)
        r = subprocess.run(["sh", run, "--dest", dest, "--yes", "--plugins", ",".join(m["type"] for m in picks), "--no-update-check"],
                           env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True)
        print("    install %s: %s" % (",".join(m["type"] for m in picks), "ok" if r.returncode == 0 else "failed"))
        if r.returncode != 0:
            return ["install: " + (r.stdout + r.stderr).strip()[-300:]]
        for fmt in ("vst3", "clap"):
            d = os.path.join(dest, fmt, sname)
            got = sorted(os.listdir(d)) if os.path.isdir(d) else []
            want = sorted({"%s.%s" % (m["file"], fmt) for m in picks})
            if got != want:
                bad.append("%s holds %r, picked %r" % (d, got, want))
            for n in got:
                if fmt == "clap" and not os.access(os.path.join(d, n), os.X_OK):
                    bad.append(n + " is not executable")
        unins = [os.path.join(dp, f) for dp, _, fs in os.walk(os.path.join(dest, "share")) for f in fs if f == "uninstall"]
        if not unins:
            bad.append("no uninstall script")
        else:
            subprocess.run(["sh", unins[0]], env=env, capture_output=True, text=True)
            left = [n for n in ("vst3", "clap") if os.path.isdir(os.path.join(dest, n)) and os.listdir(os.path.join(dest, n))]
            if left:
                bad.append("uninstall left files in " + ", ".join(left))
    return bad


def _setup_install(exe, sname, files):
    """Windows: a silent install for this user only (every plugin, every format): each plugin's own
    file in each format, then its own uninstaller removes them. Nothing goes into the system's folders."""
    bad = []
    log = os.path.join(tempfile.gettempdir(), os.path.basename(exe) + ".log")
    r = subprocess.run([exe, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CURRENTUSER", "/LOG=" + log])
    print("    silent install for this user: exit %d" % r.returncode)
    if r.returncode != 0:
        return ["%s: silent install exit %d (log %s)" % (os.path.basename(exe), r.returncode, log)]
    common = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Programs", "Common")
    vst3_dir, clap_dir = os.path.join(common, "VST3", sname), os.path.join(common, "CLAP", sname)
    for d, ext in ((vst3_dir, ".vst3"), (clap_dir, ".clap")):
        got = sorted(n[:-len(ext)] for n in (os.listdir(d) if os.path.isdir(d) else []) if n.endswith(ext))
        if files is not None and got != sorted(files):
            bad.append("%s holds %d %s files, the suite has %d" % (d, len(got), ext, len(files)))
    unins = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Programs", "Gridline", sname, "unins000.exe")
    if not os.path.isfile(unins):
        bad.append("no uninstaller at " + unins)
    else:
        subprocess.run([unins, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"])
        import time
        for _ in range(60):  # the uninstaller finishes in a copy of itself
            if not os.path.exists(clap_dir) and not os.path.exists(vst3_dir):
                break
            time.sleep(1)
        for d in (vst3_dir, clap_dir):
            if os.path.exists(d) and os.listdir(d):
                bad.append("the uninstaller left files in " + d)
    return bad


# -------------------------------------------------------------- self test ----

def self_test():
    """Stage, build and check a whole Linux family from stand-in plugin files (no compiler, no network)."""
    fails = []
    pp = _load("package_plugins", "package-plugins.py")
    cats = {"gridline": [{"type": "gl.plasma", "name": "Plasma", "kind": "instrument", "category": "Synth", "au": "aumu/plas/GrLn"},
                         {"type": "gl.reverb", "name": "Reverb", "kind": "effect", "category": "Reverb", "au": "aufx/revb/GrLn"}],
            "mini": [{"type": "gl.minitrim", "name": "Trim", "kind": "effect", "category": "Utility", "au": "aufx/mtrm/GrLn"}]}
    with tempfile.TemporaryDirectory() as tmp:
        ins = []
        for arch in ("x86_64", "aarch64"):
            build_dir = os.path.join(tmp, "build-" + arch)
            for sid, sname in SUITES.items():
                for m in cats[sid]:
                    for fmt in ("vst3", "clap"):
                        pp.fake_single(os.path.join(build_dir, "plugins", "singles"), sname, fmt, m, "linux", arch + "-linux")
            out = os.path.join(tmp, "stage-" + arch)
            stage(build_dir, out)
            for sid, cat in cats.items():
                with open(os.path.join(out, "catalogue-%s.json" % sid), "w") as f:
                    json.dump(cat, f)
            packed = os.path.join(tmp, arch + (".tar.xz" if arch == "x86_64" else ".tar"))
            pack(out, packed)
            unpacked = os.path.join(tmp, "unpacked-" + arch)
            unpack(packed, unpacked)
            if not os.access(os.path.join(unpacked, "CLAP", "Gridline Suite", "Plasma.clap"), os.X_OK):
                fails.append("the stage tar loses the execute bit")
            ins.append((arch, unpacked))
        # An installed tree (lib/vst3/<suite>, lib/clap/<suite>, CLAP files as 644) stages the same way.
        inst = os.path.join(tmp, "installed")
        for sid, sname in SUITES.items():
            for m in cats[sid]:
                for fmt in ("vst3", "clap"):
                    q = pp.fake_single(os.path.join(tmp, "inst-src"), sname, fmt, m, "bsd", "x86_64-freebsd")
                    dst = os.path.join(inst, "lib", fmt, sname, os.path.basename(q))
                    os.makedirs(os.path.dirname(dst), exist_ok=True)
                    if os.path.isdir(q):
                        shutil.copytree(q, dst)
                    else:
                        shutil.copy(q, dst)
                        os.chmod(dst, 0o644)
        istage = os.path.join(tmp, "istage")
        stage(inst, istage)
        if not os.access(os.path.join(istage, "CLAP", "Gridline Suite Mini", "Trim.clap"), os.X_OK) or \
                not os.path.isdir(os.path.join(istage, "VST3", "Gridline Suite", "Reverb.vst3")):
            fails.append("an installed tree does not stage")
        try:
            stage(os.path.join(tmp, "nothing-here"), os.path.join(tmp, "nostage"))
            fails.append("a tree without plugin files stages")
        except SystemExit:
            pass
        dist = os.path.join(tmp, "dist")
        names = build("linux", "0.8.0", ins, dist)
        want = {"Gridline-Suite-0.8.0-linux-x86_64-vst3.zip", "Gridline-Suite-0.8.0-linux-x86_64-clap.zip",
                "Gridline-Suite-0.8.0-linux-aarch64-vst3.zip", "Gridline-Suite-0.8.0-linux-aarch64-clap.zip",
                "Gridline-Suite-Mini-0.8.0-linux-all.zip",
                "Gridline-Suite-0.8.0-linux-x86_64-setup.run", "Gridline-Suite-0.8.0-linux-aarch64-setup.run",
                "Gridline-Suite-Mini-0.8.0-linux-x86_64-setup.run", "Gridline-Suite-Mini-0.8.0-linux-aarch64-setup.run"}
        if set(names) != want:
            fails.append("linux files: %r" % sorted(names))
        if check("linux", "0.8.0", dist, ins[0][1], install=True) != 0:
            fails.append("the check of good files fails")
        # CI builds a release's Linux files in parts on separate runners (--only): each part makes
        # exactly its files, and the parts together make the same set as one build.
        parts = [["run:gridline:x86_64"], ["run:gridline:aarch64"], ["zips", "run:mini:x86_64", "run:mini:aarch64"]]
        got = []
        for i, only in enumerate(parts):
            try:
                part = build("linux", "0.8.0", ins, os.path.join(tmp, "part%d" % i), only=only)
            except TypeError as e:
                fails.append("build(only=...) is not supported: %s" % e)
                break
            got += part
            if i == 0 and set(part) != {"Gridline-Suite-0.8.0-linux-x86_64-setup.run"}:
                fails.append("--only run:gridline:x86_64 made %r" % sorted(part))
        else:
            if sorted(got) != sorted(names):
                fails.append("the parts together are not the whole build: %r" % sorted(got))
        try:
            build("linux", "0.8.0", ins, os.path.join(tmp, "partbad"), only=["run:gridline:sparc"])
            fails.append("--only with a processor that has no input is accepted")
        except (SystemExit, TypeError):
            pass
        # A zip that lost its execute bits, or a plugin, is caught; so is a missing zip.
        bad = os.path.join(tmp, "bad")
        os.makedirs(bad)
        src = os.path.join(dist, "Gridline-Suite-0.8.0-linux-x86_64-clap.zip")
        with zipfile.ZipFile(src) as zi, zipfile.ZipFile(os.path.join(bad, os.path.basename(src)), "w") as zo:
            for i in zi.infolist():
                if "/Reverb.clap" in i.filename:
                    continue
                data = zi.read(i)
                if i.filename.endswith(".clap"):
                    i.external_attr = (0o100644 << 16)
                zo.writestr(i, data)
        problems, _, _ = _zip_problems(os.path.join(bad, os.path.basename(src)), {"gridline": ["Plasma", "Reverb"]})
        if not any("not executable" in p for p in problems):
            fails.append("a lost execute bit is not caught")
        if not any("missing Reverb" in p for p in problems):
            fails.append("a missing plugin is not caught: %r" % problems)
        # A plugin folder without its program is caught: in a zip (nothing in it, one processor missing,
        # an empty program file) and already when the plugin files are staged.
        def zip_of(entries):
            p = os.path.join(bad, "Gridline-Suite-0.8.0-linux-x86_64-vst3.zip")
            with zipfile.ZipFile(p, "w") as z:
                for n, data in [("G/README.txt", b"r"), ("G/PLUGINS.txt", b"p")] + entries:
                    i = zipfile.ZipInfo("G/" + n if not n.startswith("G/") else n)
                    i.external_attr = ((0o40755 if n.endswith("/") else 0o100755) << 16)
                    z.writestr(i, data)
            return _zip_problems(p, {"gridline": ["Plasma", "Reverb"]})[0]
        s = "VST3/Gridline Suite/%s.vst3/Contents/%s-linux/%s"
        good = [(s % ("Plasma", "x86_64", "Plasma.so"), b"x"), (s % ("Plasma", "aarch64", "Plasma.so"), b"x"),
                (s % ("Reverb", "x86_64", "Reverb.so"), b"x")]
        whole = zip_of(good + [(s % ("Reverb", "aarch64", "Reverb.so"), b"x")])
        if whole:
            fails.append("a zip of whole plugins has problems: %r" % whole)
        for what, rest in (("one processor's program missing", [(s % ("Reverb", "aarch64", ""), b"")]),
                           ("an empty program file", [(s % ("Reverb", "aarch64", "Reverb.so"), b"")])):
            got = zip_of(good + rest)
            if not any("Reverb.vst3" in p and "no program" in p for p in got):
                fails.append("not caught in a zip: %s: %r" % (what, got))
        got = zip_of(good[:2] + [(s % ("Reverb", "x86_64", ""), b""), (s % ("Reverb", "aarch64", ""), b"")])
        if not any("Reverb.vst3" in p and "no program" in p for p in got):
            fails.append("not caught in a zip: an empty plugin folder: %r" % got)
        hollow = os.path.join(tmp, "hollow")
        shutil.copytree(os.path.join(tmp, "build-x86_64"), hollow)
        d = os.path.join(hollow, "plugins", "singles", "VST3", "Gridline Suite", "Reverb.vst3", "Contents", "x86_64-linux")
        for n in os.listdir(d):
            os.remove(os.path.join(d, n))
        try:
            stage(hollow, os.path.join(tmp, "hollow-stage"))
            fails.append("a plugin folder without its program stages")
        except SystemExit as e:
            if "Reverb.vst3" not in str(e):
                fails.append("staging stops without naming the empty plugin: %s" % e)
        partial = os.path.join(tmp, "partial")
        shutil.copytree(dist, partial)
        os.remove(os.path.join(partial, "Gridline-Suite-0.8.0-linux-aarch64-clap.zip"))
        if check("linux", "0.8.0", partial, ins[0][1]) == 0:
            fails.append("a missing zip is not caught")
        # Windows without the compiler: the script and its files, each VST3 bundle with both processors.
        wins = []
        for label, arch in (("x64", "x86_64-win"), ("arm64", "arm64-win")):
            d = os.path.join(tmp, "win-" + label)
            for sid, sname in SUITES.items():
                for m in cats[sid]:
                    for fmt in ("vst3", "clap"):
                        pp.fake_single(d, sname, fmt, m, "windows", arch)
            for sid, cat in cats.items():
                with open(os.path.join(d, "catalogue-%s.json" % sid), "w") as f:
                    json.dump(cat, f)
            wins.append((label, d))
        wdist = os.path.join(tmp, "wdist")
        wnames = build("windows", "0.8.0", wins, wdist)
        if sorted(wnames) != sorted(["Gridline-Suite-0.8.0-windows-x64-vst3.zip", "Gridline-Suite-0.8.0-windows-x64-clap.zip",
                                     "Gridline-Suite-0.8.0-windows-arm64-vst3.zip", "Gridline-Suite-0.8.0-windows-arm64-clap.zip",
                                     "Gridline-Suite-Mini-0.8.0-windows-all.zip"]):
            fails.append("windows files without the compiler: %r" % wnames)
        work = os.path.join(wdist, "_setup-gridline")
        if not os.path.isfile(os.path.join(work, "Gridline-Suite-0.8.0-windows.iss")):
            fails.append("no Inno script")
        v = os.path.join(work, "vst3", "Plasma.vst3", "Contents")
        if not (os.path.isdir(os.path.join(v, "x86_64-win")) and os.path.isdir(os.path.join(v, "arm64-win"))):
            fails.append("the setup's VST3 bundle lacks a processor")
        if not os.path.isfile(os.path.join(work, "clap", "arm64", "Plasma.clap")):
            fails.append("the setup lacks the ARM CLAP")
    names = release_names("0.8.0")
    dl = _load("downloads", "downloads.py")
    if len(names) != len(set(names)) or any(dl.classify(n, "0.8.0") is None for n in names):
        fails.append("every release name is unique and placed on the release page: %r" % names)
    for n in ("Gridline-Suite-0.8.0-linux-x86_64-setup.run", "Gridline-Suite-0.8.0-windows-setup.exe", "Gridline-Suite-Mini-0.8.0-macos-universal.pkg",
              "Gridline-Suite-0.8.0-linux-aarch64-clap.zip", "Gridline-Suite-0.8.0-macos-au-effects.zip", "Gridline-Suite-0.8.0-macos-au-instruments.zip",
              "Gridline-Suite-Mini-0.8.0-macos-clap.zip", "Gridline-Suite-Mini-0.8.0-bsd-all.zip"):
        if n not in names:
            fails.append("the release names include " + n)
    for f in fails:
        print("FAIL", f)
    print("suite-release self-test: %s" % ("ok" if not fails else "%d failed" % len(fails)))
    return 1 if fails else 0


# The processors (Windows, Linux) or systems (BSD) a release builds the plugin downloads for.
RELEASE_LABELS = {"macos": [""], "windows": ["x64", "arm64"], "linux": ["x86_64", "aarch64"],
                  "bsd": ["freebsd-x86_64", "openbsd-x86_64", "netbsd-x86_64"]}


def release_names(version):
    """Every Gridline Suite and Suite Mini file a release has, with the zips split as package-plugins'
    ZIPS says (the release job checks each one is there)."""
    pp = _load("package_plugins", "package-plugins.py")
    si = _load("suite_installer", "suite-installer.py")
    names = list(si.release_installer_names(version))
    for sid in SUITES:
        for family, labels in RELEASE_LABELS.items():
            fmts = ["vst3", "clap", "component"] if family == "macos" else ["vst3", "clap"]
            names += [z[0] for z in pp.zip_plan(sid, family, version, [(label, fmts) for label in labels])]
    return names


def main(argv):
    if argv[1:] == ["--self-test"]:
        return self_test()
    if len(argv) == 3 and argv[1] == "--print-names":
        print("\n".join(release_names(argv[2])))
        return 0
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("stage")
    s.add_argument("src")
    s.add_argument("out")
    s.add_argument("--cli")
    s.add_argument("--tar", help="also pack OUT into this .tar or .tar.xz")
    u = sub.add_parser("unpack")
    u.add_argument("tar")
    u.add_argument("out")
    b = sub.add_parser("build")
    b.add_argument("--family", choices=FAMILIES, required=True)
    b.add_argument("--version", required=True)
    b.add_argument("--input", action="append", required=True)
    b.add_argument("--out", required=True)
    b.add_argument("--license")
    b.add_argument("--sign", action="store_true")
    b.add_argument("--iscc")
    b.add_argument("--only", action="append", help="build only this part (repeatable): zips, installers, run:<suite>:<label>")
    c = sub.add_parser("check")
    c.add_argument("--family", choices=FAMILIES, required=True)
    c.add_argument("--version", required=True)
    c.add_argument("--dir", required=True)
    c.add_argument("--catalogues")
    c.add_argument("--install", action="store_true")
    a = ap.parse_args(argv[1:])
    if a.cmd == "stage":
        stage(a.src, a.out, a.cli, a.tar)
        return 0
    if a.cmd == "unpack":
        unpack(a.tar, a.out)
        return 0
    if a.cmd == "build":
        lic = a.license if a.license and os.path.isfile(a.license) else None
        build(a.family, a.version, _parse_inputs(a.input), a.out, lic, a.sign, a.iscc, a.only)
        return 0
    return check(a.family, a.version, a.dir, a.catalogues, a.install)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
