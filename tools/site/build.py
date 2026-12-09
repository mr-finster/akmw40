#!/usr/bin/env python3

import argparse, datetime, json, os, shutil, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'build', 'site')
REPO = 'https://github.com/mr-finster/akmw40'
README_MEDIA = ('trailer.png', 'art-flip.gif', 'widescreen.gif', 'rewind.gif', 'miracle-run.gif', 'arena-trap.gif',
                'sixteen-bit.gif', 'title.png', 'tablet.png', 'gold-cartridge.jpg', 'art-steps.png', 'art-tile-zoom.png',
                'backdrop-layers.gif')
FILES = {'%WIN_FILE%': 'AlexKidd-windows.zip', '%MAC_FILE%': 'AlexKidd-mac.zip',
         '%LINUX_FILE%': 'AlexKidd-linux-x86_64.tar.gz', '%ARM_FILE%': 'AlexKidd-linux-arm64.tar.gz',
         '%AND_FILE%': 'AlexKidd-android.apk'}

MEDIA = ('media/trailer.mp4', 'media/screen.mp4', 'media/screen.webp', 'media/poster.jpg', 'media/og.jpg', 'img/lockup.png')


def clear():
    keep = {os.path.normpath(f) for f in MEDIA}
    for d, dirs, files in os.walk(OUT, topdown=False):
        for f in files:
            full = os.path.join(d, f)
            if os.path.relpath(full, OUT) not in keep:
                os.remove(full)
        for sub in dirs:
            full = os.path.join(d, sub)
            if os.path.islink(full):
                os.remove(full)
            elif not os.listdir(full):
                os.rmdir(full)


REFHIT = '''// The page pings /_refhit on its own origin; this passes the reading on server-side.
const SITE = "akmw40.pages.dev";
export async function onRequest(ctx) {
  const url = new URL(ctx.request.url);
  const res = new Response(null, { status: 204, headers: { "cache-control": "no-store" } });
  if (url.hostname !== SITE || !ctx.env.REF_KEY) return res;
  const q = new URLSearchParams({ s: SITE, r: url.searchParams.get("r") || "", k: ctx.env.REF_KEY });
  ctx.waitUntil(fetch(%s + q).catch(() => {}));
  return res;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--url', default='https://akmw40.pages.dev')
    ap.add_argument('--version', default=None)
    ap.add_argument('--youtube', default='')
    ap.add_argument('--soon', action='store_true', help='before the release: no downloads yet (the button plays the trailer)')
    ap.add_argument('--rom', default=os.path.join(ROOT, 'build', 'disasm', 'rev1.sms'))
    a = ap.parse_args()
    if not a.version:
        r = subprocess.run(['git', 'describe', '--tags', '--abbrev=0'], cwd=ROOT, capture_output=True, text=True)
        a.version = r.stdout.strip() or 'preview'
    for f in MEDIA:
        if not os.path.exists(os.path.join(OUT, f)):
            raise SystemExit(f'missing build/site/{f} (tools/site/media.py makes it)')
    clear()
    rm = os.path.join(ROOT, 'build', 'readme_media')
    names = sorted(f for f in (os.listdir(rm) if os.path.isdir(rm) else []) if f.endswith(('.gif', '.png', '.jpg')))
    for need in README_MEDIA:
        if need not in names:
            raise SystemExit(f'missing build/readme_media/{need} (the README shows it from the site)')
    os.makedirs(os.path.join(OUT, 'readme'), exist_ok=True)
    for f in README_MEDIA:
        shutil.copy(os.path.join(rm, f), os.path.join(OUT, 'readme', f))
    gh = REPO + '/releases/latest/download/'
    shutil.rmtree(os.path.join(ROOT, 'functions'), ignore_errors=True)
    ref_file = os.path.join(ROOT, '.refhit-url')
    ref = os.environ.get('AKMW_REF_URL') or (open(ref_file).read().strip() if os.path.exists(ref_file) else '')
    if ref:
        os.makedirs(os.path.join(ROOT, 'functions'), exist_ok=True)
        open(os.path.join(ROOT, 'functions', '_refhit.js'), 'w').write(REFHIT % json.dumps(ref + '?'))
    else:
        print('no .refhit-url (or AKMW_REF_URL): no referrer Function written')
    open(os.path.join(OUT, '_redirects'), 'w').write(''.join(f'/downloads/{f} {gh}{f} 302\n' for f in FILES.values()))
    open(os.path.join(OUT, '404.html'), 'w').write('<!doctype html><meta charset="utf-8"><title>Not found</title>'
        '<p style="font:16px sans-serif;padding:2em">Not found. <a href="/">Alex Kidd in Miracle World: 40 Year Edition</a></p>\n')
    img = os.path.join(OUT, 'img')
    subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'release', 'make_icon.py'), '--rom', a.rom, img], check=True)
    subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'site', 'icons.py'), '--rom', a.rom, '--out', os.path.join(img, 'icons')],
                   check=True)
    from PIL import Image
    icon = Image.open(os.path.join(img, 'icon.png')).convert('RGBA')
    icon.resize((64, 64), Image.NEAREST).save(os.path.join(img, 'icon-64.png'), optimize=True)
    icon.resize((16, 16), Image.NEAREST).resize((192, 192), Image.NEAREST).save(os.path.join(img, 'icon-180.png'), optimize=True)
    icon.resize((32, 32), Image.NEAREST).save(os.path.join(img, 'icon-32.png'), optimize=True)
    shutil.copy(os.path.join(img, 'AlexKidd.ico'), os.path.join(OUT, 'favicon.ico'))
    page = open(os.path.join(ROOT, 'tools', 'site', 'index.html')).read()
    today = datetime.date.today()
    subs = {'%SITE_URL%': a.url.rstrip('/'), '%VERSION%': a.version, '%DATE%': f'{today:%b} {today.day} {today.year}',
            '%REPO%': REPO, '%YOUTUBE_ID%': a.youtube, **FILES}
    for k, v in FILES.items():
        subs[k.replace('_FILE%', '_URL%')] = gh + v
    for k, v in subs.items():
        page = page.replace(k, v)
    if a.soon:
        i = page.index('<div class="cta" id="cta">'); j = page.index('<nav class="more"', i)
        page = (page[:i] + '<div class="cta" id="cta"><button class="get" data-watch aria-label="Coming soon: watch the trailer">'
                '<img class="si" src="img/icons/bag.png" alt="" width="18" height="18">Coming soon</button></div>\n  ' + page[j:])
        page = page.replace(REPO + '/issues', 'https://github.com/mr-finster').replace(REPO, 'https://github.com/mr-finster')
        page = page.replace('<p><b>' + a.version + '</b> &middot; ', '<p><b>Coming soon</b> &middot; ')
    open(os.path.join(OUT, 'index.html'), 'w').write(page)
    with open(os.path.join(ROOT, 'tools', 'site', '_headers')) as f:
        open(os.path.join(OUT, '_headers'), 'w').write(f.read())
    web = os.path.join(ROOT, 'build', 'web', 'out')
    if os.path.isfile(os.path.join(web, 'alexkidd.wasm')):
        os.makedirs(os.path.join(OUT, 'play'), exist_ok=True)
        for f in ('index.html', 'alexkidd.js', 'alexkidd.wasm'):
            shutil.copy(os.path.join(web, f), os.path.join(OUT, 'play', f))
        print('build/site/play: the browser build')
    print('build/site: ready (%s)' % a.version)


if __name__ == '__main__':
    main()
