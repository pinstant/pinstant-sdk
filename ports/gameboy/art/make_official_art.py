#!/usr/bin/env python3
"""Official-art variant for the Game Boy engine and its system entries (gb,
gbc), built from artwork the user supplied in art/official/ (the user's
decision, the same policy as the Atari 2600 official art):

  user-logo-gb.png         GAME BOY wordmark on solid black
  user-logo-gbc.png        GAME BOY COLOR wordmark on solid black
  user-hero-gb-photo.png   3D render of a Game Boy on a soft gradient (1920x1080)

    python art/make_official_art.py [--out art/official-media]

Writes <out>/{icon,hero,logo,card,cover}.png and
<out>/systems/{gb,gbc}/{icon,hero,logo,card}.png. Logos: black keyed out.
gb hero/card: the photo's device moved to the right of a background taken
from the photo itself (blurred, nothing stretched out of proportion). gbc
hero/card (no photo supplied): the GBC wordmark and the system icon on a
design-system background. Icons: the shared pinstant system icons
(art/system-icon-*.png), the same in both art variants; the user's icons
(user-icon-*.png) are not used.

The OUTPUT contains Nintendo's artwork: "Game Boy name, logos and artwork
(c) Nintendo; used without endorsement." NOT committed: art/official/ and
art/official-media/ are in .gitignore. Selected with `pin package --art
official`. Needs Pillow + numpy.

SPDX-License-Identifier: MIT (this script only)
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
USER = os.path.join(HERE, 'official')
VOID, CARBON = (13, 11, 16), (23, 20, 28)


def load(name, mode='RGB'):
    p = os.path.join(USER, name)
    if not os.path.isfile(p):
        sys.exit(f'make_official_art: missing {p}')
    return Image.open(p).convert(mode)


def key_out(im, bg, lo=18.0, hi=90.0):
    """Transparent where the pixel is the background colour, alpha ramping
    with the colour distance, colours un-mixed from the background."""
    a = np.asarray(im).astype(np.float32)
    bgv = np.array(bg, np.float32)
    dist = np.sqrt(((a - bgv) ** 2).sum(-1))
    alpha = np.clip((dist - lo) / (hi - lo), 0, 1)
    safe = np.maximum(alpha, 1e-3)[..., None]
    fg = np.clip((a - bgv * (1 - alpha[..., None])) / safe, 0, 255)
    img = Image.fromarray(np.dstack([fg, alpha * 255]).astype(np.uint8), 'RGBA')
    return img.crop(img.getbbox())


def fit(im, box):
    s = min(box[0] / im.width, box[1] / im.height)
    return im.resize((max(1, round(im.width * s)), max(1, round(im.height * s))), Image.LANCZOS)


def device_box(photo):
    """Bounding box of the device: pixels that differ from the blurred
    background gradient."""
    a = np.asarray(photo).astype(np.int32)
    bg = np.asarray(photo.filter(ImageFilter.GaussianBlur(60))).astype(np.int32)
    diff = np.abs(a - bg).sum(-1) > 60
    ys, xs = np.where(diff)
    return int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max())


def photo_scene(photo, size, dev_right=0.84, dev_h=0.92):
    """size canvas with the whole photo, scaled (same factor both ways) so
    the device fills dev_h of the height, its centre at dev_right of the
    width. Where the photo doesn't reach, the canvas continues the photo's
    own soft gradient (the device-free strip left of the device, blurred);
    the photo's edges are feathered into it."""
    w, h = size
    x0, y0, x1, y1 = device_box(photo)
    s = dev_h * h / (y1 - y0)
    ph = photo.resize((round(photo.width * s), round(photo.height * s)), Image.LANCZOS)
    dcx, dcy = (x0 + x1) / 2 * s, (y0 + y1) / 2 * s
    px, py = int(w * dev_right - dcx), int(h / 2 - dcy)
    side = photo.crop((0, 0, max(64, x0 - 60), photo.height)).filter(ImageFilter.GaussianBlur(30))
    bg = side.resize((w, h), Image.LANCZOS).filter(ImageFilter.GaussianBlur(20))
    fe = max(40, int(min(ph.size) * 0.12))
    ramp = lambda n: np.clip(np.arange(n) / fe, 0, 1)
    ax = np.minimum(ramp(ph.width), ramp(ph.width)[::-1])
    ay = np.minimum(ramp(ph.height), ramp(ph.height)[::-1])
    # edges that lie outside the canvas need no feathering
    if px >= 0: pass
    else: ax[:fe] = np.maximum(ax[:fe], (np.arange(fe) < -px))
    if px + ph.width <= w: pass
    else: ax[-fe:] = 1
    if py < 0: ay[:fe] = 1
    if py + ph.height > h: ay[-fe:] = 1
    m = Image.fromarray((np.outer(ay, ax) * 255).astype(np.uint8))
    bg.paste(ph, (px, py), m)
    return bg


