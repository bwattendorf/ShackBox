#!/usr/bin/env python3
"""Bake ShackBox's time-zone table (TZ.BIN) from Natural Earth (public
domain) GeoJSON files.

    python3 -I tools/tzbake/tzbake.py TIME_ZONES ADMIN0 ADMIN1 OUT

TIME_ZONES  ne_10m_time_zones.geojson
ADMIN0      ne_50m_admin_0_countries.geojson
ADMIN1      ne_50m_admin_1_states_provinces.geojson

The earth is cut into rows of ROW_CDEG hundredths of a degree of
latitude; each row is a list of runs (end column, entry) over columns of
COL_CDEG hundredths of a degree of longitude. An entry is a standard UTC
offset in minutes and a daylight-saving rule. The offset comes from the
time-zone polygons; the rule from the country (and, for the United
States, Canada and Australia, the state or province) by the table in
RULES below. Format: docs/TZ_FORMAT.md. Standard library only.
"""
import json
import struct
import sys
import zlib

ROW_CDEG = 10   # 0.1 degree rows
COL_CDEG = 5    # 0.05 degree columns
ROWS = 18000 // ROW_CDEG
COLS = 36000 // COL_CDEG

NONE, US, EU, AU, NZ, UNKNOWN = 0, 1, 2, 3, 4, 255

# Countries that keep daylight saving time by one of the rules built in
# (ISO 3166-1 alpha-2). Facts as of 2026, from memory: see the format doc.
EU_RULE = set(
    "AT BE BG HR CY CZ DK EE FI FR DE GR HU IE IT LV LT LU MT NL PL PT RO SK SI ES SE "
    "GB NO CH LI AD MC SM VA AL BA ME MK RS XK UA FO GI AX IM JE GG".split()
)
US_RULE = set("US CA BS BM PM".split())
AU_RULE = set("AU NF".split())
NZ_RULE = set("NZ".split())
# Places that keep daylight saving time by rules not built in.
UNKNOWN_RULE = set("CL PY CU HT TC IL PS LB EG MA EH MD GL".split())
# States and provinces without daylight saving time in countries that
# otherwise keep it.
NO_DST_STATES = {"US": {"AZ", "HI"}, "CA": {"SK", "YT"}, "AU": {"QLD", "NT", "WA"}}
# Standard offsets (minutes) where the time-zone polygons (about 2011-2014)
# are older than a change. Whole countries:
COUNTRY_OFFSET = {
    "TR": 180,   # Turkey, UTC+3 all year since 2016
    "VE": -240,  # Venezuela, 2016
    "KZ": 300,   # Kazakhstan, one zone since 2024
    "KP": 540,   # North Korea, back to UTC+9 in 2018
    "SD": 120,   # Sudan, 2017
    "SS": 120,   # South Sudan, 2021
    "MA": 60,    # Morocco, UTC+1 since 2018 (Ramadan changes not built)
    "EH": 60,
}
# States and regions: Yukon has kept UTC-7 all year since 2020; Russia's
# regions as they have been since its 2014, 2016 and 2020 changes (Sakha,
# which spans three zones, is handled below).
RU_OFFSET = {}
for codes, off in [
    ("KGD", 120),
    ("SAM UD AST SAR ULY", 240),
    ("BA CHE KGN ORE PER SVE TYU KHM YAN", 300),
    ("OMS", 360),
    ("ALT AL KEM KK KYA NVS TOM TY", 420),
    ("IRK BU", 480),
    ("ZAB AMU", 540),
    ("PRI KHA YEV", 600),
    ("MAG SAK", 660),
    ("KAM CHU", 720),
]:
    for c in codes.split():
        RU_OFFSET[c] = off
STATE_OFFSET = {("CA", "YT"): -420}
# How far (in columns along a row) a coastal water cell takes the country
# of the nearest land: the 1:50m coastlines put many harbour cities just
# off the land.
COAST_FILL = 10


def rows_of(features, value_of):
    """For each row, a list of (x0, x1, value) intervals."""
    crossings = [dict() for _ in range(ROWS)]
    for fi, f in enumerate(features):
        v = value_of(f)
        if v is None or f.get("geometry") is None:
            continue
        g = f["geometry"]
        polys = g["coordinates"] if g["type"] == "MultiPolygon" else [g["coordinates"]]
        for poly in polys:
            for ring in poly:
                for (x1, y1), (x2, y2) in zip(ring, ring[1:] + ring[:1]):
                    if y1 == y2:
                        continue
                    lo, hi = min(y1, y2), max(y1, y2)
                    # Rows whose centre latitude lies in [lo, hi).
                    r0 = int((90.0 - hi) * 100 / ROW_CDEG - 0.5)
                    r1 = int((90.0 - lo) * 100 / ROW_CDEG - 0.5) + 1
                    for r in range(max(r0, 0), min(r1, ROWS - 1) + 1):
                        lat = 90.0 - (r + 0.5) * ROW_CDEG / 100
                        if lo <= lat < hi:
                            x = x1 + (lat - y1) * (x2 - x1) / (y2 - y1)
                            crossings[r].setdefault(fi, []).append(x)
    out = []
    for r in range(ROWS):
        iv = []
        for fi, xs in crossings[r].items():
            xs.sort()
            v = value_of(features[fi])
            for a, b in zip(xs[0::2], xs[1::2]):
                iv.append((a, b, v))
        out.append(iv)
    return out


