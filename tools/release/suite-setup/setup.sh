#!/bin/sh
# Gridline Suite / Gridline Suite Mini: the pick-your-plugins installer for Linux and the BSDs.
#
# It runs from the unpacked installer (the .run file unpacks itself and starts it), next to:
#   suite.txt        "<suite id>\t<suite name>\t<version>"
#   catalogue.tsv    "<type>\t<name>\t<instrument|effect>\t<category>\t<file>", one plugin per line
#   plugins/vst3/    one "<file>.vst3" per plugin, for this processor or system
#   plugins/clap/    one "<file>.clap" per plugin
#
# Every plugin is its own file and needs nothing else. Exactly the plugins and formats you pick
# are installed, each into a folder named after the suite:
#   VST3  ~/.vst3/<suite name>/<file>.vst3   (--system: /usr/local/lib/vst3/<suite name>/)
#   CLAP  ~/.clap/<suite name>/<file>.clap   (--system: /usr/local/lib/clap/<suite name>/)
# Running it again changes the picks: plugins and formats no longer picked are removed. A receipt
# of every file it wrote is kept in ~/.local/share/gridline/suite/<suite id>/ (--system:
# /usr/local/share/gridline/suite/<suite id>/), with an "uninstall" script. /usr/lib belongs to
# the package manager and is never touched: a plugin your Gridline package provides there is
# skipped. An older "<suite name>.vst3" or ".clap" (every plugin in one file) that this installer put
# there is removed; any other (copied by Gridline or by hand) is renamed to end in .gridline-old,
# which music programs do not load, and listed in backups.txt next to the receipt: never deleted.
# The same goes for a file already in a plugin's place that this installer did not put there, or that
# changed since; one no longer picked, and one found by --uninstall, is left alone and named.
#
# Options:
#   --list                     the plugins, then exit
#   --plugins LIST             comma separated: plugin names, types (gl.plasma), all, instruments, effects
#   --formats LIST             vst3,clap (default: both)
#   --user | --system          this user's folders (default) or the system's (needs root)
#   --dest DIR                 install into DIR/vst3 and DIR/clap instead (receipt in DIR/share)
#   --replace                  does nothing now (accepted for older scripts)
#   --no-update-check          the plugins do not look for new versions by themselves
#   --yes                      no questions: the options above, or everything
#   --uninstall                remove what this installer put there
#   --text                     the text picker (the only one here; accepted for scripts)
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OWNER="suite-installer"

say() { printf '%s\n' "$*"; }
count() { if [ "$1" = 1 ]; then printf '1 %s' "$2"; else printf '%s %ss' "$1" "$2"; fi; }  # count 2 plugin -> "2 plugins"
die() { printf 'Error: %s\n' "$*" >&2; exit 1; }

read_suite() {
  [ -f "$HERE/suite.txt" ] || die "suite.txt is missing next to the installer"
  SUITE_ID=$(cut -f1 "$HERE/suite.txt"); SUITE_NAME=$(cut -f2 "$HERE/suite.txt"); VERSION=$(cut -f3 "$HERE/suite.txt")
}

PLUGINS=""; FORMATS=""; SCOPE=""; DEST=""; YES=0; UNINSTALL=0; LIST=0; NOUPDATE=0
while [ $# -gt 0 ]; do
  case "$1" in
    --list) LIST=1 ;;
    --plugins) shift; PLUGINS=${1:-} ;;
    --plugins=*) PLUGINS=${1#*=} ;;
    --formats) shift; FORMATS=${1:-} ;;
    --formats=*) FORMATS=${1#*=} ;;
    --user) SCOPE=user ;;
    --system) SCOPE=system ;;
    --dest) shift; DEST=${1:-}; SCOPE=dest ;;
    --dest=*) DEST=${1#*=}; SCOPE=dest ;;
    --replace) ;;
    --no-update-check) NOUPDATE=1 ;;
    --yes|-y) YES=1 ;;
    --uninstall) UNINSTALL=1 ;;
    --text) ;;
    -h|--help) sed -n '2,/^set -u/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) die "unknown option: $1 (see --help)" ;;
  esac
  shift
