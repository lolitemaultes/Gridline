#!/usr/bin/env bash
# macOS (CI only): a real installation of a suite's .pkg for everyone, as a person does it with every plugin
# picked. Does macOS then list every Audio Unit of the suite, and does the uninstall command take all of it away?
#   check-mac-install.sh <Gridline-Suite[-Mini]-V-macos-universal.pkg> <catalogue-*.json>
# The lines to look for:
#   Audio Units macOS lists after a real installation: N of M
#   left after uninstalling: K
# Exit 1 when N is not M or K is not 0. It changes nothing beside the package and leaves no plugin installed.
#   GRIDLINE_AU_TRIES   looks at the list, 5 s apart (24)
set -u
PKG="${1:?path to the .pkg}"
CAT="${2:?path to the catalogue}"
TRIES="${GRIDLINE_AU_TRIES:-24}"
[ "${CI:-}" = true ] || { echo "check-mac-install: only on a CI computer (it installs plugins for everyone)" >&2; exit 2; }
[ -f "$PKG" ] && [ -f "$CAT" ] || { echo "check-mac-install: no $PKG or no $CAT" >&2; exit 2; }
case "$(basename "$PKG")" in Gridline-Suite-Mini-*) SUITE="Gridline Suite Mini" ;; *) SUITE="Gridline Suite" ;; esac
LIB=/Library
PLUG="$LIB/Audio/Plug-Ins"
SUP="$LIB/Application Support/Gridline/$SUITE"
LOG=/var/log/install.log
T="$(mktemp -d)" || exit 2

here() { find "$PLUG" "$SUP" "${HOME:?}/Library/Audio/Plug-Ins" -name '*.gridline*' -prune -print -o -name 'Gridline*' -prune -print 2>/dev/null; }
if [ -n "$(here)" ]; then echo "check-mac-install: Gridline's plugins are here already:" >&2; here >&2; exit 2; fi
files() { ls -ln "$(dirname "$PKG")" "$(dirname "$CAT")"; }
files > "$T/before"

# What the catalogue names and the list does not: "<type> <subtype> <manufacturer>  <file>" per line.
missing() {
  python3 -c '
import json, sys
listed = set(" ".join(l.split()[:3]) for l in open(sys.argv[2], encoding="utf-8", errors="replace"))
for m in json.load(open(sys.argv[1], encoding="utf-8")):
    code = m["au"].replace("/", " ")
    if code not in listed: print(code + "  " + m["file"])' "$CAT" "$T/list"
}
want="$(python3 -c 'import json, sys; print(len(json.load(open(sys.argv[1], encoding="utf-8"))))' "$CAT")" || exit 2
bad=0

echo "Installing $(basename "$PKG") for everyone"
sudo installer -pkg "$PKG" -target / || { echo "::error::the installer failed"; bad=1; }
echo "Files in $PLUG: $(find "$PLUG" -name '*.vst3' -path '*Gridline*' -prune -print 2>/dev/null | wc -l | tr -d ' ') VST3, $(find "$PLUG" -name '*.clap' -path '*Gridline*' -prune -print 2>/dev/null | wc -l | tr -d ' ') CLAP, $(find "$PLUG/Components" -name 'Gridline *.component' -prune -print 2>/dev/null | wc -l | tr -d ' ') Audio Units"
n=0
while :; do
  n=$((n + 1))
  auval -a > "$T/list" 2>&1
  missing > "$T/missing" || { echo "check-mac-install: could not compare the list" >&2; bad=1; break; }
  [ -s "$T/missing" ] && [ "$n" -lt "$TRIES" ] || break
  sleep 5
done
lack="$(wc -l < "$T/missing" | tr -d ' ')"
echo "Audio Units macOS lists after a real installation: $((want - lack)) of $want"
if [ "$lack" -ne 0 ] || [ "$bad" -ne 0 ]; then
  bad=1
  echo "::error::macOS does not list $lack of the $want Audio Units of $SUITE after a real installation"
  echo "Missing:"; cat "$T/missing"
  echo "In $PLUG/Components:"; ls -l "$PLUG/Components"
  echo "The end of $LOG:"; sudo tail -n 60 "$LOG"
fi

UNINSTALL="$SUP/Uninstall $SUITE.command"
if [ -f "$UNINSTALL" ]; then sudo sh "$UNINSTALL"; else echo "::error::no uninstall command in $SUP"; bad=1; fi
here > "$T/left"
left="$(wc -l < "$T/left" | tr -d ' ')"
echo "left after uninstalling: $left"
if [ "$left" -ne 0 ]; then
  bad=1
  cat "$T/left"
  # Nothing was here before, so all of it is from this package: no later step may find it.
  while IFS= read -r p; do
    case "$p" in "$PLUG"/*|"$SUP"|"$SUP"/*|"$HOME/Library/Audio/Plug-Ins"/*) sudo rm -rf "${p:?}" ;; esac
  done < "$T/left"
fi
files > "$T/after"
if ! diff "$T/before" "$T/after"; then echo "::error::the job's own files are not as they were"; bad=1; fi
rm -rf "${T:?}"
exit "$bad"
