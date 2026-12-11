#!/usr/bin/env python3
"""Official-art variant for the Quake package (PLATFORM_PLAN.md 4a sizes).

Builds icon/hero/logo/card/cover from id Software's own artwork in the
shareware data (data/id1/pak0.pak: gfx/conback.lmp, gfx/qplaque.lmp with
gfx/palette.lmp), upscaled with Scale2x (EPX) so the chunky pixel art stays
crisp, composed onto dark backgrounds. The hero uses an in-game capture from
store/screenshots/ (real game imagery, status bar cropped off, no text).

User-supplied files win, in this order:
1. art/official/<key>.png (icon/hero/logo/card/cover): used as-is at the
   exact size, otherwise cropped/fitted (never stretched).
2. art/official/user-hero-wide.png (emblem on stone, no text) and
   art/official/user-cover-portrait.png (box art with the white wordmark at
   the top): the emblem is found by colour, re-composed onto stone texture
   mirrored from the image's own emblem-free area (no stretching), and the
   wordmark is keyed out of the portrait for the logo.
3. Otherwise everything is built from pak0.pak. Nothing is downloaded.

    python art/make_official_art.py [--out art/official-media]

The OUTPUT is id Software's artwork (Quake name, logo and artwork (c) id
Software; used under the shareware data's redistribution terms; not
endorsed). It is NOT committed: art/official/ and art/official-media/ are in
.gitignore. Selected with `pin package --art official` (pin.json
build.media_variants). Needs Pillow + numpy.

SPDX-License-Identifier: MIT (this script only)
"""
import argparse
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.dirname(HERE)
PAK = os.path.join(PORT, 'data', 'id1', 'pak0.pak')
USER = os.path.join(HERE, 'official')
SIZES = {'icon': (512, 512), 'hero': (1920, 620), 'card': (1280, 720), 'cover': (600, 900)}
LOGO_MAX = (1280, 400)


