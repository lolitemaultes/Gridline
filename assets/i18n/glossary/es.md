# Gridline glossary: Spanish (es)

Conventions for `assets/i18n/es.po`.

- **Variant and form of address:** neutral European Spanish (es-ES vocabulary: *ordenador*, *pulsar*, *archivo*, *ajustes*), addressing the user as **tú** (*Haz clic*, *Pulsa*, *Espera*, *tus cambios*). Never *usted*.
- **Style:** menu items, buttons and commands use the infinitive (*Guardar como...*, *Añadir canal*). Tooltips that describe a control use the 3rd person (*Restaura...*, *Abre...*). Direct instructions to the user use the tú imperative (*Selecciona primero...*). Uppercase section headings stay uppercase, with accents (*EXPORTACIÓN*).
- **Key names:** Gridline builds shortcut text in code with English key names (`Ctrl+`, `Shift+`, `Alt+`, `Cmd+`, `Space`, `Esc`, `Del`, `Enter`, F1–F12; `core/Keymap.cpp`). So translations keep these names exactly as the code prints them, for example *Reproducir / pausar (Space)*, *Esc cancela*. If key names are ever localised in code, the Spanish names are: Mayús (Shift), Supr (Del), Intro (Enter), Espacio (Space), Retroceso (Backspace), Insert (Ins), Inicio (Home), Fin (End), RePág/AvPág (PgUp/PgDn), Ctrl, Alt, Esc and Tab unchanged.
- **Kept in English:** brand and product names (Gridline, FL Studio, DAWproject, Plasma, Tideline, Trio Synth...), plus the established DAW anglicisms *Piano roll*, *Playlist*, *plugin*, *sampler*, *clip*, *stems*, *Warp*, *swing*, *groove*, *Tap*, *Tick*, *Pan*, *Solo*, *Pads*, *PPQ*, *BPM*, *MIDI*.
- **Abbreviations:** *min*, *s*, *ms*, *aprox.* Avoid any other ad-hoc abbreviations.

