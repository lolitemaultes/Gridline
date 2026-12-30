# OpenCode × Gridline

The integration that lets OpenCode read, edit, render and extend Gridline
projects. Everything here talks to Gridline's own interfaces; nothing drives
the UI by force.

## Status on this machine

| Capability | Channel | Status |
|---|---|---|
| Read / edit / render / export / save a project file | MCP over stdio, `gridline mcp <project>` | working |
| Compound creative edits (patterns, notes, playlist, mixer, automation, ...) | MCP tools + Lua `run_script` | working |
| Autonomous production (compose, arrange, mix, master, render, verify) | `gridline_producer.py` over MCP | working |
| Bulk analysis of a saved project | `gridline info`, project JSON, `gridline render-stats` | working |
| Live control of the running app (windows, commands, settings, selection) | MCP HTTP / `mcp --attach` | working with Settings > Integrations switches enabled (user only) |
| Touch-surface / controller control | OSC | needs Settings > MIDI switch (user only) |
| Modify Gridline itself | source tree + CMake build | working |

The app's two assistant switches are **"Allow AI assistants to control Gridline"**
and **"Allow assistants to change the project and write files"**
(Settings > Integrations). They are off by default and are user-only settings by
design: OpenCode cannot turn them on itself, and should not edit
`settings.json` behind the app's back.

## Files

- `gridline_mcp.py` – MCP client: starts the server, does the handshake, runs
  calls or a whole plan in one session.
- `gridline_operator.py` – safe operator wrapper: `doctor` (binary/endpoint
  check), `capabilities` (tool catalog + live probes), `snapshot` (project/app
  state), guarded `plan` execution (`--dry-run`, `--allow-save`), and `cli`
  passthrough to the Gridline CLI. It redacts the MCP token.
- `gridline_producer.py` – producer CLI: `analyze`, `plan`, `produce`, `mix`.
  Pure MCP tool calls (no `run_script`), so it works against both headless
  servers and the running app.
- `producer_engine.py` – session wrapper (rate-limit retry, backups, analysis,
  plan application, mixing, verification, reports).
- `producer_theory.py` – notes, keys, scales/modes, chords, voicings,
  progressions and drum humanisation.
- `producer_styles.py` – eight style profiles: instruments/presets, drum,
  bass, harmony and melodic patterns, section activity, automation and a full
  bus/send/master mix chain.
- `producer_plan.py` – deterministic renderer from style/brief to a complete,
  inspectable JSON production plan (`build_plan`, `validate_plan`,
  `plan_summary`, channel role classification).
- `examples/ai_session.lua` – builds an 8-bar drum + bass section, places it in
  the playlist, names the track and adds a marker.

## Using the client

```sh
# every tool with its summary
python3 tools/opencode/gridline_mcp.py -p song.gridline tools

# one call
python3 tools/opencode/gridline_mcp.py -p song.gridline call get_song --pretty

# a schema, an example and the description of one tool
python3 tools/opencode/gridline_mcp.py -p song.gridline call help '{"topic":"set_notes"}'

# a Lua project script (one undo step, all-or-nothing)
python3 tools/opencode/gridline_mcp.py -p song.gridline lua my_script.lua

# a whole plan in ONE server session (this is how multi-step work should run)
cat plan.jsonl | python3 tools/opencode/gridline_mcp.py -p song.gridline run --pretty
```

A plan line is one of:

```jsonl
{"tool": "add_pattern", "arguments": {"name": "Verse"}}
{"lua": "tools/opencode/examples/ai_session.lua"}
{"render": {"scope": "pattern", "pattern": 66, "path": "bounce.wav"}}
{"save": true}
{"save": {"path": "variations/song-v2.gridline"}}
```

`run --batch` sends the tool calls as one MCP `batch` (one undo step; renders,
saves, undo and redo cannot be in a batch).

### Session semantics (important)

Each invocation starts a fresh `gridline mcp` process on the saved project.
Edits live in memory until `save_project`; when the process ends unsaved changes
are discarded. So: do a whole operation in one invocation, ending with a save.
To iterate safely, run on a copy or save-as a new file.

### Safety

- `--read-only` refuses every editing and file-writing tool.
- Work on copies for experiments; save in place only when intended.
- `--backup` copies the project to `<project>.bak-<timestamp>` before the
  session starts.
- Rendering/exporting only writes `.wav`, `.mid`, `.flp`, `.zip`, `.json`
  inside the project folder or the export folder given with `--export-dir`.

## Producer workflows

`gridline_producer.py` turns a short brief into a finished, verified project
and mix. Global flags (`-p`, `--export-dir`, `--attach`, `--backup`,
`--verbose`, `--json`, `--report`) can be placed before or after the
subcommand.

### Analyze

