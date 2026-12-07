#!/bin/sh
set -e
OUT=${1:-build/pack}
if [ -z "$PYTHON" ]; then
  if [ ! -x build/venv/bin/python3 ] || ! build/venv/bin/python3 -I -c "import numpy, PIL" 2>/dev/null; then
    echo "make16: setting up build/venv (numpy, Pillow), once"
    python3 -m venv build/venv
    build/venv/bin/python3 -m pip install -q --upgrade pip
    build/venv/bin/python3 -m pip install -q numpy pillow
  fi
  PYTHON=build/venv/bin/python3
fi
AKRUN=${AKRUN:-build/bin/akrun}
ROM=${ROM_FILE:-build/disasm/rev1.sms}
if [ ! -x "$AKRUN" ] || [ ! -f "$ROM" ]; then
  echo "make16: building akrun (make akrun ROM=disasm)"
  make akrun ROM=disasm
fi
if [ ! -x "$AKRUN" ] || [ ! -f "$ROM" ]; then
  echo "make16: no $AKRUN or $ROM: build them first: make akrun ROM=disasm"
  exit 1
fi
mkdir -p "$OUT/dump"
P="--press 200:1:5 --press 400:1:5 --press 600:2:5 --press 640:R:1400"
for f in $(seq 660 12 2000); do P="$P --press $f:1:3"; done
for f in $(seq 680 45 2000); do P="$P --press $f:2:14"; done
SH=$(seq -s, 240 20 2000)
for L in $(seq 1 17); do
  mkdir -p "$OUT/dump/l$L" "$OUT/dump/map$L"
  "$AKRUN" --rom "$ROM" --level $L --frames 2001 --shot "$SH" --dump-art "$OUT/dump/l$L" --dump-map-art "$OUT/dump/map$L" \
    $P --out "$OUT/dump/l$L" >"$OUT/dump/akrun_l$L.log" 2>&1 &
done
mkdir -p "$OUT/dump/shop"
"$AKRUN" --rom "$ROM" --level 10 --frames 1000 --shot 800,850,900,950,999 --dump-art "$OUT/dump/shop" --press 200:1:5 \
  --press 400:1:5 --press 600:2:5 --press 640:R:40 --press 700:U:300 --out "$OUT/dump/shop" >"$OUT/dump/akrun_shop.log" 2>&1 &
mkdir -p "$OUT/dump/tablet"
"$AKRUN" --rom "$ROM" --level 1 --frames 951 --shot 950 --dump-art "$OUT/dump/tablet" --poke 700:c04e:01 \
  --press 200:1:5 --press 400:1:5 --press 600:2:5 --press 800:P:1 --press 850:R:22 --press 900:1:3 \
  --out "$OUT/dump/tablet" >"$OUT/dump/akrun_tablet.log" 2>&1 &
mkdir -p "$OUT/dump/items"
IT=""
for a in c046 c047 c048 c049 c04a c04b c04c c04d c04e c04f; do IT="$IT --poke 700:$a:01"; done
"$AKRUN" --rom "$ROM" --level 1 --frames 901 --shot 900 --dump-art "$OUT/dump/items" $IT \
  --press 200:1:5 --press 400:1:5 --press 600:2:5 --press 800:P:1 \
  --out "$OUT/dump/items" >"$OUT/dump/akrun_items.log" 2>&1 &
wait
if [ ! -f "$OUT/dump/items/f00900_bg.png" ]; then
  echo "make16: the pause map's inventory wasn't dumped; akrun said:"; tail -5 "$OUT/dump/akrun_items.log"; exit 1
fi
if [ ! -f "$OUT/dump/tablet/f00950_bg.png" ]; then
  echo "make16: the Hirotta Stone's close-up wasn't dumped; akrun said:"; tail -5 "$OUT/dump/akrun_tablet.log"; exit 1
fi
for L in $(seq 1 17); do
  n=$(ls "$OUT/dump/l$L" 2>/dev/null | grep -c '_bg.png$' || true)
  if [ "$n" -lt 80 ]; then
    echo "make16: level $L dumped $n of 89 screens; akrun said:"; tail -5 "$OUT/dump/akrun_l$L.log"
    bad=1
  fi
done
if [ -n "$bad" ]; then echo "make16: stopping: some levels weren't dumped"; exit 1; fi
rm -f "$OUT"/dump/l*/shot_*.png "$OUT"/dump/shop/shot_*.png "$OUT"/dump/tablet/shot_*.png "$OUT"/dump/items/shot_*.png
"$PYTHON" -I tools/pack/enhance16.py --palette-out "$OUT/colours.txt" "$OUT"/dump/l* "$OUT"/dump/shop "$OUT"/dump/map* "$OUT/redraw" > "$OUT/pairs.txt"
"$PYTHON" -I tools/pack/backdrops.py "$OUT/dump" "$OUT/backdrops"
"$PYTHON" -I tools/pack/liquids.py "$ROM" "$OUT/dump" "$OUT/colours.txt" "$OUT/liquids"
"$PYTHON" -I tools/pack/clouds.py "$OUT/dump" "$OUT/liquids/tiles"
"$PYTHON" -I tools/pack/tablet.py "$OUT/dump/tablet" "$OUT/colours.txt" "$OUT/tablet"
"$PYTHON" -I tools/pack/items.py "$OUT/dump/items" "$OUT/colours.txt" "$OUT/liquids/tiles"
"$PYTHON" -I tools/pack/bricks17.py "$OUT/liquids/tiles"
"$PYTHON" -I tools/pack/hall14.py "$OUT/dump" "$OUT/liquids/tiles"
"$PYTHON" -I tools/pack/map_edits_h.py --check
set -f; OLDIFS=$IFS; IFS='
'
set -- $(grep _bg.png "$OUT/pairs.txt")
IFS=$OLDIFS; set +f
"$PYTHON" -I tools/pack/make_pack.py --out "$OUT/alexkidd16.pack" --palette "$OUT/colours.txt" --backdrops "$OUT/backdrops" \
  --tiles "$OUT/liquids/tiles" --edits tools/pack/map_edits.txt --liquid "$OUT/tablet/tablet.png:$(cat "$OUT/tablet/keys.txt")" "$@"
if [ -d build/bin ]; then
  cp "$OUT/alexkidd16.pack" build/bin/alexkidd16.pack
  echo "make16: copied to build/bin/alexkidd16.pack"
fi
