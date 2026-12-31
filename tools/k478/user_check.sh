#!/bin/bash
# Gridline K-478: check the library's analysis on your own sample packs, read only.
#
#   tools/k478/user_check.sh "<packs folder>" [--out <folder>] [--listen N] [--app <gridline-app>]
#
# 1. Records size, modification time and a hash of the first 64 KB of every file under the packs folder
#    (<out>/before.tsv). Only metadata and file heads are read.
# 2. Runs `gridline-app --headless-index` on the folder with its own settings, cache and home inside <out>
#    (GRIDLINE_CONFIG_HOME, HOME, XDG_*), so your real index, settings and presets are never touched.
# 3. Writes <out>/report.md: counts, time, CPU, memory, type counts, agreement with unambiguous folder and
#    file names, the top 30 disagreements (file names only), key and tempo agreement. With --listen N, also
#    N random files and their five nearest "more like this" (<out>/run/listen.tsv, paths only).
# 4. Records the folder again (<out>/after.tsv) and compares: any difference prints "FAIL: a sample file
#    changed" and exits 1. Expected: identical.
#
# It writes only inside <out> (default ~/Desktop/gridline-k478-check), which must lie outside the packs
# folder. It never changes directory into the packs and never follows a link out of them. Nothing from a
# run is meant for git: share report.md if you like (numbers and file names, no audio).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
PY="python3 -I"

usage() {
  sed -n '2,19p' "$0" | sed 's/^# \{0,1\}//'
  exit 2
}

[ $# -ge 1 ] || usage
ROOT="$1"
shift
OUT="$HOME/Desktop/gridline-k478-check"
LISTEN=0
APP="${GRIDLINE_APP:-}"
while [ $# -gt 0 ]; do
  case "$1" in
    --out) [ $# -ge 2 ] || usage; OUT="$2"; shift 2 ;;
    --listen) [ $# -ge 2 ] || usage; LISTEN="$2"; shift 2 ;;
    --app) [ $# -ge 2 ] || usage; APP="$2"; shift 2 ;;
    -h|--help) usage ;;
    *) echo "unknown option: $1" >&2; usage ;;
  esac
done
case "$LISTEN" in ''|*[!0-9]*) echo "--listen takes a number" >&2; exit 2 ;; esac

if [ ! -d "$ROOT" ]; then
  echo "not a folder: $ROOT" >&2
  exit 2
fi
# --out and the packs folder must not overlap either way (after resolving links): nothing is ever written
# into the packs, and the script clears its own folders inside --out between runs.
if ! $PY -c '
import os, sys
root, out = os.path.realpath(sys.argv[1]), os.path.realpath(sys.argv[2])
def inside(a, b):
    return a == b or a.startswith(b.rstrip(os.sep) + os.sep)
sys.exit(1 if inside(out, root) or inside(root, out) else 0)' "$ROOT" "$OUT"; then
  echo "--out and the folder it checks must not contain each other: nothing is ever written into the packs" >&2
  exit 2
fi
# A folder this script made before (it carries a marker) is reused; any other non-empty folder is refused.
MARK=".gridline-k478-check"
if [ -e "$OUT" ] && [ ! -e "$OUT/$MARK" ] && [ -n "$(ls -A "$OUT" 2>/dev/null)" ]; then
  echo "--out exists and is not a folder this check made: choose another (it is wiped between runs)" >&2
  exit 2
fi

if [ -z "$APP" ]; then
  for c in "$REPO/build/gridline-app" "$REPO"/build*/gridline-app; do
    if [ -x "$c" ]; then APP="$c"; break; fi
  done
fi
if [ -z "$APP" ] || [ ! -x "$APP" ]; then
  echo "no gridline-app found: build Gridline, or pass --app <path to gridline-app>" >&2
  exit 2
fi
# An older build does not know --headless-index and would open its window instead: refuse it up front.
if ! LC_ALL=C grep -a -q -e '--headless-index' "$APP"; then
  echo "this gridline-app is older than the library check: build Gridline from this branch, or pass --app" >&2
  exit 2
fi

mkdir -p "$OUT"
touch "$OUT/$MARK"
rm -rf "$OUT/run" "$OUT/user-home" "$OUT/before.tsv" "$OUT/after.tsv" "$OUT/report.md"
mkdir -p "$OUT/run/config" "$OUT/user-home/tmp"

echo "1/4 recording the folder (metadata and the first 64 KB of each file) ..."
$PY "$HERE/readonly_snapshot.py" snap "$ROOT" "$OUT/before.tsv"

echo "2/4 indexing with Gridline (its own settings and cache in $OUT) ..."
GRIDLINE_CONFIG_HOME="$OUT/run/config" HOME="$OUT/user-home" XDG_CONFIG_HOME="$OUT/user-home/.config" XDG_DATA_HOME="$OUT/user-home/.local/share" \
  XDG_CACHE_HOME="$OUT/user-home/.cache" XDG_STATE_HOME="$OUT/user-home/.local/state" TMPDIR="$OUT/user-home/tmp" \
  "$APP" --headless-index "$ROOT" --out "$OUT/run" --listen "$LISTEN" >"$OUT/run/index.log" 2>&1 || {
  echo "the index run failed: see $OUT/run/index.log" >&2
  RUNFAILED=1
}

echo "3/4 writing the report ..."
if [ -z "${RUNFAILED:-}" ]; then
  $PY "$HERE/report.py" "$OUT/run" "$OUT/report.md"
fi

echo "4/4 recording the folder again and comparing ..."
$PY "$HERE/readonly_snapshot.py" snap "$ROOT" "$OUT/after.tsv"
if ! $PY "$HERE/readonly_snapshot.py" compare "$OUT/before.tsv" "$OUT/after.tsv" >"$OUT/compare.txt"; then
  cat "$OUT/compare.txt"
  echo "FAIL: a sample file changed"
  exit 1
fi
tail -n 1 "$OUT/compare.txt"
if [ -n "${RUNFAILED:-}" ]; then exit 3; fi
echo "done: $OUT/report.md"
