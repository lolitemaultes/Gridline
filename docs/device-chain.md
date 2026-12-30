# The Device chain and Braid

The **Device chain** shows the sound path of the selected channel in one place: its instrument, then
the effects of its mixer track. In Studio it shows the plugins themselves, side by side, so you can
play with a synth and its effects without opening a window for each. **Braid** is the Device chain's
graph view: the same chain drawn as a board of cards and cables, where you can split the sound into
parallel paths or bands, layer instruments and route modulation.

Open the Device chain with **View > Panels > Device chain** in every layout. In Clips it is the
**Devices** band under the main view (Shift+Tab switches between the clip band and the device band),
and in the Tracker it shows in the lower area.

## Studio's Device chain

The chain shows the selected channel's instrument followed by its mixer track's effects, each as its
own editor, scaled to the height of the panel. Make the panel taller for bigger editors; scroll
sideways with the scroll bar or Shift+wheel. An installed plugin shows a compact card: **Show its
window** opens its own interface, and controls you move in that window can be pinned to the card.

An instrument's inline card (built-in or hosted) has a **Plugin** / **Misc** page switch in its header
(also in the card's menu). **Plugin** shows the instrument's own editor, embedding a hosted plugin's
interface. **Misc** shows the channel's Misc page in the card instead: tuning, polyphony, cut groups,
expression, echo, layering, MIDI, macros and the channel's note processors, the same controls as the
channel window's Misc tab. While **Misc** is shown a hosted plugin's interface detaches (one editor
at a time); choosing **Plugin** embeds it again. The Misc page keeps its 600 px content width and
scrolls inside the card when the panel is shorter or the card narrower. Effects keep their own
editors and have no page switch.

Each device has a header:

- **The power light**: turns an effect on or off (on the instrument: mutes or unmutes the channel).
- **Fold** (the chevron, or a double-click on the header): folds the device to a slim strip.
- **Drag** the header to reorder an effect (hold **Alt** to copy it).
- **Presets**: previous, next and the preset list.
- **Mix**: an effect's wet and dry mix.
- **Show its window**: the device in a floating window of its own.
- **Remove this effect**, and the **...** device menu with **Copy**, **Cut**, **Paste effect after**,
  **Duplicate**, **Replace** and more.

At the end of the chain, **+ Add effect** adds an effect to the mixer track and **+ Junction** inserts
a Junction FX patch. A Junction in the chain has **Edit graph**, which opens it in Braid.

Folded devices, and devices scrolled out of view, cost no drawing time.

## Braid: the graph view

The **Row** | **Braid** switch at the top of the Device chain changes between the row of devices and the
board. The choice is your own for each layout and is not shared with collaborators. Braid works in all
four layouts, with the same board; in the Tracker an opened card shows its controls as the Tracker's
value bars, and the other layouts show knobs.

### The board

The board has two zones: the **CHANNEL** zone on the left (the notes, note effects and the
instrument) and the **MIXER TRACK** zone on the right of a dashed seam (its effects and the output).
Each device is a card; cables run from outputs to inputs, crossing the seam only at the mixer track's
input. At rest the board is calm: one quiet cable colour, with modulation and sidechain cables hidden
until you pick a card, or until **SHOW** **Modulation** or **Sidechain** turns them on.

- **Pick** a card to select it; its connections show in the right column.
- **Open** a card (double-click, or **Space**) to show the device's own controls on the board; the
  board makes room. **Space** or **Collapse** closes it again. An installed plugin keeps its interface
  in its own window (**Show its window**).
- **Drag** a card to move it on the grid. **Tidy** lays the board out left to right by signal order,
  **Fit** (or **F**) zooms to show the whole board.
- **Wire**: drag from a card's output port onto another card (low on its left edge for its sidechain
  input). A modulator dragged onto a card asks **Modulate which parameter?**.
- **+ Add**, or a double-click on the empty board, adds a device.

### What a card's menu does

Right-click a card for:

- **Open on the board** / **Close on the board**, **Show its window**.
- **Bypass** (**B**) and, inside a branch, **Mute** (**M**).
- **Split**: **Copy (a parallel path with a dry lane)**, **Bands: 2** or **Bands: 3**.
- **Add a layer...** on the instrument: another instrument plays the same notes.
- **Add a device after it...**, **Open its Junction**, **Remove** (**Del**).

Right-click a cable to **Insert a device here...** or **Remove this cable**, or drop a plugin from the
picker on a cable to insert it there.

Every edit is one undo step and reaches collaborators.

### The Front panel

The right column (show or hide it with **Panel**) holds the **Front panel**: up to 16 knobs from any
device in the chain, six shown at once (**More knobs** and **Earlier knobs** page through them). Right-click
any knob of a device and choose **Add to Front panel**. **+ Store** keeps the Front panel's values as a
snapshot; click a snapshot to recall them. Front panel knobs are ordinary parameters, so they can be
automated.

The right column also shows **This braid** (the number of devices, Junctions and the latency) and the
picked device's connections.

### Braid presets

**Save as Braid preset...** keeps the whole chain; **Load Braid preset** loads one onto this channel.
When the mixer track is shared with other channels, Gridline warns that loading changes their sound
too and offers to give this channel its own mixer track.

## How Braid maps to Junction

Braid is a view, not a new format. A straight run of effects stays ordinary mixer slots, exactly as
Row view shows them. Each branched part of the mixer track (parallel paths, bands, a modulator, a
feedback cable) becomes one [Junction FX](instruments.md#junction) in one slot, holding its devices
and cables; layered instruments, or effects before the seam, make the channel's instrument one
Junction. A branch made and then taken apart again leaves the slots as they were. So a project made with Braid opens and
plays in Row view, and a Junction made by hand can be edited in Braid.

Some devices cannot join a branch: an automated or routed device stays in the plain row (Braid says
why; remove its automation first).

## See also

- [Mixer](mixer.md)
- [Instruments: Junction](instruments.md#junction)
- [Plugin windows](plugin-window.md)
- [LFO board](lfo-board.md)
- [Workspaces](workspaces.md)
