#!/usr/bin/env python3
"""Store art for emulated games (Atari 2600, Game Boy, Game Boy Color, and
future systems), drawn from the game's own captured frames.

    import gameart
    gameart.render(title, plays, out_dir, name, 'gb', par=1.0, opts=g.get('art', {}))

title / plays are PIL images of raw console frames (one console pixel per
image pixel; `par` is the pixel aspect ratio, e.g. 12/7 for the NTSC TIA).
Writes, like games/tools/make_art.py (packaging.md section 4a):

  icon.png   512x512, opaque: a tight crop of the game's most recognisable
             sprite or title (opts['icon']), integer-scaled on its own
             background colour, with a small system badge
  hero.png   1920x620, opaque, no text: blurred, darkened gameplay backdrop
             and a sharp integer-scaled gameplay screen in a bezel drawn in
             the system's colours, in the right two-thirds
  logo.png   transparent, trimmed, <= 1280x400: the name in Plus Jakarta Sans
             ExtraBold, or the game's own title logo cut from its title
             screen (opts['logo_cut']) where it reads well
  card.png   1280x720: backdrop, framed title screen on the right, logo and
             system badge on the left
  cover.png  600x900: backdrop, logo on top, framed screen, system badge

Per-game opts (games.json "art"):
  icon:     {"src": "title"|"play1".., "box": [x0, y0, x1, y1], "bg": [r,g,b]}
  logo_cut: {"src": "title", "box": [...], "key": [[r,g,b], ...] | "bg",
             "outline": [r,g,b] (optional), "tol": 24}
  hero_play (0 = the title screen), card_src ("title"|"playN"), accent [r,g,b]

SPDX-License-Identifier: MIT
"""
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
SDK = os.path.dirname(os.path.dirname(HERE))
FONTS = os.path.join(SDK, 'games', 'fonts')

# design-system tokens
VOID = (13, 11, 16)
CARBON = (23, 20, 28)
GRAPHITE = (37, 33, 43)
SLATE = (57, 51, 63)
MIST = (184, 178, 192)
WHITE = (255, 255, 255)
RASP_L = (197, 90, 129)
RASP = (163, 34, 88)

# Bezel styles, in the colours of each system's icon (design/pinstant-ds/
# system-icons): body gradient, screen surround, a trim line, the LED.
SYSTEMS = {
    'atari2600': dict(name='Atari 2600', badge='ports/atari2600/art/system-icon.png',
                      body=(61, 50, 64), body_dark=(46, 37, 50), bezel=(24, 20, 27),
                      trim=(180, 104, 58), trim_dark=(143, 79, 42), led=(224, 64, 90)),
    'gb': dict(name='Game Boy', badge='ports/gameboy/art/system-icon-gb.png',
               body=(217, 211, 196), body_dark=(189, 181, 163), bezel=(111, 100, 120),
               trim=(184, 51, 106), trim_dark=None, led=(184, 51, 106)),
    'gbc': dict(name='Game Boy Color', badge='ports/gameboy/art/system-icon-gbc.png',
                body=(47, 176, 164), body_dark=(35, 137, 127), bezel=(61, 52, 70),
                trim=(242, 193, 78), trim_dark=None, led=(242, 193, 78)),
}

SS = 4  # supersampling for the bezel shapes


def font(weight, px):
    return ImageFont.truetype(os.path.join(FONTS, 'PlusJakartaSans-%s.ttf' % weight), int(px))


def mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


# ------------------------------------------------------------------ frames
def content_box(im, thresh=30):
    a = np.asarray(im.convert('RGB')).astype(int).sum(-1)
    ys, xs = np.where(a > thresh)
    if not len(xs):
        return (0, 0, im.width, im.height)
    return (int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1)


ROWS = None   # (y0, y1) picture rows shared by all frames of a game (TIA)


def screen_crop(im, par):
    """The visible picture: full LCD frames as they are; TIA frames cropped
    to the game's picture rows (overscan removed), full width."""
    if par == 1.0 or ROWS is None:
        return im
    return im.crop((0, ROWS[0], im.width, ROWS[1]))


def bg_color(im):
    a = np.asarray(im.convert('RGB')).reshape(-1, 3)
    vals, counts = np.unique(a, axis=0, return_counts=True)
    return tuple(int(v) for v in vals[counts.argmax()])


