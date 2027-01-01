#!/bin/bash
# Gridline - K-498 (GitHub #95): the debug info of every program and plugin binary a Linux release
# ships moves into the symbols folder, so the packages carry none of it.
#
#   tools/release/split-symbols.sh <build dir> <symbols dir>
#
# The release builds have GRIDLINE_RELEASE_SYMBOLS on (line tables in every target, CMakeLists.txt).
# For gridline-app, the CLI `gridline` and the plugins in <build dir>/plugins (Gridline, Gridline
# Suite, Gridline Suite Mini: each .clap and each VST3's .so), this writes <symbols dir>/<file>.debug
# (objcopy --only-keep-debug), strips the debug info from the binary itself and links it to that file
# (--add-gnu-debuglink). tools/crash_symbolize.py finds <module>.debug for a crash code's frames; the
# folder is zipped as Gridline-<version>-symbols-linux-<arch>.zip. Run it after the build and before
# anything is installed or packed (cpack, the .tar.gz, the AppImage, the Suite downloads), which all copy
# from the build folder. Test programs and plugins elsewhere in the build folder are left alone.
# K-798: every plugin's own file (plugins/singles) is linked without line tables (cmake/GridlineSingles.cmake):
# over 300 files with 67 MB each, packed, fit neither a release file nor the runner's disk. The files keep their
# function names, so a crash code's frame still resolves to its function, from the plugin file itself. One that
# has line tables all the same stops this script.
# Prints one line per binary; fails when a binary is missing or two share a name. A second run on the
# same build leaves the binaries split by the first and their .debug files as they are.
set -euo pipefail
# K-883: whether <file> has a section of that name. The list is read to its end: `readelf | grep -q` under pipefail
# answers "no" by chance, when grep has found the name and gone before readelf has written the rest.
has_section() { local s; s="$(readelf -S -W "$1")"; grep -q -- "$2" <<< "$s"; }
split() {  # <binary> <symbols dir>
  local f="$1" out="$2" m before
  m="$(basename "$f")"
  before=$(stat -c%s "$f")
  objcopy --only-keep-debug --compress-debug-sections "$f" "$out/$m.debug"
  objcopy --strip-debug --add-gnu-debuglink="$out/$m.debug" "$f"
  echo "split-symbols: $m $before -> $(stat -c%s "$f") bytes, $m.debug $(stat -c%s "$out/$m.debug") bytes"
}
b="${1:?build dir}"
out="${2:?symbols dir}"
mkdir -p "$out"
files=()
for f in "$b/gridline-app" "$b/gridline"; do
  test -f "$f" || { echo "split-symbols: $f is missing" >&2; exit 1; }
  files+=("$f")
done
shopt -s nullglob
for f in "$b"/plugins/*.clap "$b"/plugins/*.vst3/Contents/*-linux/*.so; do
  test -f "$f" && files+=("$f")
done
for f in "$b"/plugins/singles/CLAP/*/*.clap "$b"/plugins/singles/VST3/*/*.vst3/Contents/*-linux/*.so; do
  if has_section "$f" " \.debug_"; then echo "split-symbols: $f carries line tables" >&2; exit 1; fi
done
test "${#files[@]}" -gt 2 || { echo "split-symbols: no plugins in $b/plugins" >&2; exit 1; }
declare -A seen
for f in "${files[@]}"; do
  m="$(basename "$f")"
  if [ -n "${seen[$m]:-}" ]; then echo "split-symbols: two binaries named $m" >&2; exit 1; fi
  seen[$m]=1
  # Already split (a second run on the same build): its .debug stays as it is.
  if has_section "$f" "\.gnu_debuglink" && ! has_section "$f" " \.debug_"; then
    test -s "$out/$m.debug" || { echo "split-symbols: $m was split before, but $out/$m.debug is missing" >&2; exit 1; }
    echo "split-symbols: $m already split"
    continue
  fi
  split "$f" "$out"
done
