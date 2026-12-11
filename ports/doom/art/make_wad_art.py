#!/usr/bin/env python3
"""Store/dashboard art (PLATFORM_PLAN.md 4a) for a Doom-engine game, built
from the game's own WAD graphics and its own in-game frames.

    python -I art/make_wad_art.py --wad <file.wad> --out <media dir>
        --hero <frame.png> [--hero-fy 0.5] [--icon-crop x,y,w,h]
        [--logo-text "TEXT"] [--no-cover]

- logo:  the WAD's M_DOOM menu logo (or --logo-text drawn with the WAD's own
         STCFN HUD font), transparent, trimmed.
- card:  TITLEPIC shown 4:3 in the middle of a 16:9 tile, the sides filled
         with the WAD's FLOOR4_8 flat, darkened.
- cover: TITLEPIC filling a 2:3 portrait (cropped, never squeezed) under a
         dark band carrying the logo.
- icon:  a square crop of TITLEPIC (--icon-crop in TITLEPIC pixels).
- hero:  an in-game frame rendered by the engine itself (320x200, no status
         bar), cropped to 1920x620.

Doom's 320x200 art is made for a 4:3 screen (pixels 1.2x taller than wide);
every image is shown that way. Upscaling is pixel art only: Scale2x (EPX)
then nearest neighbour; no smoothing, no stretching beyond Doom's own pixel
aspect. Output PNGs are 8-bit RGB(A) at the exact 4a sizes.

The OUTPUT is the WAD's artwork and carries the WAD's licence (Freedoom:
BSD-3-Clause; DOOM: id Software). Generated files are not committed.
Needs Pillow + numpy.

SPDX-License-Identifier: MIT (this script only)
"""
import argparse
import os
import struct
import sys

import numpy as np
from PIL import Image

SIZES = {'icon': (512, 512), 'hero': (1920, 620), 'card': (1280, 720), 'cover': (600, 900)}
LOGO_MAX = (1280, 400)
ASPECT = 1.2          # Doom pixel aspect (320x200 shown 4:3)


# ------------------------------------------------------------------ WAD
class Wad:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        kind, n, off = struct.unpack('<4sII', self.d[:12])
        if kind not in (b'IWAD', b'PWAD'):
            sys.exit(f'{path}: not a WAD')
        self.lumps = {}
        for i in range(n):
            p, s = struct.unpack('<II', self.d[off + 16 * i:off + 16 * i + 8])
            name = self.d[off + 16 * i + 8:off + 16 * i + 16].split(b'\0')[0].decode('latin-1').upper()
            self.lumps[name] = (p, s)          # last one wins, like the engine
        pal = self.lump('PLAYPAL')[:768]
        self.pal = np.frombuffer(pal, dtype=np.uint8).reshape(256, 3)

    def lump(self, name):
        p, s = self.lumps[name]
        return self.d[p:p + s]

    def has(self, name):
        return name in self.lumps

    def patch(self, name):
        """Doom picture format -> RGBA numpy array."""
        b = self.lump(name)
        w, h, _, _ = struct.unpack('<hhhh', b[:8])
        out = np.zeros((h, w, 4), dtype=np.uint8)
        cols = struct.unpack(f'<{w}I', b[8:8 + 4 * w])
        for x, c in enumerate(cols):
            top = -1
            while True:
                t = b[c]
                if t == 0xFF:
                    break
                # tall patches: delta offsets
                top = t if t > top else top + t
                ln = b[c + 1]
                px = b[c + 3:c + 3 + ln]
                for i, v in enumerate(px):
                    y = top + i
                    if 0 <= y < h:
                        out[y, x, :3] = self.pal[v]
                        out[y, x, 3] = 255
                c += ln + 4
        return out

    def flat(self, name):
        b = self.lump(name)
        idx = np.frombuffer(b[:4096], dtype=np.uint8).reshape(64, 64)
        rgb = self.pal[idx]
        return np.dstack([rgb, np.full((64, 64), 255, np.uint8)])


# ------------------------------------------------------------------ pixel scaling
def scale2x(a):
    """EPX / Scale2x on an HxWxC array (exact pixel-art upscale)."""
    p = np.pad(a, ((1, 1), (1, 1), (0, 0)), mode='edge')
    B = p[:-2, 1:-1]; D = p[1:-1, :-2]; E = p[1:-1, 1:-1]; F = p[1:-1, 2:]; H = p[2:, 1:-1]
    eq = lambda x, y: np.all(x == y, axis=2, keepdims=True)
    cond = ~eq(B, H) & ~eq(D, F)
    e0 = np.where(cond & eq(D, B), D, E)
    e1 = np.where(cond & eq(B, F), F, E)
    e2 = np.where(cond & eq(D, H), D, E)
    e3 = np.where(cond & eq(H, F), F, E)
    h, w, c = a.shape
    out = np.empty((h * 2, w * 2, c), dtype=a.dtype)
    out[0::2, 0::2] = e0; out[0::2, 1::2] = e1
    out[1::2, 0::2] = e2; out[1::2, 1::2] = e3
    return out


