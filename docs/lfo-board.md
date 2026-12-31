# Moving any knob with an LFO

The **Modulation** board (Alt+F9; called the LFO board before 0.8.0) holds the song's LFOs, its **Chaos** and **Random** sources (see
[Chaos and Random](#chaos-and-random)) and its **Envelopes** (see [Envelope](#envelope)): up to 32 of them together, each able to move any number of
knobs anywhere in the project. A built-in or installed plugin's parameter, a channel or mixer control, an
effect's mix, a macro (which then moves everything it drives) and even another LFO's own settings can
all be moved.

Open it with **Alt+F9** or **View > Modulation** in every layout:

- **Studio**: a tab beside the Mixer. In the narrow mixer column it shows a compact list; **Pop out**
  opens the full board in a window of its own, and **Dock** puts it back beside the mixer.
- **Tracker**: the **Mod** page, after Mix. As with the other page keys, Alt+F9 shows the page (pressed
  again it stays); **Exit** or Esc closes the board and goes back to the pattern.

## The cards and the inspector

Each source is a calm card: its colour, on lamp, number and name (double-click to rename), its wave
as it plays, a one-line summary (shape, rate and restart) and how many targets it moves. The round
**handle** and the **...** menu show when you point at a card or select it. Click a card to select it:
the **inspector** beside the cards shows everything about it:

- The wave, large, with a dot at the current position (for the drawn shape: the shape editor, see
  [Drawing a shape](#drawing-a-shape)).
- Eight shapes: sine, triangle, saw up, saw down, square, random hold, random glide and **Draw**.
  **Edit this shape** turns the shape shown into points you can change.
- **Hz** or **Tempo**, the rate (note values with dotted and triplet ones, or 0.01 to 40 Hz), and
  when it restarts: **Free** (runs freely), **Play** (locked to the song: the same place in the song is
  always the same place in the wave) or **Note** (restarts on every note of a channel).
- Knobs for **Rate**, **Phase**, **Depth**, **Offset** and **Smooth**, in the source's colour. These
  are ordinary knobs: they can be automated, linked to a macro or moved by another source.
- **Targets**: a row for each knob the source moves, with its owner, the control and the amount as a
  bar. Click a row for its settings; **+ Add target** lists every control in the project, with a
  search, to pick from.
- **Presets**: load a preset into the source, or save it as one (see [LFO presets](#lfo-presets)).

Where the board is short, the inspector lays out in two columns: the picture
and the shapes on the left, the rate, knobs and targets on the right. Where it is narrow, the cards
fill the width without an inspector; select a card and use **Edit in a window**.

**+ New LFO** adds a sine at 1/4, locked to the song; the arrow beside it adds **Chaos**, **Random**
or a **New LFO from a preset**. With no sources yet the board shows the same three choices. The
toolbar filters the cards (**All**, **Moving now**, **No targets**), finds a source or a target by
name, sorts them and switches between **Cards** and **Compact** (one row each; the list scrolls a row
at a time).

## The Links list

**Sources | Links** on the board's toolbar (in the **...** menu when the board is narrow) switches
between the cards and one list of every control something moves: LFOs, envelopes, chaos, random,
macros, controller plugins and MIDI links alike. The controls are grouped by where they live (a
channel, a mixer track, the song), one row each:

- a small ring with the reach of its links, and the control's name;
- a button for each link: the source's colour, its name and how far it moves the control.

Click a link to choose it (a board source's card is selected too); **Delete** removes the chosen link,
in one undo step. Right-click a row for the knob's own menu: **Show the knob**, and **Modulate** with
every source, followed by a **Remove** item for each of the row's links. The filter shows **All**,
**This channel** (the selected channel's controls) or **Installed plugins** (only their controls), and
the count in the board's header follows it.

Point at a row (or one of its links) and its control lights up wherever it is on screen, with an
orange outline and every link's arc; the link you point at is drawn on top. When nobody can see the control (another
window is over it, it is scrolled away, or its window is closed), the row says **Not in view** and offers **Show the
knob**, which brings it into view (on a row full of links, the hint says so and **Show the knob** is in the row's
right-click menu: the links never move while you point at them).

When a row has more links than fit, it ends in a **+N** button: click it for a list of the hidden
links, where a click chooses one (then **Delete** removes it). The sort and view controls only work in
the Sources view; in the Links list they are dimmed.

## Linking a knob

Three ways, each one undo step:

- Drag an LFO's **handle** onto any knob. Every knob that can take it shows a ring while you drag, and
  the tooltip says what the drop will do ("Drop: LFO 1 moves Resonance").
- Right-click any knob and choose **Modulate > LFO**: pick an LFO, **New LFO**, or a new LFO from a
  preset. (**Modulate > Chaos** and **Modulate > Random** do the same for the other sources.)
- **+ Add target** on a card: a search over every control, the ones you touched lately, or **Pick on
  screen** (the next knob you click anywhere becomes the target; Esc cancels).

**An installed plugin's own window** (VST3, CLAP and the others, with their own interface): drop the
handle on the plugin's window (its bar, its interface or its title bar), then move the control in the
plugin. The bar says "Move a control in the plugin to link LFO 1"; the next control of that plugin you
move gets the link (one undo step, "Touch-link LFO 1"). Esc, 20 seconds, or going back to Gridline's
window cancels it. Macros and controller outputs can be dropped there the same way.

On installed plugins a new link smooths its movement over 5 ms, so a fast LFO does not step. A CLAP
plugin whose control takes modulation is moved without changing its own setting: its interface keeps
showing your value and the movement goes on top (the plugin's **Processing** page, **Board sources
modulate parameters**, on by default). Other plugins have the value itself moved; switching the source
off or removing the link puts your value back.

A new target swings **around the knob** by 25 percent: the knob stays where you set it and the LFO
moves it up and down from there. Its settings:

- **Moves**: **Around the knob** (by the **Amount**, minus 100 to plus 100 percent) or **Between two
  values** (the LFO sweeps from one value to another and the knob's own setting is ignored).
- **Direction**: both ways, up only or down only.
- **Invert**, the **Curve** the movement follows, and **Smoothing**. The curve shows as a small
  picture with the source's position as a moving dot; click it to pick one: the fixed curves,
  **Steps** with your own count from 2 to 32, **Exponential** and **S curve** with a bend (a slider, or
  drag the picture), or **Drawn**, drawn with the same points as a drawn LFO shape (Line, Smooth and
  Step). Each target has its own curve, and macro and controller links have the same choice.
- **Show the knob** opens the window with the control, **Disable** stops this LFO moving it (the link
  stays), **Remove target** removes the link.

Hold **Alt** and drag a knob an LFO moves to change the amount without opening anything. A knob an LFO
moves shows its swing as an arc and its live value as a dot; **Show on knobs** on the board's
toolbar turns these marks off.

## Choosing a control on screen

**Pick on screen**, on the board, waits for the control the source should move: every control that can
take it shows a ring, and a click on one links it. The keys do the same, in every layout:

| Key | What it does |
|---|---|
| Tab, Shift+Tab | the next or previous control, in reading order, the window in front first; a pane that scrolls follows, down and sideways |
| Enter | links the marked control, in one undo step |
| Esc | cancels; nothing is linked |

The status bar names the source and the marked control (the board's toolbar does where a layout has no
status bar). A screen reader hears each one, and how the pick ended: linked, already linked or cancelled. A text field you are typing in keeps its own Tab,
Enter and Esc while the pick waits.

## The Modulate menu

Every knob's right-click menu has one **Modulate** submenu with every source that can move it, always
in this order:

| Row | What it holds |
|---|---|
| **LFO**, **Chaos**, **Random** | the board's sources of that kind (a check on each one moving the knob; click to link it or unlink it), then **New LFO**, **New chaos** or **New random** (a new source moving the knob, one undo step) and, for LFOs, **New LFO from a preset** |
| **Macro** | the channel's or mixer track's macros (and a layer's), **New macro**, **Unlink from macro** |
| **Controller plugin** | the outputs of the project's controller plugins (greyed out when there are none) |
| *source* **settings** | one row per source moving the knob now, with its amount: the same settings as its chip on the board |
| **Remove all modulation** | removes every source's link to the knob in one undo step |
| **Open the Modulation board** | Alt+F9 |

A submenu with a source moving the knob has a dot after its name. Rows that have nothing for the
control are left out (a song setting such as the tempo takes no modulation; a macro knob is not
linked to its own set). The same menu is on plugin parameter lists, an installed plugin's parameters
and **Tools > Last moved control**; the MIDI link rows stay at the end of the knob menu, after it.

## Chaos and Random

Two more kinds of source sit on the board beside the LFOs. They move knobs exactly as an LFO does:
the same handle to drag, the same targets with their amount, direction, invert, curve and
smoothing, the same marks on a moved knob, Alt-drag, undo and saving. Add one with **+ Chaos** or
**+ Random** on the toolbar (in the **...** menu when the board is narrow), the dashed new card, or
a knob's **Modulate > Chaos** or **Modulate > Random**. They are numbered by kind: Chaos 1,
Random 1.

**Chaos** is a smooth movement that never repeats. Its card shows the walk round where it is now.

- **Rate**: in Hz or note values (**Hz** / **Tempo**): about one bend of the line per cycle.
- **Character**: calm (one slow bend at a time) to wild (faster layers on top and sudden turns).
- **Depth**, **Smooth** and **Offset**, as on an LFO.
- **Free**, **Play** (locked to the song), **Note** (starts again on every note of a channel) or
  **Bar** (starts again at every bar, so each bar moves the same way).
- **+-** or **+**: both ways round the knob, or up only.
- The **seed**: drag it or double-click to type one; **New seed** in the card's menu.

How it works: at every whole cycle of the rate the seed gives a repeatable random value, and a smooth
curve joins them (a smoothed random walk). The character adds up to three faster, weaker layers of
the same kind and lets a slow layer push the walk ahead and hold it back.

**Random** holds a random value until the next trigger. Its card shows the steps.

- The trigger: **Tempo** (a new value every note value of the rate, locked to the song), **Hz** (at a
  rate in times a second), **Note** (every note of a channel, or of every channel; the button under
  it picks) or **Roll** (only when you press **Roll**).
- **Depth**, **Glide** (slides from one value to the next instead of jumping) and **Offset**.
- **Even** or **Middle**: every value as likely as any other, or values near the middle more often.
- **Steps**: snap every value to 2 to 16 even steps across the range (the card draws them).
- **+-** or **+**, and the seed, as for Chaos.

Both are repeatable: the same seed from the same place in the song plays the same movement every
time, so an export comes out the same on every run and every computer. Nothing random is kept on one
computer only: in a shared session the sources, their seeds and every **Roll** reach everyone (a roll
is one undo step). A Chaos or Random source that moves no knob costs nothing while the song plays or
rests.

## Envelope

An **Envelope** rises when a note starts and falls when it ends: an attack, a decay to the sustain
level, a hold while the note is held, then a release. Add one with **+ Envelope** on the empty board,
**New envelope** in the arrow menu beside **+ New LFO**, or a knob's **Modulate > Envelope > New
envelope** (it then follows that knob's channel's notes). Its card draws the shape for one held note,
with the dot on the stage it is in now.

- **Attack**, **Decay**, **Sustain**, **Release** and **Depth** on the card. Each stage takes its time
  from wherever the envelope is, so a new note never jumps.
- **Notes**: the channel whose notes it follows, or every channel's notes.
- **Retrigger** starts the attack again on every note. **Legato** starts it only when no note was
  held, so notes played over each other carry on from where it is.
- **vel**: how much a soft note lowers the peak (0 % ignores velocity).
- Presets: **Envelope pluck**, **Envelope swell** and **Envelope gate**.

The release starts when the last held note of its channel (or of every channel) ends. A note the
sustain pedal holds still counts as held while Gridline holds the notes (the channel's **Sustain
pedal**, or a keyboard's pedal with **Sustain holds notes (CC 64)** on, the default): the release then
starts when the pedal comes up. With that setting off, the instrument hears the pedal itself and the
envelope's release starts at key-up. There is one envelope per source, shared by all notes, not one
per voice.

## LFOs, macros and other LFOs

An LFO can move a macro, and everything the macro drives moves with it in the same moment. An LFO can
also move another LFO's depth, rate or phase. Gridline refuses a link that would make a loop (an LFO
moving a macro that moves the same LFO's depth, for instance) and says which links would close it.

## Drawing a shape

Pick **Draw** in the shapes, or **Edit this shape** to start from the shape you have (a sine, a saw,
the random steps and so on become points that play the same). The inspector's large wave becomes
the editor:

- **Points**: click to add a point, drag a point to move it, drag the small diamond in the middle of a
  line to bend it, right-click a point to remove it.
- **Pencil**: draw the shape by hand. With a grid, every cell you cross becomes a step at the height
  you drew; without one, the line follows your hand.
- **Grid**: off, or 4, 8, 16, 32 or 64 steps across the cycle. Points snap to it.
- **Line**, **Smooth** and **Step** set the selected point: a straight line to the next point (bent by
  its curve), a smooth curve flat at both points, or a hold until the next point.
- **Flip** mirrors the shape left to right, **Invert** turns it upside down and **Clear** leaves a flat
  line at the middle to draw on.

Each stroke, point move or button is one undo step. The shape is saved with the project and, in a
shared session, reaches the others as one change when you let go of the mouse. A shape holds up to
128 points.

## LFO presets

A preset keeps a whole source: its shape (a drawn one too), rate, restart and knobs. It never keeps
the targets, so loading one into a source changes how it moves and leaves what it moves alone.

- **Load**: the card's **...** menu (**Load a preset**), the inspector's **Presets** button, or the
  Browser's **LFO presets** (double-click loads one into the selected LFO, or makes a new one when none
  is selected; right-click for **New LFO from it** and **Load into the selected LFO**).
- **New**: **New LFO from a preset** beside **+ New LFO**, in the board's **...** menu and in every
  knob's **Modulate > LFO** menu.
- **Save**: **Save as a preset...** in the card's menu or under **Presets**. A name with a `/` makes a
  folder. Your presets go to the `lfos` folder of your preset folder (see
  [the data folder](data-folder.md)) and show under **My presets** next to the factory ones.

The factory presets are Slow swell, Wobble 1/4, Dotted wobble, Triplet tremolo, Gate 1/8, Ramp up bar,
Random steps, Drift, and three drawn ones: Stutter gate, Sidechain pump and Bounce 1/2.

The Browser lists **LFO presets** with the other presets in Studio and the Tracker.

## More settings

The card's **...** menu renames, turns off, duplicates, colours and reorders a source (or a Chaos or
Random source, with its seed and, for Random, Roll, the spread and the steps), loads and saves presets
and has the settings that are not on the card: **Up only** (the knob is the bottom of the swing), the
pulse width of the square, the steps per cycle and new values of the random shapes, a **Fade in**
after each restart and the channel whose notes restart a **Note** LFO. **Edit in a window** shows the
selected source in a window of its own, the same as the inspector.

## Saving and sharing

LFOs, Chaos and Random sources are saved with the project. A project saved before the Modulation board opens
and plays exactly as it did. A version of Gridline that does not know a kind of source leaves that
source and its links out rather than playing it as something else. In a shared session every change to an LFO or a target is one undo step and reaches the others
at once.

## From an automation clip

The automation editor's **LFO tool** draws an LFO into a clip as points. **Make a live LFO instead**
makes a song LFO with the same shape and speed that sweeps the clip's parameter between the same two
values as it plays, and opens the board; the clip itself is left as it is.
