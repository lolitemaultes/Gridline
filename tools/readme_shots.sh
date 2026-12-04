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

# Platter with a track on each deck (the showcase song on A, the demo song's drop on B),
# both playing, hot cues set.
export GRIDLINE_PLATTER_DEMO="$OUT/Showcase.wav" GRIDLINE_PLATTER_DEMO_B="$OUT/Gridline Drop.wav"
shotw platter "GRIDLINE_PLATTER_PROFILE=none GRIDLINE_PLATTER_PLAY=AB GRIDLINE_PLATTER_HOTS=1" "$SONG" --hide rack --plugin gl.platter $S --frames 600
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
# Suite), copied into the plug-in folders of the shots' own home folder (macOS layout).
PLUG="$HOME/Library/Audio/Plug-Ins"
if want plugins; then
  rm -rf "$OUT/scan" "$PLUG" && mkdir -p "$OUT/scan" "$PLUG/VST3" "$PLUG/CLAP" "$PLUG/VST" "$PLUG/LV2"
  for e in "CLAP test-clap/GridlineTest.clap" "VST3 test-vst3/GridlineTest.vst3" "VST test-vst2/GridlineTestVst2.vst" \
           "LV2 test-lv2/GridlineTest.lv2" "CLAP plugins/Gridline.clap" "VST3 plugins/Gridline.vst3" \
           "CLAP plugins/Gridline Suite.clap" "VST3 plugins/Gridline Suite.vst3" \
           "CLAP plugins/Gridline Suite Mini.clap" "VST3 plugins/Gridline Suite Mini.vst3"; do
    [ -e "$BUILD/${e#* }" ] && cp -R "$BUILD/${e#* }" "$PLUG/${e%% *}/"
  done
  n=0
  for d in "$PLUG"/*/*; do
    case "$d" in */VST3/*) f=vst3 ;; */CLAP/*) f=clap ;; */VST/*) f=vst2 ;; */LV2/*) f=lv2 ;; esac
    n=$((n + 1))
    "$BUILD/gridline" --scan-plugin "$f" "$d" --out "$OUT/scan/$n.json" >/dev/null 2>&1 || true
  done
  "$PY" "$G/tools/readme_scan_cache.py" "$OUT/scan" "$OUT/config/gridline/plugin-cache.json"
fi
shotw plugins "GRIDLINE_HIDE_PLUGINS= GRIDLINE_NO_SUITE_INSTALL=1" "$SONG" --hide rack --show plugins $S --frames 120
if want plugins; then rm -rf "$OUT/config/gridline/plugin-cache.json" "$PLUG"; fi

# Seltmann with two bars of the showcase song's beat chopped, the sequence lane under the waveform.
export GRIDLINE_SELTMANN_DEMO="$OUT/Beat.wav"
shotw seltmann "" "$SONG" --hide rack --plugin gl.seltmann $S --frames 400
unset GRIDLINE_SELTMANN_DEMO

# The four layouts playing the demo song at bar 67, full window (docs/images/layouts/). Clips opens on
# its clip grid: its view button (top right) shows the arrangement, and its browser opens; Smooth opens
# its mixer in the lower pane. The pointer rests on an empty spot.
GROUP=layouts
for l in studio:studio live:clips logic:smooth tracker:tracker; do
  EXTRA="5 seekbeat 264 seek
40 move 1560 640"
  pane=""
  [ "${l%%:*}" = logic ] && pane="--pane mixer"
  [ "${l%%:*}" = live ] && pane="--pane browser" && EXTRA="10 sdlat clipsviewtoggle
12 sdldown 0
14 sdlup 0
$EXTRA"
  shotw "layout_${l#*:}" "" "$DEMO" --layout "${l%%:*}" --hide rack $pane --play $S --frames 330
done
EXTRA=

GROUP=inst
# Every instrument page picture (docs/images/instruments/): the plugin's window with its header,
# cropped by the window's own rectangle. Sample players get two bars of the beat.
SAMPLED=" sampler slicer granular grainscan scratch splinescratch tracker multisampler waveprogram "
for t in plasma seltmann platter tideline chater edison terrace synth analog twinva sawswarm dcosynth warmsynth \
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
  esac
  frames=60
  case $t in platter|seltmann|edison) frames=400 ;; esac
  shotw "inst_$t" "$envs" "$@" --size 1600x1100 --scale 2 --frames $frames
  unset GL_PLASMA_PRESET GRIDLINE_PLATTER_DEMO GRIDLINE_PLATTER_DEMO_B GRIDLINE_SELTMANN_DEMO
done
GROUP=

# Release screenshots (docs/images/release-<version>/, cropped by make_readme_art.py): the demo song,
# saved as Gridline.gridline in the shots' home folder (Export audio shows its folder and file name).
GROUP=release
RDEMO="$HOME/Projects/Gridline.gridline"
mkdir -p "$HOME/Projects" && cp "$DEMO" "$RDEMO"
# A built-in plugin under the one-row header: Parametric EQ on the Kick track, playing.
EXTRA="5 seekbeat 264 seek
10 move 1590 990"
shotw r_header "" "$RDEMO" --layout studio --hide rack --fx 1 0 --play $S --frames 200
# The chord lane: a progression in A minor typed from bar 61, a chord's inspector open, playing.
CH="Am F C G Am F C G Am F C G Am F C G Am F C G Am F C G"
EXTRA="10 harmonytype \"$CH\" 61
11 harmonykey 9 2 61
20 seekbeat 264 seek
150 atchord 9
152 down 0
154 up 0
160 move 1590 990"
shotw r_chords "" "$RDEMO" --layout studio --hide rack --play $S --frames 200
# Pads in Studio (browser and mixer closed): a clip grid made from the song, the first scene playing,
# the third waiting. (The points are the "Make a clip grid" button and the scene buttons.)
EXTRA="20 move 673 453
22 down 0
24 up 0
50 move 1145 188
52 down 0
54 up 0
300 move 1145 276
302 down 0
304 up 0
310 move 1590 990"
shotw r_pads "" "$RDEMO" --layout studio --hide rack --hide browser --hide mixer --pane pads $S --frames 330
# Note Script on a Hi-hat channel: its editor popped out, the "Chord from key" example loaded.
EXTRA="20 move 800 783
22 down 0
24 up 0
30 move 438 158
32 down 0
34 up 0
38 atitem \"Chord from key\"
40 down 0
42 up 0
46 move 10 890"
shotw r_notescript "" "$SONG" --hide rack --plugin gl.notescript --size 1440x900 --scale 2 --frames 70
# The Export audio window.
EXTRA="10 move 1590 990"
shotw r_export "" "$RDEMO" --layout studio --hide rack --show export $S --frames 60
# Autox's Needle view with a sung phrase, on a mixer track named Vocal.
EXTRA="2 mcp call edit_mixer_track {'mixer':1,'name':'Vocal'}
10 move 1590 990"
shotw r_autox "GRIDLINE_AUTOX_VIEW=needle GRIDLINE_AUTOX_PREVIEW=1" "$SONG" --hide rack --plugin gl.autox $S --frames 90
# Braid in Studio's Device chain: the Kick channel, Parametric EQ split onto a parallel path, Limiter open.
EXTRA="5 palette open
7 palette run menu:View/Panels/Device chain
9 palette close
20 parts braid on
30 parts braid split s0 copy
50 parts braid open s1
62 move 1590 990"
shotw r_braid "" "$RDEMO" --layout studio --hide rack --play $S --frames 150
EXTRA=
GROUP=
