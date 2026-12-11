#!/usr/bin/env python3
"""Store art (packaging.md section 4a) for the native reference games, drawn
from each game's own look: pinstant design-system colours, the game's
accent, Plus Jakarta Sans.

    python games/tools/make_art.py snake  games/snake/media
    python games/tools/make_art.py 2048   games/2048/media

Writes icon.png (512, opaque), hero.png (1920x620, opaque, no text, subject
in the right two-thirds), logo.png (transparent, trimmed, <= 1280x400),
card.png (1280x720) and cover.png (600x900). Shapes are drawn at 2x and
downsampled for clean edges. Needs Pillow.

SPDX-License-Identifier: MIT
"""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = os.path.join(HERE, '..', 'fonts')

VOID = (13, 11, 16)
CARBON = (23, 20, 28)
GRAPHITE = (37, 33, 43)
SLATE = (57, 51, 63)
MIST = (184, 178, 192)
WHITE = (255, 255, 255)
RASP_L = (197, 90, 129)
RASP = (163, 34, 88)
RASP_D = (105, 21, 54)
GOLD = (242, 184, 75)

SS = 2  # supersampling


def font(weight, px):
    return ImageFont.truetype(os.path.join(FONTS, 'PlusJakartaSans-%s.ttf' % weight), int(px))


def mix(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t + 0.5) for i in range(3))


def background(w, h, glow_at=None, glow_r=None, glow=RASP_D, strength=0.55):
    """Void with a soft raspberry light."""
    im = Image.new('RGB', (w, h), VOID)
    px = im.load()
    gx, gy = glow_at or (w * 0.62, h * 0.5)
    gr = glow_r or max(w, h) * 0.6
    for y in range(h):
        base = mix(VOID, (20, 17, 25), y / h)
        for x in range(w):
            d = ((x - gx) ** 2 + (y - gy) ** 2) / (gr * gr)
            k = strength * math.exp(-d * 3.0) if d < 1.5 else 0
            px[x, y] = mix(base, glow, k)
    return im


def glow_layer(size, cx, cy, r, color, a):
    """An RGBA soft light to alpha-composite."""
    w, h = size
    layer = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=color + (int(255 * a),))
    return layer.filter(ImageFilter.GaussianBlur(r * 0.45))


def downsample(im, w, h):
    return im.resize((w, h), Image.LANCZOS)


def trim(im):
    box = im.getchannel('A').getbbox()
    return im.crop(box) if box else im


# ------------------------------------------------------------------ snake
HEAD = (142, 245, 194)
BODY = (72, 199, 142)
TAIL = (29, 107, 85)


def snake_path(points, cell):
    """Dense samples along a polyline of cell centres."""
    out = []
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        n = max(1, int(math.hypot(x1 - x0, y1 - y0) * cell / 3))
        for i in range(n):
            t = i / n
            out.append((x0 + (x1 - x0) * t, y0 + (y1 - y0) * t))
    out.append(points[-1])
    return out


def draw_snake(im, points, cell, ox, oy, width, head_dir):
    """points: cell coords from head to tail."""
    d = ImageDraw.Draw(im)
    path = snake_path(points, cell)
    n = len(path)
    for i in range(n - 1, -1, -1):
        k = i / (n - 1)
        c = mix(HEAD, BODY, k / 0.12) if k < 0.12 else mix(BODY, TAIL, (k - 0.12) / 0.88)
        w = width * (1 - 0.4 * k * k)
        x, y = ox + path[i][0] * cell, oy + path[i][1] * cell
        d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=c)
    # eyes
    hx, hy = ox + points[0][0] * cell, oy + points[0][1] * cell
    fx, fy = head_dir
    for s in (-1, 1):
        ex = hx + fx * width * 0.06 - fy * s * width * 0.26
        ey = hy + fy * width * 0.06 + fx * s * width * 0.26
        r = width * 0.2
        d.ellipse((ex - r, ey - r, ex + r, ey + r), fill=WHITE)
        r2 = width * 0.11
        px, py = ex + fx * r * 0.35, ey + fy * r * 0.35
        d.ellipse((px - r2, py - r2, px + r2, py + r2), fill=VOID)


