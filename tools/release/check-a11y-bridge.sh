#!/usr/bin/env bash
# K-763: fails when a Linux download has no screen-reader bridge (rust/a11y_bridge, AccessKit) that starts in its app,
# not the licence texts of the bridge and the bundled libraries, or an app that calculates with the Rust library's
# floor, fmod... instead of the system's (cmake/GridlineA11y.cmake orders them; fmod and cbrt are calls on every
# processor). Looks into the packed files themselves, so a build that left the bridge out quietly cannot be released.
# Needs objdump, xvfb-run and the libraries the app needs.
#   tools/release/check-a11y-bridge.sh <.AppImage | .deb | .rpm | .tar.gz>...
set -euo pipefail
[ "$#" -gt 0 ] || { echo "check-a11y-bridge: no file given" >&2; exit 2; }
bad=0
for f in "$@"; do
  f="$(readlink -f "$f")"
  tmp="$(mktemp -d)"
  fail() { echo "::error::$(basename "$f"): $1"; bad=1; ok=0; }
  ok=1
  mkdir "$tmp/x" "$tmp/cfg"
  case "$f" in
    *.AppImage) (cd "$tmp/x" && "$f" --appimage-extract > /dev/null) ;;
    *.deb) dpkg-deb -x "$f" "$tmp/x" ;;
    *.rpm) rpm2archive - < "$f" | tar -C "$tmp/x" -xz ;;
    *.tar.gz) tar -C "$tmp/x" -xzf "$f" ;;
    *) echo "check-a11y-bridge: not a Linux download: $f" >&2; exit 2 ;;
  esac
  app="$(find "$tmp/x" -type f -path '*/bin/gridline-app')"
  [ -n "$app" ] || { fail "no gridline-app in it"; continue; }
  # The app itself says which bridge it started (no D-Bus is needed for this).
  echo "10 a11y reader" > "$tmp/keys.txt"
  said="$(env -u GRIDLINE_NO_SCREEN_READER GRIDLINE_CONFIG_HOME="$tmp/cfg" SDL_AUDIODRIVER=dummy GRIDLINE_NO_PLUGIN_SCAN=1 GRIDLINE_NO_NETWORK=1 \
    timeout 300 xvfb-run -a "$app" --hidden --no-ui-sounds --no-update-check --dev-input "$tmp/keys.txt" --frames 20 2>&1 | grep "^SCREEN_READER" || true)"
  case "$said" in
    "SCREEN_READER platform=accesskit_unix "*" windows=1"*) ;;
    *) fail "the app started no screen-reader bridge (${said:-it said nothing})" ;;
  esac
  [ "$(objdump -T "$app" | grep -cE '\*UND\*.* (fmod|cbrt)$')" = 2 ] || fail "the app does not take fmod and cbrt from the system's maths library"
  for t in LICENSE accesskit-licences.txt rust-library-licences.html third_party/NOTICE.md third_party/imgui/LICENSE.txt; do
    [ -s "$(dirname "$app")/../share/gridline/licences/$t" ] || fail "the licence text $t is missing"
  done
  [ "$ok" = 0 ] || echo "check-a11y-bridge: $(basename "$f"): the bridge starts, the licence texts are in"
  rm -rf "$tmp"
done
exit "$bad"
