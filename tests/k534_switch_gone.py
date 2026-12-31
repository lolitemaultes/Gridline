# Gridline - K-534: the development switch that kept the Clips and Smooth layouts alive for the tests
# during their removal is gone for good. This test fails if its name appears anywhere under gridline/
# (sources, tests, tools, docs, build scripts, assets), so it can never come back. Build folders and
# hidden folders are not part of the tree and are skipped.
#   python3 k534_switch_gone.py <gridline source dir>
import os
import sys

# The name in two halves, so this file does not hold it.
NEEDLE = ("GRIDLINE_DEV_K534" + "_OLD_LAYOUTS").encode()


def main(root):
    hits = []
    scanned = 0
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if not d.startswith(".") and not d.startswith("build")]
        for name in filenames:
            path = os.path.join(dirpath, name)
            try:
                with open(path, "rb") as f:
                    data = f.read()
            except OSError:
                continue
            scanned += 1
            if NEEDLE in data:
                hits.append(os.path.relpath(path, root))
    if scanned < 100:
        print("FAIL: only %d files found under %s (wrong folder?)" % (scanned, root))
        return 1
    for h in hits:
        print("FAIL: the K-534 development switch is named in %s" % h)
    print("%d files scanned, %d name the switch" % (scanned, len(hits)))
    return 1 if hits else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
