#!/bin/sh
set -e
OUT=${1:?OUT}
MOVIE=${2:-build/route16/e2/play.movie}
ARGS=${3:-build/route16/e2/play.args}
PACK=${PACK:-build/pack/alexkidd16.pack}
mkdir -p "$OUT"
N=$(wc -c < "$MOVIE")
build/bin/akrun --rom build/disasm/rev1.sms --movie "$MOVIE" $(cat "$ARGS") --frames "$N" --fast --trace "$OUT/trace.txt" > /dev/null 2>&1
awk '{s=$2%16; b=(s==7||s==9); if(b && !pb) st=$1; if(!b && pb && $1-st>20) print st, $1; pb=b}' "$OUT/trace.txt" > "$OUT/boxes.txt"
awk '{s=$2%16; if(p==7 && s!=7) print $1; p=s}' "$OUT/trace.txt" > "$OUT/closes.txt"
F=""
while read a b; do F="$F,$((a-12)),$((a+40)),$(((a+b)/2)),$((b-20)),$((b+12))"; done < "$OUT/boxes.txt"
for e in $(cat "$OUT/closes.txt"); do F="$F,$((e-4))-$((e+16))"; done
build/bin/akrun --rom build/disasm/rev1.sms --movie "$MOVIE" $(cat "$ARGS") --frames "$N" --fast --warm 240 --gl --aspect 2.3333 \
  --size 840x360 --art "$PACK" --out "$OUT" --shot "${F#,}" > "$OUT/akrun.log" 2>&1
python3 -I - "$OUT" <<'PY'
import sys, numpy as np
from PIL import Image
D = sys.argv[1]
W = 96 * 840 // 448
def pic(f): return np.array(Image.open('%s/gl_%05d.png' % (D, f)).convert('RGB')).astype(int)
def wings(x): return np.concatenate([x[:, :W], x[:, -W:]], axis=1)
for l in open(D + '/boxes.txt'):
    a, b = map(int, l.split())
    fs = [a - 12, a + 40, (a + b) // 2, b - 20, b + 12]
    ims = [pic(f) for f in fs]
    ch = [round((np.abs(wings(x) - wings(ims[0])).max(axis=2) > 40).mean() * 100, 1) for x in ims[1:]]
    print('box %d-%d: wings changed %% (start mid end after): %s' % (a, b, ch))
    im = Image.new('RGB', (840 * 5, 360))
    for k, x in enumerate(ims): im.paste(Image.fromarray(x.astype('uint8')), (k * 840, 0))
    im.save('%s/ev_%d.png' % (D, a))
for l in open(D + '/closes.txt'):
    e = int(l)
    fs = list(range(e - 4, e + 17))
    ims = [pic(f) for f in fs]
    def d(p, q): return (np.abs(p - q).max(axis=2) > 48).mean() * 100
    def flat(x):
        q = x.reshape(-1, 3)
        _, n = np.unique(q, axis=0, return_counts=True)
        return n.max() / len(q)
    fl = [flat(x) for x in ims]
    bad = [fs[k] for k in range(1, len(fs) - 1)
           if (d(ims[k - 1], ims[k]) > 3 and d(ims[k], ims[k + 1]) > 3 and d(ims[k - 1], ims[k + 1]) < d(ims[k - 1], ims[k]) / 3)
           or fl[k] > max(fl[k - 1], fl[k + 1]) + 0.25]
    print('close %d: %s' % (e, ('FLASH at %s' % bad) if bad else 'ok'))
PY
