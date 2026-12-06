#!/usr/bin/env python3
"""Generates the shipped ORIGINAL art: the 'sprigs' sprite pack and three pixel-art wallpapers.
Dev tool only (Pillow); the shell itself just loads the PNGs. Nothing here is derived from any third-party artwork."""
import math, os, random
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "sprites", "sprigs")
WALL = os.path.join(ROOT, "assets", "wallpapers")
os.makedirs(OUT, exist_ok=True); os.makedirs(WALL, exist_ok=True)

def rgba(h, a=255):
    h = h.lstrip('#'); return (int(h[0:2],16), int(h[2:4],16), int(h[4:6],16), a)

def outline(img, col):
    w, h = img.size; px = img.load(); out = img.copy(); o = out.load()
    for y in range(h):
        for x in range(w):
            if px[x, y][3] == 0:
                for dx, dy in ((1,0),(-1,0),(0,1),(0,-1)):
                    nx, ny = x+dx, y+dy
                    if 0 <= nx < w and 0 <= ny < h and px[nx, ny][3] > 0:
                        o[x, y] = col; break
    return out

def blob(d, box, fill):  d.ellipse(box, fill=fill)
def put(img, pts, col):
    for x, y in pts:
        if 0 <= x < 16 and 0 <= y < 16: img.putpixel((x, y), col)

def sprig(f):
    im = Image.new("RGBA", (16,16), (0,0,0,0)); d = ImageDraw.Draw(im); b = f
    g, gd, gl = rgba("#6fcf7a"), rgba("#3f9b4d"), rgba("#a6ec9a")
    blob(d, (2, 6+b, 13, 14), g)
    put(im, [(5,7+b),(6,7+b),(5,8+b)], gl)                       # shine
    put(im, [(7,5+b),(7,4+b),(8,3+b),(9,3+b),(10,4+b),(9,4+b),(8,4+b)], gd)  # stem + leaf
    put(im, [(9,2+b),(10,3+b),(11,3+b),(11,4+b)], gl)
    put(im, [(5,10+b),(10,10+b)], rgba("#20301f")); put(im, [(5,9+b),(10,9+b)], rgba("#20301f"))
    put(im, [(4,12+b),(11,12+b)], rgba("#f4a6a6"))                # blush
    put(im, [(7,12+b),(8,12+b)], rgba("#20301f"))                 # mouth
    return outline(im, rgba("#1d3a26"))

def cinder(f):
    im = Image.new("RGBA", (16,16), (0,0,0,0)); d = ImageDraw.Draw(im); b = f
    o, od, cr = rgba("#ff9a4d"), rgba("#d9622a"), rgba("#ffe2b8")
    blob(d, (3, 6+b, 12, 14), o)
    put(im, [(3,3+b),(3,4+b),(4,4+b),(4,5+b),(3,5+b),(4,6+b)], o); put(im, [(12,3+b),(12,4+b),(11,4+b),(11,5+b),(12,5+b),(11,6+b)], o)  # ears
    put(im, [(4,4+b),(11,4+b)], od)
    put(im, [(6,11+b),(7,12+b),(8,12+b),(9,11+b),(6,12+b),(9,12+b)], cr)   # muzzle
    put(im, [(5,9+b),(10,9+b),(5,8+b),(10,8+b)], rgba("#2a1608"))
    put(im, [(7,11+b),(8,11+b)], rgba("#2a1608"))
    # flame tail
    put(im, [(13,10),(14,9-b),(14,8-b),(13,8-b),(14,7-b)], rgba("#ffd34d")); put(im, [(13,9),(13,10)], rgba("#ff6a2a"))
    return outline(im, rgba("#4a1d0c"))

def pebble(f):
    im = Image.new("RGBA", (16,16), (0,0,0,0)); d = ImageDraw.Draw(im); b = f
    s, sd, m = rgba("#a9b0bd"), rgba("#7c8493"), rgba("#6fcf7a")
    d.rounded_rectangle((2, 5+b, 13, 14), radius=3, fill=s)
    put(im, [(3,13),(4,13),(11,13),(12,13),(12,12),(3,12)], sd)
    put(im, [(3,5+b),(4,5+b),(5,5+b),(4,4+b),(9,5+b),(10,5+b),(10,4+b),(11,5+b)], m)   # moss
    put(im, [(5,9+b),(6,9+b),(9,9+b),(10,9+b)], rgba("#1a1d24")); put(im, [(5,8+b),(9,8+b)], rgba("#e8edf6"))
    put(im, [(7,12+b),(8,12+b)], rgba("#1a1d24"))
    if f: put(im, [(5,9),(9,9)], sd)
    return outline(im, rgba("#2b2f39"))

