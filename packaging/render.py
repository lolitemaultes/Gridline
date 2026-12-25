#!/usr/bin/env python3
"""K-1: writes the files each distribution channel needs for one Gridline release.

    python3 packaging/render.py --out <dir> [--version <v>] [checksums] [options]

The templates (*.in) in packaging/ carry placeholders; this fills them in from the release:

    @VERSION@        full version, 0.7.2 / 0.7.2-beta.1 (CMakeLists.txt unless --version)
    @NUMERIC@        0.7.2
    @PKGVER@         Arch pkgver (no dash): 0.7.2 / 0.7.2beta.1 (sorts before 0.7.2)
    @RPMRELEASE@     1 / 0.1.beta.1
    @DATE@           release date, YYYY-MM-DD           @RPMDATE@  the same as "Mon Nov 02 2026"
    @MAINTAINER@     FreeBSD port maintainer (--maintainer)
    @SHA256:<name>@  SHA-256 of Gridline-<version>-<name>  (@SHA256UPPER:...@ in capitals);
                     Suite-<rest> and Suite-Mini-<rest> name Gridline-Suite[-Mini]-<version>-<rest>

The plugin suites' templates (packaging/suite/*.in) are written once per suite, with
    @SUITE_NAME@ @SUITE_PKG@ @SUITE_FILE@ @SUITE_KEY@ @SUITE_WINGET@ @SUITE_DESC@ @SUITE_LONG@
    @SUITE_PRODUCT_CODE@ (the Windows setup's AppId, as tools/release/suite-installer.py makes it)

Checksums come from one of:
    --dist <dir>        the release files themselves (SHA-256 and size are computed)
    --sums <file>       a Gridline-<version>-SHA256SUMS file (sizes: --dist or --from-github)
    --from-github       the published release on GitHub: its SHA256SUMS, file sizes, date and commit
    --fake-sums         made-up sums, one per file (CI checks that every template renders; never submit these)

Output (each folder is what goes into that channel's repository or submission):
    flathub/            com.lolitemaultes.Gridline.yml building the release tag (needs --commit)
    aur/gridline-bin/   PKGBUILD + .SRCINFO (the release's Linux tarball)
    aur/gridline/       PKGBUILD + .SRCINFO (built from the source archive)
    homebrew/Casks/     gridline.rb
    winget/manifests/g/Gridline/Gridline/<version>/   the three manifests
    scoop/              gridline.json
    chocolatey/gridline/   gridline.nuspec + tools/
    freebsd/audio/gridline/   Makefile, distinfo, pkg-descr, pkg-plist
    copr/               gridline.spec
    homebrew/Casks/gridline-suite.rb, winget/manifests/g/Gridline/GridlineSuite/<version>/,
    scoop/gridline-suite.json, chocolatey/gridline-suite/, aur/gridline-suite-bin/
                        the plugins without the app (and the same for gridline-suite-mini)
    snap/               snapcraft.yaml (copy it to snap/snapcraft.yaml at the source root)
Nothing is uploaded or submitted anywhere.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
REPO = "lolitemaultes/Gridline"
APP_ID = "com.lolitemaultes.Gridline"
DEFAULT_MAINTAINER = "188165912+lolitemaultes@users.noreply.github.com"

# Every release file a template names (Gridline-<version>-<name>).
RELEASE_FILES = [
    "source.tar.gz",
    "linux-x86_64.tar.gz", "linux-aarch64.tar.gz",
    "macos-universal.dmg",
    "windows-x64-installer.exe", "windows-arm64-installer.exe",
    "windows-x64.zip", "windows-arm64.zip",
    "Suite-macos-universal.pkg", "Suite-windows-setup.exe",
    "Suite-Mini-macos-universal.pkg", "Suite-Mini-windows-setup.exe",
]  # + the suites' all-plugins zips the channels use (suite_zip_keys, after SUITES)

# The plugin suites on their own: templates written once per suite (see the module text).
SUITE_TEMPLATES = [
    ("suite/homebrew.rb.in", "homebrew/Casks/{pkg}.rb"),
    ("suite/winget.yaml.in", "winget/manifests/g/Gridline/{winget}/{v}/Gridline.{winget}.yaml"),
    ("suite/winget.installer.yaml.in", "winget/manifests/g/Gridline/{winget}/{v}/Gridline.{winget}.installer.yaml"),
    ("suite/winget.locale.en-US.yaml.in", "winget/manifests/g/Gridline/{winget}/{v}/Gridline.{winget}.locale.en-US.yaml"),
    ("suite/scoop.json.in", "scoop/{pkg}.json"),
    ("suite/chocolatey.nuspec.in", "chocolatey/{pkg}/{pkg}.nuspec"),
    ("suite/chocolateyinstall.ps1.in", "chocolatey/{pkg}/tools/chocolateyinstall.ps1"),
    ("suite/aur-PKGBUILD.in", "aur/{pkg}-bin/PKGBUILD"),
    ("suite/aur-SRCINFO.in", "aur/{pkg}-bin/.SRCINFO"),
]


def _suite_release_files():
    out = []
    for sid in ("gridline", "mini"):
        for family, labels in ZIP_LABELS.items():
            for label in labels:
                for k in suite_zip_keys(sid, family, label):
                    if k not in out:
                        out.append(k)
    return out


def suite_product_code(suite_id):
    """The Windows plugin installer's AppId (tools/release/suite-installer.py windows_iss)."""
    import uuid
    return "{%s}" % str(uuid.UUID(hashlib.md5(("gridline-suite-installer:" + suite_id).encode()).hexdigest())).upper()


