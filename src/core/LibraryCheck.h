// Gridline — K-478 L6: the library's index run on its own, for the user's read-only check of their packs
// (tools/k478/user_check.sh). `gridline-app --headless-index <root> --out <dir> [--listen N] [--seed S]`
// indexes <root> to completion (tempo, key, kind, the library's facts and likeness) with its cache in
// <dir>/config, then quits: no window, no audio, no settings. It writes only inside <dir>:
//   entries.tsv  one line per file, paths relative to <root>, what the index knows about it
//   run.json     counts, wall and CPU time, peak memory, cache sizes
//   listen.tsv   with --listen N: N random sources and their five nearest "more like this"
// Files under <root> are only read (the index never writes beside a sample); <dir> must lie outside <root>.
#pragma once

namespace gl::libcheck {

// argv[1] is "--headless-index". Returns the process exit code (0 done, 2 bad arguments).
int headlessIndexMain(int argc, char** argv);

}  // namespace gl::libcheck