def wisp(f):
    im = Image.new("RGBA", (16,16), (0,0,0,0)); d = ImageDraw.Draw(im); b = f
    c, cl = rgba("#8f86f5"), rgba("#c9c4ff")
    blob(d, (3, 3+b, 12, 11+b), c); d.rectangle((3, 8+b, 12, 12+b), fill=c)
    wav = [(3,13),(5,13),(7,13),(9,13),(11,13)] if not f else [(4,13),(6,13),(8,13),(10,13),(12,13)]
    put(im, wav, c)
    put(im, [(5,5+b),(6,4+b)], cl)
    put(im, [(5,8+b),(6,8+b),(9,8+b),(10,8+b),(5,7+b),(9,7+b)], rgba("#ffffff")); put(im, [(6,8+b),(10,8+b)], rgba("#2a2466"))
    put(im, [(7,10+b),(8,10+b)], rgba("#2a2466"))
    return outline(im, rgba("#2a2466"))

def dew(f):
    im = Image.new("RGBA", (16,16), (0,0,0,0)); d = ImageDraw.Draw(im); b = f
    t, tl = rgba("#4fd3cf"), rgba("#bff7f2")
    blob(d, (2, 6+b, 13, 14), t); d.polygon([(7,2+b),(5,7+b),(10,7+b)], fill=t); put(im, [(7,3+b),(8,3+b)], t)
    put(im, [(4,8+b),(5,8+b),(4,9+b)], tl)
    put(im, [(5,10+b),(10,10+b),(5,9+b),(10,9+b)], rgba("#0e3b3a"))
    put(im, [(7,12+b),(8,12+b)], rgba("#0e3b3a"))
    return outline(im, rgba("#0d4a52"))

creatures = [("Sprig","sprig.png",sprig),("Cinder","cinder.png",cinder),("Pebble","pebble.png",pebble),("Wisp","wisp.png",wisp),("Dew","dew.png",dew)]
manifest = ['name = "sprigs"', 'license = "CC0-1.0"', 'author = "PokeShell"', '']
for name, fn, fnc in creatures:
    strip = Image.new("RGBA", (32,16), (0,0,0,0))
    strip.paste(fnc(0), (0,0)); strip.paste(fnc(1), (16,0))
    strip.save(os.path.join(OUT, fn))
    manifest += ['[[creature]]', f'name = "{name}"', f'file = "{fn}"', 'frames = 2', '']
open(os.path.join(OUT, "pack.toml"), "w").write("\n".join(manifest))

# ---- wallpapers: 384x216 pixel-art landscapes (nearest-neighbour upscaled by the shell) --------------------------------
def lerp(a, b, t): return tuple(int(a[i] + (b[i]-a[i])*t) for i in range(3))
def landscape(name, sky_top, sky_bot, hills, stars, sun, seed):
    random.seed(seed)
    W, H = 384, 216
    im = Image.new("RGB", (W, H)); px = im.load()
    for y in range(H):
        c = lerp(sky_top, sky_bot, min(1, y / (H*0.75)))
        for x in range(W): px[x, y] = c
    d = ImageDraw.Draw(im)
    if stars:
        for _ in range(110):
            x, y = random.randrange(W), random.randrange(int(H*0.55)); v = random.choice([140,190,230])
            px[x, y] = (v, v, min(255, v+20))
    sx, sy, sr, sc = sun
    d.ellipse((sx-sr, sy-sr, sx+sr, sy+sr), fill=sc)
    for i, col in enumerate(hills):
        base = int(H*(0.52 + i*0.13)); amp = 16 + i*5; ph = random.random()*6
        for x in range(W):
            y0 = int(base + amp*math.sin(x/(38.0-i*5)+ph) + 7*math.sin(x/(13.0+i*3)+ph*2))
            d.line((x, y0, x, H), fill=col)
        for _ in range(26 - i*4):  # little trees
            x = random.randrange(W); y0 = int(base + amp*math.sin(x/(38.0-i*5)+ph) + 7*math.sin(x/(13.0+i*3)+ph*2))
            tc = tuple(max(0, v-18) for v in col)
            d.rectangle((x, y0-5-i, x+1, y0-1), fill=tc); d.rectangle((x-1, y0-8-i, x+2, y0-4-i), fill=tc)
    im.save(os.path.join(WALL, name))
landscape("ember-night.png", rgba("#10121c")[:3], rgba("#4a2a3a")[:3], [rgba("#2a1d2e")[:3], rgba("#1d1624")[:3], rgba("#130f19")[:3]], True, (300, 60, 14, (255, 190, 120)), 1)
landscape("tidepool.png", rgba("#06161c")[:3], rgba("#14515a")[:3], [rgba("#0f3c44")[:3], rgba("#0a2c33")[:3], rgba("#07191f")[:3]], True, (90, 52, 12, (190, 245, 240)), 2)
landscape("meadow-day.png", rgba("#8fd3f4")[:3], rgba("#f6efd2")[:3], [rgba("#9bd37a")[:3], rgba("#6fbd5f")[:3], rgba("#4a9e4d")[:3]], False, (280, 50, 15, (255, 244, 190)), 3)
print("assets written")
