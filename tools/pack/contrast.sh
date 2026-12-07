#!/bin/bash
cd "$(dirname "$0")/../.."
O=$1; mkdir -p $O
P="--press 200:1:5 --press 400:1:5 --press 600:2:5 --press 640:R:1400"; for f in $(seq 660 12 2000); do P="$P --press $f:1:3"; done; for f in $(seq 680 45 2000); do P="$P --press $f:2:14"; done
for L in $(seq 1 17); do mkdir -p $O/$L; build/bin/akrun --rom build/disasm/rev1.sms --level $L --frames 1201 --gl --fx off --aspect 1.3333 --size 256x192 --art build/pack/alexkidd16.pack --shot 760,1200 $P --out $O/$L >/dev/null 2>&1 & done; wait
python3 -I tools/pack/contrast2.py "$O"