done

read_suite
if [ -z "$SCOPE" ]; then
  if [ "$(id -u)" = 0 ]; then SCOPE=system; else SCOPE=user; fi
fi
case "$SCOPE" in
  user) VST3_DIR="$HOME/.vst3"; CLAP_DIR="$HOME/.clap"; SHARE="${XDG_DATA_HOME:-$HOME/.local/share}/gridline/suite/$SUITE_ID" ;;
  system) VST3_DIR=/usr/local/lib/vst3; CLAP_DIR=/usr/local/lib/clap; SHARE="/usr/local/share/gridline/suite/$SUITE_ID" ;;
  dest) [ -n "$DEST" ] || die "--dest needs a folder"; mkdir -p "$DEST" && DEST=$(cd "$DEST" && pwd)
        VST3_DIR="$DEST/vst3"; CLAP_DIR="$DEST/clap"; SHARE="$DEST/share/gridline/suite/$SUITE_ID" ;;
esac
if [ "$SCOPE" = system ] && [ "$(id -u)" != 0 ]; then die "--system needs root (sudo), or install for this user with --user"; fi
RECEIPT="$SHARE/receipt.txt"
BACKUPS="$SHARE/backups.txt"
PRINTS="$SHARE/prints.txt"
# The package manager's folders (a test may point this at a scratch folder; --dest ignores them otherwise).
SYSLIB=""
if [ -n "${GRIDLINE_SUITE_SYSLIB:-}" ]; then SYSLIB=$GRIDLINE_SUITE_SYSLIB
elif [ "$SCOPE" != dest ]; then SYSLIB=/usr/lib; fi

