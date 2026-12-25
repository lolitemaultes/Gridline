#!/bin/sh
# Capture the README screenshots with gridline-app's off-screen renderer, then
# build docs/images with tools/make_readme_art.py.
#
#   tools/readme_shots.sh BUILD_DIR OUT_DIR [shot ...]
#
# BUILD_DIR holds gridline-app; OUT_DIR receives the raw captures (PNG) and the
# showcase project. With shot names, only those captures are retaken. The app
# runs with its own config and home folders inside OUT_DIR (no personal
# settings, no plugin scan, no preset libraries of other products), so the
# shots are the same on every machine.
set -e
G="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$(cd "$1" && pwd)"
OUT="$2"
shift 2
mkdir -p "$OUT/config/gridline"
OUT="$(cd "$OUT" && pwd)"
# The browser lists Gridline's demo song folder instead of the home folders.
printf '%s\n' "$G/assets/demo" > "$OUT/config/gridline/browser-folders.txt"
export GRIDLINE_CONFIG_HOME="$OUT/config"
export GRIDLINE_NO_PLUGIN_SCAN=1
export GRIDLINE_HIDE_PLUGINS=all
# Never the real audio device (the --play shots would sound) and no crash dialog on screen.
export SDL_AUDIODRIVER=dummy
export GRIDLINE_CRASH_TEST_SENTINEL="$OUT/crash-sentinel"
# The app's caches inside OUT, and no update check (the welcome screen checks for updates).
export GRIDLINE_CACHE_DIR="$OUT/cache"
export GRIDLINE_NO_UPDATE_CHECK=1
# Public pictures show what anyone sees: no reference install is read (Sample Keys sets, stand-in data).
mkdir -p "$OUT/no-reference"
export GRIDLINE_FL_DATA="$OUT/no-reference"
mkdir -p "$OUT/home"
export HOME="$OUT/home"
APP="$BUILD/gridline-app"
PY="${PYTHON:-python3}"
SONG="$OUT/showcase.gridline"
"$PY" "$G/tools/readme_showcase.py" "$SONG" "$G"
# The demo song (the layouts, Platter's second deck and the release shots).
DEMO="$OUT/demo.gridline"
[ -f "$DEMO" ] || "$BUILD/gridline" demo "$DEMO" >/dev/null
# Audio rendered from the songs: two bars of the showcase beat (Seltmann, the sample players),
# the showcase song and the demo song's drop (Platter's decks).
[ -f "$OUT/Beat.wav" ] || "$BUILD/gridline" render "$SONG" -o "$OUT/Beat.wav" --scope pattern:1 --loops 2 --tail cut >/dev/null 2>&1
[ -f "$OUT/Showcase.wav" ] || "$BUILD/gridline" render "$SONG" -o "$OUT/Showcase.wav" >/dev/null 2>&1
[ -f "$OUT/Gridline Drop.wav" ] || "$BUILD/gridline" render "$DEMO" -o "$OUT/Gridline Drop.wav" --scope range:65-96 >/dev/null 2>&1
# A sung phrase for Scribe's picture (the voice the Scribe tests sing; needs the test programs built).
[ -f "$OUT/Voice.wav" ] || { [ -x "$BUILD/gridline_test_scribe_link" ] && "$BUILD/gridline_test_scribe_link" --write-voice "$OUT/Voice.wav" 8 0 >/dev/null 2>&1; } || true

want() { [ -z "$ONLY" ] || case " $ONLY " in *" $1 "*) return 0 ;; *) return 1 ;; esac; }
ONLY="$*"

shot() {  # shot NAME "VAR=value ..." args...
  name=$1
  envs=$2
  shift 2
  want "$name" || return 0
  (cd "$G" && env $envs "$APP" --hidden "$@" --fixed-dt 16 --screenshot "$OUT/$name.ppm" >/dev/null 2>&1) || true
  sips -s format png "$OUT/$name.ppm" --out "$OUT/$name.png" >/dev/null 2>&1 ||
    "$PY" -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])" "$OUT/$name.ppm" "$OUT/$name.png"
  rm -f "$OUT/$name.ppm"
  echo "captured $name"
}

