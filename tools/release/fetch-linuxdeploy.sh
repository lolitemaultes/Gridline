#!/bin/sh
# Gridline - K-765: the tools that make the AppImage, at fixed releases and checked against their SHA-256:
# linuxdeploy, and the runtime, the small program at the front of every AppImage that starts it (linuxdeploy
# would download the newest one by itself, unchecked).
#   tools/release/fetch-linuxdeploy.sh <x86_64|aarch64> <out dir>
# Writes <out dir>/linuxdeploy and <out dir>/appimage-runtime; pass the second one as LDAI_RUNTIME_FILE.
# To move to newer ones: change the two releases and the four checksums, and look at the image it makes.
set -eu
arch=${1:?usage: fetch-linuxdeploy.sh <x86_64|aarch64> <out dir>}
out=${2:?usage: fetch-linuxdeploy.sh <x86_64|aarch64> <out dir>}
linuxdeploy=1-alpha-20251107-1
runtime=20251108
case "$arch" in
  x86_64) ld_sum=c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
          rt_sum=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d ;;
  aarch64) ld_sum=620095110d693282b8ebeb244a95b5e911cf8f65f76c88b4b47d16ae6346fcff
           rt_sum=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444 ;;
  *) echo "fetch-linuxdeploy: no checksum for $arch" >&2; exit 1 ;;
esac
mkdir -p "$out"
get() {
  curl --proto '=https' --tlsv1.2 --retry 5 --retry-connrefused -fsSL -o "$2" "$1"
  echo "$3  $2" | sha256sum -c -
}
get "https://github.com/linuxdeploy/linuxdeploy/releases/download/$linuxdeploy/linuxdeploy-$arch.AppImage" "$out/linuxdeploy" "$ld_sum"
get "https://github.com/AppImage/type2-runtime/releases/download/$runtime/runtime-$arch" "$out/appimage-runtime" "$rt_sum"
chmod +x "$out/linuxdeploy"