ask() {  # ask "question" default -> answer in REPLY
  if [ "$YES" = 1 ] || [ ! -t 0 ]; then REPLY=$2; return; fi
  printf '%s [%s]: ' "$1" "$2"
  read -r REPLY || REPLY=$2
  [ -n "$REPLY" ] || REPLY=$2
}
yes_no() {  # yes_no "question" y|n -> status 0 for yes
  ask "$1 (y/n)" "$2"
  case "$REPLY" in [Yy]*) return 0 ;; *) return 1 ;; esac
}
dir_of() { case "$1" in vst3) printf '%s' "$VST3_DIR" ;; clap) printf '%s' "$CLAP_DIR" ;; esac; }
# >>> own files (suite-installer.py puts these lines into the macOS script too)
# Only what this installer can prove is its own is replaced or removed: prints.txt holds a line
# "<SHA-256>\t<path>" for every plugin it placed, and the file there must still match it.
note() { printf '%s\n' "$*"; }
sha() {
  if command -v sha256sum >/dev/null 2>&1; then sha256sum | cut -d' ' -f1
  elif command -v shasum >/dev/null 2>&1; then shasum -a 256 | cut -d' ' -f1
  elif command -v sha256 >/dev/null 2>&1; then sha256 -q
  else cksum | tr ' ' '-'; fi
}
there() { [ -e "$1" ] || [ -L "$1" ]; }
print_of() {  # print_of <file or bundle>: one SHA-256 of all it holds; fails for a link
  [ -L "$1" ] && return 1
  if [ -d "$1" ]; then
    (cd "$1" && find . ! -type d ! -name .DS_Store -print | LC_ALL=C sort | while IFS= read -r q; do
      if [ -L "$q" ]; then printf 'link %s %s\n' "$q" "$(readlink "$q")"; else printf '%s %s\n' "$(sha < "$q")" "$q"; fi
    done) | sha
  elif [ -f "$1" ]; then sha < "$1"
  else return 1; fi
}
proven() {  # proven <path>: this installer placed it, and it has not changed since
  case "$1" in */../*|*/..) return 1 ;; esac
  [ -f "$PRINTS" ] || return 1
  # (macOS: Audio Units lie straight in Components, which may itself be a link to another disk)
  [ ! -L "$(dirname "$1")" ] || [ "$(dirname "$1")" = "${DEST:-}/Components" ] || return 1
  h=$(print_of "$1") && [ -n "$h" ] && grep -qxF -- "$h	$1" "$PRINTS"
}
move_aside() {  # move_aside <path>: renamed (ASIDE) to end in .gridline-old, which music programs do not load
  ASIDE="$1.gridline-old"; k=2
  while there "$ASIDE"; do ASIDE="$1.gridline-old-$k"; k=$((k + 1)); done
  mv -- "$1" "$ASIDE" || return 1
  printf '%s\n' "$ASIDE" >> "$BACKUPS"
}
place() {  # place <new copy> <path>: puts it there; when that fails, what was there is back as it was
  h=$(print_of "$1") && [ -n "$h" ] || return 1
  back=""; aside=0
  if there "$2"; then
    if proven "$2"; then
      back="$2.gridline-replaced"
      rm -rf -- "$back"; mv -- "$2" "$back" || return 1
    else
      move_aside "$2" || return 1
      back=$ASIDE; aside=1
    fi
  fi
  h=$(print_of "$1")
  if printf '%s\t%s\n' "$h" "$2" >> "$PRINTS" && printf '%s\n' "$2" >> "$RECEIPT" && mv -- "$1" "$2"; then
    if [ "$aside" = 1 ]; then note "Set aside $2 (this installer did not put it there, or it changed since) as $back"
    elif [ -n "$back" ]; then rm -rf -- "$back"; fi
    return 0
  fi
  rm -rf -- "$2"
  [ -n "$back" ] && mv -- "$back" "$2"
  if [ "$aside" = 1 ] && there "$2"; then
    sed '$d' "$BACKUPS" > "$BACKUPS.new" && mv -- "$BACKUPS.new" "$BACKUPS"
  fi
  return 1
}
# <<< own files
remove_own() {  # remove_own <path>: deletes it when it is provably this installer's, else leaves and names it (LEFT)
  if proven "$1"; then rm -rf -- "$1"; return 0; fi
  if there "$1"; then LEFT=$((LEFT + 1)); say "Left alone, because it is not the file this installer put there: $1"; fi
  return 1
}
LEFT=0
# The older form of a suite: every plugin in one bundle ("<suite name>.vst3", or ".clap" with its
# "-assets" folder beside it), either straight in the plug-in folder or in the suite's folder (zips).
legacy_paths() {  # legacy_paths <format>
  d=$(dir_of "$1")
  for b in "$d/$SUITE_NAME.$1" "$d/$SUITE_NAME/$SUITE_NAME.$1"; do
    [ -e "$b" ] && printf '%s\n' "$b"
  done
}
legacy_meta() {  # the folder holding a legacy bundle's version and ownership files
  case "$1" in *.clap) printf '%s' "${1%.clap}-assets" ;; *) printf '%s' "$1/Contents/Resources" ;; esac
}
legacy_ours() {  # legacy_ours <bundle>: this installer wrote it (it says so in installed-by.txt, or the receipt lists it)
  m=$(legacy_meta "$1")
  { [ -f "$m/installed-by.txt" ] && grep -q "^$OWNER" "$m/installed-by.txt"; } || { [ -f "$RECEIPT" ] && grep -qxF -- "$1" "$RECEIPT"; }
}
set_aside() {  # set_aside <bundle>: renamed, with a CLAP's "-assets" folder, to a name hosts do not load
  rest=""; case "$1" in *.clap) rest="${1%.clap}-assets" ;; esac
  for part in "$1" "$rest"; do
    [ -n "$part" ] && there "$part" || continue
    mkdir -p "$SHARE" && move_aside "$part" || return 1
    say "Set the older $part aside as $ASIDE"
  done
}
remove_legacy() {  # remove_legacy <bundle>
  rm -rf -- "$1"
  case "$1" in *.clap) rm -rf -- "${1%.clap}-assets" ;; esac
}
tidy() {  # remove the suite's folders when they are empty
  for d in "$VST3_DIR/$SUITE_NAME" "$CLAP_DIR/$SUITE_NAME"; do
    [ -d "$d" ] && rmdir -- "$d" 2>/dev/null
  done
  return 0
}