def fruit(im, x, y, r, color=RASP, light=RASP_L):
    im.alpha_composite(glow_layer(im.size, x, y, r * 3.2, light, 0.45))
    d = ImageDraw.Draw(im)
    d.ellipse((x - r, y - r, x + r, y + r), fill=color)
    r2 = r * 0.45
    d.ellipse((x - r * 0.25 - r2, y - r * 0.25 - r2, x - r * 0.25 + r2, y - r * 0.25 + r2), fill=light)
    r3 = r * 0.18
    d.ellipse((x - r * 0.4 - r3, y - r * 0.4 - r3, x - r * 0.4 + r3, y - r * 0.4 + r3), fill=(255, 220, 235))


def board(im, x, y, cols, rows, cell, radius):
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((x - 14 * SS, y - 14 * SS, x + cols * cell + 14 * SS, y + rows * cell + 14 * SS), radius + 2 * SS, fill=SLATE)
    d.rounded_rectangle((x - 12 * SS, y - 12 * SS, x + cols * cell + 12 * SS, y + rows * cell + 12 * SS), radius, fill=CARBON)
    for j in range(rows):
        for i in range(j & 1, cols, 2):
            d.rectangle((x + i * cell, y + j * cell, x + (i + 1) * cell - 1, y + (j + 1) * cell - 1), fill=mix(CARBON, GRAPHITE, 0.55))


# A long snake winding over a board (cell coordinates, head first)
SNAKE_HERO = [(14.5, 3.5), (14.5, 6.5), (10.5, 6.5), (10.5, 2.5), (5.5, 2.5), (5.5, 8.5), (12.5, 8.5),
              (12.5, 10.5), (2.5, 10.5)]