SUITES = [
    {"SUITE_ID": "gridline", "SUITE_NAME": "Gridline Suite", "SUITE_PKG": "gridline-suite", "SUITE_FILE": "Gridline-Suite",
     "SUITE_KEY": "Suite", "SUITE_WINGET": "GridlineSuite", "SUITE_DESC": "Gridline's instruments and effects as VST3, CLAP and Audio Unit plugins",
     "SUITE_LONG": "Gridline Suite is the 121 instruments and effects of the Gridline music workstation as plugins for other music programs, without the app."},
    {"SUITE_ID": "mini", "SUITE_NAME": "Gridline Suite Mini", "SUITE_PKG": "gridline-suite-mini", "SUITE_FILE": "Gridline-Suite-Mini",
     "SUITE_KEY": "Suite-Mini", "SUITE_WINGET": "GridlineSuiteMini", "SUITE_DESC": "Gridline's compact effects as VST3, CLAP and Audio Unit plugins",
     "SUITE_LONG": "Gridline Suite Mini is 35 compact effects from the Gridline music workstation as plugins for other music programs, without the app."},
]


# K-484: the all-plugins zips come from tools/release/package-plugins.py, which decides how each
# suite's zips are split (ZIPS: one zip per format and processor, or one per family). The channels
# that take zips (Scoop: Windows per processor; AUR: Linux per processor) follow it.
ZIP_LABELS = {"windows": ("x64", "arm64"), "linux": ("x86_64", "aarch64")}
SCOOP_ARCH = {"x64": "64bit", "arm64": "arm64"}


