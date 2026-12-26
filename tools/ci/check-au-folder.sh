#!/usr/bin/env bash
# macOS (CI only): does the system find an Audio Unit in a subfolder of Components, where Gridline's plugin
# installers put them (Components/Gridline Suite/Plasma.component)? Apple names the folders it searches, not
# whether it looks inside their folders. One built component is signed as the installer signs it and tried in both places:
#   check-au-folder.sh <a built .component> [<suite name>]
# Exit 1: found directly in Components but not in the subfolder (users would not see the plugins). Found in
# neither place: this computer cannot tell; it says so and exits 0.
#   GRIDLINE_AU_TRIES   looks per place, 5 s apart (12)
set -u
SRC="${1:?path to a built .component}"
SUITE="${2:-Gridline Suite}"
TRIES="${GRIDLINE_AU_TRIES:-12}"
[ "${CI:-}" = true ] || { echo "check-au-folder: only on a CI computer (it puts a plugin into this user's Library)" >&2; exit 2; }
COMP="${HOME:?}/Library/Audio/Plug-Ins/Components"
NAME="$(basename "$SRC")"
SUB="$COMP/$SUITE/$NAME"
PLAIN="$COMP/Gridline $NAME"
for p in "$COMP/$SUITE" "$PLAIN"; do [ ! -e "$p" ] || { echo "check-au-folder: $p is there already" >&2; exit 2; }; done
info() { plutil -extract "AudioComponents.0.$1" raw "$SRC/Contents/Info.plist"; }
T="$(info type)" && S="$(info subtype)" && M="$(info manufacturer)" && [ -n "$T" ] && [ -n "$S" ] && [ -n "$M" ] ||
  { echo "check-au-folder: no AudioComponents in $SRC" >&2; exit 2; }

clean() { rm -rf "${SUB:?}" "${PLAIN:?}"; rmdir "$COMP/$SUITE" 2>/dev/null; again; }
again() { killall -9 AudioComponentRegistrar >/dev/null 2>&1; return 0; }  # it reads the folders again when next asked
trap clean EXIT
listed() { LIST="$(auval -a 2>&1)"; printf '%s\n' "$LIST" | grep -F "$T $S $M"; }
find_in() {  # find_in <path>: puts the component there, looks for it, leaves it there
  mkdir -p "$(dirname "$1")" && cp -R "$SRC" "$1" && codesign --force --sign - "$1" || { echo "check-au-folder: could not place $1" >&2; exit 2; }
  n=0
  while [ "$n" -lt "$TRIES" ]; do
    n=$((n + 1))
    again; sleep 5
    if listed; then echo "  after look $n"; return 0; fi
  done
  return 1
}
take_out() {  # take_out <path>: and waits until it is off the list, so the next answer is about the next place
  rm -rf "${1:?}"; n=0
  while [ "$n" -lt "$TRIES" ]; do
    n=$((n + 1)); again; sleep 5
    listed >/dev/null || return 0
  done
  echo "::warning::$T $S $M stays on the list after its file is gone: the next answer may be about the old file"
}
valid() {  # auval's own test of the component; reported only (the folder is the question here)
  if out="$(auval -v "$T" "$S" "$M" 2>&1)"; then echo "yes"; else echo "NO"; printf '%s\n' "$out" | tail -n 25 >&2; fi
}

echo "Looking for $T $S $M ($NAME) on macOS $(sw_vers -productVersion 2>/dev/null), $(uname -m)"
if listed; then echo "check-au-folder: it is on the list before the test" >&2; exit 2; fi
sub=no plain=no sv=- pv=-
if find_in "$SUB"; then sub=yes; sv="$(valid)"; fi
take_out "$SUB"
if find_in "$PLAIN"; then plain=yes; pv="$(valid)"; fi
if [ "$sub" = no ] && [ "$plain" = yes ]; then  # once more, now that this computer has shown it can find one
  take_out "$PLAIN"
  if find_in "$SUB"; then sub=yes; sv="$(valid)"; fi
fi
echo "ANSWER Components/$SUITE/$NAME: found $sub, auval passes: $sv"
echo "ANSWER Components/Gridline $NAME: found $plain, auval passes: $pv"
[ "$sv" != NO ] && [ "$pv" != NO ] || echo "::warning::auval does not pass $NAME (its words are above)"
if [ "$sub" = yes ]; then exit 0; fi
if [ "$plain" = yes ]; then
  echo "::error::macOS does not find Audio Units in Components/$SUITE: they belong directly in Components (MAC_AU_IN_FOLDER in tools/release/suite-installer.py)"
  exit 1
fi
echo "::warning::macOS found the Audio Unit in NEITHER place: this computer cannot tell where they belong"
echo "The last list began:"; printf '%s\n' "$LIST" | head -n 15
exit 0