# shotw: like shot, but keeps the window rectangles the dev input "windows" prints
# (make_readme_art.py crops by them). $EXTRA holds more dev input lines ("frame command");
# $GROUP names a set of shots taken together (layouts, inst, release).
shotw() {  # shotw NAME "VAR=value ..." args...
  name=$1
  envs=$2
  shift 2
  want "$name" || { [ -n "${GROUP:-}" ] && want "$GROUP"; } || return 0
  { printf '%s windows\n' "${WINFRAME:-55}"; [ -n "${EXTRA:-}" ] && printf '%s\n' "$EXTRA"; } > "$OUT/$name.in.txt"
  (cd "$G" && env $envs "$APP" --hidden "$@" --fixed-dt 16 --dev-input "$OUT/$name.in.txt" --screenshot "$OUT/$name.ppm" >"$OUT/$name.win.txt" 2>/dev/null) || true
  sips -s format png "$OUT/$name.ppm" --out "$OUT/$name.png" >/dev/null 2>&1 ||
    "$PY" -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])" "$OUT/$name.ppm" "$OUT/$name.png"
  rm -f "$OUT/$name.ppm"
  echo "captured $name"
}

# Views: 1600x1000 window at UI scale 2 (3200x2000 captures). Patterns of the
# showcase: 0 Beat, 1 Fill, 2 Bassline, 3 Chords, 4 Lead, 5 Pad, 6 Arp;
# channels: 0-7 demo kit, 8 Lead, 9 Pad, 10 Arp, 11 Texture.
S="--size 1600x1000 --scale 2"
shot main "" "$SONG" --hide rack --play $S --frames 330
shot pr "" "$SONG" --hide rack --edit 4 8 $S --frames 400
shotw chords "" "$SONG" --hide rack --edit 5 9 --show chords $S --frames 400
shotw edison "GRIDLINE_EDISON_DEMO=1 GRIDLINE_EDISON_VIEW=spectral" "$SONG" --hide rack --plugin gl.edison $S --frames 400
# The automation clip editor with one shape saved (its Shapes list is not empty).
EXTRA="20 move 328 775
22 down 0
24 up 0
26 text Swell
30 move 445 775
32 down 0
34 up 0
40 move 1590 990"
shotw autoedit "" "$SONG" --hide rack --show autoedit $S --frames 90
EXTRA=
# Capture's options, opened by a right-click on its button: two made-up inputs, 16 eighths played at 92 BPM on the first.
if want capture; then
  mkdir -p "$OUT/capture/gridline"
  cp "$OUT/config/gridline/browser-folders.txt" "$OUT/capture/gridline/"
  printf '%s\n' '{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}' > "$OUT/capture/gridline/settings.json"
  printf '%s\n' '{"inputs": [{"name": "Keys", "enabled": 1, "port": 0, "controller": "", "notes": 1}, {"name": "Pads", "enabled": 1, "port": 0, "controller": "", "notes": 1}]}' > "$OUT/capture/gridline/midi.json"
  EXTRA='4 waitfor midi-settled 5
5 toasts clear
6 midifake in add "Keys"
6 midifake in add "Pads"
7 waitfor "midi-open:Keys|Pads" 10
10 midifake later 2304 "Pads" 0x90 67 90
10 midifake later 2424 "Pads" 0x80 67 0'
  i=0
  while [ $i -lt 16 ]; do
    on=$((1000 + i * 326))
    v=$((110 - i % 2 * 50))
    EXTRA="$EXTRA
10 midifake later $on \"Keys\" 0x90 60 $v
10 midifake later $((on + 120)) \"Keys\" 0x80 60 0"
    i=$((i + 1))
  done
  EXTRA="$EXTRA