def _package_plugins():
    import importlib.util
    path = os.path.join(ROOT, "tools", "release", "package-plugins.py")
    spec = importlib.util.spec_from_file_location("package_plugins", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def suite_zip_keys(suite_id, family, label):
    """The checksum keys of the zips that hold every plugin of a suite, in VST3 and CLAP, for one
    processor of `family` (one zip per format, or the family's single zip)."""
    pp = _package_plugins()
    if pp.ZIPS[suite_id] == "family":
        names = [pp.all_name(suite_id, "0", family)]
    else:
        names = [pp.format_name(suite_id, "0", family, label, f) for f in ("vst3", "clap")]
    return [release_key("0", n) for n in names]


def _url(key):
    return "https://github.com/lolitemaultes/Gridline/releases/download/v@VERSION@/" + release_name("@VERSION@", key)


def suite_channel_values(suite):
    """The parts of the Scoop and AUR manifests that list the zips (see suite_zip_keys)."""
    sid, sname = suite["SUITE_ID"], suite["SUITE_NAME"]
    arch, auto = {}, {}
    for label in ZIP_LABELS["windows"]:
        keys = suite_zip_keys(sid, "windows", label)
        arch[SCOOP_ARCH[label]] = {"url": [_url(k) for k in keys], "hash": ["@SHA256:%s@" % k for k in keys],
                                   "extract_dir": [sname] * len(keys)}
        auto[SCOOP_ARCH[label]] = {"url": [_url(k).replace("@VERSION@", "$version") for k in keys]}
    pkgb, srci = [], []
    for label in ZIP_LABELS["linux"]:
        keys = suite_zip_keys(sid, "linux", label)
        urls = [_url(k).replace("v@VERSION@/", "v${_ver}/").replace("@VERSION@", "${_ver}") for k in keys]
        pkgb.append("source_%s=(%s)" % (label, " ".join('"%s"' % u for u in urls)))
        pkgb.append("sha256sums_%s=(%s)" % (label, " ".join("'@SHA256:%s@'" % k for k in keys)))
        srci += ["\tsource_%s = %s" % (label, _url(k)) for k in keys]
        srci += ["\tsha256sums_%s = @SHA256:%s@" % (label, k) for k in keys]
    ind = lambda d: json.dumps(d, indent=4).replace("\n", "\n    ")
    return {"SCOOP_ARCH": ind(arch), "SCOOP_AUTO_ARCH": ind(auto).replace("\n", "\n    "),
            "AUR_SOURCES": "\n".join(pkgb), "AUR_SRCINFO_SOURCES": "\n".join(srci)}


def release_name(version, key):
    """The release file a checksum key names (see the module text)."""
    for k, p in (("Suite-Mini-", "Gridline-Suite-Mini-"), ("Suite-", "Gridline-Suite-")):
        if key.startswith(k):
            return f"{p}{version}-{key[len(k):]}"
    return f"Gridline-{version}-{key}"


def release_key(version, name):
    """The checksum key of a release file name, or None."""
    for p, k in ((f"Gridline-Suite-Mini-{version}-", "Suite-Mini-"), (f"Gridline-Suite-{version}-", "Suite-"), (f"Gridline-{version}-", "")):
        if name.startswith(p):
            return k + name[len(p):]
    return None

# template (relative to packaging/) -> output (relative to --out); {v} is the full version.
TEMPLATES = [
    ("aur/gridline-bin/PKGBUILD.in", "aur/gridline-bin/PKGBUILD"),
    ("aur/gridline-bin/.SRCINFO.in", "aur/gridline-bin/.SRCINFO"),
    ("aur/gridline/PKGBUILD.in", "aur/gridline/PKGBUILD"),
    ("aur/gridline/.SRCINFO.in", "aur/gridline/.SRCINFO"),
    ("homebrew/gridline.rb.in", "homebrew/Casks/gridline.rb"),
    ("winget/Gridline.Gridline.yaml.in", "winget/manifests/g/Gridline/Gridline/{v}/Gridline.Gridline.yaml"),
    ("winget/Gridline.Gridline.installer.yaml.in", "winget/manifests/g/Gridline/Gridline/{v}/Gridline.Gridline.installer.yaml"),
    ("winget/Gridline.Gridline.locale.en-US.yaml.in", "winget/manifests/g/Gridline/Gridline/{v}/Gridline.Gridline.locale.en-US.yaml"),
    ("scoop/gridline.json.in", "scoop/gridline.json"),
    ("chocolatey/gridline.nuspec.in", "chocolatey/gridline/gridline.nuspec"),
    ("chocolatey/tools/chocolateyinstall.ps1.in", "chocolatey/gridline/tools/chocolateyinstall.ps1"),
    ("freebsd/audio/gridline/Makefile.in", "freebsd/audio/gridline/Makefile"),
    ("copr/gridline.spec.in", "copr/gridline.spec"),
]
COPIES = [
    ("chocolatey/tools/chocolateyuninstall.ps1", "chocolatey/gridline/tools/chocolateyuninstall.ps1"),
    ("freebsd/audio/gridline/pkg-descr", "freebsd/audio/gridline/pkg-descr"),
    ("freebsd/audio/gridline/pkg-plist", "freebsd/audio/gridline/pkg-plist"),
    ("snap/snapcraft.yaml", "snap/snapcraft.yaml"),
]
PLACEHOLDER = re.compile(r"@[A-Z0-9_]+(?::[A-Za-z0-9._-]+)?@")


RELEASE_FILES += _suite_release_files()


def project_version(cmakelists):
    """The forms of the version at the top of CMakeLists.txt (as tools/release/version.sh)."""
    text = open(cmakelists, encoding="utf-8").read()
    m = re.search(r"^project\(gridline VERSION ([0-9]+\.[0-9]+\.[0-9]+)", text, re.M)
    p = re.search(r'^set\(GRIDLINE_VERSION_PRE "([0-9A-Za-z.]*)"\)', text, re.M)
    if not m or not p:
        raise SystemExit(f"no project(gridline VERSION x.y.z) / GRIDLINE_VERSION_PRE in {cmakelists}")
    return version_forms(m.group(1) + (f"-{p.group(1)}" if p.group(1) else ""))


def version_forms(full):
    m = re.fullmatch(r"([0-9]+\.[0-9]+\.[0-9]+)(?:-([0-9A-Za-z]+(?:\.[0-9A-Za-z]+)*))?", full)
    if not m:
        raise SystemExit(f"not a Gridline version: {full}")
    numeric, pre = m.group(1), m.group(2) or ""
    return {
        "full": full,
        "numeric": numeric,
        "pre": pre,
        "pkgver": numeric + pre,  # pacman: 0.7.2beta.1 < 0.7.2
        "rpm_release": f"0.1.{pre}" if pre else "1",
    }


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def parse_sums(text, version):
    out = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) != 2 or not re.fullmatch(r"[0-9a-f]{64}", parts[0]):
            continue
        key = release_key(version, parts[1].lstrip("*"))
        if key is not None:
            out[key] = parts[0]
    return out