```sh
# read-only report: structure, harmony, channels, patterns, mixer, automation,
# loudness and style suggestions (works headless or on the live app)
python3 tools/opencode/gridline_producer.py -p song.gridline --export-dir out analyze
python3 tools/opencode/gridline_producer.py --attach analyze
```

`analyze` calls only read tools (it skips `--read-only` on the server because
`chord_lane list` is gated by that flag) and reports key/chords, section
markers, playlist clips, channels, pattern activity, buses/effects/sends,
automation, loudness and concrete observations (missing bass, raw mix, no
limiter, empty chord lane, static arrangement, ...).

### Plan (no project touched)

```sh
python3 tools/opencode/gridline_producer.py plan \
  --style house --title "Neon Drive" --key "F minor" --tempo 124 \
  --mood uplifting --template short --target-lufs -12 --seed 3 \
  --plan-out plans/neon-drive.json
python3 tools/opencode/gridline_producer.py produce --dry-run --style trance \
  --title "Skyline" --template standard
```

Plans are deterministic for a `--seed`, validated before use, and are plain
JSON that can be inspected or edited by hand. Top-level fields:
`song`, `theory`, `chordLane`, `channels`, `patterns` (steps and notes per
role), `arrangement` (`sections`, `clips`, `markers`), `automation` and `mix`
(`buses`, `sends`, `master`, `target_lufs`, `auto_gain`).

| Style | Default tempo / key | Target | Channels |
|---|---|---|---|
| `house` | 124 BPM, F minor | -11.5 LUFS | 9 |
| `techno` | 132 BPM, A minor | -10.5 LUFS | 9 |
| `trance` | 138 BPM, E minor | -11.0 LUFS | 9 |
| `synthwave` | 108 BPM, C minor | -12.0 LUFS | 8 |
| `lofi` | 84 BPM, D minor | -14.0 LUFS | 9 |
| `hiphop` | 90 BPM, G minor | -10.5 LUFS | 9 |
| `ambient` | 76 BPM, D major | -16.0 LUFS | 8 |
| `drumandbass` | 174 BPM, B minor | -10.5 LUFS | 9 |

Templates: `short` = 20 bars (Intro 4, Verse 4, Chorus 8, Outro 4);
`standard` = 36 bars (adds Break and Final Chorus); `extended` = 44 bars
(adds Verse 2 and Final Chorus).

### Produce (compose + arrange + mix + master + verify)

```sh
# build a new project from a brief (headless: one MCP session, saved at the end)
python3 tools/opencode/gridline_producer.py \
  -p lab/neon-drive.gridline --export-dir lab \
  produce --style house --title "Neon Drive" --key "F minor" --tempo 124 \
  --template short --target-lufs -12 --seed 3 \
  --render neon-drive.wav --save --report lab/neon-drive.report.json

# edit a saved plan and apply it unchanged
python3 tools/opencode/gridline_producer.py -p lab/song.gridline produce \
  --plan-file plans/neon-drive.json --render song.wav --save --backup
```

What `produce` does in one persistent MCP session:

1. Sets song metadata, key and chord-lane progression.
2. Adds channels with built-in plugin presets, volume and pan.
3. Creates/updates section patterns with full step rows and note lists.
4. Arranges looping section clips and section markers.
5. Creates buses, routes channels, loads/presets effects, sets sends, and adds
   the master EQ/compressor/limiter chain.
6. Adds automation clips (filter sweeps, master fade).
7. Auto-levels to the loudness target by adjusting the limiter's `Gain` (or
   master volume if no limiter exists), checking peak/clipping.
8. Renders the WAV, saves, and reads the project back for verification.

Verification returns 22 checks covering song metadata, channel IDs and bus
routing, bus/master effects, sends, pattern bars and note/step counts,
playlist clips, markers, chord lane/key/symbols, automation names/points,
loudness target, peak headroom, clipping, silence, render file existence and
render/analysis loudness consistency.

Safety:

- Refuses a non-empty project unless `--allow-existing` is given; with it,
  verification checks the delta from the snapshot taken before editing.
- `--backup` copies the project to `<project>.bak-<timestamp>` before a
  headless session.
- `--save-as PATH` (relative to the project/export folder) saves elsewhere in
  one step; it also implies saving.
- `--dry-run` prints the plan without connecting.
- Render and save paths must be inside the project folder or `--export-dir`.
- On the live app, saving requires an explicit `--save-as`; a run without save
  stays in memory and can be undone with the assistant history (`undo`).

### Mix an existing project

```sh
# classify channels by name/plugin into Drums/Bass/Music/Lead, build the
# profile's buses/sends/master chain, auto-level and verify
python3 tools/opencode/gridline_producer.py -p song.gridline --export-dir out \
  mix --profile lofi --target-lufs -14 --render remix.wav --save --backup
```

