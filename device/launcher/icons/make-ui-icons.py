#!/usr/bin/env python3
"""Small line icons for widget buttons and the weather details page (thin black lines,
transparent background; <name>_white.png for use on black). Drawn at 4x, scaled down."""
import math, os
from PIL import Image, ImageDraw, ImageFilter

S, N = 4, 64
W = 3 * S
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ui")
os.makedirs(out, exist_ok=True)


def new():
    im = Image.new("L", (N * S, N * S), 0)
    return im, ImageDraw.Draw(im)


def save(im, name):
    a = im.resize((N, N), Image.LANCZOS)
    for col, suffix in ((0, ""), (255, "_white")):
        rgba = Image.new("RGBA", (N, N), (col, col, col, 0))
        rgba.putalpha(a)
        rgba.save(os.path.join(out, name + suffix + ".png"))


def p(x, y):
    return (x * S, y * S)


def arrow_head(d, tip, angle, size=9):
    for da in (2.5, -2.5):
        a = angle + da
        d.line([p(*tip), p(tip[0] + size * math.cos(a), tip[1] + size * math.sin(a))], fill=255, width=W)


# refresh: open circle with an arrow head at its clockwise end
im, d = new()
d.arc([p(14, 14), p(50, 50)], start=-40, end=240, fill=255, width=W)
th = math.radians(240)
end = (32 + 18 * math.cos(th), 32 + 18 * math.sin(th))
dx, dy = -math.sin(th), math.cos(th)          # clockwise direction
nx, ny = -dy, dx
tip = (end[0] + dx * 9, end[1] + dy * 9)
d.polygon([p(*tip), p(end[0] + nx * 8 - dx * 2, end[1] + ny * 8 - dy * 2), p(end[0] - nx * 8 - dx * 2, end[1] - ny * 8 - dy * 2)], fill=255)
save(im, "refresh")

# plus
im, d = new()
d.line([p(32, 14), p(32, 50)], fill=255, width=W)
d.line([p(14, 32), p(50, 32)], fill=255, width=W)
save(im, "plus")

# settings: gear
im, d = new()
for i in range(8):
    an = i * math.pi / 4
    d.line([p(32 + 14 * math.cos(an), 32 + 14 * math.sin(an)), p(32 + 22 * math.cos(an), 32 + 22 * math.sin(an))], fill=255, width=W * 2)
d.ellipse([p(15, 15), p(49, 49)], fill=0)
d.ellipse([p(15, 15), p(49, 49)], outline=255, width=W)
d.ellipse([p(26, 26), p(38, 38)], outline=255, width=W)
save(im, "settings")

# humidity: drop
im, d = new()
pts = [p(32 + 14 * math.sin(t) , 40 - 14 * math.cos(t)) for t in [math.radians(x) for x in range(-130, 131, 5)]]
d.line([p(32, 10)] + [p(32 + 14 * math.sin(math.radians(x)), 38 + 14 * math.cos(math.radians(x))) for x in range(130, -131, -5)] + [p(32, 10)], fill=255, width=W, joint="curve")
save(im, "humidity")

# wind: three curved lines
im, d = new()
d.line([p(10, 24), p(40, 24)], fill=255, width=W); d.arc([p(36, 14), p(48, 26)], start=-180, end=90, fill=255, width=W)
d.line([p(10, 34), p(50, 34)], fill=255, width=W)
d.line([p(10, 44), p(34, 44)], fill=255, width=W); d.arc([p(30, 42), p(42, 54)], start=-90, end=180, fill=255, width=W)
save(im, "wind")

# pressure: gauge
im, d = new()
d.arc([p(10, 12), p(54, 56)], start=150, end=390, fill=255, width=W)
d.line([p(32, 34), p(44, 22)], fill=255, width=W)
d.ellipse([p(29, 31), p(35, 37)], fill=255)
save(im, "pressure")

# uv: small sun
im, d = new()
d.ellipse([p(22, 22), p(42, 42)], outline=255, width=W)
for i in range(8):
    an = i * math.pi / 4
    d.line([p(32 + 15 * math.cos(an), 32 + 15 * math.sin(an)), p(32 + 22 * math.cos(an), 32 + 22 * math.sin(an))], fill=255, width=W)
save(im, "uv")

# sunrise / sunset: half sun on horizon with arrow
for name, up in (("sunrise", True), ("sunset", False)):
    im, d = new()
    d.arc([p(18, 26), p(46, 54)], start=180, end=360, fill=255, width=W)
    d.line([p(8, 42), p(56, 42)], fill=255, width=W)
    d.line([p(32, 6), p(32, 20)], fill=255, width=W)
    ty, by = (6, 12) if up else (20, 14)
    d.line([p(32, ty), p(26, by)], fill=255, width=W)
    d.line([p(32, ty), p(38, by)], fill=255, width=W)
    save(im, name)

# visibility: eye
im, d = new()
d.arc([p(8, 14), p(56, 62)], start=200, end=340, fill=255, width=W)
d.arc([p(8, 2), p(56, 50)], start=20, end=160, fill=255, width=W)
d.ellipse([p(25, 25), p(39, 39)], outline=255, width=W)
save(im, "visibility")

# rain chance: umbrella
im, d = new()
d.chord([p(10, 12), p(54, 52)], start=180, end=360, outline=255, width=W)
d.line([p(32, 32), p(32, 50)], fill=255, width=W)
d.arc([p(32, 44), p(42, 54)], start=0, end=180, fill=255, width=W)
save(im, "rain")

# feels like: thermometer
im, d = new()
d.rounded_rectangle([p(26, 8), p(38, 42)], radius=6 * S, outline=255, width=W)
d.ellipse([p(21, 36), p(43, 58)], outline=255, width=W)
d.ellipse([p(27, 42), p(37, 52)], fill=255)
d.line([p(32, 24), p(32, 44)], fill=255, width=W)
save(im, "thermometer")
print("written to", out)
