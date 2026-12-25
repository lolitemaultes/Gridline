#!/bin/sh
# Installs the Rust that builds the screen-reader bridge (K-475 A7, rust/a11y_bridge) into ~/.cargo: rustup's own
# installer at a pinned version, checked against its SHA-256, and the bridge's oldest supported Rust
# (rust-version in rust/a11y_bridge/Cargo.toml). Needs curl; for x86_64 and aarch64 Linux with glibc.
#   tools/ci/install-rust.sh
set -eu
rust=1.87.0
v=1.28.2
case "$(uname -m)" in
  x86_64) sum=20a06e644b0d9bd2fbdbfd52d42540bdde820ea7df86e92e533c073da0cdd43c ;;
  aarch64) sum=e3853c5a252fca15252d07cb23a1bdd9377a8c6f3efa01531109281ae47f841c ;;
  *) echo "install-rust: no rustup $v for $(uname -m)" >&2; exit 1 ;;
esac
d="$(mktemp -d)"
curl --proto '=https' --tlsv1.2 --retry 5 --retry-connrefused -fsSL -o "$d/rustup-init" "https://static.rust-lang.org/rustup/archive/$v/$(uname -m)-unknown-linux-gnu/rustup-init"
echo "$sum  $d/rustup-init" | sha256sum -c -
chmod +x "$d/rustup-init"
n=1
until "$d/rustup-init" -y -q --profile minimal --default-toolchain "$rust" --no-modify-path; do
  [ "$n" -ge 4 ] && exit 1
  echo "install-rust: rustup failed; trying again in $((n * 30)) s" >&2
  sleep $((n * 30))
  n=$((n + 1))
done
rm -rf "$d"
"${CARGO_HOME:-$HOME/.cargo}/bin/cargo" --version
