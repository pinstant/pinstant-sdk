#!/usr/bin/env python3
"""Original art for the Atari 2600 engine and its system entry
(PLATFORM_PLAN.md 4a / 6e sizes), drawn from scratch: a black ribbed
console top, a procedural woodgrain band, rainbow stripes and a joystick /
console silhouette. No Atari logo, trademark artwork or photos.

    python art/make_art.py [--out media]

Writes <out>/{icon,hero,logo,card,cover}.png (the engine's own art) and
<out>/systems/atari2600/{icon,hero,logo,card}.png (the system's art). The
default art of the package (`pin package`); `--art official` uses
art/make_official_art.py instead. Needs Pillow + numpy.
Fonts: art/fonts/RussoOne-Regular.ttf (SIL OFL 1.1).

SPDX-License-Identifier: MIT (this script and the images it makes)
"""
import argparse
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.dirname(HERE)
FONT = os.path.join(HERE, 'fonts', 'RussoOne-Regular.ttf')
# our own stripe palette (warm to cool)
STRIPES = [(214, 64, 36), (232, 120, 30), (240, 176, 40), (120, 176, 60), (40, 140, 170), (70, 80, 170)]


def ribs(w, h, seed=1):
    """Black plastic with horizontal ribs."""
    y = np.arange(h)[:, None]
    period = 26
    t = (y % period) / period
    v = 14 + 10 * np.clip(np.sin(t * np.pi * 2) * 1.6, -1, 1) + (t > 0.85) * 10
    rng = np.random.default_rng(seed)
    v = v + rng.normal(0, 1.2, (h, w))
    v = np.clip(v, 0, 255)
    return Image.fromarray(np.dstack([v, v, v * 1.05]).clip(0, 255).astype(np.uint8))


