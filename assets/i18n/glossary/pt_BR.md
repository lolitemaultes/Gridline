# Gridline glossary: Brazilian Portuguese (pt_BR)

Conventions for `assets/i18n/pt_BR.po`.

- **Form of address:** *você*. Buttons, menu items and checkboxes use the infinitive ("Salvar", "Abrir recente").
  Instructions and status messages use the *você* imperative ("Selecione primeiro...", "Pressione...", "Clique para...").
  Never use *tu*, and never use European Portuguese forms ("ficheiro", "ecrã", "registo", "utilizador", "guardar", "transferir" for download).
- **Loanwords:** Brazilian producers use English DAW terms. Keep *playlist*, *piano roll*, *mixer*, *plugin*, *pattern*, *loop*,
  *sampler*, *stems*, *groove*, *swing*, *warp*, *pads*, *tick*, *BPM*, *PPQ*, *MIDI*, *buffer*. Lowercase them mid-sentence
  ("Seleção do piano roll") and capitalise them only at the start of a label. *Pattern* and *loop* are masculine ("o pattern", "novos patterns").
- **Key names:** the code builds shortcut text from English key names (`src/core/Keymap.cpp`: Ctrl, Alt, Shift, Space, Esc, Del, Enter...),
  and Brazilian ABNT2 keyboards print the same names. Key names inside a msgstr stay English ("Esc cancela", "(Space)", "(F4)").
  Mouse buttons are translated: right-click → "botão direito".
- **Length:** for labels under ~16 characters (knobs, toggles, tabs, column headers), keep the translation within ~1.4x the English.

| English | pt_BR | Notes |
|---|---|---|
| track (playlist / mixer) | faixa | "Mixer track" → "faixa do mixer". Avoid "trilha" |
| channel | canal | channel rack rows. Mixer strip layouts also use "canais" ("Canais compactos") |
| channel rack | rack de canais | |
| pattern | pattern (m.) | Don't use "padrão": it means *default* across the UI ("Modelo padrão"), and "Modo padrão" reads as "default mode" |
| playlist | playlist | |
| arrangement | arranjo | |
| clip | clipe | |
| region | região | |
| mixer | mixer | |
| insert (mixer) | faixa do mixer / inserir | Mixer insert = "faixa do mixer". "Insert" as a verb = "inserir" |
| send (mixer) | envio | Avoid "enviar" in labels |
| bus | barramento | |
| master | master | "Volume master", "Cadeia master" |
| plugin | plugin | plural "plugins" |
| preset | predefinição | Adobe/Microsoft pt-BR convention. FL Studio's presets = "predefinições do FL Studio" |
| sample (audio file) | amostra | "Localizar amostras ausentes". Sample count/latency is also "amostras". sample rate = "taxa de amostragem" |
| sampler | sampler | |
| note | nota | |
| root note | nota raiz | Shared by scale menus and sampler root-key params, so don't use "tônica" |
| velocity | velocidade | |
| pitch | afinação | knob/envelope target. Avoid "tom" (= key) |
| pan / panning | pan / panorâmica | |
| piano roll | piano roll | |
| step sequencer | sequenciador de passos | |
| step | passo | sequencer step, grid step, LFO step shape. Never "etapa" |
| automation | automação | |
| envelope | envelope | |
| LFO | LFO | "Painel de LFO" |
| tempo | andamento | "Tap tempo" stays as is (common term on hardware) |
| BPM | BPM | |
| bar | compasso | |
| beat | tempo | Music-theory "tempo" (Apple pt: "Compassos e tempos"). Echo/delay "Time" knob is also "Tempo", and the context separates them |
| time signature / meter | fórmula de compasso / métrica | "Métrica" in compact phrases ("mudança de métrica") |
| count-in | contagem prévia | |
| metronome | metrônomo | Brazilian spelling (not "metrónomo") |
| playhead | cursor de reprodução | Keep apart from the mouse pointer |
| pointer (mouse) | ponteiro | |
| project | projeto | |
| song | música | "Modo música", "Música de demonstração" |
| template | modelo | |
| render | renderizar / renderização | |
| export / import | exportar / importar | |
| freeze | congelar | |
| undo / redo | desfazer / refazer | an undo step = "ação" ("Desfazer a última ação"). "Undo history" = "Histórico de ações" |
| slice | fatiar | tool name |
| chop | picotar | "Picotar e repetir..." (stutter = repetir) |
| split / join | dividir / unir | |
| trim (crop an edit) | aparar | not the "Trim" msgid itself: see Shared msgids below |
| reverse | reverso | Never "reverter" (= Revert) |
| invert | inverter | |
| normalize | normalizar | |
| snap | ajustar | Adobe pt-BR "Ajustar". "Smooth snapping" = "Ajuste suave" |
| knob | knob / botão giratório | |
| fader | fader | |
| mute / unmute | mudo / reativar o som | Toggle label "Mudo". Action phrases: "silenciar". Avoid "desmutar" |
| solo / unsolo | solo / desativar solo | |
| arm (record) | armar | "Armar para gravação" |
| loop | loop | |
| marker | marcador | Never use it for "tapper" |
| group / ungroup | agrupar / desagrupar | noun "grupo" |
| strings (instrument role) | cordas | not "textos" |
| zipped | compactado | |
| backup | backup | |
| Settings | Configurações | |
| Options | Opções | |
| Cancel | Cancelar | |
| Apply | Aplicar | |
| OK | OK | |
| Keep | Manter | "Manter este tema?" |
| Revert | Reverter | |
| Reset | Redefinir | |
| Restore | Restaurar | |
| Delete | Excluir | Avoid "apagar"/"eliminar" |
| Remove | Remover | |
| Clear | Limpar | |
| Save / Save as | Salvar / Salvar como | Never "guardar" (pt-PT) |
| Open recent | Abrir recente | |
| file / folder | arquivo / pasta | Never "ficheiro" |
| browser | navegador | |
| window | janela | |
| docked / floating | acoplada / flutuante | |
| layout | layout | |
| tooltip / hint | dica | |
| welcome screen | tela inicial | |
| clipboard | área de transferência | |
| right-click | botão direito | |
| double-click | clique duplo | |
| default | padrão | "Pastas padrão", "Modelo padrão" |
| View (menu) | Exibir | |
| Quit | Sair | |

