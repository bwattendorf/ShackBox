#!/usr/bin/env python3
"""A PC preview of MENU > MAPS > CLOCK, the world map page, 480 x 272.

    python3 tools/worldpreview.py [--map card/WORLD.MAP] [--utc 2026-12-16T14:30]
                                  [-o preview.png] [--scale 2]

Reads WORLD.MAP as the radio does (src/app/world_map.h's layout, CRC
checked), shades day, the gray line, nautical twilight and night for the
UTC time given with the same equations (NOAA's Solar Calculator, in
floating point here) and the same colours as src/app/world_draw.c, draws the
30-degree grid, the sun, our place and some made-up stations (N0CALL-style
calls only), and the panels with sample text. A picture to look at before
the radio: the fonts are the PC's, not the radio's.
"""
import argparse
import datetime
import math
import struct
import zlib

from PIL import Image, ImageDraw, ImageFont

W, H = 360, 180
SCREEN = (480, 272)
TOP = 23 + 22                           # the status bar and the title bar
SRC = {"FT8": (0x60, 0xDC, 0x8C), "FT4": (0x40, 0xCE, 0xEC), "WSPR": (0xB4, 0x8C, 0xFF),
       "APRS": (0xFF, 0xB8, 0x40), "DV": (0xFF, 0x5A, 0x6E)}


def read_map(path):
    f = open(path, "rb").read()
    if f[:8] != b"SBWMAP1\n" or struct.unpack("<HH", f[8:12]) != (W, H):
        raise SystemExit(f"{path}: not a 360 x 180 map file")
    if zlib.crc32(f[:-4]) & 0xFFFFFFFF != struct.unpack("<I", f[-4:])[0]:
        raise SystemExit(f"{path}: bad CRC")
    n = f[12]
    pal = [tuple(f[16 + 3 * i:19 + 3 * i]) for i in range(n)]
    px, at = [], 16 + 3 * n
    while at < len(f) - 4:
        b = f[at]
        at += 1
        run = (b & 15) + 1
        if run == 16:
            run = 16 + f[at]
            at += 1
        px += [b >> 4] * run
    assert len(px) == W * H
    return pal, px


def subsolar(t):
    """NOAA Solar Calculator: the subsolar latitude and longitude, degrees."""
    j2000 = datetime.datetime(2000, 1, 1, 12, tzinfo=datetime.timezone.utc)
    d = (t - j2000).total_seconds() / 86400
    T = d / 36525
    l0 = (280.46646 + 36000.76983 * T) % 360
    m = math.radians(357.52911 + 35999.05029 * T)
    e = 0.016708634 - 0.000042037 * T
    c = (1.914602 - 0.004817 * T) * math.sin(m) + 0.019993 * math.sin(2 * m) + 0.000289 * math.sin(3 * m)
    om = math.radians(125.04 - 1934.136 * T)
    lam = math.radians(l0 + c - 0.00569 - 0.00478 * math.sin(om))
    eps = math.radians(23.439291 - 0.0130042 * T + 0.00256 * math.cos(om))
    dec = math.degrees(math.asin(math.sin(eps) * math.sin(lam)))
    y = math.tan(eps / 2) ** 2
    L = math.radians(l0)
    eqt = 4 * math.degrees(y * math.sin(2 * L) - 2 * e * math.sin(m) + 4 * e * y * math.sin(m) * math.cos(2 * L)
                           - 0.5 * y * y * math.sin(4 * L) - 1.25 * e * e * math.sin(2 * m))
    minutes = t.hour * 60 + t.minute + t.second / 60
    lon = -(minutes - 720 + eqt) / 4
    lon = (lon + 180) % 360 - 180
    return dec, lon


def level(lat, lon, slat, slon):
    s = (math.sin(math.radians(lat)) * math.sin(math.radians(slat)) +
         math.cos(math.radians(lat)) * math.cos(math.radians(slat)) * math.cos(math.radians(lon - slon)))
    return 0 if s >= 0 else 1 if s >= -math.sin(math.radians(6)) else 2 if s >= -math.sin(math.radians(12)) else 3