def ds_background(size, tint):
    """Design-system style: void to carbon with a soft glow of the tint."""
    w, h = size
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    base = np.array(VOID, np.float32) + (np.array(CARBON, np.float32) - VOID) * (x / w)[..., None]
    g = np.exp(-(((x - w * 0.72) / (w * 0.35)) ** 2 + ((y - h * 0.5) / (h * 0.6)) ** 2))[..., None]
    img = base * (1 - 0.35 * g) + np.array(tint, np.float32) * 0.35 * g
    return Image.fromarray(img.clip(0, 255).astype(np.uint8))


def tile(path, size):
    im = Image.open(path).convert('RGB').resize((size, size), Image.LANCZOS)
    mask = Image.new('L', (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, size - 1, size - 1], radius=size // 8, fill=255)
    out = Image.new('RGBA', (size, size))
    out.paste(im, (0, 0), mask)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(HERE, 'official-media'))
    a = ap.parse_args()
    photo = load('user-hero-gb-photo.png')
    logo_gb = fit(key_out(load('user-logo-gb.png'), (0, 0, 0), lo=24, hi=110), (1280, 400))
    logo_gbc = fit(key_out(load('user-logo-gbc.png'), (0, 0, 0), lo=24, hi=110), (1280, 400))
    icon_gb = Image.open(os.path.join(HERE, 'system-icon-gb.png')).convert('RGB')
    icon_gbc = Image.open(os.path.join(HERE, 'system-icon-gbc.png')).convert('RGB')

    gb = {'icon': icon_gb, 'logo': logo_gb, 'hero': photo_scene(photo, (1920, 620), dev_right=0.80, dev_h=0.88)}
    card = photo_scene(photo, (1280, 720), dev_right=0.73, dev_h=0.86)
    lg = fit(logo_gb, (600, 220))
    card.paste(lg, (60, (720 - lg.height) // 2), lg)
    gb['card'] = card

    gbc = {'icon': icon_gbc, 'logo': logo_gbc}
    hero = ds_background((1920, 620), (47, 176, 164))
    t = tile(os.path.join(HERE, 'system-icon-gbc.png'), 500)
    hero.paste(t, (1920 - 500 - 170, 60), t)
    gbc['hero'] = hero
    card = ds_background((1280, 720), (47, 176, 164))
    t = tile(os.path.join(HERE, 'system-icon-gbc.png'), 440)
    card.paste(t, (1280 - 440 - 70, 140), t)
    lg = fit(logo_gbc, (620, 420))
    card.paste(lg, (50, (720 - lg.height) // 2), lg)
    gbc['card'] = card

    for key, art in (('gb', gb), ('gbc', gbc)):
        d = os.path.join(a.out, 'systems', key)
        os.makedirs(d, exist_ok=True)
        for k, im in art.items():
            im.save(os.path.join(d, k + '.png'), optimize=True)
            if key == 'gb':
                im.save(os.path.join(a.out, k + '.png'), optimize=True)
            print('official art: %s %s %dx%d' % (key, k, im.width, im.height))
    # engine cover 600x900: the photo's device centred, the wordmark on top
    cover = photo_scene(photo, (600, 900), dev_right=0.5, dev_h=0.66)
    lg = fit(logo_gb, (520, 160))
    cover.paste(lg, ((600 - lg.width) // 2, 40), lg)
    cover.save(os.path.join(a.out, 'cover.png'), optimize=True)
    print('official art: cover 600x900')


if __name__ == '__main__':
    main()
