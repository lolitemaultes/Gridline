#!/usr/bin/env python3
# Gridline - K-475 A7: the licences of every crate the screen-reader bridge (rust/a11y_bridge) is built from.
# `cargo metadata` lists them (every crate in Cargo.lock, for every system); each must be under a permissive
# licence that the GPL-3.0 can take in (an SPDX expression: OR needs one allowed side, AND both).
#   --write       regenerate third_party/accesskit-licences.tsv (crate, version, licence, source)
#   --check       fail on a licence outside the allowed list, or when the list in third_party is out of date
#   --texts <file>  also write the licence texts of the crates the Linux builds use, for the packages, and beside
#                 it Rust's own notices for its standard library (rust-library-licences.html, when Rust has them)
#   --self-test   the expression rules on known cases (no cargo)
# Options: --cargo <path> --manifest <Cargo.toml> [--offline --vendor <cargo vendor dir>]
import argparse
import json
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIST = os.path.join(ROOT, "third_party", "accesskit-licences.tsv")
LINUX = ("x86_64-unknown-linux-gnu", "aarch64-unknown-linux-gnu")
ALLOWED = {
    "MIT", "MIT-0", "Apache-2.0", "Apache-2.0 WITH LLVM-exception", "BSD-2-Clause", "BSD-3-Clause", "ISC", "Zlib",
    "Unicode-3.0", "Unicode-DFS-2016", "BSL-1.0", "CC0-1.0", "0BSD", "Unlicense",
}


def allowed(expr):
    """True when an SPDX licence expression can be met with allowed licences only."""
    if not expr or not expr.strip():
        return False
    tokens = re.findall(r"\(|\)|[A-Za-z0-9.\-+]+(?: WITH [A-Za-z0-9.\-+]+)?", expr.replace("/", " OR "))
    pos = 0

    def atom():
        nonlocal pos
        if pos >= len(tokens):
            raise ValueError("expression ends early: " + expr)
        t = tokens[pos]
        pos += 1
        if t == "(":
            v = disj()
            if pos >= len(tokens) or tokens[pos] != ")":
                raise ValueError("unbalanced: " + expr)
            pos += 1
            return v
        if t in ("AND", "OR", ")"):
            raise ValueError("unexpected '%s': %s" % (t, expr))
        return t in ALLOWED

    def conj():
        nonlocal pos
        v = atom()
        while pos < len(tokens) and tokens[pos] == "AND":
            pos += 1
            v = atom() and v
        return v

    def disj():
        nonlocal pos
        v = conj()
        while pos < len(tokens) and tokens[pos] == "OR":
            pos += 1
            v = conj() or v
        return v

    try:
        v = disj()
        return v and pos == len(tokens)
    except ValueError:
        return False


def self_test():
    cases = [("MIT", True), ("MIT OR Apache-2.0", True), ("Apache-2.0 OR MIT", True), ("MIT/Apache-2.0", True),
             ("Apache-2.0 WITH LLVM-exception OR Apache-2.0 OR MIT", True), ("(MIT OR Apache-2.0) AND Unicode-3.0", True),
             ("Unlicense OR MIT", True), ("BSD-3-Clause", True), ("Zlib OR Apache-2.0 OR MIT", True),
             ("GPL-3.0", False), ("MIT AND GPL-2.0", False), ("MPL-2.0", False), ("LGPL-2.1-or-later OR GPL-3.0", False),
             ("SSPL-1.0 OR MIT", True), ("", False), (None, False), ("MIT AND", False), ("(MIT", False),
             ("Proprietary", False)]
    bad = [(e, w) for e, w in cases if allowed(e) != w]
    for e, w in bad:
        print("FAIL: %r should be %s" % (e, "allowed" if w else "refused"))
    # the same path the build takes, on made-up `cargo metadata`: our own crate left out, a copyleft crate refused
    meta = {"workspace_members": ["own 0.1.0"], "packages": [
        {"id": "own 0.1.0", "name": "gl_a11y_bridge", "version": "0.1.0", "license": "GPL-3.0-or-later"},
        {"id": "a 1.0.0", "name": "a", "version": "1.0.0", "license": "MIT OR Apache-2.0", "repository": "https://example.org/a"},
        {"id": "b 2.0.0", "name": "b", "version": "2.0.0", "license": "LGPL-2.1-only"},
        {"id": "c 3.0.0", "name": "c", "version": "3.0.0", "license": None, "license_file": "LICENSE"}]}
    rs = rows(meta)
    refused = [r[0] for r in rs if not allowed(r[2])]
    flow = [r[0] for r in rs] == ["a", "b", "c"] and refused == ["b", "c"]
    print(("ok" if flow else "FAIL") + ": made-up metadata: listed %s, refused %s" % ([r[0] for r in rs], refused))
    print("self-test: %d of %d cases right" % (len(cases) - len(bad), len(cases)))
    return 1 if bad or not flow else 0


