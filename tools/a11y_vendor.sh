#!/bin/sh
# Gridline - K-475 A7: every crate of the screen-reader bridge (rust/a11y_bridge, as pinned by its Cargo.lock)
# in one tarball, for packagers who build without network (Debian, offline CI). Gridline's git holds none of it.
#
#   tools/a11y_vendor.sh <out dir>
#
# Writes <out dir>/gridline-a11y-vendor-<lock>.tar.xz (a `vendor/` folder), its .sha256 and the Cargo.lock it
# was made from (<lock>: the first 12 hex digits of the lock's SHA-256). To build from it:
#
#   tar -xJf gridline-a11y-vendor-<lock>.tar.xz -C <dir>
#   cmake -S gridline -B build -DGRIDLINE_A11Y=ON -DGRIDLINE_A11Y_VENDOR=<dir>/vendor
#
# The build then runs cargo with --offline --locked against that folder (cmake/GridlineA11y.cmake) and checks
# every crate's licence first (tools/a11y_licences.py). Flatpak builds take the crates from Cargo.lock instead
# (flatpak-cargo-generator; see docs/accessibility.md).
set -eu
out=${1:?usage: tools/a11y_vendor.sh <out dir>}
root=$(cd "$(dirname "$0")/.." && pwd)
manifest="$root/rust/a11y_bridge/Cargo.toml"
lock="$root/rust/a11y_bridge/Cargo.lock"
cargo=${CARGO:-cargo}

sha() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

mkdir -p "$out"
out=$(cd "$out" && pwd)
tag=$(sha "$lock" | cut -c1-12)
name="gridline-a11y-vendor-$tag"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT INT TERM

"$cargo" vendor --quiet --locked --versioned-dirs --manifest-path "$manifest" "$work/vendor" >/dev/null
# the same bytes from the same lock: sorted names, no times or owners (GNU tar; other tars as they can)
if tar --version 2>/dev/null | grep -q "GNU tar"; then
  tar -C "$work" --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -cf "$work/$name.tar" vendor
else
  tar -C "$work" -cf "$work/$name.tar" vendor
fi
xz -9e -T1 -c "$work/$name.tar" > "$out/$name.tar.xz"
cp "$lock" "$out/$name.Cargo.lock"
(cd "$out" && sha "$name.tar.xz" > "$name.tar.xz.sha256")
crates=$(find "$work/vendor" -mindepth 1 -maxdepth 1 -type d | wc -l | tr -d ' ')
size=$(du -k "$out/$name.tar.xz" | cut -f1)
echo "$out/$name.tar.xz: $crates crates, ${size} KiB"
echo "build with: -DGRIDLINE_A11Y=ON -DGRIDLINE_A11Y_VENDOR=<unpacked>/vendor"
