#!/usr/bin/env python3
"""Original art for the Game Boy engine and its two system entries (gb,
gbc), PLATFORM_PLAN.md 4a / 6e sizes. Drawn from scratch: an LCD dot-matrix
pattern in the four classic greens (gb) or in colours (gbc), the system name
in Russo One, and the shared pinstant system icons (art/system-icon-gb.png,
art/system-icon-gbc.png from design/pinstant-ds/system-icons). No Nintendo
logos, trademark artwork or photos.

    python art/make_art.py [--out media]

Writes <out>/{icon,hero,logo,card,cover}.png (the engine's own art) and
<out>/systems/{gb,gbc}/{icon,hero,logo,card}.png. The default art of the
package; `--art official` uses art/make_official_art.py. Needs Pillow+numpy.

SPDX-License-Identifier: MIT (this script and the images it makes)
"""
import argparse
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.dirname(HERE)
FONT = os.path.join(HERE, 'fonts', 'RussoOne-Regular.ttf')
GREENS = [(15, 56, 15), (48, 98, 48), (139, 172, 15), (155, 188, 15)]
COLOURS = [(20, 18, 40), (52, 176, 165), (242, 193, 78), (226, 72, 110), (98, 92, 190)]
SYS = {
    'gb': {'name': 'GAME BOY', 'pal': GREENS, 'ink': (210, 230, 140), 'icon': 'system-icon-gb.png'},
    'gbc': {'name': 'GAME BOY COLOR', 'pal': COLOURS, 'ink': (245, 240, 230), 'icon': 'system-icon-gbc.png'},
}


def font(sz):
    return ImageFont.truetype(FONT, sz)


def dots(w, h, pal, seed, cell=24):
    """An LCD dot matrix: square dots with gaps, shades from a smooth noise
    field, darkened towards the left so text stays readable."""
    rng = np.random.default_rng(seed)
    gw, gh = w // cell + 2, h // cell + 2
    small = rng.random((max(2, gh // 4), max(2, gw // 4)))
    field = np.array(Image.fromarray((small * 255).astype(np.uint8)).resize((gw, gh), Image.BICUBIC)) / 255.0
    ramp = np.linspace(0.15, 1.0, gw)[None, :]
    lvl = np.clip(field * 0.7 + ramp * 0.5 - 0.2, 0, 0.999)
    im = Image.new('RGB', (w, h), pal[0])
    d = ImageDraw.Draw(im)
    n = len(pal)
    for gy in range(gh):
        for gx in range(gw):
            c = pal[int(lvl[gy, gx] * n)]
            x, y = gx * cell, gy * cell
            d.rounded_rectangle([x + 2, y + 2, x + cell - 3, y + cell - 3], radius=3, fill=c)
    # dim the whole thing so the icon and the name stand out
    return Image.blend(im, Image.new('RGB', (w, h), pal[0]), 0.6)


def icon_tile(key, size):
    im = Image.open(os.path.join(HERE, SYS[key]['icon'])).convert('RGB').resize((size, size), Image.LANCZOS)
    mask = Image.new('L', (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, size - 1, size - 1], radius=size // 8, fill=255)
    out = Image.new('RGBA', (size, size))
    out.paste(im, (0, 0), mask)
    return out


def text_block(draw, xy, text, size, fill, max_w):
    f = font(size)
    while f.getlength(text) > max_w and size > 20:
        size -= 4
        f = font(size)
    x, y = xy
    draw.text((x + 6, y + 6), text, font=f, fill=(0, 0, 0))
    draw.text((x, y), text, font=f, fill=fill)


def make_hero(key, w=1920, h=620):
    s = SYS[key]
    im = dots(w, h, s['pal'], 3 if key == 'gb' else 5)
    t = icon_tile(key, 480)
    im.paste(t, (w - 480 - 160, (h - 480) // 2), t)
    return im


def make_card(key, w=1280, h=720):
    s = SYS[key]
    im = dots(w, h, s['pal'], 7 if key == 'gb' else 9)
    t = icon_tile(key, 440)
    im.paste(t, (w - 440 - 80, (h - 440) // 2), t)
    d = ImageDraw.Draw(im)
    words = s['name'].split()
    lines = [' '.join(words[:2]), ' '.join(words[2:])] if len(words) > 2 else [s['name']]
    for i, l in enumerate(lines):
        text_block(d, (70, 250 + i * 120), l, 104, s['ink'], 620)
    return im


def make_logo(key):
    s = SYS[key]
    f = font(200)
    txt = s['name']
    l, t, r, b = f.getbbox(txt)
    w, h = r - l + 40, b - t + 40
    im = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.text((20 - l + 8, 10 - t + 8), txt, font=f, fill=(0, 0, 0, 160))
    if key == 'gbc':                       # each letter of COLOR in its own colour
        x = 20 - l
        for i, ch in enumerate(txt):
            c = (245, 240, 230) if i < 9 else COLOURS[1 + (i - 9) % 4]
            d.text((x, 10 - t), ch, font=f, fill=c + (255,))
            x += f.getlength(ch)
    else:
        d.text((20 - l, 10 - t), txt, font=f, fill=s['ink'] + (255,))
    im = im.crop(im.getbbox())
    im.thumbnail((1280, 400), Image.LANCZOS)
    return im


def make_cover(w=600, h=900):
    im = dots(w, h, GREENS, 11)
    t = icon_tile('gb', 420)
    im.paste(t, ((w - 420) // 2, 300), t)
    d = ImageDraw.Draw(im)
    f = font(76)
    for i, l in enumerate(('GAME BOY', 'ENGINE')):
        tw = d.textlength(l, font=f)
        d.text(((w - tw) / 2 + 5, 70 + i * 100 + 5), l, font=f, fill=(0, 0, 0))
        d.text(((w - tw) / 2, 70 + i * 100), l, font=f, fill=GREENS[3])
    return im


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(PORT, 'media'))
    a = ap.parse_args()
    for key in SYS:
        sysdir = os.path.join(a.out, 'systems', key)
        os.makedirs(sysdir, exist_ok=True)
        art = {'icon': Image.open(os.path.join(HERE, SYS[key]['icon'])).convert('RGB'),
               'hero': make_hero(key), 'logo': make_logo(key), 'card': make_card(key)}
        for k, im in art.items():
            im.save(os.path.join(sysdir, k + '.png'), optimize=True)
            if key == 'gb':
                im.save(os.path.join(a.out, k + '.png'), optimize=True)
            print('art: %s %s %dx%d' % (key, k, im.width, im.height))
    make_cover().save(os.path.join(a.out, 'cover.png'), optimize=True)
    print('art: cover 600x900')


if __name__ == '__main__':
    main()