# ------------------------------------------------------------------ pak / lmp
def read_pak(path):
    d = open(path, 'rb').read()
    if d[:4] != b'PACK':
        sys.exit(f'{path}: not a Quake PAK file')
    off, ln = struct.unpack('<ii', d[4:12])
    files = {}
    for i in range(ln // 64):
        n, o, l = struct.unpack('<56sii', d[off + i * 64:off + i * 64 + 64])
        files[n.split(b'\0')[0].decode()] = d[o:o + l]
    return files


def qpic(files, name, pal):
    b = files[f'gfx/{name}.lmp']
    w, h = struct.unpack('<ii', b[:8])
    idx = np.frombuffer(b[8:8 + w * h], np.uint8).reshape(h, w)
    rgb = pal[idx]
    alpha = np.where(idx == 255, 0, 255).astype(np.uint8)     # 255 = transparent in qpics
    return Image.fromarray(np.dstack([rgb, alpha]), 'RGBA')


# ------------------------------------------------------------------ pixel-art scaling
def scale2x(im):
    """EPX / Scale2x on RGBA: smooths diagonals, keeps hard pixel edges."""
    a = np.asarray(im).astype(np.uint32)
    p = (a[..., 0] << 24) | (a[..., 1] << 16) | (a[..., 2] << 8) | a[..., 3]
    P = np.pad(p, 1, mode='edge')
    E = P[1:-1, 1:-1]
    B, D, F, H = P[:-2, 1:-1], P[1:-1, :-2], P[1:-1, 2:], P[2:, 1:-1]
    c = (B != H) & (D != F)
    e0 = np.where(c & (D == B), D, E)
    e1 = np.where(c & (B == F), F, E)
    e2 = np.where(c & (D == H), D, E)
    e3 = np.where(c & (H == F), F, E)
    h, w = E.shape
    out = np.empty((h * 2, w * 2), np.uint32)
    out[0::2, 0::2], out[0::2, 1::2], out[1::2, 0::2], out[1::2, 1::2] = e0, e1, e2, e3
    rgba = np.dstack([(out >> 24) & 255, (out >> 16) & 255, (out >> 8) & 255, out & 255]).astype(np.uint8)
    return Image.fromarray(rgba, 'RGBA')


def upscale(im, w, h):
    """Scale2x until at least (w, h), then a clean resample to exactly (w, h)."""
    while im.width < w or im.height < h:
        im = scale2x(im)
    if im.size != (w, h):
        im = im.resize((w, h), Image.LANCZOS)
    return im


def cover_crop(im, w, h, fx=0.5, fy=0.5):
    k = max(w / im.width, h / im.height)
    nw, nh = max(w, round(im.width * k)), max(h, round(im.height * k))
    im = im.resize((nw, nh), Image.LANCZOS)
    x = int(min(max(0, nw * fx - w / 2), nw - w))
    y = int(min(max(0, nh * fy - h / 2), nh - h))
    return im.crop((x, y, x + w, y + h))


def vignette(im, strength=0.6):
    w, h = im.size
    m = Image.new('L', (w, h), 0)
    ImageDraw.Draw(m).ellipse([-w * 0.2, -h * 0.3, w * 1.2, h * 1.3], fill=255)
    m = m.filter(ImageFilter.GaussianBlur(min(w, h) * 0.18))
    dark = Image.new('RGB', (w, h), (0, 0, 0))
    return Image.composite(im.convert('RGB'), Image.blend(im.convert('RGB'), dark, strength), m)


# ------------------------------------------------------------------ pieces
def wordmark(files, pal):
    """Horizontal QUAKE wordmark from the vertical menu plaque (rune Q, U, A, K, E)."""
    pl = qpic(files, 'qplaque', pal)
    rows = [(2, 26), (25, 49), (47, 71), (69, 93), (89, 113)]
    strip = Image.new('RGBA', (32 * 5, 24))
    strip = Image.new('RGBA', (28 * 5, 24))
    for i, (y0, y1) in enumerate(rows):
        strip.paste(pl.crop((2, y0, 30, y1)), (i * 28, 0))      # inner part: no plaque border seams
    return lift(strip, 1.35, 1.15)


def logo_image(files, pal):
    strip = wordmark(files, pal)
    big = upscale(strip, strip.width * 8, strip.height * 8)        # 1120x192
    w, h = big.size
    pad = 10
    out = Image.new('RGBA', (w, h + 2 * pad), (0, 0, 0, 0))
    mask = Image.new('L', big.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, w - 1, h - 1], radius=28, fill=255)
    shadow = Image.new('RGBA', out.size, (0, 0, 0, 0))
    sm = Image.new('L', out.size, 0)
    ImageDraw.Draw(sm).rounded_rectangle([6, pad + 6, w - 1, h + pad + 5], radius=28, fill=170)
    shadow.putalpha(sm.filter(ImageFilter.GaussianBlur(6)))
    out = Image.alpha_composite(out, shadow)
    plate = Image.new('RGBA', big.size, (0, 0, 0, 0))
    plate.paste(big, (0, 0), mask)
    out.alpha_composite(plate, (0, pad))
    out = out.crop(out.getbbox())
    if out.width > LOGO_MAX[0] or out.height > LOGO_MAX[1]:
        k = min(LOGO_MAX[0] / out.width, LOGO_MAX[1] / out.height)
        out = out.resize((int(out.width * k), int(out.height * k)), Image.LANCZOS)
    return out


def lift(im, bright=1.0, contrast=1.0):
    mode = im.mode
    im = ImageEnhance.Contrast(ImageEnhance.Brightness(im.convert('RGB')).enhance(bright)).enhance(contrast)
    return im.convert(mode) if mode == 'RGBA' else im


def conback(files, pal):
    # the console background is dim by design (text is drawn over it): lift it
    return lift(qpic(files, 'conback', pal), 1.9, 1.25).convert('RGBA')


# ------------------------------------------------------------------ user files
def user_file(key):
    p = os.path.join(USER, key + '.png')
    if not os.path.isfile(p):
        for ext in ('.jpg', '.jpeg', '.webp'):
            if os.path.isfile(p[:-4] + ext):
                p = p[:-4] + ext
                break
        else:
            return None
    im = Image.open(p)
    print(f'  {key}: using user-supplied {os.path.relpath(p, PORT)}')
    if key == 'logo':
        im = im.convert('RGBA')
        bb = im.getbbox()
        im = im.crop(bb) if bb else im
        if im.width > LOGO_MAX[0] or im.height > LOGO_MAX[1]:
            k = min(LOGO_MAX[0] / im.width, LOGO_MAX[1] / im.height)
            im = im.resize((int(im.width * k), int(im.height * k)), Image.LANCZOS)
        return im
    im = im.convert('RGB')
    return im if im.size == SIZES[key] else cover_crop(im, *SIZES[key])