def fill_coast(row):
    """Give water cells near land the land's value, from either side."""
    last, gap = None, 0
    left = [None] * COLS
    for c in range(COLS):
        if row[c] is not None:
            last, gap = row[c], 0
        else:
            gap += 1
            if last is not None and gap <= COAST_FILL:
                left[c] = (gap, last)
    last, gap = None, 0
    for c in range(COLS - 1, -1, -1):
        if row[c] is not None:
            last, gap = row[c], 0
            continue
        gap += 1
        cand = left[c]
        if last is not None and gap <= COAST_FILL and (cand is None or gap < cand[0]):
            cand = (gap, last)
        if cand is not None:
            row[c] = cand[1]


def col_of(lon):
    return min(max(int(round((lon + 180.0) * 100 / COL_CDEG)), 0), COLS)


def paint(row, intervals):
    for a, b, v in intervals:
        c0, c1 = col_of(a), col_of(b)
        if c1 > c0:
            row[c0:c1] = [v] * (c1 - c0)


def main():
    tz_path, a0_path, a1_path, out_path = sys.argv[1:5]
    tz = json.load(open(tz_path))["features"]
    a0 = json.load(open(a0_path))["features"]
    a1 = json.load(open(a1_path))["features"]

    def offset(f):
        z = f["properties"].get("zone")
        return None if z is None else int(round(float(z) * 60))

    def country(f):
        p = f["properties"]
        c = p.get("ISO_A2_EH") or p.get("ISO_A2")
        return c if c and c != "-99" else None

    keep = {"USA": "US", "CAN": "CA", "AUS": "AU", "RUS": "RU"}

    def state(f):
        p = f["properties"]
        c = keep.get(p.get("adm0_a3"))
        if not c:
            return None
        code = (p.get("iso_3166_2") or "").split("-")[-1]
        if c == "AU":
            code = {"QLD": "QLD", "NT": "NT", "WA": "WA"}.get(code, code)
        return (c, code)

    tz_rows = rows_of(tz, offset)
    c_rows = rows_of(a0, country)
    s_rows = rows_of(a1, state)

    entries = []
    index = {}

    def entry(off, rule):
        k = (off, rule)
        if k not in index:
            index[k] = len(entries)
            entries.append(k)
        return index[k]

    rows = []
    for r in range(ROWS):
        # Offsets: nautical (15 degree bands) where no polygon says.
        offs = [int(round(((c + 0.5) * COL_CDEG / 100 - 180.0) / 15.0)) * 60 for c in range(COLS)]
        paint(offs, tz_rows[r])
        ctry = [None] * COLS
        paint(ctry, c_rows[r])
        st = [None] * COLS
        paint(st, s_rows[r])
        fill_coast(ctry)
        fill_coast(st)
        runs = []
        for c in range(COLS):
            cc, s, off = ctry[c], st[c], offs[c]
            rule = NONE
            if cc in EU_RULE:
                rule = EU
            elif cc in US_RULE:
                rule = US
            elif cc in AU_RULE:
                rule = AU
            elif cc in NZ_RULE:
                rule = NZ
            elif cc in UNKNOWN_RULE:
                rule = UNKNOWN
            off = COUNTRY_OFFSET.get(cc, off)
            if s is not None:
                if s[1] in NO_DST_STATES.get(s[0], ()):
                    rule = NONE
                off = STATE_OFFSET.get(s, off)
                if s[0] == "RU":
                    # Russia: the table; Sakha one hour back from 2011's
                    # all-year summer time the polygons show; elsewhere
                    # (unlisted European Russia, Crimea as kept there) +3.
                    off = RU_OFFSET.get(s[1], off - 60 if s[1] == "SA" else 180)
            e = entry(off, rule)
            if runs and runs[-1][1] == e:
                runs[-1][0] = c + 1
            else:
                runs.append([c + 1, e])
        rows.append(runs)
    if len(entries) > 255:
        sys.exit("too many entries")

    body = bytearray()
    row_off = []
    for runs in rows:
        row_off.append(len(body))
        for end, e in runs:
            body += struct.pack("<HB", end, e)
    row_off.append(len(body))
    head = bytearray(b"SBXTZ1")
    head += struct.pack("<HHHHB", ROWS, COLS, ROW_CDEG, COL_CDEG, len(entries))
    for off, rule in entries:
        head += struct.pack("<hB", off, rule)
    table = b"".join(struct.pack("<I", o) for o in row_off)
    data = bytes(head) + table + bytes(body)
    data += struct.pack("<I", zlib.crc32(data) & 0xFFFFFFFF)
    open(out_path, "wb").write(data)
    runs = sum(len(r) for r in rows)
    print(f"{out_path}: {len(data)} bytes, {len(entries)} entries, {runs} runs")


if __name__ == "__main__":
    main()
