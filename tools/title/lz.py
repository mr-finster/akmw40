def compress(data):
    data = bytes(data)
    out, lit = bytearray(), bytearray()
    chains = {}
    i, n = 0, len(data)

    def flush():
        while lit:
            k = min(128, len(lit))
            out.append(k - 1)
            out.extend(lit[:k])
            del lit[:k]

    while i < n:
        best_len, best_d = 0, 0
        if i + 3 <= n:
            key = data[i:i + 3]
            for j in reversed(chains.get(key, [])[-256:]):
                d = i - j
                if d > 65535:
                    break
                L = 0
                while L < 130 and i + L < n and data[j + L] == data[i + L]:
                    L += 1
                if L > best_len:
                    best_len, best_d = L, d
                    if L == 130:
                        break
        if best_len >= 3:
            flush()
            out.append(0x80 | (best_len - 3))
            out += bytes([best_d & 255, best_d >> 8])
            step = best_len
        else:
            lit.append(data[i])
            step = 1
        for k in range(i, min(i + step, n - 2)):
            chains.setdefault(data[k:k + 3], []).append(k)
        i += step
    flush()
    return bytes(out)


def decompress(src):
    out = bytearray()
    i = 0
    while i < len(src):
        t = src[i]
        i += 1
        if t & 0x80:
            L, d = (t & 0x7f) + 3, src[i] | (src[i + 1] << 8)
            i += 2
            for _ in range(L):
                out.append(out[-d])
        else:
            out += src[i:i + t + 1]
            i += t + 1
    return bytes(out)