# ---------------------------------------------------------------- uninstall
uninstall() {
  if [ ! -f "$RECEIPT" ]; then say "$SUITE_NAME is not installed by this installer in $(dirname "$VST3_DIR")."; return 0; fi
  n=0
  for f in vst3 clap; do
    while IFS= read -r b <&3; do
      [ -n "$b" ] && legacy_ours "$b" && remove_legacy "$b" && n=$((n + 1))
    done 3<<LEGACY
$(legacy_paths "$f")
LEGACY
  done
  while IFS= read -r p <&3; do
    [ -n "$p" ] && remove_own "$p" && n=$((n + 1))
  done 3< "$RECEIPT"
  tidy
  if [ -s "$BACKUPS" ]; then say "Older copies set aside by the installer stay where they are:"; cat "$BACKUPS"; fi
  if [ "$LEFT" -gt 0 ]; then
    say "$(count "$n" file) of $SUITE_NAME removed, $LEFT left alone (named above; delete them by hand if you do not need them)."
    return 0
  fi
  rm -rf -- "$SHARE"
  say "$SUITE_NAME is removed ($(count "$n" file)). Rescan plugins in your music program."
}
if [ "$UNINSTALL" = 1 ]; then uninstall; exit 0; fi

# ---------------------------------------------------------------- the plugins
N=$(grep -c . "$HERE/catalogue.tsv")
if [ "$LIST" = 1 ]; then
  say "$SUITE_NAME $VERSION: $N plugins"
  awk -F'\t' '{ printf "%4d  %-24s %-11s %s\n", NR, $2, $3, $4 }' "$HERE/catalogue.tsv"
  exit 0
fi

lower() { printf '%s' "$1" | tr 'A-Z' 'a-z'; }
# Picks: line numbers of catalogue.tsv, one per line, from a list of words.
picks_from_words() {
  out=""
  old_ifs=$IFS; IFS=','
  for w in $1; do
    IFS=$old_ifs
    w=$(printf '%s' "$w" | sed 's/^ *//; s/ *$//'); lw=$(lower "$w")
    case "$lw" in
      "") ;;
      all) out="$out $(awk '{print NR}' "$HERE/catalogue.tsv")" ;;
      instruments) out="$out $(awk -F'\t' '$3=="instrument"{print NR}' "$HERE/catalogue.tsv")" ;;
      effects) out="$out $(awk -F'\t' '$3=="effect"{print NR}' "$HERE/catalogue.tsv")" ;;
      *[!0-9-]*)
        n=$(awk -F'\t' -v w="$lw" 'tolower($1)==w || tolower($2)==w || tolower($5)==w {print NR; exit}' "$HERE/catalogue.tsv")
        [ -n "$n" ] || die "no plugin called \"$w\" (see --list)"
        out="$out $n" ;;
      *-*) a=${lw%-*}; b=${lw#*-}; [ -n "$a" ] && [ -n "$b" ] || die "bad range: $w"
           out="$out $(awk -v a="$a" -v b="$b" 'BEGIN{for(i=a;i<=b;i++)print i}')" ;;
      *) out="$out $lw" ;;
    esac
    IFS=','
  done
  IFS=$old_ifs
  for n in $out; do
    [ "$n" -ge 1 ] 2>/dev/null && [ "$n" -le "$N" ] || die "no plugin number $n (1 to $N)"
    echo "$n"
  done | sort -n -u
}

