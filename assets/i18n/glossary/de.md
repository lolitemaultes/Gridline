# Gridline German glossary (de)

The terms `assets/i18n/de.po` and `assets/i18n/help/de.po` follow. Reviewed for K-545.

## Conventions

- **Address and instructions:** short instructions use the infinitive ("Zum Kopieren klicken", "Zuerst einen Kanal
  auswählen"). Descriptive sentences may address the reader as **Sie** ("wenn Sie die Maustaste loslassen", "Ihr Name").
  Never write *du*. Full sentences in messages and empty panels may ask with the Sie imperative ("Prüfen Sie die
  Internetverbindung ..."); buttons, menu rows and short hints never do.
- **Status and progress labels:** use the passive with *wird/werden* ("Wird kopiert", "Wird vorbereitet", "Audio wird
  gerendert"). Do not use first person ("Kopiere").
- **Key names:** the app prints shortcut text in code (`keys::format`, `core/KeyCaps.cpp`) with English key names
  (Ctrl, Shift, Alt, Space, Enter, Esc, Del, PgUp, ...), and no catalogue entry translates them. Translations use
  the same names so that text matches the shortcut editor, the menus and `{key}`: "Ctrl-Klick", "mit gehaltener
  **Shift**-Taste", "Enter drücken", "(Space)". The only German key word is "Leertaste", and only in running prose
  next to the printed name ("Die Leertaste (Space) ..."). Do not write Strg, Entf, Umschalt(taste) or
  Eingabetaste: the app never shows those words.
- **Compounds with English loanwords or abbreviations** take a hyphen: Song-Position, Song-Modus, Pattern-Modus,
  Pattern-Länge, Mixer-Spur, Plugin-Fenster, Kanal-Rack, MIDI-Datei, KI-Assistent, Track-Nachweis. Established
  German compounds are written closed: Audiodatei, Audioeinstellungen, Projektskripte, Oberflächenanimationen.
- **Brand and product names** stay as they are: Gridline, FL Studio, DAWproject, Trio Synth, Plasma, Tideline. The
  theme style names (Classic, Graphite, Hairline, Slate) are descriptive words, so they are translated (Klassisch,
  Graphit, Haarlinie, Schiefer). Lumen stays.
- **Numbers in prose** use the German decimal comma ("0,1"). Numbers the app prints keep the form the app prints.
- **Quotes:** German quotation marks „…“ (UTF-8), for example for a window name: Fenster „Leistung“.
- **Length:** a button, tab, column header or knob label should be at most about 1.4 times the English length. If a
  German word is too long, use the short form that German DAWs use (Pan, Velocity, Trim).

## DAW vocabulary

| English | Deutsch | Notes |
|---|---|---|
| track (playlist/arrangement) | Spur (die), Spuren | Playlist rows and Tracks layout. Avoid *Track* in this sense. |
| track (a released song, Track Receipt) | Track (der) | Only in "Track-Nachweis" (the licence receipt for a finished song). Do not use *Spur* here. |
| channel (channel rack) | Kanal (der), Kanäle | |
| channel rack | Kanal-Rack | |
| mixer | Mixer | Avoid *Mischpult*. |
| mixer track / insert (FL sense) | Mixer-Spur | "Insert" as a noun for a mixer track is also *Mixer-Spur*. The verb "insert" is *einfügen*. |
| send | Send | Mixer send. Avoid *Senden*. |
| bus | Bus | |
| strip (mixer) | Kanalzug | "Compact strips" = Kompakte Kanalzüge. |
| master | Master | Master-Lautstärke, Master-Kette. |
| fader | Fader | Volume fader = Lautstärke-Fader. *Regler* means knob. |
| knob | Drehregler (help), Regler (short) | "More controls" = Weitere Regler. |
| lamp / LED | Leuchte, LED | Avoid *Lämpchen*. |
| level meter | Pegelanzeige | Meter = Anzeige. |
| pattern | Pattern (das), Patterns | FL sense. Not *Muster*, which reads as a design or textile pattern. Help keyword lines keep "Muster" as an extra search word. |
| playlist | Playlist | |
| arrangement | Arrangement | |
| clip | Clip (der), Clips | Audioclip, MIDI-Clip, Playlist-Clip. |
| region | Region (die), Regionen | |
| piano roll | Pianorolle | Pianorollen-Auswahl. Avoid *Piano Roll*. |
| step sequencer / step | Step-Sequencer / Schritt | 16 Schritte pro Takt. |
| plugin | Plugin (das), Plugins | Plugin-Fenster, Plugin-Datenbank. |
| preset | Preset (das), Presets | "Swing presets" = Swing-Presets. Not *Vorlage*, which means template. |
| template | Vorlage | Standardvorlage. |
| sample | Sample (das), Samples | |
| sampler | Sampler | |
| slice (noun, sample slice) | Slice (das) | |
| Slice (tool) | Schneiden | Tool label: the tool cuts clips and notes. |
| Slip (tool) | Verschieben | Moves the content inside a clip. |
| note | Note (die), Noten | Musical notes. See "Notes" in the open items. |
| velocity | Velocity (die) | Short enough for knob and column labels. Used in prose too, for consistency. Avoid *Anschlagstärke* (too long). |
| pan | Pan | Knob label. Avoid *Panorama* (too long). |
| pitch | Tonhöhe | Master pitch = Master-Tonhöhe. |
| trim (gain) | Trim | Input or gain trim. Not *Zuschneiden*. |
| crop (clip) | zuschneiden | Crop clip = Clip zuschneiden. |
| automation | Automation (die) | Not *Automatisierung*. |
| envelope | Hüllkurve | |
| LFO | LFO | |
| tempo | Tempo | Tap tempo = Tempo tippen. Song tempo = Song-Tempo. |
| BPM | BPM | "Schläge pro Minute" in prose. |
| bar | Takt (der), Takte | Musical measure. |
| beat | Schlag (der), Schläge | |
| time signature / meter | Taktart | Add meter change = Taktartwechsel hinzufügen. |
| tick | Tick | |
| count-in | Vorzähler | |
| metronome | Metronom | |
| project | Projekt | |
| song | Song (der) | Song-Modus, Song-Position, Demo-Song. |
| pattern mode / song mode / live mode | Pattern-Modus / Song-Modus / Live-Modus | |
| render | rendern | Render to file = In Datei rendern. |
| export / import | exportieren / importieren | Export (noun) = Export. |
| freeze | einfrieren | Frozen audio = eingefrorenes Audio. |
| hibernate | Ruhezustand | Plugin sleep state. |
| undo / redo | Rückgängig / Wiederholen | One undo step = ein Rückgängig-Schritt. Undo history = Verlauf. |
| mute / unmute | Stumm (label), stummschalten / Stummschaltung aufheben | Avoid *entstummen*. |
| solo / unsolo | Solo / Solo aufheben | |
| arm (for recording) | scharfschalten | Armed = scharfgeschaltet. |
| record / recording | aufnehmen / Aufnahme | |
| punch | Punch | Open item: settled only for the help pilot. |
| take | Take (der), Takes | |
| loop | Loop (der) | Loop-Marker, Loop-Starter. Looping (verb) = in Schleife spielen. |
| cycle | Cycle-Bereich | |
| marker | Marker | |
| playhead / song position | Abspielposition / Song-Position | |
| snap | Raster | Smooth snapping = Sanftes Einrasten. |
| warp | warpen | Warp marker = Warp-Marker. |
| quantize | quantisieren | |
| transpose | transponieren | |
| reverse (audio) | umkehren | |
| invert | invertieren | Exception: "Invert selection" = Auswahl umkehren (standard UI wording). |
| smooth (curve/shape) | weich | Adjective. *Glätten* only for an action. |
| root note / scale | Grundton / Tonleiter | |
| chord / progression | Akkord / Akkordfolge | |
| velocity, pan, release (note properties) | Velocity, Pan, Release | |
| typing keyboard | Computertastatur | Typing keyboard to piano = Computertastatur als Klaviatur. |
| controller | Controller | MIDI and game controllers. |
| latency / delay compensation | Latenz / Latenzausgleich | |
| sample rate / buffer size | Abtastrate / Puffergröße | |
| strings (instrument group) | Streicher | Not *Zeichenketten*. |

## Interface words

| English | Deutsch | Notes |
|---|---|---|
| Settings | Einstellungen | |
| Cancel | Abbrechen | |
| Apply | Anwenden | |
| Accept | Übernehmen | |
| OK | OK | |
| Keep / Revert | Behalten / Zurücksetzen | Confirmation dialogs (theme, language, audio). |
| Reset / Reset all | Zurücksetzen / Alle zurücksetzen | |
| Close / Dismiss | Schließen | |
| Delete / Remove | Löschen / Entfernen | |
| Clear | Leeren | |
| Select / selected / choose | auswählen / ausgewählt / wählen | Use "ausgewählt" for "selected". Avoid *gewählt* in that sense. |
| file / folder | Datei / Ordner | |
| browser | Browser | |
| window / floating / docked | Fenster / schwebend / angedockt | |
| tooltip | Tooltip (der) | Avoid *Hinweis* (which translates "hint") and *QuickInfo*. |
| hint | Hinweis | |
| status bar / status line | Statusleiste / Statuszeile | |
| pointer | Mauszeiger | |
| button | Schaltfläche | *Taste* means a keyboard key. Window button = Fensterschaltfläche. |
| switch / toggle | Schalter / umschalten | |
| list box / dropdown | Listenfeld / Dropdown | |
| keyboard shortcut / shortcut | Tastenkürzel | Avoid *Tastaturkürzel* and a bare *Kürzel*. Default map = Standardbelegung. |
| key (keyboard) | Taste | |
| theme | Design | |
| layout | Layout | Window layout = Fensterlayout. |
| interface | Oberfläche | |
| welcome screen / Home | Startbildschirm / Start | |
| recent projects | zuletzt verwendete Projekte | Open recent = Zuletzt geöffnet. |
| backup | Sicherung | |
| autosave | automatisches Speichern | Section header AUTOM. SPEICHERN. |
| zipped | gezippt / komprimiert | |
| log | Protokoll | |
| script | Skript | Projektskripte, Skript-Konsole, Skript-Editor. |
| collaborator | Mitwirkende(r) | Avoid *Mitarbeiter* (employee). |
| AI assistant | KI-Assistent | |
| Preparing / Copying / Saving | Wird vorbereitet / Wird kopiert / Wird gespeichert | |

## Key names (as the app prints them)

| Key | In German text | Avoid |
|---|---|---|
| Ctrl | Ctrl, Ctrl-Klick, Ctrl-Taste | Strg |
| Shift | Shift, Shift-Klick, **Shift**-Taste | Umschalt, Umschalttaste |
| Alt | Alt, **Alt**-Taste | |
| Cmd | Cmd | Befehlstaste |
| Space | Space; in prose "Leertaste (Space)" | Leertaste on its own inside a shortcut label |
| Enter | Enter | Eingabetaste |
| Esc | Esc | |
| Del / Ins | Del / Ins | Entf / Einfg |
| F1 to F12, PgUp, PgDn, Home, End | unchanged | |

## Open items

- "Notes": one msgid serves musical notes (recording options, references, scribe) and the Notes panel tab in the
  layout strip (`LayoutShellUi.cpp`). It stays "Noten", which is wrong for the panel ("Notizen"). The code would need a
  context or a separate msgid.
- "Tick": one msgid serves a tracker timing tick and the checklist action "Tick / Untick" in `NoteEdit.cpp`
  (German: "Abhaken"). It stays "Tick".
- "Punch" and "Take" are kept as loanwords. A German DAW manual sometimes writes "Punch-In/Out" in full.

## Words with two senses (K-545b)

The code gives each sense its own entry (`C_("context", "text")`, msgctxt in the catalogue): translate each for its sense.

| English | Sense (msgctxt) | de |
|---|---|---|
| Tick | tracker time | Tick |
| Tick | checkbox | Abhaken |
| Notes | musical notes | Noten |
| Notes | text notes | Notizen |
| Join | join regions | Verbinden |
| Join | collab session | Beitreten |
| Back | go back | Zurück |
| Back | depth | Hinten |
| Time | time format | Zeit |
| Time | clock time | Uhrzeit |
| Time | duration | Zeit |
| Step | grid step | Schritt |
| Step | step shape | Stufe |
| Root note | scale root | Grundton |
| Root note | sample root key | Grundton |
| Smooth | curve shape | Weich |
| Smooth | smoothing | Glätten |
| Start | begin | Start |
| Start | start position | Start |
| Trim | input gain | Trim |
| Trim | sample trim | Trim |
| Invert | chord inversion | Umkehrung |
| Invert | flip | Umkehren |
| Cut | clipboard | Ausschneiden |
| Cut | cutoff | Cutoff |
| Cut | choke group | Cut |
| Cut | render tail | Abschneiden |
| Cut | slice | Schnitt |

- **Cut (K-545c):** five senses. The choke-group field keeps "Cut" next to its untranslated "Cut By".

- **Invert (flip) (K-545c):** "Umkehren" (shorter than "Invertieren" for the narrow mode buttons).

- **Gap fill (K-545d):** Tideline, Terrace, Kerf and Patch Player strings found untranslated in the sweep shots. Bend and Glide stay as in English (ja in katakana); "Repeats" is abbreviated where the step-lane buttons are narrow.