14 waitfor never 7.5
18 sdlat capture
20 sdldown 1
21 sdlup 1
30 capture settle"
  WINFRAME=40
  shotw capture "GRIDLINE_CONFIG_HOME=$OUT/capture GRIDLINE_TEST_MIDI=fake" "$SONG" --hide rack --no-update-check --no-ui-sounds --size 1440x900 --scale 2 --frames 44
  unset WINFRAME
  EXTRA=
fi
if want picker && [ ! -d "$OUT/config/gridline/thumbs" ]; then  # editor previews for the picker
  (cd "$G" && "$APP" --hidden --make-thumbs --size 1440x900 --frames 100000 --screenshot "$OUT/thumbs.ppm" >/dev/null 2>&1) || true
  rm -f "$OUT/thumbs.ppm"
fi
printf '20 move 54 260\n21 down 0\n22 up 0\n23 move 1500 40\n' > "$OUT/picker-synth.txt"  # sidebar: Synth
shot picker "" "$SONG" --picker $S --frames 400 --dev-input "$OUT/picker-synth.txt"
# Plasma with a factory preset; a collaborative session with a simulated
# collaborator (the panel, their cursor over the playlist).
export GL_PLASMA_PRESET="Reese Growl"  # a name with a space: exported, not passed through shot's env list
shotw plasma "" "$SONG" --hide rack --plugin gl.plasma --size 1600x1100 --scale 2 --frames 90
# its Patch view (both sends in use, Filter 1 selected) and its Effects tab
shotw patch "GL_PLASMA_VIEW=patchsends" "$SONG" --hide rack --plugin gl.plasma --size 1600x1100 --scale 2 --frames 90
shotw plasmafx "GL_PLASMA_VIEW=effects" "$SONG" --hide rack --plugin gl.plasma --size 1600x1100 --scale 2 --frames 90
unset GL_PLASMA_PRESET
printf '200 move 640 203\n202 down 0\n204 move 700 203\n206 move 820 203\n208 move 880 203\n210 up 0\n212 move 1590 990\n' > "$OUT/collab-panel.txt"  # the panel to the right
shot collab "" "$SONG" --hide rack --show collab-demo-panel $S --frames 400 --dev-input "$OUT/collab-panel.txt"
# Plugin editors at UI scale 2: instruments (channel window) 1600x1100, effects 1440x900.
for t in matrixfm harmor wavetable; do
  shotw "ed_$t" "" "$SONG" --hide rack --plugin "gl.$t" --size 1600x1100 --scale 2 --frames 60
done
for t in eq hall amprack; do
  shotw "ed_$t" "" "$SONG" --hide rack --plugin "gl.$t" --preset 2 --size 1440x900 --scale 2 --frames 60
done

# (PLATTER_FRAMES: fewer frames where drawing is slow, or the records run to their end.)
# Platter with a track on each deck (the showcase song on A, the demo song's drop on B),
# both playing, hot cues set.
export GRIDLINE_PLATTER_DEMO="$OUT/Showcase.wav" GRIDLINE_PLATTER_DEMO_B="$OUT/Gridline Drop.wav"
shotw platter "GRIDLINE_PLATTER_PROFILE=none GRIDLINE_PLATTER_PLAY=AB GRIDLINE_PLATTER_HOTS=1" "$SONG" --hide rack --plugin gl.platter $S --frames ${PLATTER_FRAMES:-600}
unset GRIDLINE_PLATTER_DEMO GRIDLINE_PLATTER_DEMO_B

