#!/usr/bin/env python3
"""Official-art variant for the Atari 2600 engine and its system entry
(PLATFORM_PLAN.md 4a / 6e sizes), built from artwork the user supplied in
art/official/ (the user's decision; same policy as the Quake official art):

  user-logo-red.png             red ATARI 2600 wordmark on solid black
  user-logo-chrome-rainbow.png  chrome Fuji + ATARI 2600 + rainbow bar on near-white
  user-hero-wide.png            ribbed black, woodgrain band, rainbow, Fuji + ATARI (1920x1080)

    python art/make_official_art.py [--out art/official-media]

Writes <out>/{icon,hero,logo,card,cover}.png and
<out>/systems/atari2600/{icon,hero,logo,card}.png. Backgrounds are keyed out
by colour distance (soft edges, colour decontaminated), images are only
cropped and downscaled (never stretched; Lanczos).

The OUTPUT is Atari's artwork: "Atari name, logo and artwork (c) Atari
Interactive; used without endorsement." It is NOT committed: art/official/
and art/official-media/ are in .gitignore. Selected with
`pin package --art official` (pin.json build.media_variants); the default
(`--art original`) is art/make_art.py. Needs Pillow + numpy.

SPDX-License-Identifier: MIT (this script only)
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
USER = os.path.join(HERE, 'official')


def load(name):
    p = os.path.join(USER, name)
    if not os.path.isfile(p):
        sys.exit(f'make_official_art: missing {p}')
    return Image.open(p).convert('RGB')


def key_out(im, bg, lo=18.0, hi=90.0):
    """Transparent where the pixel is the background colour `bg`; alpha
    ramps with the colour distance from lo to hi; colours are un-mixed from
    the background so edges don't keep a dark/white fringe."""
    a = np.asarray(im).astype(np.float32)
    bgv = np.array(bg, np.float32)
    dist = np.sqrt(((a - bgv) ** 2).sum(-1))
    alpha = np.clip((dist - lo) / (hi - lo), 0, 1)
    safe = np.maximum(alpha, 1e-3)[..., None]
    fg = np.clip((a - bgv * (1 - alpha[..., None])) / safe, 0, 255)
    out = np.dstack([fg, alpha * 255]).astype(np.uint8)
    img = Image.fromarray(out, 'RGBA')
    return img.crop(img.getbbox())


def fit(im, box):
    """Downscale to fit inside box (never upscale beyond 1:1 unless needed)."""
    w, h = im.size
    s = min(box[0] / w, box[1] / h)
    return im.resize((max(1, round(w * s)), max(1, round(h * s))), Image.LANCZOS)


def cover_crop(im, size, cx=0.5, cy=0.5):
    """Scale to cover `size`, then crop around (cx, cy) (fractions)."""
    w, h = im.size
    s = max(size[0] / w, size[1] / h)
    r = im.resize((round(w * s), round(h * s)), Image.LANCZOS)
    x = int(min(max(cx * r.width - size[0] / 2, 0), r.width - size[0]))
    y = int(min(max(cy * r.height - size[1] / 2, 0), r.height - size[1]))
    return r.crop((x, y, x + size[0], y + size[1]))


def band_rows(im):
    """Rows of the woodgrain band in the wide hero (brown, saturated)."""
    a = np.asarray(im).astype(np.int32)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    woody = ((r - b) > 40) & (r > 70)
    frac = woody[:, : im.width // 2].mean(1)
    rows = np.where(frac > 0.5)[0]
    return int(rows.min()), int(rows.max())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(HERE, 'official-media'))
    a = ap.parse_args()
    sysdir = os.path.join(a.out, 'systems', 'atari2600')
    os.makedirs(sysdir, exist_ok=True)

    wide = load('user-hero-wide.png')                       # 1920x1080
    red = load('user-logo-red.png')                         # on black
    chrome = load('user-logo-chrome-rainbow.png')           # on (247,247,247)

    art = {}
    # logo: the red wordmark, black keyed out
    logo = key_out(red, (0, 0, 0), lo=24, hi=110)
    art['logo'] = fit(logo, (1280, 400))

    # hero 1920x620: the band (wood + rainbow) with ribs above and below,
    # centred a little below the band's middle so the rainbow stays in
    top, bot = band_rows(wide)
    mid = (top + bot) // 2 + 20
    y0 = max(0, min(wide.height - 620, mid - 310))
    art['hero'] = wide.crop((0, y0, 1920, y0 + 620))

    # card 1280x720: the chrome Fuji + ATARI 2600 + rainbow logo (keyed)
    # on the ribbed black of the wide image (rows above the band, mirrored
    # to fill; no stretching)
    ribs = wide.crop((0, 0, 1920, max(1, top - 4)))
    bg = Image.new('RGB', (1920, 1080))
    y, flip = 0, False
    while y < 1080:
        bg.paste(ribs.transpose(Image.FLIP_TOP_BOTTOM) if flip else ribs, (0, y))
        y += ribs.height
        flip = not flip
    card = bg.resize((1280, 720), Image.LANCZOS)
    cl = key_out(chrome, (247, 247, 247), lo=10, hi=60)
    cl = fit(cl, (1040, 400)) if cl.width > 1040 else cl
    card.paste(cl, ((1280 - cl.width) // 2, (720 - cl.height) // 2), cl)
    art['card'] = card

    # cover 600x900: the right part of the wide image (badge side)
    art['cover'] = cover_crop(wide, (600, 900), cx=0.80, cy=0.5)

    # icon 512x512: the shared pinstant system-icon style (our own drawing,
    # design/pinstant-ds/system-icons.md), the same for both art variants
    art['icon'] = Image.open(os.path.join(HERE, 'system-icon.png')).convert('RGB')

    for k, im in art.items():
        im.save(os.path.join(a.out, k + '.png'), optimize=True)
        if k != 'cover':
            im.save(os.path.join(sysdir, k + '.png'), optimize=True)
        print('official art: %s %dx%d' % (k, im.width, im.height))


if __name__ == '__main__':
    main()
