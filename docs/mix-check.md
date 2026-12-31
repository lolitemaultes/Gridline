# Mix check

**View > Panels > Mix check** listens to the whole song in the background and lists the few things worth
checking: what it is, in which bars, its likely cause and what to try. It never changes the mix.

- **Measure** renders the song without playing it. You can keep working; **Cancel** stops it.
- **Main** says it in everyday words. **Advanced** gives the measurements.
- A click on a line, or on its colour over the song, shows it. **Open** goes to the track or the
  effect, **Go to bar** moves the playhead there.
- **Mark as intended** takes a finding off the list, also the next time you measure. It is saved
  with the project. A difference from one reference does not count as one from another.
- **Compare with a song...** takes a finished song you like (an audio file) and adds what differs from
  it. The file is only read, and it is not put in the project.
- The button at the right end opens the full view: the whole song over its bars and markers.
  Dragging the window wider does the same.

## What it looks for

| Finding | When it is listed |
|---|---|
| **Too loud: it may distort** (Over 0 dB on the Master) | The highest peak is over full scale. |
| **It may crackle as an MP3** (True peak over 0 dB) | The samples stay under full scale, but the curve between them goes over it. |
| **Not heard at all** | A track plays but leads nowhere: no send, no sidechain, no effect that sends its sound on. |
| **Heard twice** | A track goes to a group that other tracks are heard through, and also straight to the Master. |
| **Louder on the left / right** | One side is at least 3 dB louder over the whole song. |
| **Deep sound nobody hears** (Strong level below 20 Hz) | What is below 20 Hz is less than 10 dB under the whole mix. |
| **Heard only through the reverb** | Every way from a mixer track to the Master leads into a Reverb, Convolver or Cloister that lets no dry sound through. |
| **Hardly heard** | A track plays for at least four seconds, and for 90% of that time it lies at least 10 dB under what the other tracks put into its ranges. |
| **Fades on one speaker** (Track lost in mono) | A single track loses at least 6 dB when its two sides are added together, and is no more than 30 dB under the whole mix. |
| **Weaker on one speaker** (Lost in mono) | The song is at least 2.5 dB quieter when both sides are added together, or four bars in a row are at least 4 dB quieter. |
| **Bass fades on one speaker** (Low end out of the middle) | What is below 120 Hz loses at least 3 dB when both sides are added together. |
| **This part sounds dull** (Highs fade away) | Eight bars or more have at least 10 dB less above 5 kHz than the rest of the song, although they are about as loud. |
| **Suddenly quiet** (Sudden drop) | One to eight bars are at least 6 dB quieter than the two bars before, and then the music comes back. |
| **Pressed flat** (Hardly any peaks left) | The song is at least -12 LUFS loud and its highest peak is less than 6 dB over that. |
| **Bass turned up 3 times** (Low end boosted) | Three or more of Gridline's EQs and dynamics effects on one track each raise its low end by at least 2 dB. |
| **Two reverbs on one track** | A track has a Reverb, Convolver or Cloister of its own and is also sent to a shared one. |
| **Silence at the start** | At least three seconds under -60 dB before the first sound. |
| **Silence at the end** | At least three seconds under -60 dB after the last sound. |

With a song to compare with:

| Finding | When it is listed |
|---|---|
| **More / Less bass**, **Thicker / Thinner**, **Stronger / Weaker middle**, **Brighter / Darker than the reference** | With both songs equally loud, 40-150 Hz, 150-600 Hz, 600 Hz-4 kHz or 4-16 kHz differs by at least 6 dB. |
| **Louder / Quieter than the reference** | The loudness differs by at least 3 LU. |
| **More / Less contrast than the reference** | The loudness range (EBU Tech 3342) differs by at least 5 LU. Both songs last at least 30 seconds. |

A song that is meant to sound different will differ: pick one of the same kind.

Loudness is measured as in ITU-R BS.1770 (K-weighted), one value for each bar.

Every mixer track is measured along the way, with its effects, its fader and what its groups do to it.
So a finding about the sound names the tracks it mostly comes from: what leans to one side, what is
lost in mono, what stops at a sudden drop. Channels that play straight into the Master are named as the
Master. A track that also sends its sound on through an effect (Mixer Send, a bus, a band splitter) is
heard, but not judged on its own.

Frozen tracks and channels are heard as their renders, as in an export.

A finding is a hint, not a mistake: a pause before a chorus is often there on purpose. Mix check
cannot see inside installed plugins, so it does not know that one of them is a reverb or a widener.

Like an export, it loads installed plugins a second time while it measures: a project full of large
sample libraries needs free memory for that.
