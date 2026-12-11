#!/usr/bin/env python3
"""Store art for the example screensavers from a host-harness frame
(common/host): card, hero, icon and cover are crops of the 1920x1080
frame, the logo is the title in Plus Jakarta Sans. Original art (CC BY 4.0,
The Pinstant SDK authors); needs Pillow.

    python common/make_art.py <frame.ppm|png> <saver dir> "<Title>"

SPDX-License-Identifier: MIT (this script)
"""
import os
import sys
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, '..', '..', '..', 'games', 'fonts', 'PlusJakartaSans-ExtraBold.ttf')


def crop(im, w, h, cx=0.5, cy=0.5, scale=1.0):
    """the largest w:h box around (cx, cy), shrunk by scale, resized to w x h"""
    W, H = im.size
    bw = min(W, H * w / h) / scale
    bh = bw * h / w
    x = min(max(cx * W - bw / 2, 0), W - bw)
    y = min(max(cy * H - bh / 2, 0), H - bh)
    return im.crop((int(x), int(y), int(x + bw), int(y + bh))).resize((w, h), Image.LANCZOS)


def main():
    src, out, title = sys.argv[1], sys.argv[2], sys.argv[3]
    im = Image.open(src).convert('RGB')
    m = os.path.join(out, 'media')
    os.makedirs(m, exist_ok=True)
    crop(im, 1280, 720).save(os.path.join(m, 'card.png'))
    crop(im, 1920, 620, 0.55, 0.5).save(os.path.join(m, 'hero.png'))
    crop(im, 512, 512, 0.5, 0.5, 1.2).save(os.path.join(m, 'icon.png'))
    crop(im, 600, 900, 0.5, 0.5).save(os.path.join(m, 'cover.png'))
    font = ImageFont.truetype(FONT, 220)
    l, t, r, b = font.getbbox(title)
    logo = Image.new('RGBA', (r - l + 8, b - t + 8), (0, 0, 0, 0))
    ImageDraw.Draw(logo).text((4 - l, 4 - t), title, font=font, fill=(255, 255, 255, 255))
    if logo.width > 1280 or logo.height > 400:
        logo.thumbnail((1280, 400), Image.LANCZOS)
    logo.save(os.path.join(m, 'logo.png'))
    print('art: wrote', m)


if __name__ == '__main__':
    main()
