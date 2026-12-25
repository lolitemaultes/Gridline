# Plugin safety

Installed plugins run their own code. When one of them closes Gridline, Gridline finds out which one
it was and keeps it from doing it again, without changing your projects.

## Which plugin it was

Each crash or freeze report now says which plugin Gridline was calling and what it was doing, for
example `plugin: clap:com.example.synth (Example Synth) during process`. When a plugin's own
background thread crashes, the report names the plugin whose file the crash was in
(`plugin module: ...`). A crash in Gridline's own code names no plugin.

## Its own process from the next start

On macOS and Linux, when a report shows that one plugin closed Gridline, the next start moves that
plugin to **its own process** (the same as **Run in sandbox** in its window). If it crashes there
again, it goes silent instead of closing Gridline, and you can reload it. It keeps its own window
and sounds the same. A notice says what happened:

- **OK** keeps it in its own process.
- **Keep it inside Gridline** puts it back. If it closes Gridline again, Gridline asks first.

Gridline asks first instead of moving it when:

- the plugin froze Gridline rather than closing it;
- the crash was in a file several plugins share, or an older report only names the file;
- the plugin edits audio clips (ARA), which it cannot do in its own process;
- on Windows and the BSDs, where a plugin in its own process cannot show its own window yet;
- you chose to keep it inside Gridline before.

A report older than two weeks (for example one from before this version) is only added to the
plugin's history: it moves nothing and asks nothing.

The question offers **Run it in its own process**, **Leave it as it is** and **Don't load it for
now**. A plugin that is not loaded keeps its place and settings in every project.

**Plugin Manager** shows why a plugin runs in its own process, with **Run inside Gridline**, and
**Turn it back on** for one you turned off. It also says how often a plugin closed Gridline in the
last 90 days. These choices are per computer and are never shared with collaborators.

## Keeping time in its own process

A plugin in its own process plays with the same real-time priority as Gridline's own audio threads.
While you play, it has a little less than one block to answer (80% of the block's length). If it is
late, only that plugin is silent for that block: the rest of the mix keeps playing. Exporting waits
for every block, however long a plugin takes, so an export sounds exactly the same whether a plugin
runs inside Gridline or in its own process. The plugin report counts the blocks a plugin was too late
for.

An instrument in its own process gets each block at the start, before Gridline works on the rest of
the mix, so it computes while everything else does. Several such instruments then take about as long
as the slowest of them, not all of them added up. (An effect cannot start before the effects ahead of
it are done, so it waits its turn.) While Gridline waits for a plugin in its own process it is not
working, and it uses its other threads for the rest of the mix in that time.

## When it crashes again

A plugin that crashes in its own process goes silent, and Gridline keeps running. Its window says so,
with **Reload plugin**. From its third crash in one session, the window also offers **Turn it off for
now**. Gridline never turns a plugin off by itself. A plugin that is turned off keeps its place and
settings in every project, and **Plugin Manager** turns it back on.

When a plugin that was moved to its own process after a crash has been updated since, Gridline asks
once whether to try the new version inside Gridline again. If you don't answer, nothing changes.
Trying it inside gives it a clean slate: if it closes Gridline again, it moves back to its own
process at the next start. Gridline's own plugins never move, and neither does anything while
Gridline runs inside another program.

## The plugin report

**View > Performance** has a **Plugins** tab: every plugin of the project, where it is (channel, or
mixer track and slot), its format, whether it runs inside Gridline, in its own process or through
the 32-bit bridge, its CPU (average and peak, as a share of one core) and the delay it adds (in
samples and milliseconds), with its crash history. Click a column to sort, click a row to show the
plugin. **Copy as text** and **Save as JSON...** make a copy to share. The total delay to the output
is under the table. In the Tracker the tab shows the plugin, CPU, peak and delay.

An installed plugin that set up its main output as one channel (some instruments do when they load as
a mono AU or VST3 part) says **Mono output: both sides play the same** in the health column, and its
JSON row has `"outputChannels": 1`. Gridline plays that channel on both sides, so its sound has no
width, and rendering it to audio makes a stereo file with identical sides; the render's notice names
the instruments that play in mono. Pick the plugin's stereo version or output to get stereo back.

From the command line, `gridline plugin-report <project> [--seconds S] [--json out.json]` plays the
first seconds of the project offline on one thread and prints the same table. Assistants connected
over MCP can ask for it with `plugin_report`.

## Safe mode

Safe mode starts Gridline with third-party plugins off, so a plugin cannot keep Gridline from
starting. Start it by:

- holding **Shift** while Gridline starts;
- **Help > Restart in safe mode...**;
- **Restart in safe mode** in the crash window;
- `gridline-app --safe-mode`.

When Gridline closed twice within a minute of starting, the next start offers safe mode.

In safe mode, Gridline's own plugins work as usual. Installed plugins are not loaded: their slots
keep their settings, and saving the project keeps them exactly as they were. There is no plugin
scan, no project opens by itself, and controller scripts and the MCP and OSC connections are off. A
strip at the bottom of the window says so, with **Plugin Manager** (to turn single plugins off) and
**Restart normally**.

## Keeping installed plugins light on the processor

Installed plugins do most of the work in a big project, so a few settings make the most difference:

- **Buffer size** (**Settings > Audio**): a larger buffer means fewer, longer turns for every plugin and
  less overhead per second. Use 256 or 512 samples while mixing; go small only while you record or play
  live.
- **Processing threads** (**Settings > Audio**): **Auto** uses half the computer's hardware threads, at
  most 8. Never choose more threads than the computer has cores: extra threads only take turns away from
  each other. Threads with nothing to do sleep until work comes.
- **Plugins in their own process**: a plugin there is safe from taking Gridline down, but every block it
  plays is handed over between two processes, which costs a little each time. Keep only the plugins that
  need it there; the button in the plugin window's **Processing** tab moves a plugin back inside.
- **Resting**: with **Options > Rest silent instruments** on (the default), an instrument with no notes to
  play and nothing coming out stops using the processor until a note comes. While the song plays, an
  effect that reports its tail, and whose input and output have stayed silent for that tail plus 4
  seconds, rests too, and any
  note, parameter change or jump of the song position wakes it. A plugin that makes sound on its own,
  such as a drum machine following the song or a pad that keeps evolving without notes, should have
  **Keep processing in silence** switched on in its window's **Processing** tab, so it never rests. For
  a whole channel, its menu has **Keep running when silent**.
- **Plugin windows**: an open plugin interface draws itself and costs processor time even when you are
  not looking at it. Close the ones you are not using. While you work in a plugin's interface, Gridline's
  own window redraws more slowly and the plugin keeps its own pace. A plugin window you minimise is told
  it cannot be seen (CLAP plugins are asked to hide their interface), and Gridline then gives it only a
  few turns a second until you bring it back. (A plugin running in its own process keeps
  its own pace when its window is minimised; close the window to save its drawing.) Gridline's own list of a plugin's parameters asks the plugin
  for a value's text only when the value changes (and once a second), not for every row on every frame.

**View > Performance** has a **Plugins** tab that shows which plugin costs the most (see
[The plugin report](#the-plugin-report)).
