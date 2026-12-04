# Scratching and nudging on Platter

Platter (`gl.platter`) treats each deck's platter like a turntable: the record follows your hand
while you hold it, and the motor takes it back when you let go. The mouse on the editor's
platter and a controller's jog wheel work the same way.

## The mouse on the platter

- **The record (the black part).** Press on it and drag round: the record turns with your hand.
  Clockwise plays forward, anti-clockwise plays backwards, holding still stops it. Let go and the
  motor brings it back up to speed (over the deck's **Start time**, at least a few hundredths of
  a second, so it never jumps). A synced deck is never jumped back onto the beat: it eases back
  in phase by at most 1% of its speed. A stopped deck's record stops where you let go of it.
  Key lock and tempo sync start off, so a deck sounds like a plain turntable; with key lock on,
  the record is never time-stretched while your hand is on it or until the motor has settled. Let go
  of a record you are spinning fast (more than 2.5 times its speed) and it is thrown: it coasts
  and slows down by itself.
- **The rim (the dotted band round the edge).** Drag along it to nudge the speed for a moment:
  clockwise speeds the deck up, anti-clockwise slows it down, and the speed goes back to the
  tempo fader's once you stop. Use it to bring two decks into line by ear. On a stopped deck the
  rim turns the record a little, to find a spot. The rim lights while the pointer is on it.
- **The scroll wheel** over the platter nudges too, one small push per notch.
- **VINYL off.** Then the whole platter nudges, as a CD player's does, and never scratches.
- **The waveform.** Dragging a deck's waveform sideways scratches it as well.

## A controller's jog wheel

With a controller mapped (see **Controller...** in the Platter window), touching the top of the
jog wheel grabs the record (with VINYL on) and turning it scratches; its side nudges the speed.
The **Jog** knob on each deck sets how far the record turns for a turn of the wheel (1.0 on a new
deck: one turn of the wheel turns the record once, so riding a playing record at its own speed
plays it at its own speed; decks in projects saved before keep the setting they had), and **JOG
TICKS / TURN** in the mapping drawer how many steps the wheel sends per turn. A wheel sends its
turns as numbers centred on 64, in two's complement, or as a sign bit and a size; the mapping
list shows which one a wheel is bound with, and clicking it picks the next one if the wheel turns
the wrong way or in jumps. A wheel follows its controller's own filter, as its Mixxx mapping
sets it; **Hand feel** sets how closely the record follows the mouse: tighter follows quick
scratches more closely, looser plays slow drags smoother.

## The tempo fader, key lock and sync

Each deck's tempo fader works like the TEMPO slider of a DJ controller: up plays slower, down plays
faster (double-click to centre it). Above it you see the tempo change in percent and the BPM it gives.
The range button under it steps through 6 %, 10 %, 16 % and WIDE (100 %); new decks start at 10 %. A
DDJ-200's slider moves it the same way round. Projects saved before keep the range they had (4, 8, 16
or 50 %) and play at the same tempo until you pick a new range.

Key lock and tempo sync start off on a new deck, so playing, holding, pushing and scratching a record
sound like a turntable: the record is only ever sped up or slowed down, never time-stretched. Turn
**KEY LOCK** or **SYNC** on per deck, or pick the **Club Mix** setup, which turns both on. With key lock
on, the track keeps its key while the tempo changes; it is not used while your hand is on the record
or until the motor has settled, and it comes in and goes out without a click. With sync on, the tempo
fader is not used, and the deck starts on the beat at full speed. Saved projects keep the key lock
and sync they were saved with.

**CUE** can be tapped as fast as you like: every tap plays from the cue point, with sync on as well.

## Why it stays smooth

A computer never hands over the hand's moves evenly: the mouse is read once a screen frame, in
whole pixels, and the editor gets round to each frame at a slightly different moment; a
controller's moves can be bunched together by its USB connection. Platter times each mouse move
by the start of the frame that read it (not the moment the editor was drawn), so moves made at
an even pace arrive evenly spaced. A pixel crossed and crossed back by the rounding of the
pointer's place is ignored, so a hand that holds still holds the record still. The record is
never given a speed of its own for each mouse move: it is pulled toward the hand's place,
smoothed over a few frames (longer on a slow hand, whose moves are single pixels, and when the
frames come unevenly; shorter on a quick one, and at once where the hand turns round). So a drag
of a pixel every few frames plays a steady slow speed instead of stops and jumps, and a quick
scratch is still followed within a few frames. Grabbing a playing record does not brake it: it
keeps going for a moment, as if your hand moved with it, and follows your hand from its first
move.

Measured with the mouse at 30 to 240 frames a second, uneven frames, controllers that bunch
their moves and audio buffers of 64 to 1024 samples (`tests/packs/test_platter_jog.cpp`,
`tests/packs/test_platter_hand.cpp`): a held record stays put, the record never turns where the
hand did not, and every drag, from a tenth of normal speed up, plays a steady speed with no
stalls or jumps. Controllers that bunch their moves are still heard as some unevenness.

A controller's jog wheel scratches with code from [Mixxx](https://mixxx.org) 2.4.2
([source](https://github.com/mixxxdj/mixxx), GPL-2.0-or-later, Copyright (C) 2001-2024 Mixxx
Development Team), modified for Gridline: the touch, the wheel's filter, the release ramp and the
side of the wheel's nudge play as they do in Mixxx with the same controller mapping, including
Mixxx's lag of about 55 to 70 ms on a quick scratch and its reading of the wheel once per audio
buffer. The mouse's scratching (which reads the hand's moves at a steady interval and assumes a
late move rather than a stop) and the ramps back to the motor follow Mixxx's approach in
Gridline's own code. See `third_party/NOTICE.md` for the files and the licence.
