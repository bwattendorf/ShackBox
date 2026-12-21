#!/usr/bin/env python3
"""Writes tests/ocean.osm: a MADE-UP map (not OpenStreetMap data) in open
water in the middle of the North Atlantic (30.00..30.06 N, 40.06..40.00 W),
where no roads or towns exist, for the tiled-map tests. MIT.

  python3 tools/mapbake/tests/make_ocean.py > tools/mapbake/tests/ocean.osm

The pbf copies are made from it with web/test/pbfwrite.js (see
tools/mapbake/tests/make_ocean_pbf.js).
"""
import math

LAT0, LON0 = 30.0, -40.06
nodes = []  # (id, lat, lon, tags)
ways = []   # (id, refs, tags)
nid = [1]
wid = [1000]


def node(lat, lon, tags=()):
    i = nid[0]
    nid[0] += 1
    nodes.append((i, round(lat, 7), round(lon, 7), list(tags)))
    return i


def way(refs, tags):
    ways.append((wid[0], refs, list(tags)))
    wid[0] += 1


def line(pts, tags):
    way([node(a, b) for a, b in pts], tags)


# A street grid, 2 km square, 300 m apart, gently wiggling (points every 25 m).
for k in range(8):
    off = 0.0027 * k
    n = 80
    line([(LAT0 + 0.010 + off + 0.0001 * math.sin(j / 5.0), LON0 + 0.010 + 0.0230 * j / n) for j in range(n + 1)], [("highway", "residential")])
    line([(LAT0 + 0.010 + 0.0200 * j / n, LON0 + 0.010 + 0.0031 * k + 0.0001 * math.cos(j / 4.0)) for j in range(n + 1)], [("highway", "service" if k % 2 else "residential")])
# A winding primary road across the whole area (and beyond it), every ~20 m.
n = 400
line([(LAT0 - 0.005 + 0.070 * j / n + 0.004 * math.sin(j / 20.0), LON0 - 0.005 + 0.070 * j / n) for j in range(n + 1)], [("highway", "primary")])
# A straight motorway east-west, long segments.
line([(LAT0 + 0.0412, LON0 - 0.01 + 0.02 * j) for j in range(5)], [("highway", "motorway"), ("ref", "X 1")])
# A meandering river.
n = 300
line([(LAT0 + 0.003 + 0.054 * j / n, LON0 + 0.045 + 0.006 * math.sin(j / 12.0)) for j in range(n + 1)], [("waterway", "river")])
# An island's coast, counter-clockwise (land on the left), closed.
n = 200
ring = [node(LAT0 + 0.048 + 0.006 * math.sin(2 * math.pi * j / n), LON0 + 0.012 + 0.008 * math.cos(2 * math.pi * j / n) * (1 + 0.1 * math.sin(7 * 2 * math.pi * j / n))) for j in range(n)]
way(ring + [ring[0]], [("natural", "coastline")])
# Things the baker drops.
line([(LAT0 + 0.02, LON0 + 0.02), (LAT0 + 0.021, LON0 + 0.021)], [("highway", "footway")])
line([(LAT0 + 0.03, LON0 + 0.03), (LAT0 + 0.0301, LON0 + 0.0301)], [("building", "yes")])
# Places, one of each kind, invented names.
node(LAT0 + 0.020, LON0 + 0.020, [("place", "city"), ("name", "Port Nowhere")])
node(LAT0 + 0.035, LON0 + 0.050, [("place", "town"), ("name", "Driftwood")])
node(LAT0 + 0.005, LON0 + 0.030, [("place", "village"), ("name", "Gull & Tern")])
node(LAT0 + 0.0465, LON0 + 0.012, [("place", "hamlet"), ("name", "Isla Ficticia")])
node(LAT0 + 0.040, LON0 + 0.040, [("place", "locality"), ("name", "Open Water")])


def esc(s):
    return s.replace("&", "&amp;").replace('"', "&quot;").replace("<", "&lt;").replace(">", "&gt;")


out = ["<?xml version='1.0' encoding='UTF-8'?>", '<osm version="0.6">']
for i, lat, lon, tags in nodes:
    a = f' <node id="{i}" lat="{lat:.7f}" lon="{lon:.7f}"'
    if tags:
        out.append(a + ">" + "".join(f'<tag k="{esc(k)}" v="{esc(v)}"/>' for k, v in tags) + "</node>")
    else:
        out.append(a + "/>")
for i, refs, tags in ways:
    out.append(f' <way id="{i}">' + "".join(f'<nd ref="{r}"/>' for r in refs) + "".join(f'<tag k="{esc(k)}" v="{esc(v)}"/>' for k, v in tags) + "</way>")
out.append("</osm>")
print("\n".join(out))