# The welcome screen with a few recent projects (Gridline's own songs and templates, the
# demo song a favourite) in a config folder of its own.
WEL="$OUT/welcome"
if want welcome; then
  rm -rf "$WEL" && mkdir -p "$WEL/config/gridline" "$WEL/Projects"
  "$BUILD/gridline" demo "$WEL/Projects/Gridline.gridline" >/dev/null
  cp "$SONG" "$WEL/Projects/Showcase.gridline"
  cp "$G/tests/fixtures/test_song.gridline.json" "$WEL/Projects/First steps.gridline"
  cp "$G/assets/templates/Basics/Beat starter.gridline" "$WEL/Projects/Beat starter.gridline"
  cp "$G/assets/templates/Mixing/Mixing desk.gridline" "$WEL/Projects/Mixing desk.gridline"
  now=$(date +%s)
  : > "$WEL/config/gridline/recent.txt"
  : > "$WEL/config/gridline/recent-times.tsv"
  age=600
  for p in Gridline Showcase "First steps" "Beat starter" "Mixing desk"; do
    printf '%s\n' "$WEL/Projects/$p.gridline" >> "$WEL/config/gridline/recent.txt"
    printf '%s\t%s\n' "$((now - age))" "$WEL/Projects/$p.gridline" >> "$WEL/config/gridline/recent-times.tsv"
    age=$((age * 9))
  done
  printf '%s\n' "$WEL/Projects/Gridline.gridline" > "$WEL/config/gridline/favourite-projects.txt"
fi
export GRIDLINE_CONFIG_HOME="$WEL/config"
shot welcome "" --show launcher --size 1280x800 --scale 2 --frames 240
export GRIDLINE_CONFIG_HOME="$OUT/config"
# The welcome screen's Collaborative view with simulated collaborators.
shot collabview "" --show launcher-collab-demo $S --frames 240

# The plugin manager over a plugin cache that holds only Gridline's own builds (the
# in-tree test plugins in VST3, CLAP, VST2 and LV2, Gridline as a plugin, the Gridline
# Suite), copied into the plug-in folders of the shots' own home folder (the system's own places).
if [ "$(uname)" = Darwin ]; then
  PLUG="$HOME/Library/Audio/Plug-Ins"; P3="$PLUG/VST3" PC="$PLUG/CLAP" P2="$PLUG/VST" PL="$PLUG/LV2"
else
  P3="$HOME/.vst3" PC="$HOME/.clap" P2="$HOME/.vst" PL="$HOME/.lv2"
