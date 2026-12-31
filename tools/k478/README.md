# K-478 library check (read only)

`user_check.sh` checks Gridline's sample-library analysis on your own packs, on your own computer. It only
reads the packs; everything it writes goes into one folder of its own (`--out`), which you can delete
afterwards.

```
tools/k478/user_check.sh "$HOME/Music/Music Creation" --out ~/Desktop/gridline-k478-check --listen 20
```

Options:

- `--out <folder>`: where the check writes (default `~/Desktop/gridline-k478-check`). It must not lie inside
  the packs folder, and the packs folder must not lie inside it. A folder this check made before is reused
  (its old results are replaced); any other folder that is not empty is refused.
- `--listen N`: also pick N random files and list their five nearest "more like this" (`run/listen.tsv`,
  file paths only).
- `--app <gridline-app>`: the Gridline build to use (default: `gridline/build*/gridline-app` of this
  checkout). It must be a build that knows `--headless-index`; an older one is refused.

What happens:

1. **Before.** Every file under the packs folder is recorded (relative path, size, modification time and a
   hash of its first 64 KB) into `before.tsv`. Links are recorded as links, never followed.
2. **Index.** `gridline-app --headless-index` indexes the packs with its own settings, cache and home
   folder inside `--out` (`GRIDLINE_CONFIG_HOME`, `HOME`, `XDG_*`, `TMPDIR`), so your real browser index,
   settings and presets are never touched. No window opens and no sound plays.
3. **Report.** `report.md`: how many files, how long, how much CPU and memory; what it heard (types,
   one-shot / loop / long); agreement with folder and file names where a name names exactly one kind; the
   30 surest disagreements (file names only); key and tempo agreement; the "more like this" lists.
4. **After.** The packs are recorded again (`after.tsv`) and compared with `before.tsv`. If anything
   differs the script prints `FAIL: a sample file changed`, lists the files and exits with 1. The expected
   result is `SAME`.

What to share: `report.md` holds numbers and file names, no audio. Share it if you like; nothing from a run
goes into git.

The CI test `tests/k478_user_check.py` runs the same script on a generated folder and proves it writes
nothing outside `--out`, refuses an `--out` that overlaps the packs, and fails when a sample changes.

`readonly_snapshot.py` is the recorder the script uses (`snap <root> <out.tsv>`, `compare <a> <b>`);
`report.py` writes the report from the index run's files.
