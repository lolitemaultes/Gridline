# MIDI devices

Gridline plays and records from MIDI keyboards and controllers, follows an external MIDI clock or
time code, and sends clock and notes to MIDI outputs. Devices are set up in **Settings > MIDI**.

| System  | MIDI service                          |
|---------|---------------------------------------|
| macOS   | CoreMIDI                              |
| Linux   | ALSA (and JACK when it is installed)  |
| Windows | Windows Multimedia                    |
| BSDs    | sndio                                 |

## Input devices

Every input that is found is listed with an **On** switch, a controller type (a template picked by
the device's name, a script, or none), a port number that links can filter on, and **Notes**
(whether the device plays notes or only drives controls). **Rescan devices** looks for devices
plugged in since Gridline started; new devices are switched on with the next free port number.

## Linking a control to your controller

Right-click any knob, fader or button (in the mixer, the channel rack, plugin windows, built-in
plugin editors and hosted plugin parameters) and choose **Link to controller...**. The dialog opens
listening: it says **Move a control on your controller**.

- Move one knob, fader or button. The dialog shows the device, the MIDI channel, the kind of control
  and its number, and a meter that follows the control as you move it.
- Moved the wrong one? Move another: the last control you moved on purpose is the one that links.
- Then choose the range, invert, curve, takeover (**Jump**, **Pick up** or **Scale**) and, for an
  endless encoder, its relative mode, and press **Apply** (one undo step). **Cancel** links nothing;
  **Remove link** deletes a link the control already has. From then on, moving the controller moves
  the control at once.

What the dialog does not take, so it never links the wrong thing:

- MIDI clock, active sensing and SysEx;
- a control that only sends the same value over and over, or a fader that jitters by one step;
- messages that were already on their way when the dialog opened, and a pitch wheel at rest;
- the keys and pads, unless you tick **Notes and pads too** (on by default for buttons and
  transport actions), so a hand on the keyboard does not take over.

While the dialog listens, the controller's knobs and faders move nothing else. An NRPN or RPN knob
(CC 99 and 98, or 101 and 100, then data entry) links as one NRPN or RPN control, and a fader that
sends 14 bits (a CC from 0 to 31 followed by its partner 32 higher) links as one 14-bit control.
An endless encoder links once you turn it a little both ways.

### Curve and invert

The dialog's **Curve** shows how the controller's travel maps onto the control, as a small picture
with the controller's last position as a dot that moves while you turn it. Click it to pick a curve:

- the ready-made ones (linear, fast or slow rise, a switch, a centre dead zone, ...) and a formula;
- **Steps**, with your own count from 2 to 32, so the control takes only that many even values
  (to match hardware with fixed settings);
- **Exponential** and **S curve**, with a bend you set with a slider or by dragging the picture up
  and down;
- **Drawn**, a curve you draw with points, as on the Modulation board (line, smooth or step between them).

The same curve picture and choices are on every macro target and every target in the Modulation board's
inspector. Each target has its own curve, saved with the project, and a change is one undo step.
Projects from earlier versions open and play as before.

**Invert** turns the control the other way round. It works on every kind of control: faders and
knobs, endless encoders (relative modes) and buttons that step a value up. Changing a link starts
its pick up or scale takeover afresh.

### Tempo, swing, master pitch and accents

The tempo, the song's swing, the master pitch and the swing's accents can be linked like any
other control. Linked to a controller plugin, a macro or the Modulation board, they move while the song
plays, and their readouts follow in every layout.

A link is tied to the input port it came from (**Input port** in the dialog; choose **Any device**
to take it from every input). A knob, fader or button that a control surface such as an FLkey's DAW
port owns can be linked too: the dialog says so, and once linked that control moves what you linked
it to instead of what the surface's page gives it. The surface's other controls carry on as before.

## Control surfaces: Mackie Control and HUI

Surfaces that speak the Mackie Control protocol (and the many that copy it in their "MC" or "MCU" mode) or HUI drive the mixer and transport. In **Settings > MIDI**, set the surface's input to one of the **Control surfaces** controller types, and enable its output of the same name: Gridline sends the fader positions, LEDs, rings, names, timecode and meters back to it.

| Controller type | What it is |
| --- | --- |
| Mackie Control (main unit) | eight strips, transport, jog wheel, displays |
| Mackie Control extender 1, 2, 3 | eight more strips each, to the right of the main unit (needs the main unit) |
| Mackie Control, one strip | one fader that follows the selected mixer insert |
| HUI | eight strips and transport over the HUI protocol |

- **Faders** set each insert's volume and follow it when it changes in Gridline (a fader you are holding is left alone).
- **Encoders** pan; push one to centre it. The LED ring shows the pan.
- **Rec, Solo, Mute, Select** per strip. Select also selects the insert in the mixer.
- **Bank** buttons move the strips by eight inserts, **Channel** buttons by one.
- **Play, Stop, Record, Rewind and Fast forward** (a bar back or on), **Cycle** (song / pattern mode), **Click** (metronome), **Undo** and the **jog wheel** (moves the play position a beat per step). The main unit's master fader sets the master volume.
- The **scribble strips** show each insert's name and the **timecode display** shows bars, beats and ticks.

Each move is one undo step, and in a shared session it reaches the other people like a mouse edit.

Keyboards whose transport buttons send Mackie notes can use the **Mackie Control transport** controller template instead, which only maps the transport buttons.

## Pad controllers

Some controllers have a mode made for music software: Gridline switches them into it, lights their pads and
buttons from the project and gives them pages of their own. They are found by their port name and also listed
under **Control surfaces** in the controller type list. Gridline gives them back their standalone mode when it
quits or the device is unplugged, and sets them up again when they are plugged back in. Each connected one has
its own options under the input list.

| Controller | Guide |
| --- | --- |
| Novation Launchpad Pro [MK3] | [docs/controllers/launchpad-pro-mk3.md](controllers/launchpad-pro-mk3.md) |

## Novation FLkey keyboards

Every Novation FLkey (FLkey Mini, 37, 49, 61 and FLkey 2 Mini 25, 37, 49, 61) is found by its DAW port's name and works as a full controller: step pads for the selected channel, knobs and faders on plugins and the mixer, transport and edit buttons, and the screen showing what moves. See [Novation FLkey keyboards](controllers/novation-flkey.md).

## DJ controllers and Platter

A DJ controller such as the Pioneer DDJ-200 is mapped in Platter's own window (**Controller...**),
not in the controller links above. For a jog wheel bound to a control change, Platter's mapping
list shows how the wheel sends its turns: **Centred** (on 64), **Two's** (two's complement) or
**Sign bit**. Click it to pick the next one when a wheel turns the wrong way or in jumps after
learning. See [Scratching and nudging on Platter](plugins/platter-scratching.md#a-controllers-jog-wheel).

## Pedals

**Settings > MIDI > Pedals** sets what the pedals of a keyboard do:

- **Sustain holds notes (CC 64)** is on by default. While the sustain pedal is down, Gridline holds
  the notes you let go of until you lift the pedal, and also sends the pedal to the instrument.
  Gridline's own instruments have no pedal of their own, so this is what makes them sustain.
- Turn it off for instruments that model their own pedal, such as piano plugins. Notes then end
  when you lift the keys, the pedal still reaches the instrument, and the instrument decides how
  long the notes ring.
- **Sostenuto (CC 66)** holds only the notes that are down when you press it.
- **Soft (CC 67)** plays notes softer while it is down, by **Soft velocity**.

These settings belong to this computer, like the other MIDI settings, and are not saved in projects.

### Recording the pedal

When you record notes, the sustain pedal is recorded with them, as the channel's **Sustain pedal**
automation, and each note keeps the length you held its key. On playback the instrument gets the
pedal where you pressed and lifted it, and with **Sustain holds notes** on, Gridline holds the notes
just as it did while you played. With the switch off, the notes end where you lifted the keys and
the instrument hears the pedal. **Sustain pedal** can also be drawn, automated and linked like any
other control of a channel. Stopping playback lifts it.

## MIDI Out to other channels

A MIDI Out channel sends to the MIDI output device and also to every channel in the project that
listens on its **Port**: its notes, its controller knobs and their automation (CC, RPN, NRPN,
pressure and note knobs), program and bank changes, the pitch bend range, and the pitch bend,
pressure, controllers and pedals you play into it from a keyboard.

To make a channel listen, open its channel settings, choose the **Misc** tab (a sampler: the Audio
clip window's **Layer and MIDI** module) and set **MIDI input**
to the same port number. Every instrument and controller channel has this setting, including
Envelope Mod and Keyboard Mod, so a MIDI Out channel's notes can trigger an envelope too. It starts
at **None**, and projects made before it open with every channel set to None.

- What a MIDI Out channel sends reaches its listeners in the same audio block, on the same sample,
  so a plugin plays the notes exactly in time. Knob automation arrives in the block where the
  automation moves the knob.
- Plugins with a MIDI output (arpeggiators, chord tools) use the same port numbers: set the
  plugin's output port in its window's settings page.
  What such a plugin sends can also be written into a pattern as notes: see
  [An installed plugin's MIDI output](channel-rack.md#an-installed-plugins-midi-output).
- Instruments with a sequencer of their own send what it plays the same way: **Acid Bass** and
  **Step Bass** send the notes of their sequence, and **Plasma** what its **MIDI Out** setting picks
  (**Clip Player**, **Arpeggiator**, or **Synth** for both).
  Set the port under **MIDI** on the **Misc** tab of the channel settings (**Out**). Without a port
  the sequence plays only on its own channel.
- Note effects (the arpeggiator, the note sequencer, chords) on a MIDI Out channel send the notes
  they make, so an arpeggiator can play an external synth or every channel listening on the port.
- A channel never hears its own MIDI. If ports would send MIDI round in a circle, through one
  channel or several, the link that closes the circle is left out and the listening channel's
  **MIDI input** says so.
- A frozen channel keeps the notes a MIDI Out channel sent it in its render.

## MIDI controllers to a channel's instrument

A channel can send MIDI controllers, such as **Modulation (CC 1)** and **Expression (CC 11)**, straight to
its own instrument. Many sample libraries take their dynamics from them.

- In the piano roll, open the lane menu under the notes, choose **MIDI controllers** and pick one. More are
  under **Other**, where **CC number** takes any other number (Enter or **Add**). It opens as an automation
  lane of the pattern, drawn and edited like any other
  ([Automation](automation.md#the-automation-lane-in-the-piano-roll)).
- A controller is sent when its value changes, and again when playback starts, jumps or loops, or when the
  plugin loads again. It always comes before the notes at the same place. Without a lane, an automation clip or a link that moves it,
  nothing is sent.
- In a song, the value stays where the last lane left it until the next one begins, as with all pattern
  automation. While playback is stopped, and in a pattern without the lane in pattern mode, the controller
  rests: modulation at 0, expression at full. What still sounds when playback stops keeps its value until it
  has ended or you press a key. On a MIDI Out channel, whose sound Gridline does not hear, it rests at once. A controller that came with a MIDI file rests at its first value.
- A lane on a layer channel reaches the channels it plays. A channel's own lane for the same controller
  comes first.
- The lanes stay when you change the channel's instrument. On a MIDI Out channel they go out on its port.
- **Remove lane from rack** also takes the controller out of the channel, once no other pattern, clip or
  link uses it.
- The sustain pedal (CC 64) is the channel's **Sustain pedal**. Bank select, data entry, RPN / NRPN,
  channel mode messages and CC 33 to 63 (the fine halves of 14-bit controllers) are not offered.
- Where the notes' colours put them on several MIDI channels, a plugin gets the controllers on each of those.
- A VST3 plugin gets the controllers it assigns to its parameters. Other formats get the MIDI message.
- **MIDI files:** tick **Modulation and expression (CC 1, CC 11) as pattern automation** in the MIDI
  import window. MIDI export writes every controller lane, and the automation clips of controllers in the playlist. CC 7 and CC 10 are the channel's own volume and
  pan there when those have lanes.

## Hardware Insert

The **Hardware Insert** effect (in a mixer insert's effect slots) puts outboard gear in the mix: a compressor, a pedal, a tape machine.

- **Send** is the extra output pair of the audio device the track goes out of (the pairs after the main outputs). With the ASIO driver they are its extra outputs. With JACK / PipeWire on Linux, the extra output pairs are the ports Out 3 and up (**Settings > Audio > Extra output pairs**). With the system audio (macOS, and Linux with PulseAudio, PipeWire or ALSA) choose **Settings > Audio > Output channels** 4, 6 or 8: channels 3-4 are pair 1, 5-6 pair 2, 7-8 pair 3. For the return, set **Input channels** to 4 or 8 under Input and recording. **Return** is the input pair it comes back on; **Return mono** takes one input for both sides.
- **Send level**, **Return level** and **Mix** (dry against what comes back).
- **PING** sends a single click out of the send and counts the samples until it comes back on the return. That **round trip** is written into the insert (one undo step) and reported as its latency, so plugin delay compensation holds the rest of the mix back by the same amount and the gear stays in time. **Offset** trims it by hand. Ping again after changing the buffer size or the device.
- **External instruments:** set **Send** to **None** and the insert is an audio return. Put it on the mixer track of a [MIDI Out](#midi-out-to-other-channels) channel that plays a hardware synth, with the synth's audio on the return inputs, and set the round trip by hand (the synth's delay from note to sound). The synth then plays in time with the rest.

Without the outputs or inputs it names, and when exporting (outboard gear cannot run faster than real time), the insert passes the sound on unchanged. In a shared session the send, the return and the round trip belong to each person's own studio and are not shared.

## When MIDI devices are unavailable

Gridline asks the system's MIDI service for its devices in the background, so a service that is
slow, stuck or broken never holds up startup or the interface. If the service does not answer
within a few seconds, or refuses with an error, Gridline carries on without MIDI devices:

- audio, opening and saving projects, playback, recording audio, plugins and the typing keyboard
  (the computer keyboard as a piano) all work as usual;
- **Settings > MIDI** shows that MIDI devices are unavailable, the reason the service gave (or that
  it is not responding), and when Gridline will try again;
- Gridline tries again on its own, waiting a little longer each time (5, 15, 30 seconds, then
  every minute), and **Retry now** asks again straight away;
- as soon as the service answers, your devices open with their saved settings, without a restart.

A stuck MIDI service is usually cleared by restarting the computer. Gridline keeps checking in the
meantime, so you can go on working.

Developers can simulate both cases with the environment variable `GRIDLINE_TEST_MIDI`: `fail`
makes the service refuse, `hang` makes it never answer. The real MIDI service is not asked in
either case.

Hidden and scripted runs (`--hidden`, `--dev-input`, `--screenshot`: tests and tools) open no
MIDI devices at all, inputs or outputs, so a connected keyboard never reaches a test; tests send
MIDI through the dev commands (`tracker midi on|off <pitch>`). Setting `GRIDLINE_TEST_MIDI`
(`1` for the real devices) asks the system MIDI service again in such a run.
