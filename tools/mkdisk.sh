#!/bin/sh
# Build a disk side: program, shared charset, car sprites, then the tracks
# listed in tracks.txt (in order) while they fit, then report blocks free.
# A hand-tuned track in tracks64/ (track64edit.html) replaces the converted
# one in data/.
# Usage: mkdisk.sh <program.prg> <out.d64>
set -e
prg=$1; out=$2; dir=$(dirname "$0")/..; t=$dir/data
rm -f "$out"
c1541 -format "slide64,s6" d64 "$out" -write "$prg" slide64 \
    -write "$t/chars.prg" chars -write "$t/sprites.prg" sprites >/dev/null 2>&1
added=0; skipped=0
while read -r name; do
    [ -z "$name" ] && continue
    case $name in \#*) continue;; esac
    file=$t/$name.trk
    [ -f "$dir/tracks64/$name.trk" ] && file=$dir/tracks64/$name.trk
    [ -f "$file" ] || { echo "missing $file" >&2; continue; }
    lower=$(echo "$name" | tr 'A-Z' 'a-z')
    c1541 "$out" -write "$file" "$lower,u" >/dev/null 2>&1 || true
    if c1541 "$out" -list 2>/dev/null | grep -q "\"$lower\" *usr"; then
        added=$((added + 1))
    else
        skipped=$((skipped + 1))
    fi
done < "$dir/tracks.txt"
free=$(c1541 "$out" -list 2>/dev/null | grep "blocks free" | sed 's/[^0-9].*//')
echo "$out: $added tracks, $skipped did not fit, $free blocks free"