def shades(rgb):
    """world_draw.c's make_colour: day, gray line, nautical, night; and with the grid"""
    keep, blue = (255, 150, 100, 70), (0, 4, 10, 16)
    out = []
    for lv in range(4):
        r = min(255, rgb[0] * keep[lv] // 255 + (10 if lv == 1 else 0))
        g = rgb[1] * keep[lv] // 255
        b = min(255, rgb[2] * keep[lv] // 255 + blue[lv])
        out.append(((r, g, b), (r + (200 - r) // 4, g + (210 - g) // 4, b + (220 - b) // 4)))
    return out


def xy(lat, lon):
    return min(W - 1, max(0, int((lon + 180) * W / 360))), min(H - 1, max(0, int((90 - lat) * H / 180)))


def font(size, bold=False):
    for name in (("DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf"),):
        for d in ("/usr/share/fonts/truetype/dejavu/",):
            try:
                return ImageFont.truetype(d + name, size)
            except OSError:
                pass
    return ImageFont.load_default()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--map", default="card/WORLD.MAP")
    ap.add_argument("--utc", default="2026-12-16T14:30")
    ap.add_argument("-o", "--out", default="preview.png")
    ap.add_argument("--scale", type=int, default=1, help="also enlarge the picture this many times")
    a = ap.parse_args()
    t = datetime.datetime.fromisoformat(a.utc).replace(tzinfo=datetime.timezone.utc)
    pal, px = read_map(a.map)
    slat, slon = subsolar(t)
    cols = [shades(c) for c in pal]

    img = Image.new("RGB", SCREEN, (6, 9, 14))
    d = ImageDraw.Draw(img)
    # the status bar and the title bar, as the radio's look
    d.rectangle((0, 0, 479, 22), fill=(16, 22, 32))
    d.text((8, 4), "14.074.00  USB-D", fill=(0x60, 0xDC, 0x8C), font=font(13, True))
    d.rectangle((0, 23, 479, 44), fill=(27, 34, 48))
    d.text((240, 26), "CLOCK", fill=(236, 240, 245), font=font(15, True), anchor="mt")
    # the map
    for y in range(H):
        lat = 90 - y - 0.5
        for x in range(W):
            lon = x - 180 + 0.5
            lv = level(lat, lon, slat, slon)
            grid = x % 30 == 0 or y % 30 == 0
            img.putpixel((x, TOP + y), cols[px[y * W + x]][lv][1 if grid else 0])
    # made-up stations: (call, lat, lon, source, approximate, age minutes)
    me = (41.5, -73.0)
    stations = [
        ("N0CALL", 51.5, -0.1, "FT8", 0, 2), ("N1CALL", 48.9, 2.3, "FT8", 0, 5),
        ("N2CALL", -33.9, 151.2, "WSPR", 0, 20), ("N3CALL", 35.7, 139.7, "FT4", 0, 1),
        ("N4CALL", 40.4, -3.7, "FT8", 0, 40), ("N5CALL", 41.0, -74.2, "APRS", 0, 3),
        ("N6CALL", 41.2, -73.6, "APRS", 0, 9), ("N7CALL", 37.0, -120.0, "DV", 1, 1),
        ("N8CALL", 54.4, -2.1, "DV", 1, 6), ("N9CALL", -23.5, -46.6, "WSPR", 0, 70),
        ("N0CALM", 59.3, 18.1, "FT8", 0, 12), ("N0CALN", 19.4, -99.1, "FT8", 0, 3),
        ("N0CALP", -26.2, 28.0, "WSPR", 0, 30), ("N0CALQ", 64.1, -21.9, "FT8", 0, 8),
    ]
    for call, lat, lon, src, approx, age in sorted(stations, key=lambda s: -s[5]):
        x, y = xy(lat, lon)
        opa = 255 if age <= 15 else int(255 - (255 - 80) * (age - 15) / 105)
        c = tuple(int(v * opa / 255) for v in SRC[src])
        r = 3 if approx else 2
        box = (x - r, TOP + y - r, x + r, TOP + y + r)
        if approx:
            d.ellipse(box, outline=c)
        else:
            d.ellipse(box, fill=c, outline=(0, 0, 0))
    x, y = xy(slat, slon)
    d.ellipse((x - 5, TOP + y - 5, x + 5, TOP + y + 5), fill=(255, 224, 64), outline=(0, 0, 0))
    x, y = xy(*me)
    d.line((x - 5, TOP + y, x + 5, TOP + y), fill=(255, 255, 255), width=2)
    d.line((x, TOP + y - 5, x, TOP + y + 5), fill=(255, 255, 255), width=2)
    # the farthest station placed by its own locator or position, the last hour
    def km(la1, lo1, la2, lo2):
        p1, p2, dl = math.radians(la1), math.radians(la2), math.radians(lo2 - lo1)
        return round(6371 * math.acos(min(1, math.sin(p1) * math.sin(p2) + math.cos(p1) * math.cos(p2) * math.cos(dl))))
    dx = max((km(me[0], me[1], s[1], s[2]), s[0], s[3]) for s in stations if not s[4] and s[5] <= 60)
    # the panel beside the map
    px0, y0, f12, dim, fg = 366, TOP + 2, font(11), (120, 132, 148), (236, 240, 245)
    elev = 90 - math.degrees(math.acos(
        math.sin(math.radians(me[0])) * math.sin(math.radians(slat)) +
        math.cos(math.radians(me[0])) * math.cos(math.radians(slat)) * math.cos(math.radians(me[1] - slon))))
    lines = [
        (0, "UTC", dim, f12), (12, t.strftime("%H:%M:%S"), fg, font(16, True)),
        (34, t.strftime("%Y-%m-%d"), dim, f12),
        (50, "Local " + (t - datetime.timedelta(hours=5)).strftime("%H:%M:%S"), fg, f12),
        (66, "FN31pr GPS", fg, f12),
        (82, f"Sun {elev:+.0f}° " + ["day", "gray line", "twilight", "night"][level(me[0], me[1], slat, slon)],
         fg, f12),
        (102, "HOTSPOT", dim, f12), (116, "linked", (0x60, 0xDC, 0x8C), f12), (130, "XRF000 A", dim, f12),
        (150, f"DX 1h {dx[0]} km", fg, f12), (164, f"{dx[1]} {dx[2]}", dim, f12),
    ]
    for dy, text, colour, fnt in lines:
        d.text((px0, y0 + dy), text, fill=colour, font=fnt)
    # the return key
    d.rounded_rectangle((480 - 6 - 58, 272 - 6 - 36, 480 - 6, 272 - 6), radius=7, fill=(34, 44, 60),
                        outline=(44, 58, 76))
    d.text((480 - 6 - 29, 272 - 6 - 18), "↵", fill=fg, font=font(18, True), anchor="mm")
    # under the map: the counts, the DV calls
    counts = {}
    for s in stations:
        counts[s[3]] = counts.get(s[3], 0) + 1
    for i, src in enumerate(("FT8", "FT4", "WSPR", "APRS", "DV")):
        d.text((4 + i * 72, TOP + H + 4), f"{src} {counts.get(src, 0)}", fill=SRC[src], font=f12)
    d.text((4, TOP + H + 22), "DV: N7CALL D-STAR now | N8CALL DMR 6m", fill=dim, font=f12)
    if a.scale > 1:
        img = img.resize((SCREEN[0] * a.scale, SCREEN[1] * a.scale), Image.NEAREST)
    img.save(a.out)
    print(f"{a.out}: sun over {slat:.2f}, {slon:.2f}")


if __name__ == "__main__":
    main()