# ------------------------------------------------------------------ user sources
def emblem_bbox(im):
    a = np.asarray(im.convert('RGB')).astype(int)
    m = (a[..., 0] - a[..., 2] > 35) & (a[..., 0] > 70)      # rusted bronze vs grey stone
    rows = np.where(m.sum(1) > 3)[0]
    cols = np.where(m.sum(0) > 3)[0]
    return int(cols.min()), int(rows.min()), int(cols.max()) + 1, int(rows.max()) + 1


def mirror_tile(patch, w, h):
    """Seamless texture of size (w, h) by tiling patch with mirroring."""
    pw, ph = patch.size
    row = Image.new('RGB', (pw * 2, ph))
    row.paste(patch, (0, 0)); row.paste(patch.transpose(Image.FLIP_LEFT_RIGHT), (pw, 0))
    tile = Image.new('RGB', (pw * 2, ph * 2))
    tile.paste(row, (0, 0)); tile.paste(row.transpose(Image.FLIP_TOP_BOTTOM), (0, ph))
    out = Image.new('RGB', (w, h))
    for y in range(0, h, ph * 2):
        for x in range(0, w, pw * 2):
            out.paste(tile, (x, y))
    return out


def recompose(src, out_w, out_h, emblem_h, cx, cy):
    """Scale src so the emblem is emblem_h tall (aspect kept), put the emblem
    centre at (cx, cy) on an (out_w, out_h) canvas of the image's own stone."""
    src = src.convert('RGB')
    x0, y0, x1, y1 = emblem_bbox(src)
    k = emblem_h / (y1 - y0)
    sc = src.resize((round(src.width * k), round(src.height * k)), Image.LANCZOS)
    ex0, ey0, ex1, ey1 = [round(v * k) for v in (x0, y0, x1, y1)]
    margin = round(40 * k)
    stone = sc.crop((0, 0, max(64, ex0 - margin), sc.height))           # emblem-free left band
    canvas = mirror_tile(stone, out_w, out_h)
    ox = round(cx - (ex0 + ex1) / 2)
    oy = round(cy - (ey0 + ey1) / 2)
    feather = max(40, round(160 * k))
    mask = Image.new('L', sc.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle([ex0 - margin - feather // 2, ey0 - margin - feather // 2,
                                            ex1 + margin + feather // 2, ey1 + margin + feather // 2],
                                           radius=feather, fill=255)
    mask = mask.filter(ImageFilter.GaussianBlur(feather / 2))
    canvas.paste(sc, (ox, oy), mask)
    return canvas


def wordmark_from_portrait(portrait):
    """White QUAKE wordmark from the top of the box art, keyed onto alpha."""
    p = portrait.convert('RGB')
    _, ey0, _, _ = emblem_bbox(p)
    top = np.asarray(p.crop((0, 0, p.width, max(1, ey0 - 2)))).astype(np.float32)
    lum = top.mean(2)
    sat = top.max(2) - top.min(2)
    a = np.clip((lum - 70) / (190 - 70), 0, 1) * np.clip(1 - (sat - 40) / 60, 0, 1)
    alpha = (a * 255).astype(np.uint8)
    rgb = np.clip(top * 0 + 255 * 0.96, 0, 255).astype(np.uint8)        # clean white letters
    rgb = np.where(a[..., None] > 0, np.maximum(rgb * 0 + 245, 0), 0).astype(np.uint8)
    im = Image.fromarray(np.dstack([rgb, alpha]), 'RGBA')
    bb = im.getchannel('A').point(lambda v: 255 if v > 24 else 0).getbbox()
    return im.crop(bb) if bb else im


def from_user_sources(made):
    wide_p = os.path.join(USER, 'user-hero-wide.png')
    port_p = os.path.join(USER, 'user-cover-portrait.png')
    wide = Image.open(wide_p).convert('RGB') if os.path.isfile(wide_p) else None
    port = Image.open(port_p).convert('RGB') if os.path.isfile(port_p) else None
    if not (wide or port):
        return
    print('  using user sources:', ', '.join(os.path.basename(x) for x, i in ((wide_p, wide), (port_p, port)) if i))
    mark = wordmark_from_portrait(port) if port else None
    if made.get('logo') is None and mark is not None:
        made['logo'] = mark
    if made.get('hero') is None and wide is not None:
        # emblem in the right two-thirds; the left third stays plain stone
        made['hero'] = recompose(wide, 1920, 620, 540, 1270, 310)
    if made.get('icon') is None and wide is not None:
        made['icon'] = recompose(wide, 512, 512, 440, 256, 256)
    if made.get('card') is None and (wide is not None or port is not None):
        card = recompose(wide if wide is not None else port, 1280, 720, 470 if mark else 600,
                         640, 445 if mark else 360).convert('RGBA')
        if mark is not None:
            mw = 520
            m2 = mark.resize((mw, round(mark.height * mw / mark.width)), Image.LANCZOS)
            card.alpha_composite(m2, ((1280 - mw) // 2, 36))
        made['card'] = card.convert('RGB')
    if made.get('cover') is None and port is not None:
        # 600x846 -> 600x900: extend with the image's own stone (mirrored), no stretching
        c = mirror_tile(port.crop((0, port.height - 40, port.width, port.height)), 600, 900)
        top_ext = 0                                 # the wordmark sits near the top: extend at the bottom
        c.paste(port.resize((600, round(port.height * 600 / port.width)), Image.LANCZOS), (0, top_ext))
        # soften the join
        h = round(port.height * 600 / port.width)
        band = c.crop((0, h - 30, 600, h + 30)).filter(ImageFilter.GaussianBlur(3))
        c.paste(band, (0, h - 30))
        made['cover'] = c


# ------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(HERE, 'official-media'))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    have_pak = os.path.isfile(PAK)
    files = read_pak(PAK) if have_pak else None
    pal = np.frombuffer(files['gfx/palette.lmp'], np.uint8).reshape(256, 3) if have_pak else None

    def need_pak(key):
        if not have_pak:
            sys.exit(f'{key}: no user file in art/official/ and no {PAK} to build from')

    made = {k: user_file(k) for k in ('logo', 'icon', 'hero', 'card', 'cover')}
    from_user_sources(made)
    # logo
    if made['logo'] is None:
        made['logo'] = user_file('logo')
    if made['logo'] is None:
        need_pak('logo')
        made['logo'] = logo_image(files, pal)
    logo = made['logo']

    # icon: the rune from the console background
    if made['icon'] is None:
        need_pak('icon')
        rune = conback(files, pal).crop((70, 2, 250, 182))          # 180x180 around the rune
        made['icon'] = vignette(upscale(rune, 512, 512), 0.35)

    # hero: real game imagery, no text (status bar and pickup messages cropped)
    if made['hero'] is None:
        shots = sorted(os.path.join(PORT, 'store', 'screenshots', f)
                       for f in os.listdir(os.path.join(PORT, 'store', 'screenshots'))) \
            if os.path.isdir(os.path.join(PORT, 'store', 'screenshots')) else []
        if shots:
            src = lift(Image.open(shots[0]).convert('RGB'), 1.45, 1.1)
            band = src.crop((0, 60, 1920, 940))                       # no message line, no status bar
            hero = cover_crop(band, 1920, 620, fx=0.5, fy=0.55)
        else:
            need_pak('hero')
            hero = upscale(conback(files, pal), 1920, 1200).crop((0, 290, 1920, 910)).convert('RGB')
        # left third darker: the dashboard draws the title and buttons there
        grad = Image.linear_gradient('L').rotate(90, expand=True).resize(hero.size)
        dark = Image.new('RGB', hero.size, (0, 0, 0))
        made['hero'] = Image.composite(hero, dark, grad.point(lambda v: int(110 + v * 145 / 255)))

    # card: console background + wordmark
    if made['card'] is None:
        need_pak('card')
        bg = vignette(upscale(conback(files, pal), 1280, 800).crop((0, 0, 1280, 720)), 0.45)
        lg = logo.resize((int(logo.width * 0.78), int(logo.height * 0.78)), Image.LANCZOS)
        bg = bg.convert('RGBA')
        bg.alpha_composite(lg, ((1280 - lg.width) // 2, 720 - lg.height - 60))
        made['card'] = bg.convert('RGB')

    # cover: portrait crop of the rune + wordmark
    if made['cover'] is None:
        need_pak('cover')
        cb = conback(files, pal).crop((93, 0, 227, 200))             # 134x200 around the rune
        bg = vignette(upscale(cb, 600, 900), 0.4).convert('RGBA')
        lg = logo.resize((560, int(logo.height * 560 / logo.width)), Image.LANCZOS)
        bg.alpha_composite(lg, (20, 900 - lg.height - 70))
        made['cover'] = bg.convert('RGB')

    for k, im in made.items():
        want = SIZES.get(k)
        assert want is None or im.size == want, (k, im.size)
        im.save(os.path.join(a.out, k + '.png'), optimize=True)
        print(f'  {k}: {im.size[0]}x{im.size[1]} -> {os.path.relpath(os.path.join(a.out, k + ".png"), PORT)}')


if __name__ == '__main__':
    main()