def http_get(url, accept=None):
    req = urllib.request.Request(url, headers={"User-Agent": "Gridline-packaging", **({"Accept": accept} if accept else {})})
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    if token and url.startswith("https://api.github.com/"):
        req.add_header("Authorization", f"Bearer {token}")
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()


def from_github(version):
    """SHA256SUMS, sizes, date and commit of the published release v<version>."""
    rel = json.loads(http_get(f"https://api.github.com/repos/{REPO}/releases/tags/v{version}"))
    sizes = {}
    sums_url = None
    prefix = f"Gridline-{version}-"
    for a in rel.get("assets", []):
        key = release_key(version, a["name"])
        if key is not None:
            sizes[key] = a["size"]
        if a["name"] == f"{prefix}SHA256SUMS":
            sums_url = a["browser_download_url"]
    if not sums_url:
        raise SystemExit(f"release v{version} has no {prefix}SHA256SUMS")
    sums = parse_sums(http_get(sums_url).decode("utf-8"), version)
    date = (rel.get("published_at") or "")[:10]
    ref = json.loads(http_get(f"https://api.github.com/repos/{REPO}/git/ref/tags/v{version}"))
    obj = ref["object"]
    if obj["type"] == "tag":  # annotated tag: the commit it points at
        obj = json.loads(http_get(obj["url"]))["object"]
    return sums, sizes, date, obj["sha"]