def wood(w, h, seed=2):
    """Procedural woodgrain: stretched noise + ring bands."""
    rng = np.random.default_rng(seed)
    small = rng.random((max(2, h // 6), max(2, w // 160)))
    n = np.array(Image.fromarray((small * 255).astype(np.uint8)).resize((w, h), Image.BICUBIC)) / 255.0
    fine = rng.random((h, max(2, w // 40)))
    fine = np.array(Image.fromarray((fine * 255).astype(np.uint8)).resize((w, h), Image.BICUBIC)) / 255.0
    y = np.arange(h)[:, None] / h
    rings = np.sin((y * 9 + n * 2.2) * np.pi * 2) * 0.5 + 0.5
    g = 0.55 * rings + 0.3 * fine + 0.15 * n
    base = np.array([112, 62, 30], float)
    light = np.array([176, 108, 58], float)
    img = base + (light - base) * g[..., None]
    return Image.fromarray(img.clip(0, 255).astype(np.uint8))


def stripes(draw, x0, y, x1, thick, vertical=False):
    for i, c in enumerate(STRIPES):
        if vertical:
            draw.rectangle([y + i * thick, x0, y + (i + 1) * thick - 1, x1], fill=c)
        else:
            draw.rectangle([x0, y + i * thick, x1, y + (i + 1) * thick - 1], fill=c)


def joystick(size, color=(18, 18, 20), accent=(200, 40, 30)):
    """Joystick silhouette (square base, stick, red button) on transparent."""
    s = size
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    b = int(s * 0.12)
    d.rounded_rectangle([b, int(s * 0.52), s - b, s - b], radius=int(s * 0.08), fill=color + (255,))
    d.rounded_rectangle([b + 6, int(s * 0.52) + 6, s - b - 6, s - b - 6], radius=int(s * 0.07),
                        outline=(60, 60, 64, 255), width=max(2, s // 120))
    cx = s // 2
    d.ellipse([cx - int(s * 0.16), int(s * 0.62), cx + int(s * 0.16), int(s * 0.80)], fill=(34, 34, 38, 255))
    d.rounded_rectangle([cx - int(s * 0.045), int(s * 0.16), cx + int(s * 0.045), int(s * 0.72)],
                        radius=int(s * 0.04), fill=color + (255,))
    d.ellipse([cx - int(s * 0.075), int(s * 0.10), cx + int(s * 0.075), int(s * 0.25)], fill=color + (255,))
    d.ellipse([b + int(s * 0.06), int(s * 0.56), b + int(s * 0.18), int(s * 0.64)], fill=accent + (255,))
    return im


def console(w):
    """Side-on console silhouette: ribbed black top, wood front, switches."""
    h = int(w * 0.42)
    im = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    top = ribs(w, int(h * 0.55), 7).convert('RGBA')
    mask = Image.new('L', (w, h), 0)
    md = ImageDraw.Draw(mask)
    md.polygon([(int(w * 0.06), int(h * 0.12)), (int(w * 0.94), int(h * 0.12)), (w - 1, int(h * 0.55)),
                (w - 1, h - 1), (0, h - 1), (0, int(h * 0.55))], fill=255)
    body = Image.new('RGBA', (w, h), (16, 16, 18, 255))
    body.paste(top, (0, int(h * 0.02)))
    front = wood(int(w * 0.98), int(h * 0.30), 5).convert('RGBA')
    body.paste(front, (int(w * 0.01), int(h * 0.60)))
    d = ImageDraw.Draw(body)
    for i in range(6):   # switches
        x = int(w * (0.12 + i * 0.07 + (0.34 if i >= 3 else 0)))
        d.rounded_rectangle([x, int(h * 0.0), x + int(w * 0.03), int(h * 0.30)], radius=4, fill=(150, 150, 156, 255))
    im.paste(body, (0, 0), mask)
    return im


def font(sz):
    return ImageFont.truetype(FONT, sz)


def make_hero(w=1920, h=620):
    im = ribs(w, h).convert('RGB')
    band_y, band_h = int(h * 0.30), int(h * 0.36)
    im.paste(wood(w, band_h), (0, band_y))
    d = ImageDraw.Draw(im)
    stripes(d, 0, band_y + band_h, w, 9)
    js = joystick(int(h * 0.92))
    im.paste(js, (int(w * 0.70), int(h * 0.04)), js)
    return im


def make_card(w=1280, h=720, title=True):
    im = ribs(w, h, 3).convert('RGB')
    band_y, band_h = int(h * 0.44), int(h * 0.28)
    im.paste(wood(w, band_h, 4), (0, band_y))
    d = ImageDraw.Draw(im)
    stripes(d, 0, band_y + band_h, w, 8)
    js = joystick(int(h * 0.62))
    im.paste(js, (int(w * 0.66), int(h * 0.30)), js)
    if title:
        f = font(int(h * 0.15))
        d.text((int(w * 0.06), int(h * 0.12)), 'ATARI 2600', font=f, fill=(236, 232, 224))
    return im


def make_icon(s=512):
    im = ribs(s, s, 9).convert('RGB')
    im.paste(wood(s, int(s * 0.30), 13), (0, int(s * 0.52)))
    d = ImageDraw.Draw(im)
    stripes(d, 0, int(s * 0.82), s, 10)
    js = joystick(int(s * 0.80))
    im.paste(js, ((s - js.width) // 2, int(s * 0.06)), js)
    return im


def make_logo():
    f = font(220)
    txt = 'ATARI 2600'
    l, t, r, b = f.getbbox(txt)
    w, h = r - l + 40, b - t + 70
    im = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.text((20 - l + 6, 10 - t + 6), txt, font=f, fill=(0, 0, 0, 150))
    d.text((20 - l, 10 - t), txt, font=f, fill=(240, 236, 228, 255))
    th = 9
    for i, c in enumerate(STRIPES):
        d.rectangle([20, h - 6 * th - 4 + i * th, w - 20, h - 6 * th - 4 + (i + 1) * th - 1], fill=c + (255,))
    im = im.crop(im.getbbox())
    im.thumbnail((1280, 400), Image.LANCZOS)
    return im


def make_cover(w=600, h=900):
    im = ribs(w, h, 11).convert('RGB')
    im.paste(wood(w, int(h * 0.20), 12), (0, int(h * 0.52)))
    d = ImageDraw.Draw(im)
    stripes(d, 0, int(h * 0.72), w, 10)
    js = joystick(int(w * 0.62))
    im.paste(js, ((w - js.width) // 2, int(h * 0.20)), js)
    f = font(84)
    tw = d.textlength('ATARI', font=f)
    d.text(((w - tw) / 2, int(h * 0.05)), 'ATARI', font=f, fill=(236, 232, 224))
    f2 = font(64)
    tw = d.textlength('2600', font=f2)
    d.text(((w - tw) / 2, int(h * 0.80)), '2600', font=f2, fill=(236, 232, 224))
    return im


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(PORT, 'media'))
    a = ap.parse_args()
    sysdir = os.path.join(a.out, 'systems', 'atari2600')
    os.makedirs(sysdir, exist_ok=True)
    # the icon is the shared pinstant system-icon style (art/system-icon.png,
    # from design/pinstant-ds/system-icons/gen_system_icons.py)
    icon = Image.open(os.path.join(HERE, 'system-icon.png')).convert('RGB')
    art = {'icon': icon, 'hero': make_hero(), 'logo': make_logo(), 'card': make_card(),
           'cover': make_cover()}
    for k, im in art.items():
        im.save(os.path.join(a.out, k + '.png'), optimize=True)
        if k != 'cover':
            im.save(os.path.join(sysdir, k + '.png'), optimize=True)
        print('art: %s %dx%d' % (k, im.width, im.height))


if __name__ == '__main__':
    main()
