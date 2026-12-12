#!/usr/bin/env python3
"""Generates the two shipped Japanese-inspired wallpapers (original art, drawn from geometry + noise; nothing traced).
Dev tool only (Pillow + numpy). Output: assets/wallpapers/midnight-lake.png and sakura-dawn.png (1920x1080)."""
import math, os, random
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "wallpapers")
W, H, SS = 1920, 1080, 2          # final size and supersampling factor
SW, SH = W * SS, H * SS

def hexc(h, a=255):
    h = h.lstrip('#'); return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), a)

def vgrad(stops):
    """stops: [(y_fraction, '#hex'), ...] -> RGBA image SWxSH"""
    ys = np.linspace(0, 1, SH)
    cols = np.array([[int(c[1:3], 16), int(c[3:5], 16), int(c[5:7], 16)] for _, c in stops], float)
    xs = np.array([s for s, _ in stops])
    ch = [np.interp(ys, xs, cols[:, i]) for i in range(3)]
    arr = np.stack(ch, 1)[:, None, :].repeat(SW, 1)
    return Image.fromarray(arr.astype(np.uint8), "RGB").convert("RGBA")

def ridge(rng, base, amp, freq_set, seed_off=0, peak=None):
    """heights for each x (SS px) -> y of the ridge line"""
    x = np.linspace(0, 1, SW)
    y = np.zeros(SW)
    for i, (f, a) in enumerate(freq_set):
        ph = rng.random() * 6.28
        y += a * np.sin(x * f * 6.28 + ph)
    y = base + amp * y / max(1e-6, sum(a for _, a in freq_set))
    if peak:  # (cx, width, height) cone peak (a simple symmetric volcano profile)
        cx, wd, ht = peak
        d = np.abs(x - cx) / wd
        cone = np.where(d < 1, ht * (1 - d) ** 1.25, 0)
        y = np.minimum(y, base - cone) if False else y - cone
    return y

def poly_from_ridge(y, bottom):
    pts = [(i, float(y[i])) for i in range(0, SW, 4)] + [(SW, float(y[-1])), (SW, bottom), (0, bottom)]
    return pts

def torii(d, cx, base_y, s, col):
    """Simple torii silhouette from geometry. s = pillar height in px."""
    pw = s * 0.09                      # pillar width
    gap = s * 0.62                     # distance between pillar centres
    top = base_y - s
    for sx in (-1, 1):                 # pillars (slightly tapered)
        x = cx + sx * gap / 2
        d.polygon([(x - pw / 2 * 1.08, base_y), (x + pw / 2 * 1.08, base_y), (x + pw / 2 * 0.9, top), (x - pw / 2 * 0.9, top)], fill=col)
    nuki_y = top + s * 0.22            # lower tie beam
    d.rectangle([cx - gap / 2 - pw * 1.3, nuki_y, cx + gap / 2 + pw * 1.3, nuki_y + pw * 0.62], fill=col)
    # kasagi: upswept top beam
    ky = top - pw * 0.2
    L = gap / 2 + pw * 3.4
    pts_top = [(cx + t * L, ky - pw * 1.15 * (abs(t) ** 2.6) - pw * 0.55) for t in np.linspace(-1, 1, 40)]
    pts_bot = [(cx + t * L * 0.93, ky + pw * 0.35 - pw * 0.7 * (abs(t) ** 2.6)) for t in np.linspace(1, -1, 40)]
    d.polygon(pts_top + pts_bot, fill=col)
    d.rectangle([cx - gap / 2 - pw * 0.7, ky + pw * 0.25, cx + gap / 2 + pw * 0.7, ky + pw * 0.95], fill=col)  # shimaki

def blossom_branch(d, rng, x0, y0, x1, y1, col, pink, steps=60, spread=1.0, petals=True):
    """curved branch from (x0,y0) to (x1,y1) with side twigs and blossom clusters"""
    pts = []
    for i in range(steps + 1):
        t = i / steps
        x = x0 + (x1 - x0) * t + math.sin(t * 3.1) * 40 * SS
        y = y0 + (y1 - y0) * t + math.sin(t * 5.3 + 1) * 18 * SS
        pts.append((x, y))
    for i in range(len(pts) - 1):
        wdt = max(2, int((14 - 12 * i / len(pts)) * SS))
        d.line([pts[i], pts[i + 1]], fill=col, width=wdt)
    blooms = []
    for i in range(6, len(pts), 2):
        bx, by = pts[i]
        for _ in range(3):
            ang = rng.random() * 6.28
            ln = (30 + rng.random() * 90) * SS * spread
            ex, ey = bx + math.cos(ang) * ln, by + math.sin(ang) * ln * 0.6
            d.line([(bx, by), (ex, ey)], fill=col, width=max(2, 3 * SS))
            blooms.append((ex, ey))
    return blooms