def local_commit(version):
    try:
        out = subprocess.run(["git", "rev-parse", f"v{version}^{{commit}}"], cwd=ROOT, capture_output=True, text=True, check=True)
        return out.stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def flathub_manifest(text, version, commit):
    """The in-tree Flatpak manifest with its source switched to the release tag."""
    dir_source = re.compile(r"      # render\.py replaces this.*?\n      - type: dir\n        path: \.\./\.\.\n        skip:\n(?:          - .*\n)+", re.S)
    git_source = (f"      - type: git\n        url: https://github.com/{REPO}.git\n        tag: v{version}\n        commit: '{commit}'\n"
                  f"        x-checker-data:\n          type: git\n          tag-pattern: ^v([0-9]+\\.[0-9]+\\.[0-9]+)$\n")
    text, n = dir_source.subn(git_source, text)
    if n != 1:
        raise SystemExit("packaging/flatpak: the source block of the gridline module was not found")
    cmake = "-DCMAKE_INSTALL_PREFIX=/app"
    if text.count(cmake) != 1:
        raise SystemExit("packaging/flatpak: the cmake configure line was not found")
    # The same build id as the official packages (live collaboration compares it).
    text = text.replace(cmake, f"{cmake} -DGRIDLINE_BUILD_ID={commit[:12]}")
    head = ("# Gridline for Flathub, written by packaging/render.py from packaging/flatpak in the Gridline\n"
            "# source (change it there): the in-tree manifest with the source pinned to the release tag.\n")
    lines = text.split("\n")
    while lines and lines[0].startswith("#"):
        lines.pop(0)
    return head + "\n".join(lines)


def substitute(text, values, sums, missing):
    def repl(m):
        key = m.group(0)[1:-1]
        if key.startswith("SHA256:") or key.startswith("SHA256UPPER:"):
            kind, name = key.split(":", 1)
            if name not in sums:
                missing.add(name)
                return m.group(0)
            return sums[name].upper() if kind == "SHA256UPPER" else sums[name]
        if key in values:
            return values[key]
        return m.group(0)
    return PLACEHOLDER.sub(repl, text)


