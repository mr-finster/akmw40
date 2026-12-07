#!/bin/sh
set -e
D=${1:?OUT}
M=${2:-build/route16/e2}
N=${3:-$(stat -c %s "$M/play.movie")}
[ $# -ge 3 ] && shift 3 || shift $#
mkdir -p "$D/pics"
A=""
[ -f "$M/play.args" ] && A=$(cat "$M/play.args")
S=$(seq -s, 1500 1500 $((N - 1)))
AK_SNAP_DEBUG=1 build/bin/akrun --rom build/disasm/rev1.sms --movie "$M/play.movie" $A "$@" --frames "$N" --gl \
    --size 160x100 --shot "${S:+$S,}$((N - 1))" --out "$D/pics" > "$D/log.txt" 2> "$D/err.txt"
rm -rf "$D/pics"
grep '^snap:' "$D/err.txt" > "$D/snaps.txt" || true
grep 'camera snaps' "$D/log.txt" || true
n=$(wc -l < "$D/snaps.txt")
if [ "$n" -gt 0 ]; then
    head -20 "$D/snaps.txt"
    exit 1
fi
