#!/usr/bin/env python3
"""Weather icons for the launcher's weather widget, in the stock Line theme style:
thin black lines on a transparent background. Drawn at 4x and scaled down (anti-aliased)."""
import math, os
from PIL import Image, ImageDraw

S = 4            # supersampling
N = 96           # final size
W = 3 * S        # line width
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "weather")


def canvas():
    im = Image.new("L", (N * S, N * S), 0)   # mask: 255 = ink
    return im, ImageDraw.Draw(im)


def save(im, name):
    small = im.resize((N, N), Image.LANCZOS)
    rgba = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    rgba.putalpha(small)
    rgba.save(os.path.join(out, name + ".png"))


def sun(d, cx, cy, r, rays=True):
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=255, width=W)
    if rays:
        for i in range(8):
            a = i * math.pi / 4
            r1, r2 = r + 7 * S, r + 15 * S
            d.line((cx + r1 * math.cos(a), cy + r1 * math.sin(a), cx + r2 * math.cos(a), cy + r2 * math.sin(a)), fill=255, width=W)


def moon(d, cx, cy, r):
    # crescent: big circle minus offset circle (outline only)
    im2 = Image.new("L", (N * S, N * S), 0)
    d2 = ImageDraw.Draw(im2)
    d2.ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)
    d2.ellipse((cx - r + 0.55 * r, cy - r - 0.35 * r, cx + r + 0.55 * r, cy + r - 0.35 * r), fill=0)
    inner = im2.copy()
    inner = inner.resize((N * S, N * S))
    # outline = shape minus its erosion
    from PIL import ImageFilter
    er = im2.filter(ImageFilter.MinFilter(W * 2 + 1))
    ring = Image.eval(im2, lambda v: v)
    ring.paste(0, mask=er)
    d.bitmap((0, 0), ring, fill=255)


def cloud(d, x, y, w, erase_im=None):
    """Cloud outline with its bottom at y, left at x, width w."""
    h = w * 0.55
    shape = Image.new("L", (N * S, N * S), 0)
    s = ImageDraw.Draw(shape)
    r1 = h * 0.45
    s.ellipse((x, y - 2 * r1, x + 2 * r1, y), fill=255)                       # left bump
    r2 = h * 0.62
    s.ellipse((x + w * 0.28, y - h - r2 * 0.2, x + w * 0.28 + 2 * r2, y - h - r2 * 0.2 + 2 * r2), fill=255)  # top bump
    r3 = h * 0.5
    s.ellipse((x + w - 2 * r3, y - 2 * r3, x + w, y), fill=255)               # right bump
    s.rectangle((x + r1, y - r1 * 1.2, x + w - r3, y), fill=255)
    from PIL import ImageFilter
    er = shape.filter(ImageFilter.MinFilter(W * 2 + 1))
    return shape, er


def draw_cloud(im, d, x, y, w):
    shape, er = cloud(d, x, y, w)
    # clear what is behind the cloud, then draw its outline
    im.paste(0, mask=shape)
    ring = shape.copy()
    ring.paste(0, mask=er)
    d.bitmap((0, 0), ring, fill=255)


def drops(d, xs, y0, length, slant=4):
    for x in xs:
        d.line((x * S, y0 * S, (x - slant) * S, (y0 + length) * S), fill=255, width=W)


def flakes(d, pts, r=5):
    for (x, y) in pts:
        for i in range(3):
            a = i * math.pi / 3
            d.line(((x - r * math.cos(a)) * S, (y - r * math.sin(a)) * S, (x + r * math.cos(a)) * S, (y + r * math.sin(a)) * S), fill=255, width=W)


os.makedirs(out, exist_ok=True)

im, d = canvas(); sun(d, 48 * S, 48 * S, 17 * S); save(im, "clear")
im, d = canvas(); moon(d, 46 * S, 50 * S, 26 * S); save(im, "night")
im, d = canvas(); sun(d, 58 * S, 36 * S, 13 * S); draw_cloud(im, d, 10 * S, 80 * S, 62 * S); save(im, "partly")
im, d = canvas(); moon(d, 60 * S, 34 * S, 17 * S); draw_cloud(im, d, 10 * S, 80 * S, 62 * S); save(im, "partly_night")
im, d = canvas(); draw_cloud(im, d, 12 * S, 72 * S, 72 * S); save(im, "cloudy")
im, d = canvas()
draw_cloud(im, d, 12 * S, 54 * S, 72 * S)
for y, x0, x1 in [(66, 14, 82), (76, 22, 74), (86, 14, 82)]:
    d.line((x0 * S, y * S, x1 * S, y * S), fill=255, width=W)
save(im, "fog")
im, d = canvas(); draw_cloud(im, d, 12 * S, 60 * S, 72 * S); drops(d, [32, 48, 64], 68, 16); save(im, "rain")
im, d = canvas(); draw_cloud(im, d, 12 * S, 60 * S, 72 * S); flakes(d, [(30, 76), (48, 84), (66, 76)]); save(im, "snow")
im, d = canvas()
draw_cloud(im, d, 12 * S, 60 * S, 72 * S)
d.line([(52 * S, 64 * S), (42 * S, 78 * S), (54 * S, 78 * S), (44 * S, 92 * S)], fill=255, width=W, joint="curve")
save(im, "thunder")
print("written to", out)
