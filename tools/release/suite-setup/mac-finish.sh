#!/bin/sh
# %(sname)s: puts the picked plugins in place, one file per plugin and format (see suite-installer.py).
DEST="${2:-/Library/Audio/Plug-Ins}"
PICKS="${GRIDLINE_SUITE_PICKS:-/tmp/%(pkgid)s.picks}"
FORMATS="${GRIDLINE_SUITE_FORMATS:-/tmp/%(pkgid)s.formats}"
FILES="$(dirname "$0")/files.tsv"   # type, format, the file's path in the payload, its path in Plug-Ins
SUP="$(dirname "$(dirname "$(dirname "$DEST")")")/Library/Application Support/Gridline/%(sname)s"
case "$DEST" in /Library/*) SUP="/Library/Application Support/Gridline/%(sname)s" ;; esac
PAYLOAD="$SUP/payload/singles.tar.xz"
RECEIPT="$SUP/installed.txt"
BACKUPS="$SUP/backups.txt"
PRINTS="$SUP/prints.txt"
mkdir -p "$SUP" || exit 1
%(own)s
NEW="$SUP/installed.new"
LIST="$SUP/unpack.txt"
[ -f "$PICKS" ] || : > "$PICKS"
[ -f "$FORMATS" ] || : > "$FORMATS"
for t in $(sort -u "$PICKS"); do
  for f in $(sort -u "$FORMATS"); do
    awk -F'\t' -v t="$t" -v f="$f" '$1 == t && $2 == f { print $3 "\t" $4 }' "$FILES"
  done
done > "$SUP/picked.tsv"
cut -f1 "$SUP/picked.tsv" > "$LIST"
cut -f2 "$SUP/picked.tsv" | sed "s|^|$DEST/|" | sort -u > "$NEW"

# The older form of the suite (every plugin in one file per format): plugins would show twice next
# to the new files. One this installer put there is removed; any other (copied by Gridline or by
# hand) is renamed to end in .gridline-old, which hosts do not load, and listed in backups.txt:
# nothing the user put there is deleted, and the uninstall command leaves those copies.
for d in VST3 CLAP Components; do
  for b in "${DEST:?}/$d/%(sname)s."* "${DEST:?}/$d/%(sname)s/%(sname)s."*; do
    case "$b" in
      *.vst3|*.clap|*.component)
        [ -e "$b" ] || continue
        if grep -q '^suite-installer' "$b/Contents/Resources/installed-by.txt" 2>/dev/null; then
          rm -rf "${b:?}" && echo "removed the older $b"
        else
          old="$b.gridline-old"
          [ -e "$old" ] && old="$b.gridline-old-$(date +%%Y%%m%%d%%H%%M%%S)"
          mv "$b" "$old" && echo "$old" >> "$SUP/backups.txt" && echo "set the older $b aside as $old"
        fi ;;
    esac
  done
done

# Plugins and formats picked before but not now (only paths this installer wrote).
if [ -f "$RECEIPT" ]; then
  sort -u "$RECEIPT" | comm -23 - "$NEW" | while IFS= read -r p; do
    case "$p" in
      "${DEST:?}"/*)
        if proven "$p"; then rm -rf "${p:?}"
        elif there "$p"; then note "left alone, because it is not the file this installer put there: $p"; fi ;;
    esac
  done
fi

# The picked files, from the payload.
if [ -s "$LIST" ]; then
  T="${SUP:?}/unpack"
  rm -rf "${T:?}"; mkdir -p "$T"
  # What is placed is noted as it is placed, so an install that stops part-way can still be removed.
  for l in "$RECEIPT" "$PRINTS"; do [ ! -f "$l" ] || [ -z "$(tail -c 1 "$l")" ] || echo >> "$l"; done
  tar -xJf "$PAYLOAD" -C "$T" -T "$LIST" || { echo "could not unpack the plugins"; exit 1; }
  while IFS="$(printf '\t')" read -r src dst; do
    [ -n "$src" ] && [ -n "$dst" ] || continue
    mkdir -p "$(dirname "${DEST:?}/$dst")"
    if [ -z "${GRIDLINE_SUITE_NO_SIGN:-}" ]; then  # before it moves: its print is of the signed file
      /usr/bin/codesign --force --sign - "$T/$src" >/dev/null 2>&1 || echo "could not sign $DEST/$dst"
    fi
    place "$T/$src" "${DEST:?}/${dst:?}" || { echo "could not put $DEST/$dst in place (what was there is unchanged)"; rm -rf "${T:?}"; exit 1; }
  done < "$SUP/picked.tsv"
  rm -rf "${T:?}"
fi
for d in VST3 CLAP Components; do rmdir "$DEST/$d/%(sname)s" 2>/dev/null; done
mv "$NEW" "$RECEIPT"
# Only the lines of what is installed now.
while IFS= read -r p; do
  h=$(print_of "$p") && printf '%%s\t%%s\n' "$h" "$p"
done < "$RECEIPT" > "$PRINTS.new" && mv "$PRINTS.new" "$PRINTS"
rm -rf "${SUP:?}/payload"
rm -f "$LIST" "$SUP/picked.tsv" "$PICKS" "$FORMATS"

U="$SUP/Uninstall %(sname)s.command"
cat > "$U" <<EOF
#!/bin/sh
# Removes %(sname)s as its installer put it in $DEST.
echo "Removing %(sname)s from $DEST"
[ -f "$SUP/backups.txt" ] && { echo "Older copies set aside by the installer stay where they are:"; cat "$SUP/backups.txt"; }
SUDO=""; [ -w "$DEST" ] || SUDO=sudo
DEST="$DEST"; RECEIPT="$RECEIPT"; PRINTS="$PRINTS"; BACKUPS="$BACKUPS"; LEFT=0
EOF
cat >> "$U" <<'EOF'
%(own)s
while IFS= read -r p <&3; do
  case "$p" in
    "$DEST"/*)
      if proven "$p"; then $SUDO rm -rf "${p:?}"
      elif there "$p"; then LEFT=1; note "Left alone, because it is not the file this installer put there: $p"; fi ;;
  esac
done 3< "$RECEIPT"
EOF
cat >> "$U" <<EOF
for d in VST3 CLAP Components; do \$SUDO rmdir "$DEST/\$d/%(sname)s" 2>/dev/null; done
for p in \$(pkgutil --pkgs | grep '^%(pkgid)s\.'); do \$SUDO pkgutil --forget "\$p" >/dev/null 2>&1; done
[ "\$LEFT" = 1 ] || \$SUDO rm -rf "$SUP"
killall -9 AudioComponentRegistrar >/dev/null 2>&1
echo "Done. Rescan plugins in your music program."
EOF
chmod 755 "$U"
# The system forgets removed Audio Units only when its component list is read again.
[ -n "${GRIDLINE_SUITE_NO_SIGN:-}" ] || killall -9 AudioComponentRegistrar >/dev/null 2>&1
exit 0
