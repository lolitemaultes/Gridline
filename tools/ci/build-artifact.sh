#!/bin/sh
# Hands one job's build to the jobs that test it: programs and test files, without the object files.
#   tools/ci/build-artifact.sh pack|unpack <build dir> <file.tar.zst>
set -eu
mode="$1" build="$2" file="$3"
case "$mode" in
  pack)
    # k321_fingerprint_offline reads this one object.
    keep="$build/CMakeFiles/gridline_core.dir/src/engine/Fingerprint.cpp.o"
    # --long: the test programs hold the same library, one after the other.
    { find "$build" \( -name '*.o' -o -name '*.a' -o -path "$build/_deps/*/src" \) -prune -o -print; echo "$keep"; } > "$file.list"
    tar -cf - --no-recursion -T "$file.list" | zstd -q -3 --long=27 -T0 -o "$file"
    rm -f "$file.list"
    ls -l "$file"
    ;;
  unpack)
    zstd -q -d -c "$file" | tar -xf -
    rm -f "$file"
    ;;
  *) echo "build-artifact: pack or unpack, not '$mode'" >&2; exit 2 ;;
esac
