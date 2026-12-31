#!/usr/bin/env python3
"""Shares a build's tests out between CI jobs by how long each one takes, longest first.

  test_shard.py pick <build> <shard> <shards> <times.tsv> [ctest filters, e.g. -LE catalogue]
      prints the file for `ctest -I <file>`: this shard's test numbers
  test_shard.py times <log>...
      prints a new times.tsv from CI job logs (the longest time seen for each test)
  test_shard.py --self-test

`ctest -I <file>` must run without -L, -LE, -R or -E: with one of them it counts the filtered list, not the test numbers.
"""
import os
import re
import subprocess
import sys
import tempfile

UNKNOWN = 20.0
LINE = re.compile(r"Test\s+#\d+: (\S+) \.+\s*(?:Passed|\*\*\*\w+)\s+([\d.]+) sec")


def read_times(path):
    with open(path, encoding="utf-8") as f:
        return {n: float(s) for n, s in (l.rstrip("\n").split("\t") for l in f if l.strip() and l[0] != "#")}


def share(names, times, shards):
    """{name: number} -> one list of numbers per shard; every test in exactly one."""
    parts, load = [[] for _ in range(shards)], [0.0] * shards
    for name in sorted(names, key=lambda n: (-times.get(n, UNKNOWN), n)):
        k = load.index(min(load))
        parts[k].append(names[name])
        load[k] += times.get(name, UNKNOWN)
    return parts, load


def pick(build, shard, shards, times, filters):
    out = subprocess.run(["ctest", "-N"] + filters, cwd=build, check=True, stdout=subprocess.PIPE, text=True).stdout
    names = {n: int(k) for k, n in re.findall(r"^\s*Test\s+#(\d+): (\S+)", out, re.M)}
    if not names or not 1 <= shard <= shards:
        raise SystemExit("test_shard: no tests, or no shard %d of %d" % (shard, shards))
    parts, load = share(names, times, shards)
    print("test_shard: %d of %d tests, about %.0f min of work" % (len(parts[shard - 1]), len(names), load[shard - 1] / 60), file=sys.stderr)
    return "0,0,0," + ",".join(map(str, sorted(parts[shard - 1])))


def self_test():
    with tempfile.TemporaryDirectory() as d:
        with open(os.path.join(d, "CMakeLists.txt"), "w", encoding="utf-8") as f:
            f.write("cmake_minimum_required(VERSION 3.16)\nproject(t NONE)\nenable_testing()\nforeach(i RANGE 1 23)\n"
                    "  add_test(NAME t${i} COMMAND ${CMAKE_COMMAND} -E echo ${i})\nendforeach()\n"
                    "set_tests_properties(t5 t9 PROPERTIES LABELS \"gui;catalogue\")\n")
        build = os.path.join(d, "b")
        subprocess.run(["cmake", "-S", d, "-B", build], check=True, stdout=subprocess.DEVNULL)
        ran = []
        for k in (1, 2, 3):
            path = os.path.join(d, "shard.txt")
            with open(path, "w", encoding="utf-8") as f:
                f.write(pick(build, k, 3, {"t1": 100.0, "t2": 50.0}, ["-LE", "catalogue"]) + "\n")
            out = subprocess.run(["ctest", "-I", path], cwd=build, check=True, stdout=subprocess.PIPE, text=True).stdout
            ran += re.findall(r"Test\s+#\d+: (\S+)", out)
    want = sorted("t%d" % i for i in range(1, 24) if i not in (5, 9))
    ok = sorted(ran) == want
    print("%s - every test ran in exactly one shard, the filtered ones in none (%d of %d)" % ("ok" if ok else "not ok", len(set(ran)), len(want)))
    return 0 if ok else 1


def main(argv):
    if argv[1:2] == ["--self-test"]:
        return self_test()
    if argv[1:2] == ["times"]:
        seen = {}
        for path in argv[2:]:
            with open(path, encoding="utf-8", errors="replace") as f:
                for n, s in LINE.findall(f.read()):
                    seen[n] = max(seen.get(n, 0.0), float(s))
        for n in sorted(seen):
            print("%s\t%.0f" % (n, max(seen[n], 1)))
        return 0
    if argv[1:2] != ["pick"] or len(argv) < 6:
        print(__doc__, file=sys.stderr)
        return 2
    print(pick(argv[2], int(argv[3]), int(argv[4]), read_times(argv[5]), argv[6:]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
