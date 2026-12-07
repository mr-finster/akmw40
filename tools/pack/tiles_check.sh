#!/bin/bash
cd "$(dirname "$0")/../.."
export AK_NO_SWAY=1
O=$1; mkdir -p $O
P="--press 200:1:5 --press 400:1:5 --press 600:2:5 --press 640:R:1400"; for f in $(seq 660 12 2000); do P="$P --press $f:1:3"; done; for f in $(seq 680 45 2000); do P="$P --press $f:2:14"; done
for L in $(seq 1 17); do
  mkdir -p $O/$L $O/$L/plain
  AK_FAR_DUMP=1 build/bin/akrun --rom build/disasm/rev1.sms --level $L --frames 1701 --art build/pack/alexkidd16.pack --shot 760,1200,1700 $P --out $O/$L >/dev/null 2>&1 &
  AK_FAR_DUMP=1 build/bin/akrun --rom build/disasm/rev1.sms --level $L --frames 1701 --shot 760,1200,1700 $P --out $O/$L/plain >/dev/null 2>&1 &
done; wait
python3 - "$O" <<'PY'
import sys, numpy as np
from PIL import Image
O = sys.argv[1]
bad = 0
for L in range(1, 18):
    out = []
    for f in (760, 1200, 1700):
        o = np.array(Image.open(f'{O}/{L}/plain/tiles_{f:05d}.png').convert('RGB')).astype(int)
        far = np.array(Image.open(f'{O}/{L}/far_{f:05d}.png').convert('L')) > 128
        if far.all() or not far.any():
            out.append('-'); continue
        cols, inv = np.unique(o.reshape(-1, 3), axis=0, return_inverse=True)
        inv = inv.reshape(o.shape[:2])
        share = np.array([far[inv == i].mean() for i in range(len(cols))])
        cloud = {(255, 255, 255), (0, 170, 255), (255, 255, 0), (255, 255, 170), (255, 170, 0)}
        n = sum(int((far & (inv == i)).sum()) for i in range(len(cols))
                if share[i] < 0.5 and tuple(int(v) for v in cols[i]) not in cloud)
        out.append(str(n)); bad += n > 0
    print('L%-2d %s' % (L, '  '.join('%6s' % x for x in out)))
print('frames with see-through tile pixels:', bad)
PY
