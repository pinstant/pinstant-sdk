# Original art for the example bridges: drawn here from rectangles, no third-party artwork.
# Font: Plus Jakarta Sans (OFL-1.1), from the kernel tree.
import sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter
FONT = sys.argv[1]
def font(sz, w=700):
    f = ImageFont.truetype(FONT, sz)
    try: f.set_variation_by_axes([w])
    except Exception: pass
    return f
def grad(w, h, a, b, c=None):
    im = Image.new("RGB", (w, h)); px = im.load()
    for y in range(h):
        for x in range(w):
            t = (x / w * 0.65 + y / h * 0.35)
            px[x, y] = tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))
    return im
def grid(im, step, col):
    d = ImageDraw.Draw(im, "RGBA")
    for x in range(0, im.width, step): d.line([(x, 0), (x, im.height)], fill=col)
    for y in range(0, im.height, step): d.line([(0, y), (im.width, y)], fill=col)
# pixel pictures: rows of characters, one colour per letter
MUG = ["....s...s.....", "...s...s......", "....s...s.....", "..............", ".wwwwwwwww....", ".wccccccccwww.", ".wccccccccw.w.",
       ".wccccccccw.w.", ".wccccccccwww.", ".wccccccccw...", ".wwwwwwwwww...", "..wwwwwwww...."]
CART = ["..kkkkkkkkkk..", ".kggggggggggk.", ".kgllllllllgk.", ".kglddddddlgk.", ".kglddddddlgk.", ".kglddddddlgk.", ".kgllllllllgk.",
        ".kggggggggggk.", ".kgg.gg.gg.gk.", ".kggggggggggk.", ".kkk......kkk.", "...kkkkkkkk..."]
FOLDER = ["................", ".yyyyyy.........", ".yooooyyyyyyyy..", ".yoooooooooooy..", ".yffffffffffffy.", ".yffffffffffffy.", ".yffffffffffffy.",
          ".yffffffffffffy.", ".yffffffffffffy.", ".yffffffffffffy.", ".yyyyyyyyyyyyyy.", "................"]
CODE = ["..............", "..bb......bb..", ".bb........bb.", "bb...tttt...bb", "b............b", "bb..tttttt..bb", ".bb........bb.",
        "..bb......bb..", "..............", "..............", "..............", ".............."]
BOX = ["..............", "..............", ".tttttttttttt.", "tllllllllllllt", ".tttttttttttt.", ".bbbbbbbbbbbb.", ".bffffffffffb.",
       ".bffffffffffb.", ".bffffffffffb.", ".bffffffffffb.", ".bbbbbbbbbbbb.", ".............."]
BLOCKS = ["..............", ".oooo.........", "oooooooooo....", "oooooooooo....", "..............", ".pppp.........", "pppppppppppp..",
          "pppppppppppp..", "..............", ".gggg.........", "gggggggg......", "gggggggg......"]
def pix(im, rows, x0, y0, s, pal, shadow=True):
    d = ImageDraw.Draw(im, "RGBA")
    for pas in ((1, 0) if shadow else (0,)):
        for r, row in enumerate(rows):
            for c, ch in enumerate(row):
                if ch == ".": continue
                x, y = x0 + c * s, y0 + r * s
                if pas: d.rectangle([x + s // 3, y + s // 3, x + s + s // 3 - 1, y + s + s // 3 - 1], fill=(0, 0, 0, 70))
                else: d.rectangle([x, y, x + s - 1, y + s - 1], fill=pal[ch])
THEMES = {
 "homebrew-hub": dict(a=(22, 34, 58), b=(92, 44, 110), title="Homebrew Hub", tag="Store Bridge",
    pics=[(MUG, {"w": (245, 240, 230), "c": (196, 122, 60), "s": (255, 255, 255, 150)}), (CART, {"k": (40, 44, 60), "g": (150, 156, 176), "l": (92, 110, 84), "d": (176, 204, 120)})]),
 "pico8-github": dict(a=(29, 43, 83), b=(126, 37, 83), title="PICO-8 carts on GitHub", tag="Store Bridge",
    pics=[(CODE, {"b": (41, 173, 255), "t": (255, 236, 39)}), (CART, {"k": (0, 0, 0), "g": (194, 195, 199), "l": (255, 0, 77), "d": (255, 163, 0)})]),
 "scratchbox": dict(a=(40, 30, 92), b=(214, 120, 34), title="ScratchBox", tag="Store Bridge",
    pics=[(BLOCKS, {"o": (255, 171, 25), "p": (153, 102, 255), "g": (89, 192, 89)}), (BOX, {"t": (150, 98, 52), "l": (196, 140, 80), "b": (120, 76, 40), "f": (176, 120, 64)})]),
 "folder": dict(a=(18, 44, 52), b=(30, 88, 96), title="Game files folder", tag="Store Bridge",
    pics=[(FOLDER, {"y": (214, 158, 46), "o": (244, 196, 88), "f": (250, 214, 120)}), (CART, {"k": (40, 44, 60), "g": (150, 156, 176), "l": (92, 110, 84), "d": (176, 204, 120)})]),
}
def build(name, out):
    t = THEMES[name]
    # icon 512: both pictures, overlapped
    im = grad(512, 512, t["a"], t["b"]); grid(im, 32, (255, 255, 255, 14))
    pix(im, t["pics"][1][0], 196, 190, 20, t["pics"][1][1]); pix(im, t["pics"][0][0], 56, 84, 22, t["pics"][0][1])
    im.save(f"{out}/icon.png")
    # hero 1920x620: no text, subject in the right two-thirds
    im = grad(1920, 620, t["a"], t["b"]); grid(im, 40, (255, 255, 255, 12))
    pix(im, t["pics"][0][0], 900, 120, 32, t["pics"][0][1]); pix(im, t["pics"][1][0], 1380, 170, 30, t["pics"][1][1])
    im.save(f"{out}/hero.png")
    # card 1280x720: pictures and the title
    im = grad(1280, 720, t["a"], t["b"]); grid(im, 40, (255, 255, 255, 12))
    pix(im, t["pics"][0][0], 120, 110, 26, t["pics"][0][1]); pix(im, t["pics"][1][0], 800, 130, 26, t["pics"][1][1])
    d = ImageDraw.Draw(im); d.text((120, 520), t["title"], font=font(96, 800), fill=(255, 255, 255)); d.text((124, 640), t["tag"], font=font(40, 500), fill=(255, 255, 255, 200))
    im.save(f"{out}/card.png")
    # logo: transparent, the title with a soft shadow, trimmed to its edges
    f = font(150, 800); tmp = Image.new("RGBA", (1280, 400), (0, 0, 0, 0)); d = ImageDraw.Draw(tmp)
    while d.textlength(t["title"], font=f) > 1230: f = font(f.size - 6, 800)
    sh = Image.new("RGBA", tmp.size, (0, 0, 0, 0)); ImageDraw.Draw(sh).text((24, 104), t["title"], font=f, fill=(0, 0, 0, 150)); sh = sh.filter(ImageFilter.GaussianBlur(6))
    tmp = Image.alpha_composite(tmp, sh); ImageDraw.Draw(tmp).text((20, 98), t["title"], font=f, fill=(255, 255, 255, 255))
    tmp.crop(tmp.getbbox()).save(f"{out}/logo.png")
import os
for n in (sys.argv[2:] or THEMES):
    os.makedirs(n, exist_ok=True); build(n, n)
    print(n, {k: Image.open(f"{n}/{k}.png").size for k in ("icon", "hero", "card", "logo")})
