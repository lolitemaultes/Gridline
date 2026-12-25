#!/bin/bash
# Gridline - K-498 (GitHub #95): the debug info of every program and plugin binary a Linux release
# ships moves into the symbols folder, so the packages carry none of it.
#
#   tools/release/split-symbols.sh <build dir> <symbols dir>
#   tools/release/split-symbols.sh --one <binary> <symbols dir>
#
# --one does one binary. The build calls it as soon as it has linked a plugin's own file
# (cmake/GridlineSingles.cmake, into <build dir>/symbols-singles): over 300 of them with their line tables
# still inside do not fit on a release runner's disk. The first form collects those .debug files.
# The release builds have GRIDLINE_RELEASE_SYMBOLS on (line tables in every target, CMakeLists.txt).
# For gridline-app, the CLI `gridline` and the plugins in <build dir>/plugins (Gridline, Gridline
# Suite, Gridline Suite Mini: each .clap and each VST3's .so; every plugin's own file in
# plugins/singles), this writes <symbols dir>/<file>.debug
# (objcopy --only-keep-debug), strips the debug info from the binary itself and links it to that file
# (--add-gnu-debuglink). tools/crash_symbolize.py finds <module>.debug for a crash code's frames; the
# folder is zipped as Gridline-<version>-symbols-linux-<arch>.zip. Run it after the build and before
# anything is installed or packed (cpack, the .tar.gz, the AppImage, the Suite downloads), which all copy
# from the build folder. Test programs and plugins elsewhere in the build folder are left alone.
# Prints one line per binary; fails when a binary is missing or two share a name. A second run on the
# same build leaves the binaries split by the first and their .debug files as they are.
set -euo pipefail
split() {  # <binary> <symbols dir>
  local f="$1" out="$2" m before
  m="$(basename "$f")"
  before=$(stat -c%s "$f")
  objcopy --only-keep-debug --compress-debug-sections "$f" "$out/$m.debug"
  objcopy --strip-debug --add-gnu-debuglink="$out/$m.debug" "$f"
  echo "split-symbols: $m $before -> $(stat -c%s "$f") bytes, $m.debug $(stat -c%s "$out/$m.debug") bytes"
}
if [ "${1:-}" = "--one" ]; then
  mkdir -p "${3:?symbols dir}"
  split "${2:?binary}" "$3"
  exit 0
fi
b="${1:?build dir}"
out="${2:?symbols dir}"
mkdir -p "$out"
files=()
for f in "$b/gridline-app" "$b/gridline"; do
  test -f "$f" || { echo "split-symbols: $f is missing" >&2; exit 1; }
  files+=("$f")
done
shopt -s nullglob
for d in "$b"/symbols-singles/*.debug; do mv "$d" "$out/"; done  # split by the build itself (--one)
# K-484: and every Gridline Suite and Suite Mini plugin's own file (plugins/singles), which the plugin
# downloads ship (their names do not repeat across the suites or with the plugins above).
for f in "$b"/plugins/*.clap "$b"/plugins/*.vst3/Contents/*-linux/*.so \
         "$b"/plugins/singles/CLAP/*/*.clap "$b"/plugins/singles/VST3/*/*.vst3/Contents/*-linux/*.so; do
  test -f "$f" && files+=("$f")
done
test "${#files[@]}" -gt 2 || { echo "split-symbols: no plugins in $b/plugins" >&2; exit 1; }
declare -A seen
for f in "${files[@]}"; do
  m="$(basename "$f")"
  if [ -n "${seen[$m]:-}" ]; then echo "split-symbols: two binaries named $m" >&2; exit 1; fi
  seen[$m]=1
  # Already split (a second run on the same build): its .debug stays as it is.
  if readelf -S -W "$f" | grep -q "\.gnu_debuglink" && ! readelf -S -W "$f" | grep -q " \.debug_"; then
    test -s "$out/$m.debug" || { echo "split-symbols: $m was split before, but $out/$m.debug is missing" >&2; exit 1; }
    echo "split-symbols: $m already split"
    continue
  fi
  split "$f" "$out"
done