def upscale(a, w, h):
    """Pixel-art upscale of array a to exactly w x h: Scale2x while it fits,
    then nearest neighbour (no smoothing)."""
    while a.shape[1] * 2 <= w and a.shape[0] * 2 <= h * 1.05:
        a = scale2x(a)
    mode = 'RGBA' if a.shape[2] == 4 else 'RGB'
    return np.array(Image.fromarray(a, mode).resize((w, h), Image.NEAREST))


def doom_size(a, scale):
    """Display size of Doom art at `scale` screen pixels per source column."""
    return round(a.shape[1] * scale), round(a.shape[0] * scale * ASPECT)


def darken(a, f):
    out = a.copy()
    out[..., :3] = (out[..., :3].astype(np.float32) * f).astype(np.uint8)
    return out


def paste(dst, src, x, y):
    """Alpha-composite src (RGBA) onto dst (RGB/RGBA) at x, y (clipped)."""
    h, w = src.shape[:2]
    x0, y0 = max(x, 0), max(y, 0)
    x1, y1 = min(x + w, dst.shape[1]), min(y + h, dst.shape[0])
    if x1 <= x0 or y1 <= y0:
        return
    s = src[y0 - y:y1 - y, x0 - x:x1 - x]
    d = dst[y0:y1, x0:x1]
    if s.shape[2] == 4:
        al = s[..., 3:4].astype(np.float32) / 255
        d[..., :3] = (s[..., :3] * al + d[..., :3] * (1 - al)).astype(np.uint8)
    else:
        d[..., :3] = s[..., :3]


