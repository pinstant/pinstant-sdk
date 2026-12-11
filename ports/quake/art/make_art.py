#!/usr/bin/env python3
"""Original art for the Quake port (PLATFORM_PLAN.md 4a), drawn procedurally:
a dark gothic fortress, a rune-carved gate with molten light, storm clouds and
embers. No id Software artwork or logos are used. The title is set in Pirata
One (SIL OFL 1.1, fonts/OFL.txt). Needs Pillow.

    python make_art.py [--keyart key.png] [--out ../media]

--keyart: optional painted key art (any size, 16:9-ish) used as the background
for hero/card instead of the procedural scene.
Art: CC BY 4.0, The Pinstant SDK authors (see ../README.md).
SPDX-License-Identifier: MIT (this script; the art it makes is CC BY 4.0)
"""
import argparse, math, os, random
from PIL import Image, ImageDraw, ImageFilter, ImageFont, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, 'fonts', 'PirataOne-Regular.ttf')
# rune glyphs as line segments in a 1x2 box centred on (0,0): (x1, y1, x2, y2)
RUNE_STROKES = [
    [(-.3, -1, -.3, 1), (-.3, -.6, .4, -1), (-.3, -.1, .4, -.5)],                  # fehu
    [(-.3, -1, -.3, 1), (-.3, -1, .4, -.4), (.4, -.4, .4, 1)],                    # uruz
    [(-.3, -1, -.3, 1), (-.3, -.5, .3, 0), (.3, 0, -.3, .5)],                     # thurisaz
    [(0, -1, 0, 1), (0, -1, .5, -.5), (0, -.3, .5, .2)],                          # ansuz
    [(-.4, -1, .4, 1), (.4, -1, -.4, 1)],                                         # gebo
    [(-.3, -1, -.3, 1), (.3, -1, .3, 1), (-.3, -.3, .3, .3)],                     # hagalaz
    [(0, -1, 0, 1), (-.4, -.3, .4, .3)],                                          # naudiz
    [(0, -1, 0, 1), (0, -.2, -.5, -.8), (0, -.2, .5, -.8)],                       # algiz
    [(0, -1, 0, 1), (0, -1, -.5, -.4), (0, -1, .5, -.4)],                         # tiwaz
    [(-.3, -1, -.3, 1), (-.3, -1, .3, -.5), (.3, -.5, -.3, 0), (-.3, 0, .3, .5), (.3, .5, -.3, 1)],  # berkanan
    [(-.4, -1, -.4, 1), (.4, -1, .4, 1), (-.4, -1, .4, -.2), (.4, -1, -.4, -.2)],   # mannaz
    [(0, -1, 0, 1), (0, -1, .5, -.5)],                                            # laguz
    [(-.4, -.4, .4, .4), (.4, -.4, -.4, .4), (-.4, -.4, 0, -1), (.4, -.4, 0, -1)],   # othala-ish
]


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))


def noise_layer(w, h, rnd, scale, octaves=5):
    """Cheap fractal value noise via upscaled random images."""
    acc = Image.new('F', (w, h), 0)
    amp, total = 1.0, 0.0
    for o in range(octaves):
        cw, ch = max(2, int(w / scale * 2 ** o)), max(2, int(h / scale * 2 ** o))
        small = Image.new('L', (cw, ch))
        small.putdata([rnd.randrange(256) for _ in range(cw * ch)])
        big = small.resize((w, h), Image.BICUBIC).convert('F')
        acc = ImageChops.add(acc.convert('RGB'), Image.new('RGB', (w, h)), 1, 0).convert('F') if False else acc
        acc = Image.eval(acc, lambda v: v)  # keep type
        acc = Image.blend(acc.convert('L'), big.convert('L'), amp / (total + amp)).convert('F')
        total += amp
        amp *= 0.55
    return acc.convert('L')