## Shared msgids

| English | pt_BR | Notes |
|---|---|---|
| Trim | Trim | One msgid serves the input gain trim (mixer, recording inspector, Platter) and Tideline's sample trim: keep the loanword, not *aparar* (crop), until the code separates the senses. |

## Words with two senses (K-545b)

The code gives each sense its own entry (`C_("context", "text")`, msgctxt in the catalogue): translate each for its sense.

| English | Sense (msgctxt) | pt_BR |
|---|---|---|
| Tick | tracker time | Tick |
| Tick | checkbox | Marcar |
| Notes | musical notes | Notas |
| Notes | text notes | Anotações |
| Join | join regions | Unir |
| Join | collab session | Entrar |
| Back | go back | Voltar |
| Back | depth | Fundo |
| Time | time format | Tempo |
| Time | clock time | Hora |
| Time | duration | Tempo |
| Step | grid step | Passo |
| Step | step shape | Degrau |
| Root note | scale root | Tônica |
| Root note | sample root key | Nota raiz |
| Smooth | curve shape | Suave |
| Smooth | smoothing | Suavizar |
| Start | begin | Iniciar |
| Start | start position | Início |
| Trim | input gain | Trim |
| Trim | sample trim | Trim |
| Invert | chord inversion | Inversão |
| Invert | flip | Inverter |
| Cut | clipboard | Recortar |
| Cut | cutoff | Corte |
| Cut | choke group | Cut |
| Cut | render tail | Cortar |
| Cut | slice | Corte |

- **Cut (K-545c):** five senses. The choke-group field keeps "Cut" next to its untranslated "Cut By".

- **On / Off / Tempo (K-545c):** "On", "Off" and "Tempo" stay as in the English interface (common in Brazilian DAWs); "Ligado", "Desligado" and "Andamento" did not fit the switches and tempo fields.

- **Gap fill (K-545d):** Tideline, Terrace, Kerf and Patch Player strings found untranslated in the sweep shots. Bend and Glide stay as in English (ja in katakana); "Repeats" is abbreviated where the step-lane buttons are narrow.
