#!/usr/bin/env python3
# Gridline - K-545: a translated text never names a label in English once that label has its own translation.
# K-545f/g kept English names in the hints on purpose (the labels were still drawn in English); K-545h then
# translated the labels, and hints such as de "im Tab „Links“" pointed at a name that is no longer on the screen.
# Two cases are read from each shipped catalogue: a name in quotation marks, and a name of two or more words.
#   python3 tests/k545_stale_label_names.py   (run from the source folder)
import re
import sys

# Names that are English on the screen or the disk whatever the label says: the project folder UrlImportUi.cpp writes.
ON_DISK = {"Imported"}
LANGS = ["de", "es", "fr", "ja", "pt_BR"]
QUOTED = re.compile(r'„([^“”]+)[“”]|«\s*([^»]+?)\s*»|“([^”]+)”|「([^」]+)」')


def entries(path):
    with open(path, encoding="utf-8") as f:
        blocks = f.read().split("\n\n")
    for b in blocks:
        def field(key):
            m = re.search(r'^' + key + r' ((?:".*"\n?)+)', b, re.M)
            return "".join(re.findall(r'"(.*)"', m.group(1))).replace('\\"', '"') if m else None
        i, t = field("msgid"), field("msgstr")
        if i and t:
            yield i, t


def stale(pairs):
    pairs = list(pairs)
    shown = {}
    for i, t in pairs:
        shown.setdefault(i, set()).add(t)
    names = [k for k in shown if re.fullmatch(r"[A-Z][A-Za-z]+( [A-Za-z]+)+", k) and len(k) <= 28 and k not in shown[k]]
    word = {k: re.compile(r"(?<![A-Za-z])" + re.escape(k) + r"(?![A-Za-z])") for k in names}
    for i, t in pairs:
        for q in QUOTED.findall(t):
            name = next(x for x in q if x).strip(" \u00a0\u202f")
            if name in shown and name not in shown[name] and name not in ON_DISK and re.search("[a-z]", name):
                yield name, shown[name], t
        for k in names:
            if k in t and word[k].search(t) and t not in shown[k] and not any(k in x for x in shown[k]):
                yield k, shown[k], t


def main():
    # the check itself: it finds a stale name, and leaves a translated one and a kept loanword alone
    probe = [("Links", "Routing"), ("Panels", "Panels"), ("a", "Tab „Links“"), ("b", "Tab „Routing“"), ("c", "in „Panels“")]
    if [x[0] for x in stale(probe)] != ["Links"]:
        print("not ok - the check finds its own probe")
        return 1
    bad = read = 0
    for lang in LANGS:
        pairs = list(entries(f"assets/i18n/{lang}.po"))
        read += len(pairs)
        for name, now, text in stale(pairs):
            bad += 1
            print(f"# {lang}: names \"{name}\", but the label reads {sorted(now)}: {text[:150]}")
    if read < 5000:
        print(f"not ok - only {read} entries read (run from the source folder)")
        return 1
    print(f"{'ok' if not bad else 'not ok'} - no translation names a translated label in English ({bad} do; {read} entries read)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