def metadata(a, platform=""):
    cmd = [a.cargo, "metadata", "--format-version", "1", "--locked", "--manifest-path", a.manifest]
    if platform:
        cmd += ["--filter-platform", platform]
    if a.offline:
        cmd.append("--offline")
    if a.vendor:
        cmd += ["--config", 'source.crates-io.replace-with="gridline-vendor"', "--config",
                'source.gridline-vendor.directory="%s"' % a.vendor]
    out = subprocess.run(cmd, capture_output=True, text=True)
    if out.returncode != 0:
        sys.stderr.write(out.stderr)
        sys.exit("a11y_licences: cargo metadata failed")
    return json.loads(out.stdout)


def rows(meta):
    own = set(meta.get("workspace_members", []))
    out = []
    for p in meta["packages"]:
        if p["id"] in own:
            continue
        lic = p.get("license") or ("(file: %s)" % p["license_file"] if p.get("license_file") else "")
        src = p.get("repository") or ""
        out.append((p["name"], p["version"], lic, src))
    return sorted(out)


def texts(meta, used):
    """The licence texts in the crates (AccessKit's own crates carry none: third_party/accesskit), each text once."""
    own = set(meta.get("workspace_members", []))
    found, missing = {}, []
    for p in sorted(meta["packages"], key=lambda p: (p["name"], p["version"])):
        if p["id"] in own or p["id"] not in used:
            continue
        at = os.path.dirname(p["manifest_path"])
        if p["name"] == "accesskit" or p["name"].startswith("accesskit_"):
            at = os.path.join(ROOT, "third_party", "accesskit")
        files = [os.path.join(at, f) for f in sorted(os.listdir(at))
                 if re.match(r"(un)?licen[cs]e|copying|copyright|notice", f, re.I) and os.path.isfile(os.path.join(at, f))]
        if not files:
            missing.append(p["name"] + " " + p["version"])
        for f in files:
            with open(f, encoding="utf-8", errors="replace") as h:
                text = h.read().strip("\r\n").replace("\r\n", "\n")
            crates = found.setdefault(" ".join(text.split()), (text, []))[1]
            name = "%s %s" % (p["name"], p["version"])
            if name not in crates:
                crates.append(name)
    line = "=" * 80 + "\n"
    out = ("Gridline's screen-reader support uses AccessKit and the Rust libraries below. These are their licence texts,\n"
           "each once, after the libraries it belongs to. Rust's standard library: rust-library-licences.html.\n\n")
    return out + "".join("%s%s\n%s\n%s\n\n" % (line, ", ".join(c), line, t) for t, c in found.values()), missing


def render(rs):
    head = ("# K-475 A7: every crate in the screen-reader bridge (rust/a11y_bridge, Cargo.lock), for every system.\n"
            "# Generated by tools/a11y_licences.py --write; the build checks it (--check).\n"
            "crate\tversion\tlicence\tsource\n")
    return head + "".join("\t".join(r) + "\n" for r in rs)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--texts", default="")
    ap.add_argument("--cargo", default="cargo")
    ap.add_argument("--manifest", default=os.path.join(ROOT, "rust", "a11y_bridge", "Cargo.toml"))
    ap.add_argument("--offline", action="store_true")
    ap.add_argument("--vendor", default="")
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    meta = metadata(a)
    rs = rows(meta)
    refused = [r for r in rs if not allowed(r[2])]
    for r in refused:
        print("refused licence: %s %s: %s" % (r[0], r[1], r[2] or "(none given)"))
    text = render(rs)
    if a.write:
        with open(LIST, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        print("wrote %s (%d crates)" % (LIST, len(rs)))
    elif a.check:
        try:
            with open(LIST, encoding="utf-8") as f:
                have = f.read()
        except OSError:
            have = ""
        if have != text:
            print("third_party/accesskit-licences.tsv is out of date with Cargo.lock: run tools/a11y_licences.py --write")
            return 1
    if refused:
        print("a11y_licences: %d crate(s) under a licence the bridge may not use" % len(refused))
        return 1
    if a.texts:
        text, missing = texts(meta, {n["id"] for t in LINUX for n in metadata(a, t)["resolve"]["nodes"]})
        if missing:
            print("a11y_licences: no licence text in: " + ", ".join(missing))
            return 1
        out = os.path.dirname(os.path.abspath(a.texts))
        os.makedirs(out, exist_ok=True)
        with open(a.texts, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        rustc = os.path.join(os.path.dirname(a.cargo), "rustc")
        root = subprocess.run([rustc, "--print", "sysroot"], capture_output=True, text=True).stdout.strip() if os.path.exists(rustc) else ""
        notices = os.path.join(root, "share", "doc", "rust", "COPYRIGHT-library.html")
        if root and os.path.exists(notices):
            shutil.copyfile(notices, os.path.join(out, "rust-library-licences.html"))
        else:
            print("a11y_licences: this Rust has no notices for its standard library (a release needs them)")
    print("a11y_licences: %d crates, every licence allowed" % len(rs))
    return 0


if __name__ == "__main__":
    sys.exit(main())
