# The Device chain and Braid

The **Device chain** shows the sound path of the selected channel in one place: its instrument, then
the effects of its mixer track. In Studio it shows the plugins themselves, side by side, so you can
play with a synth and its effects without opening a window for each. **Braid** is the Device chain's
graph view: the same chain drawn as a board of cards and cables, where you can split the sound into
parallel paths or bands, layer instruments and route modulation.

Open the Device chain with **View > Panels > Device chain** in every layout. In the Tracker it
shows in the lower area.

## Studio's Device chain

The chain shows the selected channel's instrument followed by its mixer track's effects, each on its
own card. With enough room a card shows the whole plugin, scaled to the height of the panel. With too
little room to read it, the card shows the plugin's **main knobs** and its picture instead. Scroll
sideways with the scroll bar or Shift+wheel. In a narrow window the cards are one below the other.

You can also choose for yourself: **Knobs** and **Plugin** in a card's header, or **Main knobs** and
**Whole plugin** in its menu. The **...** menu of the chain does it for every card: **Automatic, by free
space**, **Main knobs on every card** or **Whole plugins**. The same menu has **Fold all**, **Unfold all**
and **Plugins at 100 %**, which stops plugins from growing with the panel.

An installed plugin always shows its own interface, or a compact card: **Show its window** opens the
interface, and controls you move in that window can be pinned to the card.

Each device has a header:

- **Fold** (the arrow, or a double-click on the header): folds the device to a slim strip.
- **The power button**: turns an effect on or off (on the instrument: the channel).
- **Drag** the header, anywhere but on its buttons, to reorder an effect (hold **Alt** to copy it).
- **Presets**: previous, next and the preset list.
- **Knobs**, **Plugin**, **Envelope** and **Misc** (the instrument): the pages of the channel, as in its window. On a
  narrow card they are one button with a menu; the **...** menu has them too.
- **Slot mix**: how much of the effect is heard. Some plugins have a Mix knob of their own; this is the one
  of the slot.
- **Open its window**: the device in a floating window of its own.
- **Remove this effect**, and the **...** device menu with **Presets**, **Copy**, **Cut**, **Paste after**,
  **Duplicate**, **Replace** and more. A narrow card leaves out buttons that do not fit; the menu has them.
  In a narrow window all effect cards have the same buttons.

**Envelope** (for the instruments that have it) and **Misc** show in the card itself, at their normal size:
the card widens to the page, and goes back to its width when you return to **Plugin**. A page taller than
the panel scrolls.

A plugin in the chain is never smaller than 75 %. In a window too narrow for that, cards show the main knobs
only, and **Open its window** shows the whole plugin. In a panel too low for that, its card
scrolls up and down: use the bar at its right edge, or the mouse wheel over the card, away from its controls (over a knob the wheel turns the
knob).

**Add effect**, in the bar and at the end of the chain, adds an effect to the mixer track. Its list
opens under the button, with a search field at the top. **Junction (branches)** in that list, or **Add a Junction
(branches)** in the chain's **...** menu, adds a Junction FX patch. A Junction in the chain has **Edit
graph**, which opens it in Braid.

Folded devices, and devices scrolled out of view, cost no drawing time.

### Clicking a channel shows it here

**Settings > Interface > Show channel plugins in the Device chain** (off at first) makes a click on a
channel in the Channel rack, and adding an instrument, show the plugin in the chain instead of in a
window. The chain comes to the front, a folded instrument unfolds, and the channel window that was open
closes. **Show its window** in the device's header still opens the window.

The window opens as before when the chain is closed, folded or behind another tab, in Braid, in the
Tracker, and for an installed plugin whose interface cannot open inside Gridline.

## Braid: the graph view

The **Row** | **Braid** switch at the top of the Device chain changes between the row of devices and the
board. The choice is your own for each layout and is not shared with collaborators. Braid works in both
layouts, with the same board; in the Tracker an opened card shows its controls as the Tracker's
value bars, and the other layouts show knobs.

### The board

The board has two zones: the **CHANNEL** zone on the left (the notes, note effects and the
instrument) and the **MIXER TRACK** zone on the right of a dashed seam (its effects and the output).
Each device is a card; cables run from outputs to inputs, crossing the seam only at the mixer track's
input. At rest the board is calm: one quiet cable colour, with modulation and sidechain cables hidden
until you pick a card, or until **Modulation** or **Sidechain** in the bar turns them on.

A chain too long for the window continues on the next line, so its cards keep their size. In a narrow
window the lines are shorter. An opened card takes as much room as it needs, and the lines below move down.

- **Pick** a card to select it; its connections show in the right column.
- **Open** a card (double-click, or **Space**) to show the device's own controls on the board; the
  board makes room. **Space** or the arrow in its header closes it again. An installed plugin keeps its interface
  in its own window (**Show its window**).
- **Drag** a card to a free place to move it on the board. Drag an effect **onto another effect** of the
  mixer track to change the order of the sound: the board says where it goes, for example "Reverb goes
  first". It is one undo step, and automation, links and Front panel knobs stay with their effect. Alt and
  the arrow keys move the picked card the same way.
- **Arrange the cards** in the **...** menu lays the board out by signal order. **Fit** (or **F**) shows
  the whole board.
- **Wire**: drag from a card's output port onto another card (low on its left edge for its sidechain
  input). A modulator dragged onto a card asks **Modulate which parameter?**.
- **Add effect**, or a double-click on the empty board, adds a device.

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

The right column (show or hide it with **Front panel** in the bar) holds the **Front panel**: up to 16 knobs from any
device in the chain, six shown at once (**More knobs** and **Earlier knobs** page through them). Right-click
any knob of a device and choose **Add to Front panel**. **Store** keeps the Front panel's values as a
snapshot; click a snapshot to recall them. Front panel knobs are ordinary parameters, so they can be
automated.

The right column also lists the picked device's cables. The line at the bottom shows the delay of the
chain and the zoom, and names the other channels that play into the same mixer track.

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
- [Modulation board](lfo-board.md)
- [Workspaces](workspaces.md)