`mix` creates a fresh set of named buses (older unused buses stay in the
project), routes each channel by its inferred role, and reuses existing master
effects of the same type instead of stacking duplicates (for example an
existing master limiter is reused and its ceiling/gain updated). It returns
5 verification checks: routing, bus effects, loudness target, clipping and
render file.

### Live-app usage

With both assistant permissions enabled in Settings > Integrations, the same
commands work with `--attach`:

```sh
python3 tools/opencode/gridline_producer.py --attach analyze
python3 tools/opencode/gridline_producer.py --attach produce \
  --plan-file plans/tiny.json --allow-existing --save-as "probe.gridline"
```

`produce` with `--plan-file` and `--allow-existing` was exercised on the live
app in memory without saving: it passed verification and all assistant undo
steps were reverted, restoring the original song, channels, patterns and
mixer state. The running app binary may predate core scripting fixes until it
is rebuilt (`cmake --build build --target gridline-app -j4`) and restarted;
producer workflows only use native MCP tools, so they do not depend on those
scripting fixes.

## What the MCP surface covers

Everything in `docs/mcp.md` applies. In short:

- **Project**: `get_song`, `inspect`, `patch`, `find`, `get_history`.
- **Rack**: channels with any built-in instrument, presets, routing, layers,
  samples; patterns, step rows, per-channel lanes.
- **Sequencing**: `set_notes` (full note properties, MPE bends/pressure/timbre),
  `edit_notes` (quantize, legato, transpose, nudge, humanize, strum, arpeggiate,
  chop, glue, flip, duplicate, delete), `set_steps`.
- **Arrangement**: playlist clips, markers, meter changes, arrangements,
  automation clips and their curves, chord lane and key track.
- **Mixer**: inserts, effect slots and their parameters, sends, sidechains,
  routing, Stage rooms, per-track EQ.
- **Parameters**: `get_values` / `set_parameters` on any path
  (`song/tempo`, `channel/2/Cutoff`, `mixer/3/slot/1/Decay`).
- **Files**: `render_audio` (song or pattern, 16/24-bit), `export_project`
  (MIDI, `.flp`, zipped loop package), `save_project`.
- **Scripting**: `run_script`, the full `project` Lua API
  (`docs/scripting.md`) in Gridline's sandbox.
- **In the app only** (attach mode): `list_commands` / `run_command` (the whole
  command palette), `windows`, `get_settings` / `set_setting`, `browse` the
  browser library, `select`, `transport`, `layout`.

## Other channels

- **CLI** (`build/gridline`): `info`, `render`, `export-midi`, `import-midi`,
  `export-xm`, `import-module`, `zip`, `collect`, `bench`, `plugin-params`,
  `param-audit`, `seltmann-analyse`, `stems`, `track-receipt`, `import-flp`,
  `export-flp`, ... – good for one-shot conversions and QA without a session.
- **Project files**: versioned JSON (`.gridline`, `.gridlinez` = zipped with
  samples). Direct editing is possible for bulk/structural work, but prefer the
  MCP tools: they validate, clamp and keep the document consistent.
- **OSC** (`docs/osc.md`): transport, mixer, channels, plugin params, pattern
  and marker navigation from any OSC surface.
- **Lua**: project scripts, piano roll scripts, Loupe audio scripts, controller
  scripts and the console (`docs/scripting.md`).

## Developing Gridline

The source tree is this repository: `src/app` (UI), `src/core` (model,
project, MCP), `src/engine` (DSP), `src/host` (plugin hosting), `src/packs`
(built-in instruments), `src/plugin` (Gridline as a plugin), `src/collab`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4            # or --target gridline / gridline-app
ctest --test-dir build             # about 1,100 tests
```

`docs/mcp.md`, `docs/scripting.md`, `docs/osc.md` and `docs/data-folder.md` are
the references for the interfaces above.

### Core fixes made for scripting/MCP

- `src/core/Script.h` / `src/core/Script.cpp`: added `Vm::checkSyntax`, which
  compiles a Lua chunk without running it.
- `src/core/ProjectScript.cpp`: `ProjectScript::loadSource` now checks syntax
  up front, then runs the top-level chunk against the scratch form project
  without failing on missing live-project state (the real top-level run in
  `run()` still reports runtime errors with the same line number). Scripts that
  inspect existing patterns/channels at top level now load correctly.
- `src/core/ProjectScript.cpp`: `changed` detection compares the document
  revision as well as history serial/position, so `run_script` reports
  changes made inside an outer MCP group step.
- `tests/test_mcp.cpp`: regression tests for top-level project-script state
  reads and the `changed` flag.

Rebuild and run the MCP tests with:

```sh
cmake --build build --target gridline gridline_tests_mcp -j4
./build/gridline_tests_mcp
```
