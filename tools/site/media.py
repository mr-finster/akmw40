#!/usr/bin/env python3

import argparse, os, subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'build', 'site')


def ff(*args):
    subprocess.run(['ffmpeg', '-v', 'error', '-y', *args], check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('trailer', nargs='?', default=os.path.join(ROOT, 'build', 'trailer', 'trailer.mp4'))
    ap.add_argument('--from', dest='t0', type=float, default=14.4)
    ap.add_argument('--to', dest='t1', type=float, default=36.8)
    ap.add_argument('--still', type=float, default=20)
    a = ap.parse_args()
    media = os.path.join(OUT, 'media')
    os.makedirs(media, exist_ok=True)
    os.makedirs(os.path.join(OUT, 'img'), exist_ok=True)
    ff('-i', a.trailer, '-an', '-vf', 'scale=640:360:flags=lanczos,fps=30',
       '-c:v', 'libx264', '-preset', 'slow', '-crf', '28', '-pix_fmt', 'yuv420p', '-movflags', '+faststart',
       os.path.join(media, 'screen.mp4'))
    ff('-i', a.trailer, '-vf', 'scale=1280:-2:flags=lanczos', '-c:v', 'libx264', '-preset', 'slow', '-crf', '26',
       '-c:a', 'aac', '-b:a', '128k', '-movflags', '+faststart', os.path.join(media, 'trailer.mp4'))
    png = os.path.join(media, 'screen.png')
    ff('-ss', str(a.t0), '-i', a.trailer, '-frames:v', '1', '-vf', 'scale=640:360:flags=lanczos', png)
    from PIL import Image
    Image.open(png).save(os.path.join(media, 'screen.webp'), quality=86)
    os.remove(png)
    ff('-ss', str(a.still), '-i', a.trailer, '-frames:v', '1', '-vf', 'scale=1280:720:flags=lanczos',
       '-q:v', '3', os.path.join(media, 'poster.jpg'))
    card = os.path.join(ROOT, 'build', 'trailer', 'in', 'end-card-cta.mp4')
    ff('-ss', '5.2' if os.path.exists(card) else str(a.still), '-i', card if os.path.exists(card) else a.trailer,
       '-frames:v', '1', '-vf', 'scale=1280:720:flags=lanczos', '-q:v', '2', os.path.join(media, 'og.jpg'))
    clean = os.path.join(ROOT, 'build', 'trailer', 'in', 'lockup_red_1x.png')
    card = os.path.join(ROOT, 'build', 'trailer', 'in', 'end-card-cta.mp4')
    if os.path.exists(clean):
        lk = Image.open(clean).convert('RGBA')
        lk.resize((lk.width * 4, lk.height * 4), Image.NEAREST).save(os.path.join(OUT, 'img', 'lockup.png'), optimize=True)
    elif os.path.exists(card):
        grab = os.path.join(media, 'card.png')
        ff('-ss', '0.2', '-i', card, '-frames:v', '1', grab)
        im = Image.open(grab).convert('RGBA')
        box = (im.width * 27 // 100, im.height * 3 // 100, im.width * 73 // 100, im.height * 66 // 100)
        lk = im.crop(box)
        px = lk.load()
        import collections
        sky = collections.Counter(lk.getpixel((x, y))[:3] for x in range(0, lk.width, 7) for y in (0, 1, lk.height - 1))
        keep = set()
        for x in range(lk.width):
            for y in range(lk.height):
                r, g, b, _ = px[x, y]
                if b > r + 20 and b >= g and not (r > 230 and g > 230 and b > 230):
                    px[x, y] = (0, 0, 0, 0)
        last = max(y for y in range(lk.height) for x in range(0, lk.width, 2) if px[x, y][3] and min(px[x, y][:3]) > 200)
        lk = lk.crop((0, 0, lk.width, last + 3))
        lk = lk.crop(lk.getbbox())
        lk.save(os.path.join(OUT, 'img', 'lockup.png'), optimize=True)
        os.remove(grab)
    print('build/site/media: trailer.mp4, screen.mp4, screen.webp, poster.jpg, og.jpg; img/lockup.png')


if __name__ == '__main__':
    main()
