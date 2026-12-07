import sys, numpy as np
from PIL import Image
O = sys.argv[1]
def lum(a): return a[..., 0] * 0.299 + a[..., 1] * 0.587 + a[..., 2] * 0.114
print("level: median colour distance across the playfield's edge, by third of the screen (top, middle, bottom)")
for L in range(1, 18):
    out = []
    for third in range(3):
        ds = []
        for f in (760, 1200):
            o = np.array(Image.open(f'{O}/{L}/shot_{f:05d}.png').convert('RGB')).astype(int)
            G = np.array(Image.open(f"{O}/{L}/gl_{f:05d}.png").convert("RGB")).astype(float); g = lum(G)
            v, n = np.unique(o.reshape(-1, 3), axis=0, return_counts=True)
            bg = (o == v[n.argmax()]).all(-1)
            y0, y1 = third * 64, third * 64 + 64
            for dy, dx in ((0, 1), (1, 0)):
                a, b = bg[y0:y1 - dy, :256 - dx], bg[y0 + dy:y1, dx:]
                ga, gb = g[y0:y1 - dy, :256 - dx], g[y0 + dy:y1, dx:]
                m = a != b
                ds += list(np.sqrt(((G[y0:y1 - dy, :256 - dx] - G[y0 + dy:y1, dx:]) ** 2).sum(-1))[m])
        out.append("%5.0f (%4d)" % (np.median(ds), len(ds)) if len(ds) > 40 else "    -       ")
    print("L%-2d %s" % (L, "  ".join(out)))