def snake_art(out):
    os.makedirs(out, exist_ok=True)
    # icon: snake curling round a fruit
    S = 512 * SS
    im = background(S // 4, S // 4, glow_at=(S / 8, S / 8), glow_r=S / 5, glow=RASP_D, strength=0.7).resize((S, S), Image.BICUBIC).convert('RGBA')
    c = S / 8
    spiral = [(3.9, 4.3), (3.9, 6.0), (6.1, 6.0), (6.1, 2.0), (1.9, 2.0), (1.9, 6.7)]
    draw_snake(im, spiral, c, 0, 0, c * 0.8, (0, -1))
    fruit(im, 3.9 * c, 3.05 * c, c * 0.36)
    im = downsample(im.convert('RGB'), 512, 512)
    im.save(os.path.join(out, 'icon.png'))

    # hero: board in the right two-thirds, long snake, fruit, no text
    W, H = 1920 * SS, 620 * SS
    im = background(W // 4, H // 4, glow_at=(W / 4 * 0.66, H / 8), glow_r=W / 4 * 0.45).resize((W, H), Image.BICUBIC).convert('RGBA')
    cell = 48 * SS
    bx, by = 760 * SS, 40 * SS
    board(im, bx, by, 23, 11, cell, 28 * SS)
    draw_snake(im, SNAKE_HERO, cell, bx, by, 34 * SS, (0, 1))
    fruit(im, bx + 14.5 * cell, by + 9.5 * cell, 16 * SS)
    fruit(im, bx + 19.5 * cell, by + 4.5 * cell, 14 * SS, GOLD, (255, 227, 163))
    # fade the board into the left third
    fade = Image.new('L', (W, H), 0)
    fp = fade.load()
    for x in range(W):
        a = int(255 * max(0.0, min(1.0, (x - 620 * SS) / (300 * SS))))
        for y in range(0, H):
            fp[x, y] = a
    base = background(W // 4, H // 4, glow_at=(W / 4 * 0.66, H / 8), glow_r=W / 4 * 0.45).resize((W, H), Image.BICUBIC).convert('RGBA')
    im = Image.composite(im, base, fade)
    hero = downsample(im.convert('RGB'), 1920, 620)
    hero.save(os.path.join(out, 'hero.png'))

    # logo: SNAKE wordmark with a mint snake underline
    f = font('ExtraBold', 300 * SS)
    tw = int(f.getlength('SNAKE')) + 80 * SS
    lg = Image.new('RGBA', (tw, 460 * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(lg)
    d.text((40 * SS, 0), 'SNAKE', font=f, fill=WHITE)
    und = [(0.0, 0.0), (6.0, 0.0)]
    draw_snake(lg, und[::-1], 60 * SS, 40 * SS + tw * 0.06, 375 * SS, 46 * SS, (1, 0))
    lg = trim(lg)
    lg = lg.resize((lg.width // SS, lg.height // SS), Image.LANCZOS)
    if lg.width > 1280 or lg.height > 400:
        k = min(1280 / lg.width, 400 / lg.height)
        lg = lg.resize((int(lg.width * k), int(lg.height * k)), Image.LANCZOS)
    lg.save(os.path.join(out, 'logo.png'))

    _card_and_cover(out, hero, lg, box=(746, 26, 1880, 594))


# ------------------------------------------------------------------ 2048
TILES = {1: ((0x34, 0x2e, 0x3c), (233, 229, 239)), 2: ((0x43, 0x3a, 0x4d), WHITE), 3: ((0x5e, 0x2f, 0x4b), WHITE),
         4: ((0x7d, 0x29, 0x53), WHITE), 5: (RASP, WHITE), 6: (RASP_L, WHITE), 7: ((0xe8, 0x80, 0x7f), VOID),
         8: ((0xf0, 0x9b, 0x66), VOID), 9: (GOLD, VOID), 10: ((0xf7, 0xd3, 0x6d), VOID), 11: ((0xff, 0xe5, 0x96), VOID)}


def tile(im, x, y, s, e, radius=None, text=True):
    bg, fg = TILES[e]
    radius = radius or s * 0.116
    if e >= 7:
        im.alpha_composite(glow_layer(im.size, x + s / 2, y + s / 2, s * 0.85, bg, 0.35 + 0.05 * (e - 7)))
    t = Image.new('RGBA', (int(s), int(s)), (0, 0, 0, 0))
    grad = Image.new('RGB', (1, int(s)))
    for j in range(int(s)):
        k = j / s
        grad.putpixel((0, j), mix(mix(bg, WHITE, 0.10), mix(bg, VOID, 0.10), k))
    grad = grad.resize((int(s), int(s)))
    mask = Image.new('L', (int(s), int(s)), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, s - 1, s - 1), radius, fill=255)
    t.paste(grad, (0, 0), mask)
    im.alpha_composite(t, (int(x), int(y)))
    if text:
        num = str(1 << e)
        size = {1: 0.53, 2: 0.53, 3: 0.44, 4: 0.32}[len(num)] * s
        f = font('ExtraBold', size)
        d = ImageDraw.Draw(im)
        d.text((x + s / 2, y + s / 2), num, font=f, fill=fg, anchor='mm')


def game2048_art(out):
    os.makedirs(out, exist_ok=True)
    # icon: the 2048 tile on carbon, with a slice of the board
    S = 512 * SS
    im = Image.new('RGBA', (S, S), CARBON + (255,))
    im.alpha_composite(glow_layer(im.size, S * 0.5, S * 0.5, S * 0.45, RASP_D, 0.8))
    d = ImageDraw.Draw(im)
    g = 26 * SS
    s = (S - g * 3) / 2
    tile(im, g, g, s, 5)
    tile(im, g * 2 + s, g, s, 9)
    tile(im, g, g * 2 + s, s, 7)
    tile(im, g * 2 + s, g * 2 + s, s, 11)
    downsample(im.convert('RGB'), 512, 512).save(os.path.join(out, 'icon.png'))

    # hero: a tilted cascade of tiles on the right, no text on the left
    W, H = 1920 * SS, 620 * SS
    im = background(W // 4, H // 4, glow_at=(W / 4 * 0.68, H / 8), glow_r=W / 4 * 0.45).resize((W, H), Image.BICUBIC).convert('RGBA')
    ts, gap = 150 * SS, 18 * SS
    grid = [[0, 1, 2, 0, 1, 0], [2, 3, 4, 5, 3, 1], [11, 10, 9, 8, 7, 6]]
    bw = 6 * ts + 7 * gap
    bx, by = W - bw - 110 * SS, (H - (3 * ts + 4 * gap)) / 2
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((bx - 2 * SS, by - 2 * SS, bx + bw + 2 * SS, by + 3 * ts + 4 * gap + 2 * SS), 34 * SS, fill=SLATE)
    d.rounded_rectangle((bx, by, bx + bw, by + 3 * ts + 4 * gap), 32 * SS, fill=CARBON)
    for j, row in enumerate(grid):
        for i, e in enumerate(row):
            x, y = bx + gap + i * (ts + gap), by + gap + j * (ts + gap)
            d.rounded_rectangle((x, y, x + ts, y + ts), 18 * SS, fill=GRAPHITE)
    for j, row in enumerate(grid):
        for i, e in enumerate(row):
            if e:
                tile(im, bx + gap + i * (ts + gap), by + gap + j * (ts + gap), ts, e)
    hero = downsample(im.convert('RGB'), 1920, 620)
    hero.save(os.path.join(out, 'hero.png'))
    box = tuple(int(v / SS) for v in (bx - 20 * SS, by - 20 * SS, bx + bw + 20 * SS, by + 3 * ts + 4 * gap + 20 * SS))

    # logo: 2048 wordmark with the raspberry underline
    f = font('ExtraBold', 300 * SS)
    tw = int(f.getlength('2048')) + 80 * SS
    lg = Image.new('RGBA', (tw, 420 * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(lg)
    d.text((40 * SS, 0), '2048', font=f, fill=WHITE)
    d.rounded_rectangle((52 * SS, 360 * SS, 52 * SS + 150 * SS, 376 * SS), 8 * SS, fill=RASP_L)
    lg = trim(lg)
    lg = lg.resize((lg.width // SS, lg.height // SS), Image.LANCZOS)
    lg.save(os.path.join(out, 'logo.png'))

    _card_and_cover(out, hero, lg, box=box)


def _card_and_cover(out, hero, logo, box):
    """box: the playfield in the hero (x0, y0, x1, y1), reused for the card and cover."""
    # card 1280x720: the playfield on the right under a scrim, logo on the left
    card = Image.new('RGBA', (1280, 720), VOID + (255,))
    card.alpha_composite(glow_layer((1280, 720), 860, 360, 420, RASP_D, 0.9))
    art = hero.crop(box)
    k = 640 / art.height
    art = art.resize((int(art.width * k), 640), Image.LANCZOS).convert('RGBA')
    card.alpha_composite(art, (1280 - art.width + int(art.width * 0.18), 40))
    fade = Image.new('RGBA', (1280, 720))
    fp = fade.load()
    for x in range(1280):
        a = int(255 * (0.35 + 0.6 * max(0.0, min(1.0, 1 - (x - 380) / 420))))
        for y in range(720):
            fp[x, y] = VOID + (a,)
    card.alpha_composite(fade)
    k = min(560 / logo.width, 240 / logo.height)
    lg = logo.resize((int(logo.width * k), int(logo.height * k)), Image.LANCZOS)
    card.alpha_composite(lg, (80, (720 - lg.height) // 2))
    card.convert('RGB').save(os.path.join(out, 'card.png'))

    # cover 600x900: logo on top, art below
    cov = Image.new('RGBA', (600, 900), VOID + (255,))
    cov.alpha_composite(glow_layer((600, 900), 300, 600, 380, RASP_D, 0.8))
    art = hero.crop(box)
    k = 560 / art.width
    art = art.resize((560, int(art.height * k)), Image.LANCZOS).convert('RGBA')
    mask = Image.new('L', art.size, 255)
    mp = mask.load()
    for y in range(art.height):
        for x in range(art.width):
            e = min(x, art.width - 1 - x, y, art.height - 1 - y)
            mp[x, y] = int(255 * min(1.0, e / 60))
    cov.paste(art, (20, 470 + (400 - art.height) // 2), mask)
    k = min(480 / logo.width, 240 / logo.height)
    lg = logo.resize((int(logo.width * k), int(logo.height * k)), Image.LANCZOS)
    cov.alpha_composite(lg, ((600 - lg.width) // 2, 140))
    cov.convert('RGB').save(os.path.join(out, 'cover.png'))


if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] not in ('snake', '2048'):
        raise SystemExit('usage: make_art.py snake|2048 <media dir>')
    (snake_art if sys.argv[1] == 'snake' else game2048_art)(sys.argv[2])
    print('art written to', sys.argv[2])