fi
if want plugins; then
  rm -rf "$OUT/scan" "$P3" "$PC" "$P2" "$PL" && mkdir -p "$OUT/scan" "$P3" "$PC" "$P2" "$PL"
  for e in "CLAP test-clap/GridlineTest.clap" "VST3 test-vst3/GridlineTest.vst3" "VST test-vst2/GridlineTestVst2.vst" "VST test-vst2/GridlineTestVst2.so" \
           "LV2 test-lv2/GridlineTest.lv2" "CLAP plugins/Gridline.clap" "VST3 plugins/Gridline.vst3" \
           "CLAP plugins/Gridline Suite.clap" "VST3 plugins/Gridline Suite.vst3" \
           "CLAP plugins/Gridline Suite Mini.clap" "VST3 plugins/Gridline Suite Mini.vst3"; do
    case "$e" in VST3*) to=$P3 ;; CLAP*) to=$PC ;; LV2*) to=$PL ;; *) to=$P2 ;; esac
    if [ -e "$BUILD/${e#* }" ]; then cp -R "$BUILD/${e#* }" "$to/"; fi
  done
  n=0
  for d in "$P3"/* "$PC"/* "$P2"/* "$PL"/*; do
    [ -e "$d" ] || continue
    case "$d" in "$P3"/*) f=vst3 ;; "$PC"/*) f=clap ;; "$P2"/*) f=vst2 ;; "$PL"/*) f=lv2 ;; esac
    n=$((n + 1))
    "$BUILD/gridline" --scan-plugin "$f" "$d" --out "$OUT/scan/$n.json" >/dev/null 2>&1 || true
  done
  "$PY" "$G/tools/readme_scan_cache.py" "$OUT/scan" "$OUT/config/gridline/plugin-cache.json"
fi
# The window's right edge is pulled out first, so that every name fits.
EXTRA="20 move 1359 500
22 down 0
26 move 1450 500
30 move 1585 500
34 up 0
40 move 1590 990"
WINFRAME=80
shotw plugins "GRIDLINE_HIDE_PLUGINS= GRIDLINE_NO_SUITE_INSTALL=1" "$SONG" --hide rack --show plugins $S --frames 120
EXTRA=
unset WINFRAME
if want plugins; then rm -rf "$OUT/config/gridline/plugin-cache.json" "$P3" "$PC" "$P2" "$PL"; fi

# Seltmann with two bars of the showcase song's beat chopped, the sequence lane under the waveform.
export GRIDLINE_SELTMANN_DEMO="$OUT/Beat.wav"
shotw seltmann "" "$SONG" --hide rack --plugin gl.seltmann $S --frames 400
unset GRIDLINE_SELTMANN_DEMO

# The two layouts playing the demo song at bar 67, full window (docs/images/layouts/).
# The pointer rests on an empty spot.
GROUP=layouts
EXTRA="5 seekbeat 264 seek
40 move 1200 990"
for l in studio tracker; do
  shotw "layout_$l" "" "$DEMO" --layout "$l" --hide rack --play $S --frames 330
done
EXTRA=

GROUP=inst
# Every instrument page picture (docs/images/instruments/): the plugin's window with its header,
# cropped by the window's own rectangle. Sample players get two bars of the beat.
SAMPLED=" sampler slicer granular grainscan scratch splinescratch tracker multisampler waveprogram "
for t in plasma seltmann platter tideline chater edison scribe terrace synth analog twinva sawswarm dcosynth warmsynth \
         pocketsynth hexsynth acid stepbass wavetable gms matrixfm fm fmduo additive harmor spectramorph alloy \
         imagesynth pixeltone string twinstring plucker pluck fingerbass keys samplekeys sampler multisampler \
         patchplayer waveprogram slicer granular grainscan scratch splinescratch tracker pads drumkit membranepad \
         membranekit kicksculpt sweepkick kick snare hat clap patcher midiout envctl keyctl cvctl cvin flex; do
  want "inst_$t" || want inst || continue
  envs=""
  set -- "$SONG" --hide rack --plugin "gl.$t"
  case "$SAMPLED" in *" $t "*) set -- "$@" --plugin-data "$OUT/Beat.wav" ;; esac
  case $t in
    plasma) export GL_PLASMA_PRESET="Reese Growl" ;;
    platter) envs="GRIDLINE_PLATTER_PROFILE=none GRIDLINE_PLATTER_PLAY=AB GRIDLINE_PLATTER_HOTS=1"
             export GRIDLINE_PLATTER_DEMO="$OUT/Showcase.wav" GRIDLINE_PLATTER_DEMO_B="$OUT/Gridline Drop.wav" ;;
    seltmann) export GRIDLINE_SELTMANN_DEMO="$OUT/Beat.wav" ;;
    edison) envs="GRIDLINE_EDISON_DEMO=1" ;;
    scribe)  # the sung phrase read, a long note with vibrato selected (the Inspector shows it); the new channel's id is the song's next id
      [ -f "$OUT/Voice.wav" ] || continue
      set -- "$@" --plugin-data "$OUT/Voice.wav"
      sid=$("$PY" -c "import json, sys; print(json.load(open(sys.argv[1]))['nextId'])" "$SONG")
      WINFRAME=80
      EXTRA="8 toasts clear
14 waitfor scribe-plugin-seeded:$sid 120
18 scribe preview off
20 scribe fit
42 atitem \"scribe note 10\"
44 down 0
46 up 0
70 move 10 1090" ;;
  esac
  frames=60
  case $t in platter) frames=${PLATTER_FRAMES:-400} ;; seltmann|edison) frames=400 ;; scribe) frames=120 ;; esac
  shotw "inst_$t" "$envs" "$@" --size 1600x1100 --scale 2 --frames $frames
  unset GL_PLASMA_PRESET GRIDLINE_PLATTER_DEMO GRIDLINE_PLATTER_DEMO_B GRIDLINE_SELTMANN_DEMO WINFRAME
  EXTRA=
done
GROUP=

# Release screenshots (docs/images/release-<version>/, cropped by make_readme_art.py): the demo song,
# saved as Gridline.gridline in the shots' home folder (Export audio shows its folder and file name).
GROUP=release
RDEMO="$HOME/Projects/Gridline.gridline"
mkdir -p "$HOME/Projects" && cp "$DEMO" "$RDEMO"
# The Score: the showcase song's lead as written music, playing.
EXTRA="4 typing off
5 layout open Score
10 move 1590 990
60 toasts clear"
shotw r_score "" "$SONG" --hide rack --edit 4 8 --play $S --frames 200
# Surround: the Stage as a circle in 5.1, the showcase song with its tracks placed round the listener, playing.
RSONG="$OUT/surround.gridline"
"$PY" -c "import json, sys
d = json.load(open(sys.argv[1], encoding='utf-8'))
at = {'Kick': (0, 0), 'Clap': (-14, 0.42), 'Snare': (14, 0.42), 'Hat': (-48, 0.55), 'Open hat': (48, 0.55), 'Bass': (0, 0.55), 'Chords': (-84, 0.3),
      'Lead': (32, 0.05), 'Perc': (84, 0.3), 'Arp': (-128, 0.6), 'Pad': (128, 0.6), 'Texture': (180, 0.8)}
for m in d['mixer']:
    if m['name'] in at:
        m['az'], m['depth'] = at[m['name']]
d['stage'] = {'depthStrength': 0.5, 'roomKind': 'none'}
d['mixer'][0]['volume'] = 0.6  # the speakers of 5.1 stay under full level
json.dump(d, open(sys.argv[2], 'w', encoding='utf-8'))" "$SONG" "$RSONG"
EXTRA="4 surround 5.1
20 move 900 431
22 down 0
24 up 0
30 move 1590 990
60 toasts clear"
shotw r_surround "" "$RSONG" --layout studio --hide rack --show mixer --show stage --play $S --frames 200
# Furrow on the showcase song's Master, playing.
FSONG="$OUT/furrow.gridline"
"$PY" -c "import json, sys
d = json.load(open(sys.argv[1], encoding='utf-8'))
s = d['mixer'][0]['slots']
s += [{'enabled': True, 'mix': 1, 'plugin': {'type': '', 'params': []}} for _ in range(10 - len(s))]
s[9] = {'enabled': True, 'mix': 1, 'plugin': {'type': 'gl.furrow', 'params': []}}
json.dump(d, open(sys.argv[2], 'w', encoding='utf-8'))" "$SONG" "$FSONG"
EXTRA="10 move 1590 990
60 toasts clear"
shotw r_furrow "" "$FSONG" --hide rack --fx 0 9 --preset 2 --play $S --frames 300
# The Mixer with the demo song playing.
EXTRA="5 seekbeat 264 seek
10 move 1590 10
60 toasts clear"
shotw r_mixer "" "$RDEMO" --layout studio --hide rack --hide browser --show mixer --play $S --frames 200
# Studio's Device chain with the channel's instrument and effects.
EXTRA="5 palette open
7 palette run menu:View/Panels/Device chain
9 palette close
12 seekbeat 264 seek
14 move 640 228
16 down 0
18 move 500 360
20 move 280 440
22 up 0
26 move 939 687
28 down 0
30 move 1200 690
32 move 1672 690
34 up 0
40 move 1690 990
60 toasts clear"
WINFRAME=80
shotw r_chain "" "$RDEMO" --layout studio --hide rack --play --size 1700x1000 --scale 2 --frames 200
unset WINFRAME
EXTRA=
GROUP=
