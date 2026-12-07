import sys, re, collections
FL = {0x20,0x36,0x2d,0x33,0x4f,0x23,0x2e,0x35,0x30,0x34,0x31,0x32,0x3d,0x40,0x41,0x42}
dxlim = int(sys.argv[2]) if len(sys.argv) > 2 else 24
st = collections.defaultdict(list)
kinds = {}
for line in open(sys.argv[1]):
    m = re.match(r'thing: seed (-?\d+) (\w+) (\d+) level (\d+) screen (\d+),(\d+) kind (\w+) x (\d+) y (\d+)', line)
    if m:
        sd, what, n, L, sr, sc, k, x, y = m.groups()
        st[(int(sd), what, int(n), int(L))].append((int(k,16), int(sc)*256+int(x), int(sr)*192+int(y)))
    m = re.match(r'kind: seed (\d+) stage (\d+) (\w+) level', line)
    if m: kinds[(int(m.group(1)), int(m.group(2)))] = m.group(3)
cnt = collections.Counter(); stages = collections.defaultdict(set); mind = []
for key, ts in st.items():
    fl = [t for t in ts if t[0] in FL]
    clouds = sorted(t[1] for t in fl if t[0] == 0x40)
    for a, b in zip(clouds, clouds[1:]): mind.append(b - a)
    for i in range(len(fl)):
        for j in range(i+1, len(fl)):
            a, b = fl[i], fl[j]
            if abs(a[1]-b[1]) < dxlim and abs(a[2]-b[2]) < 64:
                pair = tuple(sorted((a[0], b[0])))
                cnt[pair] += 1; stages[pair].add(key)
                if pair == (0x40, 0x40) and '-v' in sys.argv:
                    print('clouds', key, kinds.get((key[0], key[2]), ''), a, b)
for p, c in sorted(cnt.items(), key=lambda kv: -kv[1]):
    print('%02x+%02x: %d pairs in %d stages' % (p[0], p[1], c, len(stages[p])))
h = collections.Counter(min(d // 16 * 16, 160) for d in mind)
print('storm cloud neighbour gaps (x, 16 px bins):', sorted(h.items()))