def accent(im):
    a = np.asarray(im.convert('RGB')).reshape(-1, 3).astype(int)
    sat = a.max(1) - a.min(1)
    score = sat * 2 + a.max(1)
    c = a[score.argmax()]
    if c.max() < 120 or sat[score.argmax()] < 40:
        return RASP_L
    return tuple(int(v) for v in c)


def pixels(im, s, par):
    """Nearest scaling: s whole steps vertically (half steps allowed), s*par
    horizontally, so every console pixel stays a sharp block."""
    return im.resize((round(im.width * s * par), round(im.height * s)), Image.NEAREST)


def best_scale(im, par, max_w, max_h, halves=False):
    s = min(max_w / (im.width * par), max_h / im.height)
    if s >= 1 or not halves:
        return max(1, math.floor(s)) if not halves else max(1, math.floor(s * 2) / 2)
    return s


# ------------------------------------------------------------------ pieces
def backdrop(frame, w, h, par, side='left', glow=None):
    """Blurred, darkened gameplay filling w x h, with a void fade on `side`
    (where text goes) and a soft light in the game's accent colour."""
    s = max(w / (frame.width * par), h / frame.height) * 1.15
    big = pixels(frame, s, par).convert('RGB')
    x, y = (big.width - w) // 2, (big.height - h) // 2
    im = big.crop((x, y, x + w, y + h)).filter(ImageFilter.GaussianBlur(max(w, h) / 70))
    im = Image.blend(im, Image.new('RGB', (w, h), VOID), 0.62)
    im = im.convert('RGBA')
    if glow:
        layer = Image.new('RGBA', (w, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(layer)
        r = max(w, h) * 0.35
        cx, cy = (w * 0.68, h * 0.5) if side == 'left' else (w * 0.5, h * 0.45)
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=tuple(glow) + (60,))
        im.alpha_composite(layer.filter(ImageFilter.GaussianBlur(r * 0.5)))
    fade = Image.new('L', (w, h), 0)
    fp = fade.load()
    if side == 'left':
        for xx in range(w):
            t = max(0.0, 1 - xx / (w * 0.62))
            v = int(235 * t ** 1.4)
            for yy in range(h):
                fp[xx, yy] = v
    elif side == 'top':
        for yy in range(h):
            t = max(0.0, 1 - yy / (h * 0.45))
            v = int(225 * t ** 1.3)
            for xx in range(w):
                fp[xx, yy] = v
    im.alpha_composite(Image.merge('RGBA', (*Image.new('RGB', (w, h), VOID).split(), fade)))
    return im


def framed(screen, sysname):
    """The screen inside a bezel in the system's colours, with a drop shadow.
    Returns an RGBA image; the screen pixels are pasted unscaled (sharp)."""
    st = dict(SYSTEMS[sysname])
    for k in ('body', 'body_dark'):          # muted: a frame, not a toy
        st[k] = mix(st[k], CARBON, 0.22)
    sw, sh = screen.size
    u = max(6, round(min(sw, sh) / 28))      # bezel unit
    pad = u * 2                              # dark surround around the screen
    rim = round(u * 1.5)                     # body around the surround
    top_extra = u                            # room for the trim line + LED
    iw, ih = sw + pad * 2, sh + pad * 2 + top_extra
    ow, oh = iw + rim * 2, ih + rim * 2
    sh_off, sh_blur = u * 2, u * 3
    W, H = ow + sh_blur * 3, oh + sh_blur * 3 + sh_off
    ox, oy = sh_blur * 3 // 2, sh_blur * 3 // 2

    out = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    shadow = Image.new('L', (W, H), 0)
    ImageDraw.Draw(shadow).rounded_rectangle((ox, oy + sh_off, ox + ow, oy + oh + sh_off), radius=rim * 2, fill=170)
    shadow = shadow.filter(ImageFilter.GaussianBlur(sh_blur))
    out.alpha_composite(Image.merge('RGBA', (*Image.new('RGB', (W, H), (0, 0, 0)).split(), shadow)))

    # body (supersampled): vertical gradient, top highlight, bottom trim band
    big = Image.new('RGBA', (ow * SS, oh * SS), (0, 0, 0, 0))
    grad = Image.new('RGB', (1, oh * SS))
    for y in range(oh * SS):
        grad.putpixel((0, y), mix(st['body'], st['body_dark'], y / (oh * SS)))
    grad = grad.resize((ow * SS, oh * SS))
    mask = Image.new('L', big.size, 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle((0, 0, ow * SS - 1, oh * SS - 1), radius=rim * 2 * SS, fill=255)
    big.paste(grad, (0, 0), mask)
    d = ImageDraw.Draw(big)
    hl = mix(st['body'], WHITE, 0.35)
    d.rounded_rectangle((SS, SS, ow * SS - 1 - SS, oh * SS - 1 - SS), radius=rim * 2 * SS - SS,
                        outline=hl + (110,), width=max(1, SS * u // 6))
    if st.get('trim_dark'):           # Atari: a wood band along the bottom of the body
        band = Image.new('RGBA', big.size, (0, 0, 0, 0))
        bd = ImageDraw.Draw(band)
        y0 = (oh - rim) * SS + SS * u // 3
        bd.rectangle((0, y0, ow * SS, oh * SS), fill=st['trim'] + (255,))
        for k in range(0, ow * SS, SS * u * 2):     # grain
            bd.line((k, y0, k + SS * u, oh * SS), fill=st['trim_dark'] + (120,), width=SS)
        big.paste(band, (0, 0), Image.composite(band.split()[3], Image.new('L', big.size, 0), mask))
    # dark surround
    ix0, iy0 = rim * SS, rim * SS
    d.rounded_rectangle((ix0, iy0, ix0 + iw * SS, iy0 + ih * SS), radius=u * 2 * SS, fill=st['bezel'] + (255,))
    # trim line + LED on the surround (the Game Boy's lines, the Atari's stripe)
    ly = iy0 + (pad + top_extra) * SS // 2
    d.line((ix0 + pad * SS * 2, ly, ix0 + iw * SS - pad * SS, ly), fill=st['trim'] + (255,), width=max(SS, SS * u // 4))
    lx, lr = ix0 + pad * SS * 0.9, SS * u * 0.45
    d.ellipse((lx - lr, ly - lr, lx + lr, ly + lr), fill=st['led'] + (255,))
    body = big.resize((ow, oh), Image.LANCZOS)
    out.alpha_composite(body, (ox, oy))
    # inner glass edge, then the screen itself, sharp
    sx, sy = ox + rim + pad, oy + rim + pad + top_extra
    ImageDraw.Draw(out).rectangle((sx - 2, sy - 2, sx + sw + 1, sy + sh + 1), fill=(0, 0, 0, 255))
    out.paste(screen.convert('RGB'), (sx, sy))
    return out, (sx, sy, sx + sw, sy + sh)


def badge(sysname, size, label=True, text_px=None):
    """The system icon in a rounded tile, optionally with the system name."""
    st = SYSTEMS[sysname]
    ic = Image.open(os.path.join(SDK, st['badge'])).convert('RGB').resize((size * SS, size * SS), Image.LANCZOS)
    m = Image.new('L', ic.size, 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, ic.width - 1, ic.height - 1), radius=int(size * SS * 0.24), fill=255)
    tile = Image.new('RGBA', ic.size, (0, 0, 0, 0))
    tile.paste(ic, (0, 0), m)
    tile = tile.resize((size, size), Image.LANCZOS)
    if not label:
        return tile
    f = font('Bold', text_px or size * 0.42)
    tw = int(f.getlength(st['name']))
    gap = size // 3
    im = Image.new('RGBA', (size + gap + tw + 4, size), (0, 0, 0, 0))
    im.alpha_composite(tile)
    asc, desc = f.getmetrics()
    ImageDraw.Draw(im).text((size + gap, (size - asc - desc) // 2 + 1), st['name'], font=f, fill=MIST + (255,))
    return im


def text_logo(name, color, max_w=1280, max_h=400):
    """The name in Plus Jakarta Sans ExtraBold, white, with an accent bar and
    a soft shadow; long names wrap onto two lines."""
    px = 200
    f = font('ExtraBold', px)
    words = name.split()
    lines = [name]
    if len(name) > 13 and len(words) > 1:
        best = None
        for i in range(1, len(words)):
            a, b = ' '.join(words[:i]), ' '.join(words[i:])
            w = max(f.getlength(a), f.getlength(b))
            if best is None or w < best[0]:
                best = (w, [a, b])
        lines = best[1]
    asc, desc = f.getmetrics()
    lh = int(px * 1.02)
    tw = int(max(f.getlength(l) for l in lines))
    bar_h = int(px * 0.09)
    pad = int(px * 0.25)
    W = tw + pad * 2
    H = lh * (len(lines) - 1) + asc + desc + bar_h * 3 + pad * 2
    text = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(text)
    y = pad
    for l in lines:
        d.text((pad, y), l, font=f, fill=WHITE + (255,))
        y += lh
    bb = text.getbbox()
    by = bb[3] + bar_h
    d.rounded_rectangle((pad + 4, by, pad + 4 + int(px * 1.1), by + bar_h), radius=bar_h // 2, fill=tuple(color) + (255,))
    shadow = Image.merge('RGBA', (*Image.new('RGB', (W, H), (0, 0, 0)).split(),
                                  text.split()[3].point(lambda v: v * 0.55).filter(ImageFilter.GaussianBlur(px * 0.06))))
    im = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    im.alpha_composite(shadow, (0, int(px * 0.03)))
    im.alpha_composite(text)
    im = im.crop(im.getbbox())
    k = min(max_w / im.width, max_h / im.height, 1.0)
    return im.resize((int(im.width * k), int(im.height * k)), Image.LANCZOS) if k < 1 else im


def cut_logo(src, spec, par, max_w=1280, max_h=400):
    """The game's own title logo: crop, key out the background colours,
    optional 1-pixel outline, integer scaled."""
    crop = src.crop(tuple(spec['box'])).convert('RGB')
    a = np.asarray(crop).astype(int)
    keys = [bg_color(crop)] if spec.get('key', 'bg') == 'bg' else spec['key']
    tol = spec.get('tol', 24)
    alpha = np.full(a.shape[:2], 255, np.uint8)
    for k in keys:
        alpha[np.abs(a - np.array(k)).sum(-1) <= tol] = 0
    im = Image.fromarray(np.dstack([a.astype(np.uint8), alpha]), 'RGBA')
    if spec.get('outline'):
        pad = Image.new('RGBA', (im.width + 2, im.height + 2), (0, 0, 0, 0))
        pad.alpha_composite(im, (1, 1))
        base = Image.new('RGBA', pad.size, tuple(spec['outline']) + (255,))
        base.putalpha(pad.split()[3].filter(ImageFilter.MaxFilter(3)))
        base.alpha_composite(pad)
        im = base
    im = im.crop(im.getbbox())
    s = best_scale(im, par, max_w - 40, max_h - 40)   # room for the shadow
    im = pixels(im, s, par)
    # soft shadow so it lifts off any backdrop
    W, H = im.width + 40, im.height + 40
    out = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    sh = Image.new('L', (W, H), 0)
    sh.paste(im.split()[3].point(lambda v: v * 0.6), (20, 26))
    out.alpha_composite(Image.merge('RGBA', (*Image.new('RGB', (W, H), (0, 0, 0)).split(), sh.filter(ImageFilter.GaussianBlur(8)))))
    out.alpha_composite(im, (20, 20))
    return out.crop(out.getbbox())


def fit(im, max_w, max_h, nearest=False):
    k = min(max_w / im.width, max_h / im.height)
    return im.resize((max(1, int(im.width * k)), max(1, int(im.height * k))), Image.NEAREST if nearest else Image.LANCZOS)


# ------------------------------------------------------------------ render
def render(title, plays, out, name, sysname, par=1.0, opts=None):
    opts = opts or {}
    os.makedirs(out, exist_ok=True)
    frames = {'title': title.convert('RGB')}
    for i, p in enumerate(plays):
        frames[f'play{i + 1}'] = p.convert('RGB')
    global ROWS
    ROWS = None
    if par != 1.0:
        boxes = [content_box(f) for f in frames.values()]
        y0, y1 = min(b[1] for b in boxes) - 2, max(b[3] for b in boxes) + 2
        if y1 - y0 < 192:                  # at least a full NTSC picture
            c = (y0 + y1) // 2
            y0, y1 = c - 96, c + 96
        ROWS = (max(0, y0), min(title.height, y1))
    play = frames.get(f"play{opts.get('hero_play', 1)}", frames['title'])
    cardsrc = frames.get(opts.get('card_src', 'title'), frames['title'])
    col = tuple(opts.get('accent', accent(frames['title'])))
    glow = mix(col, VOID, 0.35)

    if opts.get('logo_cut'):
        spec = opts['logo_cut']
        logo = cut_logo(frames[spec.get('src', 'title')], spec, par)
        logo_nearest = True
    else:
        logo = text_logo(name, col)
        logo_nearest = False
    logo.save(os.path.join(out, 'logo.png'))

    # hero 1920x620, no text: framed gameplay in the right two-thirds
    hero = backdrop(screen_crop(play, par), 1920, 620, par, 'left', glow)
    scr = screen_crop(play, par)
    s = best_scale(scr, par, 1100, 470)
    fr, _ = framed(pixels(scr, s, par), sysname)
    hero.alpha_composite(fr, (min(1920 - fr.width - 60, 1300 - fr.width // 2), (620 - fr.height) // 2 + 6))
    hero.convert('RGB').save(os.path.join(out, 'hero.png'))

    # card 1280x720: framed title screen right, logo + badge left
    card = backdrop(screen_crop(play, par), 1280, 720, par, 'left', glow)
    scr = screen_crop(cardsrc, par)
    s = best_scale(scr, par, 600, 520)
    fr, _ = framed(pixels(scr, s, par), sysname)
    card.alpha_composite(fr, (1280 - fr.width - 40, (720 - fr.height) // 2))
    room = 1280 - fr.width - 40 - 72 - 36
    lg = fit(logo, min(room, 560), 260, logo_nearest)
    bd = badge(sysname, 60, text_px=28)
    block = lg.height + 40 + bd.height
    y = (720 - block) // 2
    card.alpha_composite(lg, (72, y))
    card.alpha_composite(bd, (72, y + lg.height + 40))
    card.convert('RGB').save(os.path.join(out, 'card.png'))

    # cover 600x900: logo top, framed screen, badge at the bottom
    cov = backdrop(screen_crop(cardsrc, par), 600, 900, par, 'top', glow)
    scr = screen_crop(cardsrc, par)
    s = best_scale(scr, par, 470, 420, halves=True)
    fr, _ = framed(pixels(scr, s, par), sysname)
    lg = fit(logo, 520, 230, logo_nearest)
    bd = badge(sysname, 52, text_px=26)
    cov.alpha_composite(lg, ((600 - lg.width) // 2, 56 + (230 - lg.height) // 2))
    fy = 56 + 230 + 30
    cov.alpha_composite(fr, ((600 - fr.width) // 2, fy + max(0, (900 - 90 - fy - fr.height) // 2)))
    cov.alpha_composite(bd, ((600 - bd.width) // 2, 900 - bd.height - 36))
    cov.convert('RGB').save(os.path.join(out, 'cover.png'))

    # icon 512: a tight crop of the most recognisable sprite or title
    spec = opts.get('icon')
    if spec:
        src = frames[spec.get('src', 'title')]
        crop = src.crop(tuple(spec['box']))
    else:
        src = frames['title']
        crop = src.crop(content_box(src))
    bg = tuple(spec['bg']) if spec and spec.get('bg') else bg_color(crop)
    s = best_scale(crop, par, 420, 420)
    if s < 1:
        s = min(420 / (crop.width * par), 420 / crop.height)
    pic = pixels(crop, s, par)
    icon = Image.new('RGBA', (512, 512), bg + (255,))
    icon.alpha_composite(pic.convert('RGBA'), ((512 - pic.width) // 2, (512 - pic.height) // 2))
    # a gentle vertical light so flat colours don't look dead
    shade = Image.new('L', (1, 512))
    for y in range(512):
        shade.putpixel((0, y), int(46 * (y / 511)))
    icon.alpha_composite(Image.merge('RGBA', (*Image.new('RGB', (512, 512), (0, 0, 0)).split(), shade.resize((512, 512)))))
    b = badge(sysname, 84, label=False)
    ring = Image.new('RGBA', (b.width + 12, b.height + 12), (0, 0, 0, 0))
    ImageDraw.Draw(ring).rounded_rectangle((0, 0, ring.width - 1, ring.height - 1), radius=int(ring.width * 0.26), fill=VOID + (200,))
    ring.alpha_composite(b, (6, 6))
    icon.alpha_composite(ring, (512 - ring.width - 18, 512 - ring.height - 18))
    icon.convert('RGB').save(os.path.join(out, 'icon.png'))