| English | Español | Notes |
|---|---|---|
| track (playlist / mixer) | pista | *Mixer track* = pista del mezclador. Avoid *canal* for tracks. |
| channel | canal | Channel rack entries (instruments). *Channel settings* = Ajustes del canal. |
| channel rack | rack de canales | Window and menu title. |
| mixer | mezclador | Avoid *mixer* and *consola*. |
| mixer strip | canal (del mezclador) | *Compact strips* = Canales compactos. |
| insert (mixer insert track) | pista de inserción | Only in the mixer sense. As a verb: *insertar*. |
| send | envío | As a noun. As a verb: *enviar*. |
| bus | bus | Plural *buses*. |
| master | maestro/maestra | *Master volume* = Volumen maestro, *Master chain* = Cadena maestra. |
| plugin | plugin | Plural *plugins*. Avoid *complemento*. |
| preset | preajuste | Includes *Swing presets* = Preajustes de swing. Never *ajuste*, which means setting. |
| settings | ajustes | Avoid *configuración* in short labels and *preferencias*. |
| sample (audio file) | muestra | *Sample rate* = Frecuencia de muestreo. *sampler* stays as is. |
| sample (unit of time, n samples) | muestras | Same word, from context: *%d muestras (%.1f ms)*. |
| note | nota | |
| velocity | velocidad | Standard MIDI term. |
| root note | nota raíz | Used for both the scale root and the sample root key. |
| pattern | patrón | In the FL sense: a reusable block of notes. |
| playlist | Playlist | The arrangement window. Not *lista de reproducción*, which means a media-player queue and is too long. |
| arrangement | arreglo | |
| clip | clip | Plural *clips*. |
| region | región | |
| piano roll | Piano roll | Name of the editor, kept as is. |
| step sequencer / step | secuenciador por pasos / paso | |
| automation | automatización | |
| envelope | envolvente | Feminine noun (*la envolvente*). |
| LFO | LFO | *LFO board* = Panel de LFO. |
| knob | mando | Changed from *perilla* (K-545 menu rows): *mando* is the es-ES word and most texts already had it. Avoid *botón* (button) and *pomo*. |
| tempo | tempo | *Tap tempo* (button *Tap*) for the tempo tapper. Avoid *marcador* there because it clashes with marker. |
| bar | compás | Musical measure. Never *barra*. |
| time signature / meter | tipo de compás / compás | *Add meter change* = Añadir cambio de compás. Labels use *Tipo de compás*. |
| beat | pulso | Avoids clashing with *tiempo* (time). Never *golpe* or *ritmo*. |
| tick | tick | |
| time | tiempo | |
| length (in time) | duración | Knobs and *Pattern length* = Duración del patrón. |
| project | proyecto | |
| song | canción | *Song mode* = Modo canción. |
| render | renderizar / renderizado | Audio bounce. Avoid *representar* and *procesar*. |
| export / import | exportar / importar | |
| undo / redo | deshacer / rehacer | *Undo history* = Historial de acciones. |
| slice (tool, verb) | trocear | Avoid *cortar*, which is *Cut* (clipboard). *Chop* = trocear as well. |
| cut / copy / paste | cortar / copiar / pegar | Clipboard. |
| trim | Trim | One msgid serves the input gain trim (mixer, recording inspector, Platter) and Tideline's sample trim: keep the neutral loanword, not *ganancia* or *recortar*, until the code gives the senses separate msgids. |
| trim (edit), crop | recortar | *Trim unused mixer tracks* = Quitar pistas del mezclador sin usar (removes them). |
| reverse (audio) | al revés | Avoids clashing with *Invert* = invertir (shape upside down, chord inversion). |
| warp | Warp | Name of the time-stretch mode. Not *deformar*. |
| slip (tool) | deslizar | |
| join / glue | unir | |
| split | dividir | |
| freeze | congelar | |
| consolidate | consolidar | |
| normalize | normalizar | |
| smooth (shape, adjective) | suave | *Smooth snapping* = Ajuste suave. |
| snap | ajuste | Grid snap. |
| mute / unmute | silenciar / activar el sonido | Avoid a bare *activar* for unmute. |
| solo / unsolo | solo / quitar solo | |
| arm (record) | armar | Arm for recording. Common DAW jargon in Spanish. |
| record / recording | grabar / grabación | |
| count-in | cuenta previa | |
| loop | bucle | *Loop starter* = Iniciador de bucles. *Loop marker* = marcador de bucle. |
| cycle | ciclo | |
| marker | marcador | |
| playhead | cursor de reproducción | A bare *cursor* is acceptable only where playback is obvious. |
| pointer (mouse) | puntero | Avoid *cursor*, which is used for the playhead. |
| pan | Pan | Knob label (short). *Panning* = paneo. |
| pitch | tono | |
| volume | volumen | |
| on / off (toggle values) | Sí / No | Short for toggle fields and *Off* choices in lists. Avoid *Activado/Desactivado* (too wide). |
| offline (processing) | sin tiempo real | Never *sin conexión* (network sense). |
| strings (instrument role) | cuerdas | Never *cadenas* (text strings). |
| freeze / hibernate | congelar / hibernar | |
| typing keyboard | teclado del ordenador | The computer keyboard used as a piano. |
| shortcut | atajo | *Keyboard shortcuts* = Atajos de teclado. |
| layout (window) | diseño | *Window layout* = Diseño de ventanas. |
| theme | tema | Theme style names: Clásico, Grafito, Línea fina, Lumen, Pizarra. |
| tooltip / hint | sugerencia | *Tooltip delay* = Retardo de sugerencias. |
| browser | navegador | Changed from *explorador* (K-545 menu rows). |
| window | ventana | *Floating / Always docked* = Flotantes / Siempre acopladas (agree with *ventanas*). |
| file / folder | archivo / carpeta | Never *fichero*. |
| template | plantilla | |
| backup | copia de seguridad / copia | The short *copia* is used when the context is clear. |
| autosave | autoguardado | |
| welcome screen | pantalla de bienvenida | |
| Cancel / Apply / OK / Accept | Cancelar / Aplicar / Aceptar / Aceptar | |
| Keep / Revert | Mantener / Revertir | Confirmation dialogs (*¿Mantener este tema?*). |
| Delete / Remove | Eliminar / Quitar | *Clear* = Borrar. *Clean up* = Limpiar. |
| Reset | Restablecer | |
| Close / Quit | Cerrar / Salir | |
| Open / Save / Save as... | Abrir / Guardar / Guardar como... | |
| Zoom in / out | Acercar / Alejar | *Zoom* stays as is. |
| right-click | clic derecho | |
| click | hacer clic | *Haz clic*. |

## Words with two senses (K-545b)

The code gives each sense its own entry (`C_("context", "text")`, msgctxt in the catalogue): translate each for its sense.

| English | Sense (msgctxt) | es |
|---|---|---|
| Tick | tracker time | Tick |
| Tick | checkbox | Marcar |
| Notes | musical notes | Notas |
| Notes | text notes | Notas |
| Join | join regions | Unir |
| Join | collab session | Unirse |
| Back | go back | Atrás |
| Back | depth | Fondo |
| Time | time format | Tiempo |
| Time | clock time | Hora |
| Time | duration | Tiempo |
| Step | grid step | Paso |
| Step | step shape | Escalón |
| Root note | scale root | Tónica |
| Root note | sample root key | Nota raíz |
| Smooth | curve shape | Suave |
| Smooth | smoothing | Suavizar |
| Start | begin | Iniciar |
| Start | start position | Inicio |
| Trim | input gain | Trim |
| Trim | sample trim | Trim |
| Invert | chord inversion | Inversión |
| Invert | flip | Invertir |
| Cut | clipboard | Cortar |
| Cut | cutoff | Corte |
| Cut | choke group | Cut |
| Cut | render tail | Cortar |
| Cut | slice | Corte |

**On / Off = Sí / No** (coordinator, 12-17): kept short so they fit the 48-60 px toggle fields; re-check the wording and fit against K-542's shared On|Off pair when it lands.

- **Cut (K-545c):** five senses. The choke-group field keeps "Cut" next to its untranslated "Cut By".

- **Gap fill (K-545d):** Tideline, Terrace, Kerf and Patch Player strings found untranslated in the sweep shots. Bend and Glide stay as in English (ja in katakana); "Repeats" is abbreviated where the step-lane buttons are narrow.