def scene(w, h, seed=7, focus_x=0.68):
    """Fortress + gate scene; the subject sits around focus_x of the width."""
    rnd = random.Random(seed)
    img = Image.new('RGB', (w, h))
    d = ImageDraw.Draw(img)
    top, mid, low = (14, 9, 8), (58, 30, 16), (120, 52, 18)
    for y in range(h):
        t = y / h
        c = lerp(top, mid, t / 0.6) if t < 0.6 else lerp(mid, low, (t - 0.6) / 0.4)
        d.line([(0, y), (w, y)], fill=c)
    # storm clouds
    cl = noise_layer(w, h, rnd, 260)
    cl = cl.point(lambda v: max(0, v - 110) * 2)
    tint = Image.new('RGB', (w, h), (150, 80, 35))
    img = Image.composite(tint, img, cl.point(lambda v: int(v * 0.45)))
    # glow behind the fortress
    gx, gy = int(w * focus_x), int(h * 0.78)
    glow = Image.new('L', (w, h), 0)
    ImageDraw.Draw(glow).ellipse([gx - w * 0.28, gy - h * 0.55, gx + w * 0.28, gy + h * 0.45], fill=255)
    glow = glow.filter(ImageFilter.GaussianBlur(h * 0.18))
    img = Image.composite(Image.new('RGB', (w, h), (230, 110, 30)), img, glow.point(lambda v: int(v * 0.55)))
    # distant mountains
    for layer, (col, base, amp) in enumerate((((40, 22, 14), 0.70, 0.12), ((24, 14, 10), 0.80, 0.08))):
        pts = [(0, h)]
        x = 0
        yv = h * base
        while x <= w:
            yv = min(h * (base + 0.05), max(h * (base - amp), yv + rnd.uniform(-1, 1) * h * 0.03))
            pts.append((x, yv))
            x += w / 60
        pts.append((w, h))
        ImageDraw.Draw(img).polygon(pts, fill=col)
    # fortress silhouette
    sil = Image.new('L', (w, h), 0)
    s = ImageDraw.Draw(sil)
    fw = w * 0.42
    x0 = gx - fw / 2
    ground = h * 0.86
    s.rectangle([x0, h * 0.55, x0 + fw, h], fill=255)
    for i in range(9):                       # towers with spires
        tx = x0 + fw * (i + 0.5) / 9 + rnd.uniform(-8, 8)
        tw = fw / 9 * rnd.uniform(0.45, 0.8)
        th = h * rnd.uniform(0.22, 0.48) * (1.25 if i in (3, 5) else 1)
        ty = h * 0.58 - th
        s.rectangle([tx - tw / 2, ty, tx + tw / 2, h], fill=255)
        s.polygon([(tx - tw / 2 - 4, ty), (tx, ty - th * 0.45), (tx + tw / 2 + 4, ty)], fill=255)
        for k in range(3):                   # battlements
            bx = tx - tw / 2 + k * tw / 2.5
            s.rectangle([bx, ty - 10, bx + tw / 6, ty], fill=255)
    # the gate: a pointed arch cut out and filled with light
    aw, ah = fw * 0.16, h * 0.26
    ax, ay = gx, ground
    arch = [(ax - aw / 2, ay), (ax - aw / 2, ay - ah * 0.6), (ax, ay - ah), (ax + aw / 2, ay - ah * 0.6), (ax + aw / 2, ay)]
    s.polygon(arch, fill=0)
    img = Image.composite(Image.new('RGB', (w, h), (12, 7, 6)), img, sil)
    # windows
    dd = ImageDraw.Draw(img)
    for _ in range(26):
        wx = rnd.uniform(x0 + 10, x0 + fw - 10)
        wy = rnd.uniform(h * 0.3, h * 0.75)
        if sil.getpixel((int(wx), int(wy))) > 0:
            dd.rectangle([wx, wy, wx + 3 + w // 900, wy + 7 + h // 300], fill=(255, 140, 40))
    # gate light
    gl = Image.new('L', (w, h), 0)
    ImageDraw.Draw(gl).polygon(arch, fill=255)
    core = gl.filter(ImageFilter.GaussianBlur(3))
    halo = gl.filter(ImageFilter.GaussianBlur(h * 0.05))
    img = Image.composite(Image.new('RGB', (w, h), (255, 120, 30)), img, halo.point(lambda v: int(v * 0.8)))
    swirl = noise_layer(w, h, rnd, 40, 3)
    hot = Image.composite(Image.new('RGB', (w, h), (255, 220, 140)), Image.new('RGB', (w, h), (230, 80, 20)), swirl)
    img = Image.composite(hot, img, core)
    # runes around the arch, drawn as strokes (Elder Futhark shapes, public domain)
    rl = Image.new('L', (w, h), 0)
    rd = ImageDraw.Draw(rl)
    n = 13
    rs = h * 0.022
    lw = max(2, int(h * 0.004))
    for i in range(n):
        t = i / (n - 1)
        ang = math.pi * (1 - t)
        rx = ax + math.cos(ang) * aw * 0.95
        ry = ay - ah * 0.55 - math.sin(ang) * ah * 0.62
        for (x1, y1, x2, y2) in RUNE_STROKES[(i * 7 + seed) % len(RUNE_STROKES)]:
            rd.line([(rx + x1 * rs, ry + y1 * rs), (rx + x2 * rs, ry + y2 * rs)], fill=255, width=lw)
    rglow = rl.filter(ImageFilter.GaussianBlur(4))
    img = Image.composite(Image.new('RGB', (w, h), (255, 110, 20)), img, rglow)
    img = Image.composite(Image.new('RGB', (w, h), (255, 200, 120)), img, rl)
    # lone figure before the gate
    fx, fy = ax + aw * 0.05, ay + h * 0.005
    fh = ah * 0.32
    fd = ImageDraw.Draw(img)
    fd.ellipse([fx - fh * 0.07, fy - fh, fx + fh * 0.07, fy - fh * 0.84], fill=(8, 5, 4))
    fd.polygon([(fx - fh * 0.16, fy - fh * 0.82), (fx + fh * 0.16, fy - fh * 0.82), (fx + fh * 0.12, fy - fh * 0.4),
                (fx + fh * 0.1, fy), (fx + fh * 0.02, fy), (fx, fy - fh * 0.35), (fx - fh * 0.02, fy),
                (fx - fh * 0.1, fy), (fx - fh * 0.12, fy - fh * 0.4)], fill=(8, 5, 4))
    fd.line([(fx + fh * 0.12, fy - fh * 0.6), (fx + fh * 0.42, fy - fh * 0.78)], fill=(8, 5, 4), width=max(2, int(fh * 0.05)))
    # ground and lava cracks
    gd = ImageDraw.Draw(img)
    gd.rectangle([0, ground, w, h], fill=(16, 9, 7))
    for _ in range(40):
        x = rnd.uniform(0, w)
        y = rnd.uniform(ground + 4, h)
        pts = [(x, y)]
        for _ in range(6):
            x += rnd.uniform(-w * 0.03, w * 0.03)
            y += rnd.uniform(-3, 6)
            pts.append((x, min(h, max(ground, y))))
        gd.line(pts, fill=(200, 70, 15), width=2)
    # embers
    em = Image.new('L', (w, h), 0)
    ed = ImageDraw.Draw(em)
    for _ in range(int(w * h / 9000)):
        x = rnd.gauss(gx, w * 0.22)
        y = rnd.uniform(h * 0.15, h)
        r = rnd.choice((1, 1, 1, 2, 2, 3))
        ed.ellipse([x - r, y - r, x + r, y + r], fill=rnd.randrange(120, 256))
    img = Image.composite(Image.new('RGB', (w, h), (255, 170, 70)), img, em.filter(ImageFilter.GaussianBlur(0.8)))
    # vignette
    vg = Image.new('L', (w, h), 0)
    ImageDraw.Draw(vg).ellipse([-w * 0.25, -h * 0.35, w * 1.25, h * 1.35], fill=255)
    vg = vg.filter(ImageFilter.GaussianBlur(min(w, h) * 0.2))
    img = Image.composite(img, Image.new('RGB', (w, h), (4, 2, 2)), vg)
    return img


def logo(text='QUAKE', height=300):
    f = ImageFont.truetype(FONT, int(height * 1.15))
    w = int(f.getlength(text)) + 80
    big = Image.new('L', (w, height + 160), 0)
    ImageDraw.Draw(big).text((40, 20), text, font=f, fill=255)
    bbox = big.getbbox()
    a = big.crop(bbox)
    W, H = a.size
    pad = 14
    alpha = Image.new('L', (W + 2 * pad, H + 2 * pad), 0)
    alpha.paste(a, (pad, pad))
    edge = alpha.filter(ImageFilter.MaxFilter(9))                       # dark rim
    grad = Image.new('RGB', alpha.size)
    gd = ImageDraw.Draw(grad)
    for y in range(alpha.size[1]):
        t = y / alpha.size[1]
        gd.line([(0, y), (alpha.size[0], y)], fill=lerp((255, 214, 140), (170, 60, 15), t))
    rust = noise_layer(alpha.size[0], alpha.size[1], random.Random(3), 30, 3)
    grad = Image.composite(grad, Image.new('RGB', alpha.size, (110, 45, 20)), rust.point(lambda v: 255 if v > 70 else 150))
    out = Image.new('RGBA', alpha.size, (0, 0, 0, 0))
    out.paste((20, 8, 4, 255), (0, 0), edge)
    out.paste(grad, (0, 0), alpha)
    out = out.crop(out.getbbox())
    if out.width > 1280 or out.height > 400:
        k = min(1280 / out.width, 400 / out.height)
        out = out.resize((int(out.width * k), int(out.height * k)), Image.LANCZOS)
    return out


def cover_crop(img, w, h, fx=0.5):
    k = max(w / img.width, h / img.height)
    r = img.resize((math.ceil(img.width * k), math.ceil(img.height * k)), Image.LANCZOS)
    x = int(min(max(0, r.width * fx - w / 2), r.width - w))
    y = (r.height - h) // 2
    return r.crop((x, y, x + w, y + h))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--keyart')
    ap.add_argument('--out', default=os.path.join(HERE, '..', 'media'))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    key = Image.open(a.keyart).convert('RGB') if a.keyart else None
    hero = cover_crop(key, 1920, 620, 0.5) if key else scene(1920, 620, focus_x=0.68)
    hero.save(os.path.join(a.out, 'hero.png'), optimize=True)
    lg = logo()
    lg.save(os.path.join(a.out, 'logo.png'), optimize=True)
    card = cover_crop(key, 1280, 720) if key else scene(1280, 720, seed=11, focus_x=0.5)
    card = card.point(lambda v: int(v * 0.8))
    l2 = lg.resize((int(lg.width * 0.62), int(lg.height * 0.62)), Image.LANCZOS)
    card.paste(l2, ((1280 - l2.width) // 2, 70), l2)
    card.save(os.path.join(a.out, 'card.png'), optimize=True)
    cover = scene(600, 900, seed=5, focus_x=0.5)
    l3 = lg.resize((520, int(lg.height * 520 / lg.width)), Image.LANCZOS)
    cover.paste(l3, (40, 70), l3)
    cover.save(os.path.join(a.out, 'cover.png'), optimize=True)
    icon = scene(1024, 1024, seed=9, focus_x=0.5).crop((112, 256, 912, 1056)).resize((512, 512), Image.LANCZOS)
    q = ImageFont.truetype(FONT, 330)
    ic = Image.new('L', (512, 512), 0)
    ImageDraw.Draw(ic).text((256, 230), 'Q', font=q, fill=255, anchor='mm')
    icon = Image.composite(Image.new('RGB', (512, 512), (20, 8, 4)), icon, ic.filter(ImageFilter.MaxFilter(11)))
    icon = Image.composite(Image.new('RGB', (512, 512), (240, 170, 90)), icon, ic)
    icon.save(os.path.join(a.out, 'icon.png'), optimize=True)
    print('wrote hero, logo, card, cover, icon to', os.path.abspath(a.out))


if __name__ == '__main__':
    main()