say "$SUITE_NAME $VERSION: choose plugins"
if [ -z "$PLUGINS" ]; then
  if [ "$YES" = 1 ] || [ ! -t 0 ]; then PLUGINS=all
  else
    awk -F'\t' '{ printf "%4d  %-24s %-11s %s\n", NR, $2, $3, $4 }' "$HERE/catalogue.tsv"
    say "Pick by number (3,5,10-12), by name, or all, instruments, effects."
    ask "Plugins" all; PLUGINS=$(printf '%s' "$REPLY" | tr ' ' ',')
  fi
fi
PICKS=$(picks_from_words "$PLUGINS") || exit 1
[ -n "$PICKS" ] || die "no plugins picked"
FILES=$(for n in $PICKS; do sed -n "${n}p" "$HERE/catalogue.tsv" | cut -f5; done)

HAVE=""
for f in vst3 clap; do
  ls "$HERE/plugins/$f" 2>/dev/null | grep -q . && HAVE="$HAVE $f"
done
if [ -z "$FORMATS" ]; then
  FORMATS=$(echo $HAVE | tr ' ' ',')
  if [ "$YES" != 1 ] && [ -t 0 ]; then ask "Formats:$(echo "$HAVE" | sed 's/ /, /g; s/^,//')" "$FORMATS"; FORMATS=$REPLY; fi
fi
FMTS=""
old_ifs=$IFS; IFS=', '
for f in $FORMATS; do
  f=$(lower "$f")
  case " $HAVE " in *" $f "*) FMTS="$FMTS $f" ;; *) die "format \"$f\" is not in this installer (it has:$HAVE)" ;; esac
done
IFS=$old_ifs
[ -n "$FMTS" ] || die "no formats picked"

# ---------------------------------------------------------------- install
NEW_RECEIPT=$(mktemp "${TMPDIR:-/tmp}/gridline-receipt.XXXXXX") || die "no temporary file"
OLD_RECEIPT=$(mktemp "${TMPDIR:-/tmp}/gridline-receipt.XXXXXX") || die "no temporary file"
trap 'rm -f "$NEW_RECEIPT" "$OLD_RECEIPT" "$OLD_RECEIPT.gone"' EXIT
[ -f "$RECEIPT" ] && sort -u "$RECEIPT" > "$OLD_RECEIPT"

# The older all-in-one bundles of the picked formats: plugins would show twice next to the new files.
for f in $FMTS; do
  while IFS= read -r b <&3; do
    [ -n "$b" ] || continue
    if legacy_ours "$b"; then
      remove_legacy "$b"; say "Removed the older $SUITE_NAME file (every plugin in one): $b"
    else
      set_aside "$b" || say "Could not set $b aside: its plugins will show twice in your music program until you move it."
    fi
  done 3<<LEGACY
$(legacy_paths "$f")
LEGACY
done

# What is placed is noted as it is placed, so an install that stops part-way can still be removed.
mkdir -p "$SHARE" || die "cannot create $SHARE"
[ ! -f "$RECEIPT" ] || [ -z "$(tail -c 1 "$RECEIPT")" ] || echo >> "$RECEIPT"  # a line cut off is ended first
[ ! -f "$PRINTS" ] || [ -z "$(tail -c 1 "$PRINTS")" ] || echo >> "$PRINTS"
: > "$NEW_RECEIPT"
for f in $FMTS; do
  dir="$(dir_of "$f")/$SUITE_NAME"
  placed=0; skipped=0
  if [ -n "$SYSLIB" ] && [ -e "$SYSLIB/$f/$SUITE_NAME.$f" ]; then
    say "Skipped $f: your Gridline package already provides $SUITE_NAME system-wide ($SYSLIB/$f/$SUITE_NAME.$f), with every plugin."
    continue
  fi
  mkdir -p "$dir" || die "cannot create $dir"
  for file in $FILES; do
    src="$HERE/plugins/$f/$file.$f"
    [ -e "$src" ] || die "this installer has no $file.$f"
    if [ -n "$SYSLIB" ] && [ -e "$SYSLIB/$f/$SUITE_NAME/$file.$f" ]; then
      say "Skipped $file ($f): your Gridline package provides it ($SYSLIB/$f/$SUITE_NAME/$file.$f)."
      skipped=$((skipped + 1)); continue
    fi
    target="$dir/$file.$f"
    new="$dir/.$file.$f.gridline-new"
    rm -rf -- "$new"
    if [ -d "$src" ]; then cp -Rp "$src" "$new"; else cp -p "$src" "$new"; fi || { rm -rf -- "$new"; die "copy failed into $dir"; }
    place "$new" "$target" || { rm -rf -- "$new"; die "cannot put $target in place (what was there is unchanged)"; }
    printf '%s\n' "$target" >> "$NEW_RECEIPT"
    placed=$((placed + 1))
  done
  say "Installed $(count "$placed" plugin) as $f in $dir"
