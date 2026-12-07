#!/usr/bin/env python3

import argparse, hashlib, os, re, sys

N = 16
REV1 = "6d052e0cca3f2712434efd856f733c03011be41c"
CHECK = "500575e022c2fac448ae6f1f809bd2d6e544b654"
SEALED = "a9509deaa387a7258fa871a83e490b7cfe1113a4f9ea3fae0af04f7c7c1058d45862b470cbb1b56997e852a07ca4be87f93f10f3f13c647c20ab4f16acbe45416ce0922732895fe080f4954904b3ac38d23312f33b8683c83456acf4e6e3d2a62d153e9d715007c632925406f1b4a325d9ea9684fb7fc494331b0a75b6fb58bdafdade30eeb0b96fee6ead8b27c7c5ae4dc7a7c50eb924a0ab43ab87b2564828715397415e33b6ee18b5cd6edef27679a187c8fbd130fc13a0aef67c09201cc58fecf744a6a771f0985b0e915d9868ab69e08518d16b627a219ba1f04d0d55a07990050bf188cb4e9082bf785e9e1cdf3252c26d2eb8b484602c76ac86ae3e73332240ad43cd4477a769e8ca7c9a348f056f1e7c95d8a2799827ec347c49f570f1"


def _rom(rom):
    if len(rom) % 0x4000 == 512:
        rom = rom[512:]
    if hashlib.sha1(rom).hexdigest() != REV1:
        raise ValueError("starbox: not the USA/Europe Rev 1 ROM the game plays")
    return rom


def _stream(rom, n):
    key = hashlib.sha1(b"key:" + rom).hexdigest()
    out = bytearray()
    i = 0
    while len(out) < n:
        out += hashlib.sha1(f"{key}:starbox:{i}".encode()).digest()
        i += 1
    return bytes(out[:n])


def _plain(px):
    pal = []
    for c in px:
        if c not in pal:
            pal.append(c)
    return bytes([len(pal)]) + b"".join(bytes(c) for c in pal) + bytes(pal.index(c) for c in px)


def unseal(rom):
    rom = _rom(rom)
    blob = bytes.fromhex(SEALED)
    raw = bytes(x ^ y for x, y in zip(blob, _stream(rom, len(blob))))
    if hashlib.sha1(raw).hexdigest() != CHECK:
        raise ValueError("starbox: didn't open")
    n = raw[0]
    pal = [tuple(raw[1 + 4 * i:5 + 4 * i]) for i in range(n)]
    idx = raw[1 + 4 * n:]
    return [[pal[idx[y * N + x]] for x in range(N)] for y in range(N)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", required=True)
    ap.add_argument("--seal")
    ap.add_argument("--out")
    a = ap.parse_args()
    rom = _rom(open(a.rom, "rb").read())
    if a.seal:
        from PIL import Image
        im = Image.open(a.seal).convert("RGBA")
        assert im.size == (N, N), im.size
        raw = _plain(list(im.get_flattened_data()))
        blob = bytes(x ^ y for x, y in zip(raw, _stream(rom, len(raw))))
        me = os.path.abspath(__file__)
        src = open(me).read()
        src = re.sub(r'^CHECK = .*$', 'CHECK = "%s"   # (SHA-1 of the plain bytes, written by --seal)'
                     % hashlib.sha1(raw).hexdigest(), src, count=1, flags=re.M)
        src = re.sub(r'^SEALED = .*$', 'SEALED = "%s"    # (hex, written by --seal)' % blob.hex(), src, count=1, flags=re.M)
        open(me, "w").write(src)
        print("starbox: sealed", len(blob), "bytes")
    if a.out:
        global SEALED, CHECK
        if a.seal:
            ns = {}
            exec(open(os.path.abspath(__file__)).read().split("def _rom")[0], ns)
            SEALED, CHECK = ns["SEALED"], ns["CHECK"]
        from PIL import Image
        g = unseal(rom)
        im = Image.new("RGBA", (N, N))
        im.putdata([c for row in g for c in row])
        im.save(a.out)
        print("starbox:", a.out)


if __name__ == "__main__":
    sys.exit(main())
