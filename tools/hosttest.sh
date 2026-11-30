#!/bin/sh
# Runs build/host_race on every converted track (2 minutes of racing) and
# summarises the computer cars' laps. Per-track results: build/ai_laps.txt
dir=$(dirname "$0")/..
out=$dir/build/ai_laps.txt
: > "$out"
for f in "$dir"/data/*.trk; do
    name=$(basename "$f" .trk)
    laps=$("$dir"/build/host_race "$f" 6000 ${WEAPONS:-1} | grep "frame  5999 car [123]" |
        awk '{for (i = 1; i <= NF; i++) if ($i == "lap") printf " %d", $(i + 1)}')
    echo "$name$laps" >> "$out"
done
awk '{
    lo = $2; hi = $2
    for (i = 3; i <= NF; i++) { if ($i < lo) lo = $i; if ($i > hi) hi = $i }
    n++; if (lo >= 3) all++; if (hi >= 3) one++; if (hi == 0) none++
} END {
    printf "%d tracks: all computer cars >= 3 laps on %d, at least one on %d, none on %d (%s)\n", n, all, one, none, FILENAME
}' "$out"