def tile(flat, w, h, scale):
    t = upscale(flat, flat.shape[1] * scale, flat.shape[0] * scale)
    reps = (h // t.shape[0] + 1, w // t.shape[1] + 1, 1)
    return np.tile(t, reps)[:h, :w]


def trim(a):
    ys, xs = np.nonzero(a[..., 3])
    return a[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def save(a, path, alpha=False):
    img = Image.fromarray(a[..., :4] if alpha else a[..., :3], 'RGBA' if alpha else 'RGB')
    img.save(path, optimize=True)
    print(f'  {os.path.basename(path)} {img.size[0]}x{img.size[1]}')


# ------------------------------------------------------------------ pieces
def text_logo(wad, text):
    """Text drawn with the WAD's own HUD font (STCFNxxx), as a patch."""
    glyphs = []
    for ch in text.upper():
        n = f'STCFN{ord(ch):03d}'
        if ch == ' ' or not wad.has(n):
            glyphs.append(None)
        else:
            glyphs.append(wad.patch(n))
    h = max(g.shape[0] for g in glyphs if g is not None)
    w = sum((g.shape[1] if g is not None else 4) + 1 for g in glyphs)
    out = np.zeros((h, w, 4), np.uint8)
    x = 0
    for g in glyphs:
        if g is None:
            x += 5
            continue
        y = h - g.shape[0]
        region = out[y:y + g.shape[0], x:x + g.shape[1]]
        m = g[..., 3] > 0
        region[m] = g[m]
        x += g.shape[1] + 1
    return out


def logo_art(wad, text=None):
    src = text_logo(wad, text) if text else wad.patch('M_DOOM')
    src = trim(src)
    s = min(LOGO_MAX[0] / src.shape[1], LOGO_MAX[1] / (src.shape[0] * ASPECT))
    w, h = doom_size(src, s)
    return upscale(src, w, h)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wad', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--hero', required=True, help='in-game frame, 320x200 PNG (no status bar)')
    ap.add_argument('--hero-fy', type=float, default=0.55, help='vertical centre of the hero crop (0..1)')
    ap.add_argument('--icon-crop', default=None, help='x,y,w,h in TITLEPIC pixels (default: centre)')
    ap.add_argument('--icon-src', default='TITLEPIC', help='lump for the icon (a 320x200 picture)')
    ap.add_argument('--logo-text', default=None, help='draw this text with the WAD font instead of M_DOOM')
    ap.add_argument('--card-src', default='TITLEPIC')
    ap.add_argument('--card-frame', default=None, help='use this 320x200 frame for the card (with the logo over it)')
    ap.add_argument('--icon-patch', default=None, help='icon = this patch (e.g. STFST01) on the dark flat')
    ap.add_argument('--no-cover', action='store_true')
    ap.add_argument('--cover-stack', action='store_true',
                    help='cover = TITLEPIC (top half) over the hero frame (bottom half), both whole and 4:3')
    a = ap.parse_args()
    wad = Wad(a.wad)
    os.makedirs(a.out, exist_ok=True)
    print(f'art: {a.wad} -> {a.out}')
    bg = darken(wad.flat('FLOOR4_8') if wad.has('FLOOR4_8') else np.zeros((64, 64, 4), np.uint8), 0.35)
    title = wad.patch(a.card_src)                      # 320x200
    logo = logo_art(wad, a.logo_text)
    save(logo, os.path.join(a.out, 'logo.png'), alpha=True)

    # card: TITLEPIC 4:3 (960x720) centred, flat at the sides
    W, H = SIZES['card']
    card = tile(bg, W, H, 4)
    tw = H * 4 // 3
    if a.card_frame:
        fr = np.array(Image.open(a.card_frame).convert('RGBA'))
        big = upscale(fr, W, round(200 * ASPECT * W / 320))       # 1280x960
        card = big[(big.shape[0] - H) // 2:(big.shape[0] - H) // 2 + H].copy()
        for y in range(H // 2):                                      # darken the top for the logo
            card[y] = darken(card[y:y + 1], 0.35 + 0.65 * y / (H // 2))[0]
        lw = int(W * 0.7)
        lh = round(lw * logo.shape[0] / logo.shape[1])
        paste(card, np.array(Image.fromarray(logo, 'RGBA').resize((lw, lh), Image.NEAREST)), (W - lw) // 2, 40)
    else:
        paste(card, upscale(title, tw, H), (W - tw) // 2, 0)
    save(card, os.path.join(a.out, 'card.png'))

    # cover: TITLEPIC filling 2:3 (cropped at the sides), dark band + logo on top
    if a.cover_stack and not a.no_cover:
        W, H = SIZES['cover']
        cover = np.zeros((H, W, 3), np.uint8)
        paste(cover, upscale(title, W, W * 3 // 4)[..., :3], 0, 0)
        fr = np.array(Image.open(a.hero).convert('RGB'))
        paste(cover, upscale(fr, W, W * 3 // 4), 0, H - W * 3 // 4)
        save(cover, os.path.join(a.out, 'cover.png'))
    elif not a.no_cover:
        W, H = SIZES['cover']
        big = upscale(title, H * 4 // 3, H)            # 1200x900, 4:3
        cover = big[:, (big.shape[1] - W) // 2:(big.shape[1] - W) // 2 + W].copy()
        band = int(H * 0.27)
        for y in range(band + 60):
            f = 0.0 if y < band else (y - band) / 60
            cover[y] = darken(cover[y:y + 1], f)[0]
        lw = int(W * 0.9)
        lh = round(lw * logo.shape[0] / logo.shape[1])
        if lh > band - 20:
            lh = band - 20
            lw = round(lh * logo.shape[1] / logo.shape[0])
        paste(cover, np.array(Image.fromarray(logo, 'RGBA').resize((lw, lh), Image.NEAREST)),
              (W - lw) // 2, (band - lh) // 2)
        save(cover, os.path.join(a.out, 'cover.png'))

    if a.icon_patch:
        p = trim(wad.patch(a.icon_patch))
        icon = tile(bg, 512, 512, 4)
        s_ = min(400 / p.shape[1], 400 / (p.shape[0] * ASPECT))
        w, h = doom_size(p, s_)
        paste(icon, upscale(p, w, h), (512 - w) // 2, (512 - h) // 2)
        save(icon, os.path.join(a.out, 'icon.png'))
        a.icon_src = None
    # icon: square crop (in display pixels) of a 320x200 picture
    src = wad.patch(a.icon_src) if a.icon_src else None
    disp = upscale(src, 1280, 960) if src is not None else None   # 4x, 4:3
    if a.icon_crop:
        x, y, w, h = (int(v) for v in a.icon_crop.split(','))
        sx, sy = 4, 4.8                                # source px -> display px
        side = int(max(w * sx, h * sy))
        cx, cy = int((x + w / 2) * sx), int((y + h / 2) * sy)
    else:
        side, cx, cy = 960, 640, 480
    x0 = min(max(cx - side // 2, 0), 1280 - side)
    y0 = min(max(cy - side // 2, 0), 960 - side)
    if disp is not None:
        crop = disp[y0:y0 + side, x0:x0 + side]
        icon = np.array(Image.fromarray(crop[..., :3], 'RGB').resize(SIZES['icon'], Image.NEAREST))
        save(icon, os.path.join(a.out, 'icon.png'))

    # hero: in-game frame, 6x wide, cropped to 620 high
    fr = np.array(Image.open(a.hero).convert('RGB'))
    if fr.shape[:2] != (200, 320):
        sys.exit(f'--hero must be a 320x200 frame, got {fr.shape[1]}x{fr.shape[0]}')
    W, H = SIZES['hero']
    big = upscale(fr, W, round(200 * ASPECT * W / 320))    # 1920x1440
    y0 = int((big.shape[0] - H) * a.hero_fy)
    save(big[y0:y0 + H], os.path.join(a.out, 'hero.png'))


if __name__ == '__main__':
    main()