def draw_blooms(layer, rng, blooms, colors):
    d = ImageDraw.Draw(layer)
    for (bx, by) in blooms:
        for _ in range(9):
            ox, oy = (rng.random() - .5) * 46 * SS, (rng.random() - .5) * 34 * SS
            r = (4 + rng.random() * 6) * SS
            c = colors[int(rng.random() * len(colors))]
            d.ellipse([bx + ox - r, by + oy - r, bx + ox + r, by + oy + r], fill=c)

def make(name, pal, seed):
    rng = random.Random(seed); nrng = np.random.default_rng(seed)
    img = vgrad(pal["sky"])
    # ---- stars (night) or soft clouds (day)
    layer = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); d = ImageDraw.Draw(layer)
    if pal["night"]:
        for _ in range(900):
            x, y = rng.random() * SW, (rng.random() ** 1.6) * SH * 0.62
            a = int(60 + rng.random() * 170); r = (0.6 + rng.random() * 1.5) * SS
            d.ellipse([x - r, y - r, x + r, y + r], fill=(235, 232, 255, a))
        for _ in range(22):
            x, y = rng.random() * SW, rng.random() * SH * 0.45; r = (2.2 + rng.random() * 2) * SS
            for k in (1, 2.4):
                d.line([(x - r * 2.2 * k, y), (x + r * 2.2 * k, y)], fill=(235, 232, 255, int(150 / k)), width=max(1, SS))
                d.line([(x, y - r * 2.2 * k), (x, y + r * 2.2 * k)], fill=(235, 232, 255, int(150 / k)), width=max(1, SS))
    img.alpha_composite(layer.filter(ImageFilter.GaussianBlur(0.6 * SS)))
    # ---- sun/moon with halo
    mx, my, mr = SW * pal["orb"][0], SH * pal["orb"][1], SH * pal["orb"][2]
    halo = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); hd = ImageDraw.Draw(halo)
    for k, a in ((7.0, 14), (4.6, 22), (3.0, 32), (1.9, 48)):
        hd.ellipse([mx - mr * k, my - mr * k, mx + mr * k, my + mr * k], fill=pal["halo"] + (a,))
    img.alpha_composite(halo.filter(ImageFilter.GaussianBlur(SH * 0.045)))
    od = ImageDraw.Draw(img)
    od.ellipse([mx - mr, my - mr, mx + mr, my + mr], fill=pal["orb_col"] + (255,))
    crat = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); cd = ImageDraw.Draw(crat)
    for _ in range(14):
        a = rng.random() * 6.28; rr = rng.random() ** .5 * mr * .78
        cx, cy = mx + math.cos(a) * rr, my + math.sin(a) * rr; r = (6 + rng.random() * 22) * SS
        cd.ellipse([cx - r, cy - r, cx + r, cy + r], fill=pal["orb_shade"] + (46,))
    mask = Image.new("L", (SW, SH), 0); ImageDraw.Draw(mask).ellipse([mx - mr, my - mr, mx + mr, my + mr], fill=255)
    crat.putalpha(Image.composite(crat.getchannel("A"), Image.new("L", (SW, SH), 0), mask))
    img.alpha_composite(crat.filter(ImageFilter.GaussianBlur(2 * SS)))
    # ---- soft clouds near the horizon
    cl = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); cd = ImageDraw.Draw(cl)
    for _ in range(26):
        x, y = rng.random() * SW, SH * (0.30 + rng.random() * 0.26)
        w, h = (260 + rng.random() * 520) * SS, (16 + rng.random() * 34) * SS
        cd.ellipse([x - w / 2, y - h / 2, x + w / 2, y + h / 2], fill=pal["cloud"] + (int(30 + rng.random() * 40),))
    img.alpha_composite(cl.filter(ImageFilter.GaussianBlur(18 * SS)))
    # ---- mountain ranges (far -> near) with mist between
    horizon = SH * 0.66
    ranges = [
        dict(col=pal["m"][0], base=horizon - SH * .16, amp=SH * .075, f=[(1.1, 1), (2.7, .5), (6.1, .25)], peak=(0.28, 0.20, SH * 0.20)),
        dict(col=pal["m"][1], base=horizon - SH * .10, amp=SH * .08, f=[(1.6, 1), (3.9, .55), (8.3, .22)], peak=None),
        dict(col=pal["m"][2], base=horizon - SH * .045, amp=SH * .06, f=[(2.1, 1), (5.0, .5), (11.3, .2)], peak=None),
    ]
    for i, r in enumerate(ranges):
        y = ridge(rng, r["base"], r["amp"], r["f"], peak=r["peak"])
        layer = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); ImageDraw.Draw(layer).polygon(poly_from_ridge(y, horizon + 4 * SS), fill=r["col"] + (255,))
        if r["peak"] and pal.get("snow"):  # snow cap on the cone peak
            cx = int(r["peak"][0] * SW); top = int(y[cx])
            sd = ImageDraw.Draw(layer)
            for x in range(max(0, cx - 150 * SS), min(SW, cx + 150 * SS), 3):
                yy = y[x]
                if yy < top + (60 * SS) * (1 - abs(x - cx) / (150 * SS)) * (0.7 + 0.3 * math.sin(x * 0.05)):
                    sd.line([(x, yy), (x, min(yy + 26 * SS + 14 * SS * math.sin(x * 0.09), horizon))], fill=pal["snow"] + (235,), width=3)
        img.alpha_composite(layer)
        mist = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); md = ImageDraw.Draw(mist)
        for k in range(8):
            yy = horizon - SH * (0.02 + 0.06 * (3 - i)) + k * 10 * SS
            md.rectangle([0, yy, SW, yy + 10 * SS], fill=pal["mist"] + (int(9 + 3 * k),))
        img.alpha_composite(mist.filter(ImageFilter.GaussianBlur(22 * SS)))
    # ---- lake with reflections
    lake = vgrad(pal["lake"]).crop((0, int(horizon), SW, SH))
    img.paste(lake, (0, int(horizon)))
    refl = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); rd = ImageDraw.Draw(refl)
    for k in range(70):
        t = k / 70.0
        yy = horizon + 8 * SS + t * (SH - horizon) * 0.95
        ww = mr * (1.7 - t * 0.9) * (0.5 + rng.random() * 0.7)
        off = math.sin(k * 1.7) * mr * 0.08 * (1 + t * 2)
        rd.rounded_rectangle([mx + off - ww, yy, mx + off + ww, yy + (3 + 3 * t) * SS], radius=3 * SS, fill=pal["orb_col"] + (int(120 * (1 - t) ** 1.2),))
    img.alpha_composite(refl.filter(ImageFilter.GaussianBlur(1.4 * SS)))
    # ---- island + torii, trees
    sil = pal["sil"] + (255,)
    sl = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); sd = ImageDraw.Draw(sl)
    ix, iy = SW * 0.62, horizon + SH * 0.075
    sd.ellipse([ix - 300 * SS, iy - 46 * SS, ix + 300 * SS, iy + 40 * SS], fill=sil)           # rock island
    sd.polygon([(ix - 210 * SS, iy - 20 * SS), (ix - 120 * SS, iy - 82 * SS), (ix - 40 * SS, iy - 28 * SS)], fill=sil)
    torii(sd, ix + 20 * SS, iy - 18 * SS, 215 * SS, sil)
    for k in range(7):  # pines on the island
        tx = ix - 250 * SS + k * 38 * SS; th = (50 + rng.random() * 55) * SS
        for j in range(4):
            wdt = (34 - j * 7) * SS; yb = iy - 26 * SS - th * j * 0.28
            sd.polygon([(tx - wdt, yb), (tx + wdt, yb), (tx, yb - th * 0.45)], fill=sil)
        sd.rectangle([tx - 3 * SS, iy - 28 * SS, tx + 3 * SS, iy - 20 * SS], fill=sil)
    img.alpha_composite(sl)
    # island reflection
    rf = sl.crop((0, int(iy - 260 * SS), SW, int(iy + 30 * SS))).transpose(Image.FLIP_TOP_BOTTOM)
    rf = rf.filter(ImageFilter.GaussianBlur(3 * SS)); a = rf.getchannel("A").point(lambda v: int(v * 0.30)); rf.putalpha(a)
    img.alpha_composite(rf, (0, int(iy + 30 * SS)))
    # shoreline fog + foreground sakura branch (top-left)
    fg = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); fd = ImageDraw.Draw(fg)
    blooms = blossom_branch(fd, rng, -40 * SS, SH * 0.07, SW * 0.36, SH * 0.20, pal["branch"] + (255,), pal["bloom"], steps=70)
    blooms += blossom_branch(fd, rng, SW * 0.04, SH * 0.30, SW * 0.20, SH * 0.12, pal["branch"] + (255,), pal["bloom"], steps=40, spread=.8)
    draw_blooms(fg, rng, blooms, [c + (int(150 + rng.random() * 100),) for c in pal["bloom"] for _ in range(3)])
    img.alpha_composite(fg.filter(ImageFilter.GaussianBlur(0.5 * SS)))
    # drifting petals
    pl = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); pd = ImageDraw.Draw(pl)
    for _ in range(70):
        x, y = rng.random() * SW, rng.random() * SH * 0.85; r = (3 + rng.random() * 5) * SS; rot = rng.random() * 6.28
        c = pal["bloom"][int(rng.random() * len(pal["bloom"]))] + (int(120 + rng.random() * 120),)
        pts = [(x + math.cos(rot + k * 1.2566) * r * (1.0 if k % 2 == 0 else .55), y + math.sin(rot + k * 1.2566) * r * (0.55 if k % 2 == 0 else .3)) for k in range(5)]
        pd.polygon(pts, fill=c)
    img.alpha_composite(pl.filter(ImageFilter.GaussianBlur(0.4 * SS)))
    # vignette
    v = np.zeros((SH, SW), np.float32); yy, xx = np.mgrid[0:SH, 0:SW]
    v = ((xx / SW - .5) ** 2 * 1.2 + (yy / SH - .5) ** 2 * 1.5); v = np.clip(v * pal["vig"], 0, 0.55)
    vig = Image.new("RGBA", (SW, SH), (0, 0, 0, 0)); vig.putalpha(Image.fromarray((v * 255).astype(np.uint8)))
    vig_rgb = Image.new("RGBA", (SW, SH), pal["vig_col"] + (0,)); vig_rgb.putalpha(vig.getchannel("A"))
    img.alpha_composite(vig_rgb)
    out = img.convert("RGB").resize((W, H), Image.LANCZOS)
    # fine grain to stop 8-bit gradient banding
    g = np.random.default_rng(seed).normal(0, 1.1, (H, W, 1))
    arr = np.clip(np.asarray(out).astype(np.float32) + g, 0, 255).astype(np.uint8)
    Image.fromarray(arr).save(os.path.join(OUT, name), optimize=True)
    print("wrote", name)

