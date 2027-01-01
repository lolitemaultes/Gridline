#!/bin/sh
# Build, test and smoke-test Gridline inside a BSD VM (FreeBSD, OpenBSD, NetBSD): CMake + Ninja
# with the base system's compiler. Run from the source root.
#   GRIDLINE_CMAKE_ARGS   extra configure options
#   GRIDLINE_PACKAGE=<version>   also install into a staging folder and write
#                                Gridline-<version>-<system>-<arch>.tar.gz (release.yml)
set -eu
export PATH="/usr/pkg/sbin:/usr/pkg/bin:/usr/local/sbin:/usr/local/bin:$PATH"
export PKG_CONFIG_PATH="/usr/pkg/lib/pkgconfig:/usr/X11R7/lib/pkgconfig:/usr/X11R6/lib/pkgconfig:/usr/local/libdata/pkgconfig:/usr/local/lib/pkgconfig:/usr/libdata/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export GRIDLINE_NO_PLUGIN_SCAN=1
# Root in the VM may give real-time priority to audio workers; heavy tests would then starve SSH.
export GRIDLINE_NO_REALTIME=1
uname -a
c++ --version || true
echo "sdl2: $(pkg-config --modversion sdl2 2>&1 || true)"
echo "gl:   $(pkg-config --modversion gl 2>&1 || true)"
# K-X: NetBSD under KVM: the guest clock runs at its own rate per boot (seen against the runner's log
# stamps: 0.60x, 0.97x, 0.91x, 18.56x, always constant within a run; FreeBSD and OpenBSD stay at 1.00x).
# At 18x every ctest timeout and wall-clock check fires early. Guess: the TSC calibrated at boot is
# wrong, so a timer that needs no calibration is chosen when the kernel offers one. The stamps below
# let the next log show the rate: the guest's date against the runner's time on the same line.
if [ "$(uname -s)" = NetBSD ]; then
  sysctl kern.timecounter.hardware kern.timecounter.choice || true
  dmesg | grep -i -E 'timecounter|tsc' | tail -n 8 || true
  if [ "$(sysctl -n kern.timecounter.hardware 2>/dev/null || true)" = TSC ]; then
    for tc in hpet0 ACPI-Fast; do
      if sysctl -n kern.timecounter.choice 2>/dev/null | grep -q "$tc"; then
        sysctl -w kern.timecounter.hardware="$tc" || true
        break
      fi
    done
  fi
fi
# The VM does not inherit the runner environment: tell the tests they run on a shared CI machine.
export CI="${CI:-true}"
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 2)"
# The VMs stop answering SSH under memory pressure (GCC 10 on NetBSD, the large render-cache
# tests everywhere): two compilers or tests at a time.
if [ "$JOBS" -gt 2 ]; then JOBS=2; fi
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGRIDLINE_GUI_TESTS=OFF ${GRIDLINE_CMAKE_ARGS:-}
cmake --build build -j"$JOBS" -- -k 0
test -x build/gridline-app || { echo "gridline-app was not built (SDL2 / OpenGL missing)" >&2; exit 1; }
if [ -z "${GRIDLINE_PACKAGE:-}" ]; then
  # K-830: what one reading of the clock costs here (10 to 20 us are likely on NetBSD with ACPI-Fast, under 1 elsewhere):
  # the tests that time short work read it often.
  cat > build/clockcost.c <<'EOF'
#include <stdio.h>
#include <time.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
int main(void) {
  struct timespec t;
  double a = now(), b;
  int k;
  for (k = 0; k < 20000; ++k) clock_gettime(CLOCK_MONOTONIC, &t);
  b = now();
  printf("one reading of the clock: %.2f us", (b - a) / 20000);
#ifdef CLOCK_THREAD_CPUTIME_ID
  for (k = 0; k < 20000; ++k) clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  printf(", of the thread's time: %.2f us", (now() - b) / 20000);
#endif
  printf("\n");
  return 0;
}
EOF
  echo "processors: $(sysctl -n hw.ncpu 2>/dev/null || true) (hw.ncpu)"  # (a late plugin is watched for awake only with two or more)
  { cc -O1 -o build/clockcost build/clockcost.c && build/clockcost; } || true
  # Room for the tests' files: the objects are in the libraries and programs by now (k321_fingerprint_offline reads one).
  df -k . "${TMPDIR:-/tmp}" || true
  find build -name '*.o' ! -name 'Fingerprint.cpp.o' -type f -exec rm -f {} +
  df -k . "${TMPDIR:-/tmp}" || true
  date -u
  ctest --test-dir build -j"$JOBS" --output-on-failure --timeout 2400
  date -u
fi
bash tools/ci/smoke.sh build/gridline
build/gridline-app --version

if [ -n "${GRIDLINE_PACKAGE:-}" ]; then
  sys="$(uname -s | tr '[:upper:]' '[:lower:]')"
  arch="$(uname -m)"
  [ "$arch" = "amd64" ] && arch=x86_64
  name="Gridline-$GRIDLINE_PACKAGE-$sys-$arch"
  rm -rf "dist/$name"
  mkdir -p dist
  cmake --install build --prefix "$PWD/dist/$name"
  cmake --install build --prefix "$PWD/dist/$name" --component plugins
  rm -rf "dist/$name/share/gridline/assets/sounds/src"
  # K-484: the archive carries no Gridline Suite or Suite Mini (Gridline downloads the ticked plugins).
  if find "dist/$name/lib" -name 'Gridline Suite*' 2>/dev/null | grep -q .; then
    echo "the archive must not carry the Gridline Suite:" >&2; find "dist/$name/lib" -name 'Gridline Suite*' >&2; exit 1
  fi
  deps="sndio for MIDI"
  sed -e "s/@VERSION@/$GRIDLINE_PACKAGE/g" -e "s/@SYSTEM@/$(uname -s) $(uname -r)/g" -e "s/@ARCH@/$arch/g" -e "s/@DEPS@/$deps/g" \
    tools/release/README-unix.txt > "dist/$name/README.txt"
  install -m 755 tools/release/install-unix.sh "dist/$name/install.sh"  # K-14: menus, icons, file type
  bash tools/ci/check-linux-icons.sh "dist/$name"
  "dist/$name/bin/gridline" --version
  (cd dist && tar czf "$name.tar.gz" "$name")
  ls -l "dist/$name.tar.gz"
  # Every Gridline Suite and Suite Mini plugin as its own file, for the plugin downloads (made into
  # installers and zips by release.yml outside the VM; not part of the archive above). xz with a large
  # dictionary: the files share most of their bytes, and the VM copies everything back to the runner.
  cmake --build build -j"$JOBS" --target gridline_singles
  (cd build/plugins/singles && tar cf - . | xz -T0 --lzma2=preset=3,dict=192MiB > "../../../dist/$name-singles.tar.xz")
  ls -l "dist/$name-singles.tar.xz"
  # The VM action copies the whole tree back to the runner; a 4 GB build there can drop the
  # connection (seen on FreeBSD after all tests had passed), and only the archive is needed.
  rm -rf build "dist/$name"
fi