def render(out, forms, sums, sizes, date, commit, maintainer, timestamp):
    v = forms["full"]
    d = datetime.date.fromisoformat(date)
    values = {
        "VERSION": v,
        "NUMERIC": forms["numeric"],
        "PKGVER": forms["pkgver"],
        "RPMRELEASE": forms["rpm_release"],
        "DATE": date,
        "RPMDATE": d.strftime("%a %b %d %Y"),
        "MAINTAINER": maintainer,
    }
    missing = set()
    written = []
    for src, dst in TEMPLATES:
        text = open(os.path.join(HERE, src), encoding="utf-8").read()
        text = substitute(text, values, sums, missing)
        path = os.path.join(out, dst.format(v=v))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        written.append(path)
    for suite in SUITES:
        sv = dict(suite, SUITE_PRODUCT_CODE=suite_product_code(suite["SUITE_ID"]), **suite_channel_values(suite))
        for src, dst in SUITE_TEMPLATES:
            text = open(os.path.join(HERE, src), encoding="utf-8").read()
            for k, val in sv.items():
                text = text.replace(f"@{k}@", val)
            text = substitute(text, values, sums, missing)
            path = os.path.join(out, dst.format(v=v, pkg=suite["SUITE_PKG"], winget=suite["SUITE_WINGET"]))
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
            written.append(path)
    for src, dst in COPIES:
        path = os.path.join(out, dst)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        shutil.copyfile(os.path.join(HERE, src), path)
        written.append(path)
    # FreeBSD distinfo: SHA-256 and size of the source archive.
    src_name = f"Gridline-{v}-source.tar.gz"
    distinfo = os.path.join(out, "freebsd/audio/gridline/distinfo")
    if "source.tar.gz" in sums:
        size = sizes.get("source.tar.gz")
        with open(distinfo, "w", encoding="utf-8", newline="\n") as f:
            f.write(f"TIMESTAMP = {timestamp}\nSHA256 ({src_name}) = {sums['source.tar.gz']}\n")
            f.write(f"SIZE ({src_name}) = {size if size is not None else 0}\n")
        if size is None:
            print("render: no size for the source archive (give --dist or --from-github): distinfo SIZE is 0", file=sys.stderr)
        written.append(distinfo)
    # Flathub: the tag's commit pins the source.
    if commit:
        text = open(os.path.join(HERE, "flatpak", f"{APP_ID}.yml"), encoding="utf-8").read()
        path = os.path.join(out, "flathub", f"{APP_ID}.yml")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(flathub_manifest(text, v, commit))
        written.append(path)
    else:
        print("render: no commit for the tag (give --commit or --from-github): the Flathub manifest is not written", file=sys.stderr)
    left = []
    for path in written:
        try:
            text = open(path, encoding="utf-8").read()
        except UnicodeDecodeError:
            continue
        for m in PLACEHOLDER.finditer(text):
            if not m.group(0).startswith("@SHA256"):
                left.append(f"{os.path.relpath(path, out)}: {m.group(0)}")
    return written, missing, left


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--version", help="full version (default: CMakeLists.txt)")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--sums", help="Gridline-<version>-SHA256SUMS")
    g.add_argument("--from-github", action="store_true", help="read the published release")
    g.add_argument("--fake-sums", action="store_true", help="made-up sums, one per file (template checks only)")
    ap.add_argument("--dist", help="folder with the release files (SHA-256 and sizes)")
    ap.add_argument("--commit", help="the commit of tag v<version> (Flathub)")
    ap.add_argument("--date", help="release date YYYY-MM-DD (default: today, or the release's)")
    ap.add_argument("--maintainer", default=DEFAULT_MAINTAINER, help="FreeBSD port maintainer email")
    a = ap.parse_args()

    forms = version_forms(a.version) if a.version else project_version(os.path.join(ROOT, "CMakeLists.txt"))
    v = forms["full"]
    sums, sizes, date, commit = {}, {}, a.date, a.commit
    if a.fake_sums:
        # distinct, because a manifest validator rejects two installers with the same sum
        sums = {n: hashlib.sha256(n.encode()).hexdigest() for n in RELEASE_FILES}
        sizes = {n: 0 for n in RELEASE_FILES}
        commit = commit or "0" * 40
    if a.dist:
        for n in RELEASE_FILES:
            p = os.path.join(a.dist, release_name(v, n))
            if os.path.isfile(p):
                sums[n] = sha256_file(p)
                sizes[n] = os.path.getsize(p)
    if a.sums:
        listed = parse_sums(open(a.sums, encoding="utf-8").read(), v)
        for n, h in listed.items():
            if n in sums and sums[n] != h:
                raise SystemExit(f"{release_name(v, n)}: the file's SHA-256 is not the one in {a.sums}")
            sums[n] = h
    if a.from_github:
        gs, gsz, gdate, gcommit = from_github(v)
        sums.update(gs)
        for n, s in gsz.items():
            sizes.setdefault(n, s)
        date = date or gdate
        commit = commit or gcommit
    if not commit:
        commit = local_commit(v)
    date = date or datetime.date.today().isoformat()
    timestamp = int(datetime.datetime.combine(datetime.date.fromisoformat(date), datetime.time(12, 0),
                                              tzinfo=datetime.timezone.utc).timestamp())
    # portlint rejects a distinfo TIMESTAMP in the future (a morning run on the release day).
    timestamp = min(timestamp, int(time.time()))

    written, missing, left = render(os.path.abspath(a.out), forms, sums, sizes, date, commit, a.maintainer, timestamp)
    for p in written:
        print(os.path.relpath(p, os.path.abspath(a.out)))
    if left:
        raise SystemExit("render: placeholders left:\n  " + "\n  ".join(left))
    if missing:
        raise SystemExit("render: no checksum for: " + ", ".join(release_name(v, n) for n in sorted(missing)))


if __name__ == "__main__":
    main()
