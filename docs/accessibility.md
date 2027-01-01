# Accessibility

Gridline can be used from the keyboard, in a high-contrast theme and with reduced motion. It also keeps an
accessibility tree: a description of every window and control, for screen readers and for tools. Every setting here
is yours alone: nothing is saved in a project, and nothing is sent to collaborators.

Settings > Accessibility gathers these settings in one place.

## Keyboard

Nothing changes until you ask for it: single-key shortcuts (Space, the piano roll's arrows, the typing keyboard) keep
working as before.

| Key | What it does |
|---|---|
| Ctrl+F6 (Cmd+F6 on macOS) | Next pane: the toolbar, the browser, the channel rack, the playlist, the piano roll, the mixer |
| Ctrl+Shift+F6 | Previous pane |
| Tab / Shift+Tab | Next / previous control in the pane, in reading order (rows top to bottom, left to right) |
| Space or Enter | Press the focused control |
| Shift+F10 or the Menu key | The focused control's menu |
| Esc, or a click | Leave keyboard focus (from the toolbar, the window you came from has the keys again) |
| Alt, pressed and let go | The menu bar (Windows and Linux; macOS has its own menu bar) |

All of these keys can be changed in Settings > Shortcuts (commands `a11y.nextPane`, `a11y.previousPane`,
`a11y.menuBar`).

**Knobs and faders.** With a knob or fader focused:
- the arrows adjust it (Shift adjusts it finely);
- Page Up and Page Down make coarse steps;
- Home and End go to the limits;
- Enter opens the value field to type a value.

Each key press is one undo step. Holding a key down makes one step.

**Grids.** The piano roll's notes and the playlist's arrangement are focus stops too. When one has focus, a cursor cell
moves with the arrows:
- **Enter** places a note or the current pattern, or selects what is under the cursor;
- **Shift+Left and Shift+Right** shorten and lengthen it;
- **Ctrl+arrows** move it (with Shift, by an octave);
- **Delete** removes it.

The cursor says where it is, for example "C5, bar 1 beat 2, note, length 1/16, velocity 100".

**Outline and hints.** The focused pane and control get an outline in the focus colour, which nothing else uses.
Settings > Accessibility sets its width (2, 3 or 4 px). With **Key hints** on, the hint bar names the keys that work on
the focused control.

## Seeing

- **High contrast.** Settings > Theme > High contrast (or the switch in Settings > Accessibility) has a dark variant
  (black faces, white text) and a light variant (white faces, black text). Controls are outlined, text meets WCAG AAA,
  and the focus colour is kept for focus alone. When the system asks for high contrast, Gridline offers its theme once;
  it never switches on its own.
- **Reduce motion.** Pulses, blinks, fades and glides keep still; meters and the playhead still move, because they carry
  information. Gridline follows the system's reduced-motion setting by itself. The switch is also in
  Settings > Interface > Animations.

## Screen readers and the accessibility tree

Gridline describes what it draws as a tree. For each window and pane it lists the controls in reading order, each with:
- a role (button, toggle, slider, menu, tab, grid ...);
- a name, and a value;
- its states (focused, pressed, checked, selected, disabled ...);
- its range, for adjustable controls.

Menus carry their rows. An editor grid is a single node, whose value is the cell its keyboard cursor is on.

**Screen readers.** On Linux, Orca reads Gridline through AT-SPI: the window, its panes and every control with
its role, name, value and states, the control that has keyboard focus, and the announcements below. Nothing needs
switching on: when a screen reader (or any other assistive tool) starts listening, Gridline starts describing itself,
and it stops when the reader stops. Until then it spends no time on it.

The screen reader can also act:
- **press** a button, toggle, checkbox, option, tab or row, just as a click or Space would; a menu entry, as the
  command palette runs it (the menus need not be open);
- **press** the piano roll's notes or the playlist's arrangement: Enter at its keyboard cursor (place there, or select
  what is there), one undo step;
- **set** a knob or fader to a value, or step it up and down, as its keys would (each change is one undo step);
- **move keyboard focus** to any control; the focus outline and the keys above follow it.

Collaborators see these changes like any other edit.

A window popped out of the main window into its own (the Mixer, a plugin editor) is a window of its own for the
screen reader too, with its controls in it; docked back, they are the main window's again.

On Windows (Narrator, NVDA, JAWS: UI Automation) and macOS (VoiceOver) the same bridge is built in when Gridline is
built with `-DGRIDLINE_A11Y=ON`. It is not yet on by default there, because it has not yet been tried on real Windows
and Mac machines; see the CI job "Screen reader".

On Linux the accessibility layer Gridline uses gives Orca a knob's number only (the master volume's 80% as 0.8), so
Gridline puts the value as shown ("80%", "-14.0 dB") at the start of the knob's description, which Orca reads after it.
Windows and macOS read the value as shown directly. Number fields you drag (the mixer inspector's input trim, the Settings numbers) are sliders
for the screen reader too, with their value as shown ("+0.0 dB"). Every knob and fader offers a step (its own, else what its arrow
keys move), so a screen reader's step changes it as the arrow keys would.

**Known limit (0.8.0): controls scrolled out of view.** A panel that scrolls (a long Settings page, a list) only
describes the controls you can see. Moving keyboard focus with Tab, or from the screen reader, scrolls to the next
control, so it is reached that way; browsing the screen reader's tree does not list the controls scrolled away until
they are scrolled into view.

Two more readers use the tree:
- `gridline --a11y-dump <file>` writes the tree of a run's last frame as text: one line per node, with a count of
  unnamed controls at the top;
- the MCP tool `ui_tree` (see [AI assistants](mcp.md)) returns the same tree as JSON. It never sends what is typed into
  text fields.

**Announcements.** Gridline keeps a short list of things to announce:
- play, record and stop;
- undo and redo, with the step's name ("Undo: move notes");
- every notification: project saved, export finished, errors and warnings, a collaborator joining or leaving.

Errors are said at once; the rest waits its turn. Collaborators' edits ("Sam edited the playlist") are announced only
when **Announce collaborators' edits** is on, because a busy session says a lot.

## For developers

- Every control a shared widget draws is described: knobs and faders, buttons, choices, tabs, fields and plugin
  editors' parameters.
- The tests keep an exact count of unnamed controls:
  - per layout, theme and dialog: `tests/k475_unnamed_baseline.tsv`;
  - per built-in plugin editor: `tests/k475_unnamed_editors.tsv`, checked by `gridline --a11y-editors <file>`.

  A new control without a name fails them until it has one.

### Building the screen-reader bridge

The bridge is a small Rust library (`rust/a11y_bridge`) built on [AccessKit](https://accesskit.dev). It is linked into
the Gridline app only, never into a plugin: the build checks every target, and a test scans every plugin file for its
code (`tests/k475_a7_plugins.py`).

- `-DGRIDLINE_A11Y=AUTO` (the default) builds it on Linux and the BSDs when cargo 1.87 or newer is found; without
  cargo the configure output says so in one line and everything else on this page is still built. The Linux
  downloads (`.deb`, `.rpm`, AppImage, `.tar.gz`) have it; a package built from source has it only when its recipe
  brings cargo. On Windows and macOS
  AUTO leaves it off for now: `ON` builds it there (and requires it anywhere), `OFF` leaves Rust out.
- The Rust target follows the C++ toolchain: MSVC (with the static runtime, as Gridline) or MinGW on Windows, ARM64
  when cross-compiling for it, and every architecture of a macOS universal build (joined with `lipo`).
- The build runs `cargo build --release --locked` with `rust/a11y_bridge/Cargo.lock`, so the crates are the ones
  pinned there. Before it builds, `tools/a11y_licences.py --check` checks that every crate is under a licence the
  GPL-3.0 can take in (MIT, Apache-2.0, BSD, ISC, Zlib and the like), and that `third_party/accesskit-licences.tsv`
  lists them. After changing the lock, regenerate it with `tools/a11y_licences.py --write`.
- **Offline builds (Debian and other packagers).** `tools/a11y_vendor.sh <dir>` writes every crate as one tarball (about
  6 MB, with its SHA-256 and the lock it was made from). Unpack it and configure with
  `-DGRIDLINE_A11Y=ON -DGRIDLINE_A11Y_VENDOR=<dir>/vendor`: cargo then runs with `--offline` against that folder.
- **Flatpak.** The manifest is unchanged so far. A Flatpak build with the bridge adds the crates as sources made from
  the lock (`flatpak-cargo-generator.py rust/a11y_bridge/Cargo.lock -o cargo-sources.json`), the Rust SDK extension
  (`org.freedesktop.Sdk.Extension.rust-stable`), and `CARGO_HOME=/run/build/gridline/cargo` with `--offline`. The
  Flatpak sandbox already lets apps reach the accessibility bus.
- Screen-reader support adds about 2 MB to the Linux program and no library it needs at run time: it speaks D-Bus
  itself.
- `tests/k475_a7_atspi.py` reads the app with a real AT-SPI client in a private D-Bus session (needs `at-spi2-core`,
  `dbus` and `python3-gi` with Atspi).
- On Windows and macOS the adapter subclasses the main window (the splash window the program starts in), so the
  bridge starts before that window is first shown. `tools/ci/a11y-smoke-windows.ps1` (UI Automation) and
  `tools/ci/a11y-smoke-macos.swift` (the Accessibility API; the process needs the Accessibility permission) drive the
  app as Narrator or VoiceOver would. On Linux, `k475_a7_bridge_check_*` type-check the Windows and macOS adapters
  when those Rust targets are installed.