done

# Plugins and formats picked before but not now.
sort -u "$NEW_RECEIPT" -o "$NEW_RECEIPT"
removed=0
comm -23 "$OLD_RECEIPT" "$NEW_RECEIPT" > "$OLD_RECEIPT.gone"
while IFS= read -r p <&3; do
  [ -n "$p" ] && remove_own "$p" && removed=$((removed + 1))
done 3< "$OLD_RECEIPT.gone"
rm -f "$OLD_RECEIPT.gone"
[ "$removed" -gt 0 ] && say "Removed $(count "$removed" file) of plugins or formats no longer picked."
tidy

# The receipt and an uninstall script (a copy of this installer and its lists, without the plugins).
cp "$NEW_RECEIPT" "$RECEIPT.new" && mv -- "$RECEIPT.new" "$RECEIPT" || die "cannot write $RECEIPT"
# Only the lines of what is installed now, each file's newest last.
while IFS= read -r p <&3; do
  h=$(print_of "$p") && printf '%s\t%s\n' "$h" "$p"
done 3< "$RECEIPT" > "$PRINTS.new" && mv -- "$PRINTS.new" "$PRINTS" || die "cannot write $PRINTS"
cp "$HERE/setup.sh" "$HERE/suite.txt" "$HERE/catalogue.tsv" "$SHARE/" 2>/dev/null
extra=""; [ "$SCOPE" = dest ] && extra=" --dest '$DEST'"; [ "$SCOPE" = system ] && extra=" --system"
printf '#!/bin/sh\nexec sh "$(dirname "$0")/setup.sh" --uninstall%s "$@"\n' "$extra" > "$SHARE/uninstall"
chmod +x "$SHARE/uninstall"

# The plugins' daily update check: on unless turned off here (this user only).
if [ "$NOUPDATE" = 0 ] && [ "$YES" != 1 ] && [ -t 0 ] && [ "$SCOPE" != system ]; then
  yes_no "Let the plugins check for updates (once a day, no personal data)?" y || NOUPDATE=1
fi
if [ "$NOUPDATE" = 1 ] && [ "$SCOPE" != system ]; then
  cfg="${GRIDLINE_CONFIG_HOME:-${XDG_CONFIG_HOME:-$HOME/.config}}/gridline"; state="$cfg/update-check.json"
  mkdir -p "$cfg"
  if [ -f "$state" ] && grep -q '"pluginsAuto"' "$state"; then
    sed 's/"pluginsAuto" *: *true/"pluginsAuto":false/' "$state" > "$state.tmp" && mv "$state.tmp" "$state"
  elif [ -f "$state" ]; then
    sed 's/^{/{"pluginsAuto":false,/' "$state" > "$state.tmp" && mv "$state.tmp" "$state"
  else
    printf '{"pluginsAuto":false}\n' > "$state"
  fi
  say "The plugins will not check for updates by themselves (turn it back on in any plugin's menu)."
fi
say "Done: $(count "$(echo "$PICKS" | grep -c .)" plugin). Rescan plugins in your music program. To remove: $SHARE/uninstall"
