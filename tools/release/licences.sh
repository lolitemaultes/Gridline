#!/usr/bin/env bash
# K-763: Gridline's licence and those of the libraries bundled with it, into one folder of a download (Windows and
# macOS; on Linux and the BSDs CMakeLists.txt installs the same files). The fonts, icons and measured head data keep
# theirs beside them in assets/.
#   tools/release/licences.sh <folder>
set -euo pipefail
out="${1:?folder}"
src="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$out"
out="$(cd "$out" && pwd)"
cp "$src/LICENSE" "$out/LICENSE.txt"
cd "$src/third_party"
find . -type f \( -name 'NOTICE*' -o -name 'LICEN?E*' -o -name 'COPYING*' \) | while IFS= read -r f; do
  mkdir -p "$out/third_party/$(dirname "$f")"
  cp "$f" "$out/third_party/$f"
done
test -s "$out/third_party/imgui/LICENSE.txt"