MIDNIGHT = dict(
    night=True,
    sky=[(0, "#0b0b16"), (.30, "#181826"), (.52, "#2c2745"), (.66, "#5a4a82")],
    orb=(0.72, 0.24, 0.072), orb_col=(243, 238, 255), orb_shade=(150, 140, 190), halo=(180, 170, 255), cloud=(150, 130, 210),
    m=[(66, 58, 104), (46, 41, 78), (30, 28, 54)], mist=(150, 135, 205), snow=(214, 208, 244),
    lake=[(0, "#2a2543"), (.45, "#171627"), (1, "#0c0c18")],
    sil=(14, 14, 24), branch=(20, 17, 30), bloom=[(245, 194, 231), (243, 168, 214), (255, 220, 240)], vig=1.0, vig_col=(5, 5, 12))
DAWN = dict(
    night=False,
    sky=[(0, "#9aa6e8"), (.35, "#d9b6e4"), (.56, "#f5c6cf"), (.66, "#ffdcc4")],
    orb=(0.70, 0.30, 0.062), orb_col=(255, 244, 232), orb_shade=(255, 214, 190), halo=(255, 214, 200), cloud=(255, 236, 232),
    m=[(176, 150, 200), (146, 120, 178), (104, 86, 140)], mist=(255, 232, 238), snow=(255, 246, 250),
    lake=[(0, "#d7b4d3"), (.5, "#8f7db4"), (1, "#5a4d82")],
    sil=(58, 44, 84), branch=(70, 46, 70), bloom=[(255, 190, 216), (255, 160, 196), (255, 225, 236)], vig=0.55, vig_col=(70, 50, 100))

if __name__ == "__main__":
    make("midnight-lake.png", MIDNIGHT, 7)
    make("sakura-dawn.png", DAWN, 11)
